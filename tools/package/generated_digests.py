"""Input/output receipts for generated artefacts; update only after byte comparison."""
import argparse
import ast
from contextlib import contextmanager, redirect_stderr, redirect_stdout
from dataclasses import dataclass
import hashlib
import importlib
import io
import json
import os
import shutil
from pathlib import Path
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

from tools.package import world as worlds
from tools.release.ship_inputs import ADDONS
from tools.release.rpt_summary import filtered
from tools.setup.winproc import InteropError

ROOT = Path(__file__).resolve().parents[2]
# A --check run whose host-only inputs are missing is not a pass: it exits with this code and names
# the test_queue submit line that runs the check on the lead host.
NEEDS_HOST_CHECK = 3
MANIFEST = Path('config/generated-digests.json')
RECEIPT_SCHEMA = 2
CACHE = Path.home() / '.cache/hollow-country/receipts'
_ACTIVE_TRACE = None
_IMPORT_TRACES = {}


class MissingInput(ValueError):
    """Installed evidence unavailable (CLI skip, release refusal)."""


@dataclass(frozen=True)
class Contract:
    name: str
    module: str
    outputs: tuple[str, ...]
    inputs: tuple[str, ...] = ()
    external_outputs: tuple[str, ...] = ()
    subprocess_reads: bool = False


def _contracts():
    """Use generators' declared inventories, including install-time-only deltas."""
    from tools.package import admin_world_catalog as admin, economy, gui_icons as icons
    from tools.package import snafu_optional as snafu, tactical_flava_optional as tf
    from tools.package import inventory_sizes, new_buildings, ai_route_precompute, variety_packs
    from tools.audit import gapcov_regions
    delta = tuple(sorted(economy.DELTA_FILES))
    package_data = ('tools/package/*.json', 'config/military-loot.json')
    common = (*package_data, 'config/loot-dispositions.json', 'mission/hollow-country/economy-profiles/*.json')
    return (
        Contract('dead_drop_candidates', 'tools.audit.dead_drop_candidates',
                 ('mission/hollow-country/world/dead-drop-candidates.json',)),
        Contract('ai_route_precompute', 'tools.package.ai_route_precompute', ai_route_precompute.OUTPUTS,
                 (ai_route_precompute.PINS, 'mission/hollow-country/ai/caravans.json',
                  'tools/setup/workshop_mods.json')),
        Contract('admin_world_catalog', 'tools.package.admin_world_catalog', admin.OUTPUTS,
                 (*admin.JSON_INPUTS, *admin.CE_INPUTS, 'config/map-overlays/layers/*.json')),
        Contract('military_loot', 'tools.package.military_loot', ('mission/hollow-country/ce/types.xml',), package_data),
        Contract('loot_slack', 'tools.package.loot_slack', ('tools/package/loot_slack.json',),
                 (*common, 'mission/hollow-country/loot-points/*.json', 'mission/hollow-country/ce/*.xml')),
        Contract('inventory_sizes', 'tools.package.inventory_sizes',
                 ('mods/HollowCountry/config.cpp', 'mods/HollowCountryExpansionAI/config.cpp',
                  str(inventory_sizes.PACK_TABLE.relative_to(ROOT))),
                 ('config/inventory-sizes.json', 'tools/setup/workshop_mods.json', *package_data), subprocess_reads=True),
        Contract('variety_packs', 'tools.package.variety_packs', variety_packs.OUTPUTS,
                 (variety_packs.RULES, variety_packs.FLOOR_POLICY, 'tools/setup/workshop_mods.json')),
        Contract('firearms', 'tools.package.firearms', (), common, delta),
        Contract('loot_point_preserve', 'tools.package.loot_point_preserve',
                 ('mission/hollow-country/loot-points/additions-interiors.json',),
                 ('config/loot-*.json', 'config/interior*.json', 'tools/package/interior_themes/*.json',
                  'tools/package/*.json', 'tools/package/regenerate_all.py')),
        Contract('snafu_optional', 'tools.package.snafu_optional', (), common, tuple(sorted(snafu.economy.DELTA_FILES))),
        Contract('tactical_flava_optional', 'tools.package.tactical_flava_optional', (), common, tuple(sorted(tf.DELTA_FILES))),
        Contract('gui_icons', 'tools.package.gui_icons',
                 tuple(str(icons.SOURCE / (n + '.png')) for n in icons.ICONS) +
                 tuple(str(icons.OUTPUT / (n + '.paa')) for n in icons.ICONS) + (str(icons.MANIFEST),), subprocess_reads=True),
        Contract('new_buildings', 'tools.package.new_buildings', (str(new_buildings.PATH),),
                 ('config/map-overlays/**/*.json', 'mission/hollow-country/ce/hc-event-sites.json',
                  str(new_buildings.FLOOR_POLICY),
                  'config/loot-*.json', 'tools/package/*.json', 'tools/package/interior_themes/*.json')),
        Contract('economy', 'tools.package.economy', (), common, delta),
        # Repo-local: manifests are the inputs; code and docs drift is gen_modules --check (run by regenerate_all).
        Contract('gen_modules', 'tools.package.gen_modules', (),
                 ('modules/*.module.json', 'modules/module.schema.json')),
        Contract('ai_patrols', 'tools.audit.gapcov_regions',
                 ('mission/hollow-country/ai/sites.json', gapcov_regions.DERIVED_SIDECAR)),
        Contract('anims_config', 'tools.anim.ce_variants',
                 ('mods/HollowCountryAnims/config.cpp', 'mission/hollow-country/infected/variants.json')),
    )


def manifest_path(name_world=worlds.DEFAULT_WORLD):
    worlds.world(name_world)
    return MANIFEST if worlds.is_legacy(name_world) else Path('config/generated-digests.' + name_world + '.json')


def contracts(name_world=worlds.DEFAULT_WORLD):
    worlds.require_plain_archive(name_world)
    # Inventory construction imports generators before their adapters run. Attribute
    # import-time reads to the tools modules on the stack, then retain only each
    # generator's import closure (never the inventory's combined read set).
    with trace_inputs() as trace:
        inventory = _contracts()
    for module, observed in trace.owners.items():
        prior = _IMPORT_TRACES.setdefault(module, ({}, {}))
        prior[0].update(observed[0])
        prior[1].update(observed[1])
    if worlds.is_legacy(name_world):
        return inventory
    selected = []
    for contract in inventory:
        if contract.name in worlds.WORLD_NEUTRAL:
            continue
        worlds.generator_world_args(contract.name, contract.module, name_world, ROOT)
        # World-bound outputs outside the mission root cannot be guessed. The
        # producer declares its own inventory and reproduction adapter together.
        module = importlib.import_module(contract.module)
        if not callable(getattr(module, 'receipt_contract', None)):
            raise ValueError('world_generator_unsupported=' + contract.name)
        own = module.receipt_contract(name_world)
        if not isinstance(own, Contract) or own.name != contract.name or own.module != contract.module:
            raise ValueError('world_generator_unsupported=' + contract.name)
        selected.append(own)
    return tuple(selected)


def sha(data):
    return hashlib.sha256(data).hexdigest()


_LARGE_SHA = {}
LARGE_FILE = 16 * 1024 * 1024


# Large installed files (PBOs over /mnt) cost most of a release check: about 6 minutes of
# streaming per process on this host. Their hashes persist across processes, keyed on the full
# stat identity (path, device, inode, size, mtime, ctime); any rewrite (a Steam update) changes
# the key. HC_FILE_SHA_CACHE=0 turns the persistent layer off.
FILE_SHA_CACHE = Path.home() / '.cache/hollow-country/file-sha'


def _stat_key(path, stat):
    return '\0'.join(map(str, (os.path.abspath(os.fspath(path)), stat.st_dev, stat.st_ino, stat.st_size,
                                stat.st_mtime_ns, stat.st_ctime_ns)))


def _persisted_sha(key):
    if os.environ.get('HC_FILE_SHA_CACHE') == '0':
        return None, None
    entry = FILE_SHA_CACHE / (hashlib.sha256(key.encode()).hexdigest() + '.json')
    try:
        record = json.loads(entry.read_bytes())
        if record.get('key') == key and len(record.get('sha256', '')) == 64:
            return entry, record['sha256']
    except (OSError, ValueError, AttributeError):
        pass
    return entry, None


def file_sha(path):
    # Installed PBOs are hashed by several contracts and again after generation.
    # Reuse a large file's hash while its stat identity holds (in process, then on disk).
    path = Path(path)
    stat = path.stat()
    large = stat.st_size >= LARGE_FILE
    key = _stat_key(path, stat) if large else None
    if large and key in _LARGE_SHA:
        return _LARGE_SHA[key]
    entry = None
    if large:
        entry, digest = _persisted_sha(key)
        if digest is not None:
            _LARGE_SHA[key] = digest
            return digest
    h = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            h.update(block)
    digest = h.hexdigest()
    # A file rewritten while it was read gets no cached hash.
    if large and _stat_key(path, path.stat()) == key:
        _LARGE_SHA[key] = digest
        if entry is not None:
            try:
                entry.parent.mkdir(parents=True, exist_ok=True)
                temp = entry.with_suffix('.tmp' + str(os.getpid()))
                temp.write_text(json.dumps({'key': key, 'sha256': digest}))
                os.replace(temp, entry)
            except OSError:
                pass
    return digest


def source_files(module, root=ROOT):
    """Follow repository imports, including lazy imports in generation functions."""
    pending, found = [module], set()
    while pending:
        name = pending.pop()
        path = Path(name.replace('.', '/') + '.py')
        if not (root / path).is_file():
            path = Path(name.replace('.', '/')) / '__init__.py'
        if path in found or not (root / path).is_file():
            continue
        found.add(path)
        name = '.'.join(path.with_suffix('').parts)
        package = path.parent
        while package != Path('.'):
            initializer = package / '__init__.py'
            if (root / initializer).is_file():
                pending.append('.'.join(package.parts) + '.__init__')
            package = package.parent
        for node in ast.walk(ast.parse((root / path).read_bytes())):
            if isinstance(node, ast.Import):
                pending.extend(alias.name for alias in node.names if alias.name.startswith('tools.'))
            elif isinstance(node, ast.ImportFrom):
                imported = node.module or ''
                if node.level:
                    base = name.split('.')[:-node.level]
                    imported = '.'.join([*base, *([imported] if imported else [])])
                if imported.startswith('tools'):
                    pending.append(imported)
                    pending.extend(imported + '.' + alias.name for alias in node.names)
    return sorted(found)


def local_snapshot(contract, root=None):
    root = ROOT if root is None else root
    names = set(contract.outputs)
    names.update(str(p) for p in source_files(contract.module, root))
    for pattern in contract.inputs:
        matches = [p for p in root.glob(pattern) if p.is_file()]
        if not matches and not any(c in pattern for c in '*?['):
            raise ValueError('committed input missing: ' + pattern)
        names.update(p.relative_to(root).as_posix() for p in matches if p.relative_to(root) != MANIFEST)
    result = {name: file_sha(root / name) for name in sorted(names)}
    for source in source_files(contract.module, root):
        module = '.'.join(source.with_suffix('').parts).removesuffix('.__init__')
        for name, digest in _IMPORT_TRACES.get(module, ({}, {}))[0].items():
            if traced_sha(root / name) != digest:
                raise ValueError('inputs changed since generator import: ' + name)
            result[name] = digest
        for directory, digest in _IMPORT_TRACES.get(module, ({}, {}))[1].items():
            if listing_sha(root / directory) != digest:
                raise ValueError('directory changed since generator import: ' + directory)
    return dict(sorted(result.items()))


def traced_sha(path):
    try:
        return file_sha(path)
    except FileNotFoundError:
        return 'missing'


_IGNORED = {}


def git_ignored(path, names):
    """Names in directory `path` that git ignores (never tracked ones); empty outside a work tree.

    Ignored entries (__pycache__, local excludes) differ between worktrees of the same commit, so a
    listing that counted them would stale receipts on a clean release tree (2026-12-05, bundle 221).
    """
    key = (str(path), tuple(names))
    if key not in _IGNORED:
        # The directory itself goes first: inside an ignored directory every name counts, or the
        # listing would be empty and blind to change.
        self_query = '../' + path.name + '/'
        query = [self_query] + [name + '/' if (path / name).is_dir() else name for name in names]
        try:
            done = subprocess.run(['git', '-C', str(path), 'check-ignore', '--stdin', '-z'], capture_output=True,
                                  input='\0'.join(query).encode() + b'\0', check=False)
        except OSError:
            done = None
        hits = set()
        if done is not None and done.returncode == 0:
            hits = {raw.decode() for raw in done.stdout.split(b'\0') if raw}
            hits = set() if self_query in hits else {hit.rstrip('/') for hit in hits}
        _IGNORED[key] = hits
    return _IGNORED[key]


def listing_sha(path):
    try:
        names = sorted(os.listdir(path))
    except FileNotFoundError:
        return 'missing'
    ignored = git_ignored(Path(path), names) if names else set()
    return sha(json.dumps([name for name in names if name not in ignored], separators=(',', ':')).encode())


class InputTrace:
    """One permanent audit hook, active only around generation, never around cache I/O."""
    def __init__(self):
        self.inputs, self.listings = {}, {}
        self.owners = {}
        self.busy = False

    def event(self, event, args):
        if self.busy or event not in {'open', 'os.listdir', 'os.scandir', 'glob.glob', 'glob.glob/2'}:
            return
        self.busy = True
        try:
            if event == 'glob.glob':
                return  # glob.glob/2 follows with the actual root_dir and dir_fd
            raw = args[0]
            if event == 'glob.glob/2' and not Path(os.fsdecode(raw)).is_absolute():
                base = Path(os.fsdecode(args[2])) if args[2] is not None else Path('.')
                if args[3] is not None and not base.is_absolute():
                    base = Path(os.readlink('/proc/self/fd/' + str(args[3]))) / base
                raw = base / os.fsdecode(raw)
            if isinstance(raw, int):
                try:
                    raw = os.readlink('/proc/self/fd/' + str(raw))
                except OSError:
                    return
                # Pipes and sockets read back as 'pipe:[N]'; only real paths are inputs
                # (2026-12-06: 88 churning 'missing' pipe entries in the receipts).
                if not os.path.isabs(raw):
                    return
            if raw is None and event in {'os.listdir', 'os.scandir'}:
                raw = '.'
            if not isinstance(raw, (str, bytes, os.PathLike)):
                return
            # Restrict by the repository name used by the reader, before any
            # filesystem probes on slow installed mounts. Keep symlink names:
            # hashing that name again must follow its current target.
            path = Path(os.fsdecode(raw))
            if not path.is_absolute():
                path = Path.cwd() / path
            if event == 'glob.glob/2':
                # scandir captures traversal; bind the static parent as well for
                # literal globs, which only probe existence and need no scandir.
                if any(c in str(path) for c in '*?['):
                    while any(c in str(path) for c in '*?['):
                        path = path.parent
                else:
                    path = path.parent
            try:
                rel = path.relative_to(ROOT).as_posix()
                normalized = Path(os.path.abspath(path)).relative_to(ROOT).as_posix()
            except ValueError:
                return
            if normalized == '.scratch' or normalized.startswith('.scratch/'):
                return
            if event == 'open':
                if path.is_dir():
                    return  # directory descriptors are bound when they are listed
                if path.suffix == '.pyc':
                    try:
                        source = Path(importlib.util.source_from_cache(str(path)))
                    except ValueError:
                        source = path
                    if source.is_file():
                        path = source
                        rel = path.relative_to(ROOT).as_posix()
                if rel not in self.inputs:
                    self.inputs[rel] = traced_sha(path)
            elif rel not in self.listings:
                self.listings[rel] = listing_sha(path)
            frame = sys._getframe(1)
            while frame:
                module = frame.f_globals.get('__name__', '')
                if ((module == 'tools' or module.startswith('tools.')) and module != __name__
                        and frame.f_code.co_name == '<module>'):
                    files, listings = self.owners.setdefault(module, ({}, {}))
                    if rel in self.inputs:
                        files[rel] = self.inputs[rel]
                    if rel in self.listings:
                        listings[rel] = self.listings[rel]
                frame = frame.f_back
        finally:
            self.busy = False


def _audit(event, args):
    if _ACTIVE_TRACE is not None:
        if event in {'socket.connect', 'socket.getaddrinfo'}:
            raise MissingInput('network input unavailable in offline receipt verification')
        _ACTIVE_TRACE.event(event, args)


sys.addaudithook(_audit)


@contextmanager
def trace_inputs():
    global _ACTIVE_TRACE
    previous, trace = _ACTIVE_TRACE, InputTrace()
    _ACTIVE_TRACE = trace
    try:
        yield trace
    finally:
        _ACTIVE_TRACE = previous


def contract_identity(contract):
    # Stored as a hash: module names are banned text in config/ (hygiene).
    identity = {'module': contract.module, 'inputs': list(contract.inputs),
                'subprocess_reads': contract.subprocess_reads,
                'dayz_build_override': os.environ.get('HC_DAYZ_BUILD')}
    return sha(json.dumps(identity, sort_keys=True, separators=(',', ':')).encode())


def cache_key(record):
    return sha(json.dumps(record, sort_keys=True, separators=(',', ':')).encode())


def store_verified(contract, record):
    CACHE.mkdir(parents=True, exist_ok=True)
    target = CACHE / (contract.name + '-' + cache_key(record) + '.json')
    fd, temporary = tempfile.mkstemp(prefix='.receipt-', dir=CACHE)
    try:
        with os.fdopen(fd, 'w') as stream:
            json.dump(record, stream, sort_keys=True, separators=(',', ':'))
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary, target)
    finally:
        Path(temporary).unlink(missing_ok=True)


def cached_record(contract, values, installed=None):
    for path in sorted(CACHE.glob(contract.name + '-*.json')):
        try:
            record = json.loads(path.read_bytes())
            if (not isinstance(record, dict) or record.get('schema') != RECEIPT_SCHEMA
                    or not isinstance(record.get('contract'), str)
                    or any(not isinstance(record.get(key), dict) for key in
                           ('inputs', 'listings', 'installed', 'outputs', 'external_outputs'))):
                raise ValueError('cache schema mismatch')
            if path.name != contract.name + '-' + cache_key(record) + '.json':
                raise ValueError('cache key mismatch')
        except (OSError, ValueError, TypeError):
            print('cache-miss reason=corrupt ' + contract.name)
            continue
        try:
            verify_record(contract, dict(record, verified=True), values, installed=installed)
        except (OSError, ValueError, TypeError, KeyError):
            continue
        return record
    return None


def require_dir(path, label):
    if path is None or not Path(path).is_dir():
        raise MissingInput(label + ' unavailable')
    return Path(path)


def require_file(path, label):
    if path is None or not Path(path).is_file():
        raise MissingInput(label + ' unavailable')
    return Path(path)


def official_ce_bytes(values):
    """Use only local bytes matching the official source pinned in the catalogue."""
    from tools.package.admin_world_catalog import CATALOG
    header = (ROOT / CATALOG).read_text(encoding='utf-8').splitlines()[:4]
    pinned = [line.removeprefix('// Stock CE sha256: ') for line in header
              if line.startswith('// Stock CE sha256: ')]
    source = values.get('source')
    supplied = values.get('official_ce') or os.environ.get('HC_GENERATED_OFFICIAL_CE')
    candidate = Path(supplied).expanduser() if supplied else (source / 'cfgeventspawns.xml' if source else None)
    path = require_file(candidate, 'pinned official CE source (offline)')
    data = path.read_bytes()
    if pinned != [sha(data)]:
        raise MissingInput('pinned official CE source (offline) unavailable')
    return data


@contextmanager
def offline_official_ce(module, data):
    original = module.urllib.request.urlopen
    def local_source(url, **kwargs):
        if url != module.UPSTREAM:
            raise ValueError('unrecognised official CE source')
        return io.BytesIO(data)
    module.urllib.request.urlopen = local_source
    try:
        yield
    finally:
        module.urllib.request.urlopen = original


def installed_snapshot(contract, values):
    """Stable file-list/content identities only; never persist installed paths/content."""
    name = contract.name
    name_world = values.get('world', worlds.DEFAULT_WORLD)
    worlds.require_plain_archive(name_world)
    if not worlds.is_legacy(name_world):
        module = importlib.import_module(contract.module)
        if not callable(getattr(module, 'receipt_installed', None)):
            raise ValueError('world_generator_unsupported=' + name)
        return module.receipt_installed(name_world, values)
    if name == 'dead_drop_candidates':
        module = importlib.import_module(contract.module)
        return module.receipt_installed(name_world, values)
    identities = {}
    if name == 'ai_route_precompute':
        from tools.package.ai_route_precompute import road_bytes
        try:
            identities['road_source'] = sha(road_bytes(ROOT, values['workshop']))
        except FileNotFoundError as exc:
            raise MissingInput('installed Expansion AI road source unavailable') from exc
    source = values.get('source')
    if name in {'economy', 'firearms', 'snafu_optional', 'tactical_flava_optional', 'loot_slack', 'military_loot'}:
        from tools.package.economy import INPUTS
        for rel in INPUTS:
            path = require_file(source / rel if source else None, 'stock mission ' + rel)
            identities['stock/' + rel] = file_sha(path)
        # CE core registrations and carrier checks read additional mission XML.
        # Bind the whole XML file list so newly registered extension files count.
        for path in sorted(source.rglob('*.xml')):
            identities['stock/' + path.relative_to(source).as_posix()] = file_sha(path)
        if name == 'loot_slack':
            # The feasibility graph also reads the tier map of the stock mission.
            identities['stock/areaflags.map'] = file_sha(require_file(source / 'areaflags.map', 'stock mission areaflags.map'))
    if name in {'ai_patrols', 'new_buildings', 'loot_point_preserve'}:
        for rel in ('mapgrouppos.xml', 'mapgroupproto.xml'):
            path = require_file(source / rel if source else None, 'stock mission ' + rel)
            identities['stock/' + rel] = file_sha(path)
    if name == 'ai_patrols':
        # gapcov_regions also consumes optional CE/territory anchor metadata.
        # Bind its complete file list so additions/removals invalidate receipts.
        paths = [source / 'cfgeventspawns.xml', *sorted((source / 'env').glob('*territories.xml'))]
        for path in paths:
            if path.is_file():
                identities['stock/' + path.relative_to(source).as_posix()] = file_sha(path)
    if name in {'snafu_optional', 'tactical_flava_optional'}:
        key = 'snafu_report' if name == 'snafu_optional' else 'tactical_flava_report'
        report = require_file(values.get(key), 'weapon pack verification report')
        # The generator validates its pinned build/file-list evidence on regeneration.
        identities['verification_report'] = file_sha(report)
    if name == 'inventory_sizes':
        from tools.package import inventory_sizes as inv, inventory_sources as sources
        rules = json.loads((ROOT / 'config/inventory-sizes.json').read_bytes())
        active = inv.declared_sources(rules, ROOT / 'tools/setup/workshop_mods.json')
        for provider in sorted(active):
            directory = values['addons'] if provider == 'vanilla' else values['workshop'] / sources.WORKSHOP_FOLDERS.get(provider, provider) / 'addons'
            if not directory.is_dir():
                raise MissingInput('inventory provider Addons unavailable')
            # Match inventory_sources.documents: pin the config member bytes it reads,
            # and the opaque file inventory. No multi-gigabyte asset hashing needed.
            members = {}
            families = ('characters_', 'gear_', 'weapon_', 'weapons_', 'vehicles_')
            for path in sorted(directory.iterdir(), key=lambda p: p.name.lower()):
                if path.suffix.lower() == '.ebo':
                    members[path.name] = 'encrypted-ebo'
                    continue
                if path.suffix.lower() != '.pbo':
                    continue
                if provider == 'vanilla' and not (path.name.startswith(families) or path.name in {'dz.pbo', 'plants.pbo'}):
                    continue
                # One buffered index and one open per PBO (same bytes as the audit reader).
                index = sources.read_index(path)
                entries = index['entries']
                bins = {e['name'].lower().replace('\\', '/')[:-3] for e in entries
                        if e['name'].lower().endswith('config.bin')}
                wanted = []
                for entry in entries:
                    member = entry['name'].lower().replace('\\', '/')
                    if not member.endswith(('config.bin', 'config.cpp')):
                        continue
                    if member.endswith('.cpp') and member[:-3] in bins:
                        continue
                    wanted.append(entry['name'])
                members[path.name] = {name: sha(data) for name, data in sources.iter_members(path, index, wanted)}
            if not members:
                raise MissingInput('inventory provider file list empty')
            identities['provider/' + provider] = sha(json.dumps(members, sort_keys=True).encode())
    if name == 'variety_packs':
        from tools.package import variety_packs
        try:
            identities.update(variety_packs.identities(values['addons'], values['workshop'], source))
        except FileNotFoundError as exc:
            raise MissingInput('installed variety pack or stock types unavailable') from exc
    if name == 'loot_point_preserve':
        from tools.package.regenerate_all import LOOT_REVISIONS, preservation_input
        for label, revision in LOOT_REVISIONS:
            identities['history/' + label] = sha(preservation_input(label, revision, values.get('timeout', 60)))
    if name in {'new_buildings', 'loot_point_preserve'}:
        # The geometry reader is in-repo (tools/audit/odol56.py); its bytes are the reader identity.
        identities['geometry_reader'] = file_sha(ROOT / 'tools/audit/odol56.py')
        directory = values.get('geometry_addons', values['addons'])
        files = sorted(directory.glob('*.pbo'))
        if not files:
            raise MissingInput('geometry Addons (installed vanilla *.pbo) unavailable')
        # Same rule as interior_points_gen.Assets(require_visual=True): the visual audit
        # needs the full client, not the dedicated-server PBOs that strip visual meshes.
        if (directory.parent / 'DayZServer_x64.exe').is_file() and not (directory.parent / 'DayZ_x64.exe').is_file():
            raise MissingInput('full DayZ client Addons unavailable (dedicated-server PBOs strip visual meshes)')
        identities['geometry_addons'] = sha(json.dumps({p.name: file_sha(p) for p in files}, sort_keys=True).encode())
        for i, census in enumerate(values.get('native_census', [])):
            identities['native_census/' + str(i)] = file_sha(require_file(census, 'native census'))
        if name == 'new_buildings' and contract.outputs:
            # Standing evidence from original native censuses is an input of the committed
            # bytes: without those exact files the output cannot be reproduced.
            committed = json.loads((ROOT / contract.outputs[0]).read_bytes())
            recorded = {row['sha256'] for row in committed.get('sources', {}).get('native_censuses', [])}
            if recorded - {file_sha(Path(c)) for c in values.get('native_census', [])}:
                raise MissingInput('original native census inputs unavailable (pass each recorded census with --native-census)')
    if name == 'anims_config':
        path = require_file(values['addons'] / 'characters_zombies.pbo', 'stock zombie addon')
        identities['characters_zombies.pbo'] = file_sha(path)
        events = require_file(source / 'db/events.xml' if source else None, 'stock infected events')
        identities['stock/db/events.xml'] = file_sha(events)
    if name == 'gui_icons':
        from tools.package.gui_icons import DEFAULT_TOOL
        tool = require_file(values.get('image_to_paa', DEFAULT_TOOL), 'ImageToPAA converter')
        identities['ImageToPAA'] = file_sha(tool)
    if name == 'admin_world_catalog':
        from tools.package.admin_world_catalog import UPSTREAM
        # The catalogue header pins the CE sha256 and the catalogue is a hashed
        # output, so only regeneration needs the pinned bytes (offline).
        identities['official_ce_source'] = UPSTREAM
    return identities


def targeted_preservation(prior, candidate, audited):
    """Keep baseline provenance and layout outside the explicitly audited extension.

    The preservation pass re-audits all coordinates, but a targeted reservation
    scan does not replace the original generation/selection provenance. Refuse
    unexpected changes to any unselected building rather than shipping them.
    """
    refreshed, refused = [], []
    rows = audited['sources']['point_preservation'].get('groups', {})
    evidence = ('building_model_sha256', 'collision_support', 'surface_sources', 'containers')
    for name, group in prior['groups'].items():
        after = audited['groups'].get(name)
        if name in candidate['groups'] or after == group:
            continue
        # A DayZ update can rebuild a building model or a support prop (1.30.164423:
        # Land_Airfield_Small_Control, Land_City_FireStation, the Land_Mil_Tent_Big tables and
        # boxes). Accept only a model refresh: the building pin or a support prop hash changed,
        # no point is added, and every prior point that is gone has a recorded physical refusal
        # against the new model. Nothing else in the group may move.
        row = rows.get(name, {})
        before_points = (group.get('containers') or {}).get('lootHCSurface', {}).get('points', [])
        after_points = ((after or {}).get('containers') or {}).get('lootHCSurface', {}).get('points', [])
        refusals = [r.get('point') for r in row.get('prior_refusals', [])]
        removed = [p for p in before_points if p not in after_points]
        support_sha = lambda g: sorted(e.get('support', {}).get('sha256') or '' for c in (g or {}).get(
            'collision_support', {}).values() for e in c)
        if (after is None or not (row.get('model_pin_changes') or support_sha(group) != support_sha(after)) or
                any(p not in before_points for p in after_points) or
                {k: v for k, v in (group.get('containers') or {}).items() if k != 'lootHCSurface'} !=
                {k: v for k, v in (after.get('containers') or {}).items() if k != 'lootHCSurface'} or
                sorted(map(tuple, removed)) != sorted(map(tuple, refusals)) or
                any(after.get(k) != group.get(k) for k in set(group) | set(after) if k not in evidence)):
            refused.append(name)
        else:
            refreshed.append(name)
    if refused:
        raise ValueError('preservation changed untargeted group: ' + ', '.join(refused))
    result = dict(prior, groups=dict(prior['groups']), sources=dict(prior['sources']))
    for name in [*candidate['groups'], *refreshed]:
        result['groups'][name] = audited['groups'][name]
    # The prior receipt is reproducible from the LOOT_REVISIONS baseline in git; inlining it nearly
    # quadrupled the shipped overlay, so bind it by digest only.
    prior_receipt = json.dumps(prior['sources']['point_preservation'], sort_keys=True, separators=(',', ':'))
    result['sources']['prior_point_preservation_sha256'] = hashlib.sha256(prior_receipt.encode()).hexdigest()
    result['sources']['point_preservation'] = audited['sources']['point_preservation']
    # Candidate input hashes in the receipt bind the reservation scan; historical
    # generation_partitions and prior_overlay_selection still describe the baseline.
    return result


def regenerate(contract, values, scratch):
    """Return freshly generated bytes, using disposable paths for CLI-only writers."""
    name_world = values.get('world', worlds.DEFAULT_WORLD)
    worlds.require_plain_archive(name_world)
    module = importlib.import_module(contract.module)
    if not worlds.is_legacy(name_world):
        if not callable(getattr(module, 'receipt_regenerate', None)):
            raise ValueError('world_generator_unsupported=' + contract.name)
        return module.receipt_regenerate(name_world, values, scratch)
    if contract.name == 'dead_drop_candidates':
        return module.receipt_regenerate(name_world, values, scratch)
    name, source = contract.name, values.get('source')
    load = lambda p: json.loads((ROOT / p).read_bytes())
    if name == 'ai_route_precompute':
        return module.plan(ROOT, workshop=values['workshop'])
    if name == 'admin_world_catalog':
        out = scratch / 'catalog.c'
        with offline_official_ce(module, official_ce_bytes(values)):
            module.generate(out)
        return {contract.outputs[0]: out.read_bytes(), contract.outputs[1]: out.with_suffix(".json").read_bytes()}
    if name == 'military_loot':
        out = scratch / 'types.xml'
        # Authored shelf tags fall back to each class's vanilla tags (#372), so the stock mission is an input.
        module.regenerate(out, require_dir(source, 'stock mission'))
        return {contract.outputs[0]: out.read_bytes()}
    if name == 'loot_slack':
        # The table is read back by the plan that rebuilds it: one staged pass from the committed table must
        # settle on it (a fixpoint up to the balance's rounding jitter), else the capacity or the types moved and the
        # table is stale.
        return {contract.outputs[0]: module.reproduce(require_dir(source, 'stock mission'))}
    if name == 'variety_packs':
        return module.generate(values['addons'], values['workshop'], source)
    if name == 'inventory_sizes':
        paths = [scratch / ('output-' + str(i)) for i in range(len(contract.outputs))]
        for rel, path in zip(contract.outputs, paths):
            path.write_bytes((ROOT / rel).read_bytes())
        command = [sys.executable, '-B', '-m', contract.module, '--write', '--addons', str(values['addons']),
                   '--workshop', str(values['workshop'])]
        for flag, path in zip(('--config', '--stack-config', '--pack-table'), paths):
            command += [flag, str(path)]
        result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True, timeout=values.get('timeout', 60))
        if result.returncode in (137, -9):
            raise MemoryError('inventory regeneration exit 137')
        if result.returncode:
            raise ValueError('inventory regeneration refused')
        return {rel: path.read_bytes() for rel, path in zip(contract.outputs, paths)}
    if name in {'economy', 'firearms', 'snafu_optional', 'tactical_flava_optional'}:
        if name == 'economy':
            files = module.generate(source, load('mission/hollow-country/economy-profiles/contextual-pilot.json'),
                                    roster=load('tools/package/firearms_roster.json'))
            if set(files) != set(contract.external_outputs):
                raise ValueError('declared install-time output inventory differs')
            return {'external/' + p: data for p, data in files.items()}
        if name == 'firearms':
            files = module.generate(source, load('tools/package/firearms_roster.json'))
        else:
            key = 'snafu_report' if name == 'snafu_optional' else 'tactical_flava_report'
            files = module.generate(source, json.loads(module.ALLOWLIST_PATH.read_bytes()),
                                    json.loads(values[key].read_bytes()))
        if set(files) != set(contract.external_outputs):
            raise ValueError('declared install-time output inventory differs')
        # These deltas are not committed or included in the release PBOs.
        return {'external/' + p: data for p, data in files.items()}
    if name == 'gen_modules':
        module.check()  # no committed outputs: the manifests, scripts and MODULE_STATUS rows must agree
        return {}
    if name == 'ai_patrols':
        # The legacy ai_patrols seed is now authored (routes/tuning/HC43). The
        # final producer preserves it and rebuilds only gapcov regional rows.
        # Copy all repository inputs; the writer's outputs stay disposable.
        shutil.copytree(ROOT / 'mission/hollow-country', scratch / 'mission/hollow-country')
        # The repository-only derived sidecar carries the alternate-world rows forward.
        sidecar = ROOT / module.DERIVED_SIDECAR
        (scratch / module.DERIVED_SIDECAR).parent.mkdir(parents=True)
        shutil.copyfile(sidecar, scratch / module.DERIVED_SIDECAR)
        if module.main(['--repo', str(scratch), '--stock-mission', str(source), '--write']):
            raise ValueError('regional AI sites generation refused')
        return {p: (scratch / p).read_bytes() for p in contract.outputs}
    if name == 'anims_config':
        # Reproduce both outputs of ce_variants.main, including its policy derivation.
        policy = load('mission/hollow-country/infected/variants.json')
        classes, _, _ = module.stock_config(values['addons'], policy)
        policy['substitutions'], policy['ce_pose_coverage'] = module.derive(
            (source / 'db/events.xml').read_bytes(), policy, classes)
        policy['accessories']['explicit_classes'] = {
            n: b for n, b in policy['accessories']['explicit_classes'].items()
            if n in module.PUBLIC}
        policy['accessories']['explicit_classes'].update({
            r['to']: r['from'] for r in policy['substitutions'] if r['to'].startswith('HC_')})
        config = module.render((ROOT / contract.outputs[0]).read_text(), policy, values['addons'])
        return {contract.outputs[0]: config.encode(),
                contract.outputs[1]: (json.dumps(policy, indent=2) + '\n').encode()}
    if name == 'gui_icons':
        from tools.package.gui_icons import DEFAULT_TOOL
        try:
            module.build(scratch, values.get('image_to_paa', DEFAULT_TOOL))
        except InteropError as exc:
            raise MissingInput('ImageToPAA Windows interop unavailable') from exc
        return {p: (scratch / p).read_bytes() for p in contract.outputs}
    if name == 'new_buildings':
        addons = values.get('geometry_addons', values['addons'])
        data = module.generate(addons, source, scratch / 'geometry', values.get('native_census', []))
        return {contract.outputs[0]: data}
    if name == 'loot_point_preserve':
        from tools.package.regenerate_all import LOOT_REVISIONS, preservation_input
        addons = values.get('geometry_addons', values['addons'])
        history = []
        for label, revision in LOOT_REVISIONS:
            path = scratch / (label + '.json')
            path.write_bytes(preservation_input(label, revision, values.get('timeout', 60)))
            history.append(path)
        # Audit every baseline and candidate coordinate, preserving passing prior
        # points before filling remaining space. No live mission supplies bundle data.
        parts = []
        for index in range(4):
            doc = module.preserve(*history, addons, source / 'mapgroupproto.xml', (index, 4),
                                  refresh_models=True)
            parts.append(scratch / ('preserve-' + str(index) + '.json'))
            parts[-1].write_bytes(module.encode(doc))
        doc = module.merge(parts)
        committed = json.loads((ROOT / contract.outputs[0]).read_bytes())
        audit = committed['sources']['point_preservation'].get('historical_candidate_loss_audit')
        if audit is not None:
            doc['sources']['point_preservation']['historical_candidate_loss_audit'] = audit
        module.check(*history, doc)  # the merge path of the CLI annotates the receipt in place
        prior, candidate = [json.loads(path.read_bytes()) for path in history]
        doc = targeted_preservation(prior, candidate, doc)
        return {contract.outputs[0]: module.encode(doc)}
    raise ValueError('no regeneration adapter: ' + name)


def difference_summary(path, committed, fresh):
    """Bounded entry-level evidence; formatting-only drift remains a byte failure."""
    def xml_entry(node):
        return (node.tag, sorted(node.attrib.items()), (node.text or '').strip(),
                sorted(xml_entry(child) for child in node))

    try:
        if path.endswith('.xml'):
            before, after = [
                {node.get('name'): xml_entry(node) for node in ET.fromstring(raw)}
                for raw in (committed, fresh)]
        elif path.endswith('.json'):
            docs = [json.loads(raw) for raw in (committed, fresh)]
            before, after = [{row['Id']: row for row in doc['Sites']} for doc in docs]
            metadata = []
            def fields(left, right, prefix=''):
                if isinstance(left, dict) and isinstance(right, dict):
                    for key in sorted(left.keys() | right.keys()):
                        if key == 'Sites' and not prefix:
                            continue
                        fields(left.get(key), right.get(key), prefix + '/' + key)
                elif left != right:
                    metadata.append(prefix)
            fields(*docs)
        else:
            return 'byte/format difference'
        added = sorted(after.keys() - before.keys())
        removed = sorted(before.keys() - after.keys())
        changed = sorted(k for k in before.keys() & after.keys() if before[k] != after[k])
        examples = ','.join((changed + added + removed)[:5])
        detail = ('; metadata=' + ','.join(metadata[:3])) if path.endswith('.json') and metadata else ''
        return f'entries added={len(added)} removed={len(removed)} changed={len(changed)}' + detail + (
            '; examples=' + examples if examples else '; formatting or document metadata differs')
    except (ValueError, KeyError, TypeError, ET.ParseError):
        return 'byte/structure difference'


RETRY_HEADROOM = 2 * 1024 ** 3


def cgroup_headroom():
    """Smallest free memory (bytes) along this process's cgroup chain; None when unbounded or unreadable."""
    try:
        relative = Path('/proc/self/cgroup').read_text().strip().split('\n')[0].split(':', 2)[2]
    except (OSError, IndexError):
        return None
    node, free = Path('/sys/fs/cgroup' + relative), None
    while str(node).startswith('/sys/fs/cgroup'):
        try:
            limit = (node / 'memory.max').read_text().strip()
            if limit != 'max':
                left = int(limit) - int((node / 'memory.current').read_text())
                free = left if free is None else min(free, left)
        except (OSError, ValueError):
            pass
        if node == node.parent:
            break
        node = node.parent
    return free


def wait_for_memory_headroom():
    """Before the one retry: drop garbage, then wait (bounded) while a shared memory slice is full.

    Other sessions' commands share the agent slice; an allocation failure there is usually their
    load, not ours, and an immediate retry hits the same wall.
    """
    import gc
    import time
    gc.collect()
    limit = float(os.environ.get('HC_MEMORY_RETRY_WAIT', '300'))
    start = time.monotonic()
    free = cgroup_headroom()
    while free is not None and free < RETRY_HEADROOM and time.monotonic() - start < limit:
        time.sleep(10)
        free = cgroup_headroom()
    waited = int(time.monotonic() - start)
    if free is None:
        return 'cgroup headroom unknown'
    return 'cgroup headroom %dM after %ds' % (free // 1024 ** 2, waited)


def retry_memory(name, action):
    try:
        return action()
    except (MemoryError, OSError, subprocess.CalledProcessError) as exc:
        if isinstance(exc, OSError) and exc.errno != 12:
            raise
        if isinstance(exc, subprocess.CalledProcessError) and exc.returncode not in (137, -9):
            raise
        print('RETRY ' + name + ' MemoryError/exit 137/ENOMEM; rerunning artefact alone once ('
              + wait_for_memory_headroom() + ')', flush=True)
        return action()


def fresh_record(contract, values, installed=None):
    return retry_memory(contract.name, lambda: _fresh_record(contract, values, installed))


def _fresh_record(contract, values, installed=None):
    before = local_snapshot(contract)
    if installed is None:
        installed = installed_snapshot(contract, values)
    scratch = ROOT / '.scratch'
    scratch.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='receipts-', dir=scratch) as tmp, \
            redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
        with trace_inputs() as trace:
            fresh = regenerate(contract, values, Path(tmp))
        # Committed outputs are compared with the bytes of an earlier run below.
        # External deltas have no committed bytes: reproduce them twice so a
        # nondeterministic writer cannot certify a receipt.
        again, repeated = InputTrace(), fresh
        if contract.external_outputs or not contract.outputs:
            second = Path(tmp) / 'second'
            second.mkdir()
            with trace_inputs() as again:
                repeated = regenerate(contract, values, second)
        if fresh != repeated:
            paths = sorted(fresh.keys() | repeated.keys())
            detail = next((p + '; ' + difference_summary(p, fresh.get(p, b''), repeated.get(p, b''))
                           for p in paths if fresh.get(p) != repeated.get(p)), 'inventory differs')
            raise ValueError('second-run diff: ' + detail)
    external = {p.removeprefix('external/'): data for p, data in fresh.items() if p.startswith('external/')}
    fresh = {p: data for p, data in fresh.items() if not p.startswith('external/')}
    if set(external) != set(contract.external_outputs):
        raise ValueError('install-time output inventory differs')
    if set(fresh) != set(contract.outputs):
        raise ValueError('declared output inventory differs')
    for path, data in fresh.items():
        if (ROOT / path).read_bytes() != data:
            raise ValueError('committed bytes differ: ' + path + '; ' + difference_summary(path, (ROOT / path).read_bytes(), data))
    inputs = dict(before)
    for name, digest in {**trace.inputs, **again.inputs}.items():
        if name in inputs and inputs[name] != digest:
            raise ValueError('inputs changed during regeneration')
        inputs[name] = digest
    listings = {}
    for source in source_files(contract.module, ROOT):
        module = '.'.join(source.with_suffix('').parts).removesuffix('.__init__')
        listings.update(_IMPORT_TRACES.get(module, ({}, {}))[1])
    listings.update(trace.listings)
    listings.update(again.listings)
    if (before != local_snapshot(contract) or installed != installed_snapshot(contract, values)
            or any(traced_sha(ROOT / p) != h for p, h in inputs.items())
            or any(listing_sha(ROOT / p) != h for p, h in listings.items())
            or any(again.inputs[p] != h for p, h in trace.inputs.items() if p in again.inputs)
            or any(again.listings[p] != h for p, h in trace.listings.items() if p in again.listings)):
        raise ValueError('inputs changed during regeneration')
    # A later artefact may reuse a module imported lazily by this one. Retain
    # only module-initialization reads, not another caller's runtime policies.
    for observed in (trace.owners, again.owners):
        for module, (files, directories) in observed.items():
            prior = _IMPORT_TRACES.setdefault(module, ({}, {}))
            prior[0].update(files)
            prior[1].update(directories)
    record = {'schema': RECEIPT_SCHEMA, 'contract': contract_identity(contract),
              'inputs': dict(sorted(inputs.items())), 'listings': dict(sorted(listings.items())),
              'installed': installed,
              'outputs': {p: sha(data) for p, data in sorted(fresh.items())},
              'external_outputs': {p: sha(data) for p, data in sorted(external.items())}}
    try:
        store_verified(contract, record)
    except OSError:
        print('cache-unavailable ' + contract.name + ' verified result not cached', flush=True)
    return record


def verify_record(contract, recorded, values, installed=None):
    if installed is None:
        installed = installed_snapshot(contract, values)
    verify_local(contract, recorded)
    if recorded.get('installed') != installed:
        raise ValueError('installed input identity differs')


def verify_local(contract, recorded):
    """Repository half of a receipt: schema, contract, inputs, listings and outputs."""
    if not isinstance(recorded, dict) or recorded.get('schema') != RECEIPT_SCHEMA:
        raise ValueError('stale-receipt-schema')
    if recorded.get('verified') is not True:
        raise ValueError('no byte-verified digest receipt')
    if recorded.get('contract') != contract_identity(contract):
        raise ValueError('generator contract differs')
    current = local_snapshot(contract)
    current.update({p: traced_sha(ROOT / p) for p in recorded.get('inputs', {})})
    if recorded.get('inputs') != current:
        raise ValueError('committed input/source/output digest differs')
    if recorded.get('listings') != {p: listing_sha(ROOT / p) for p in recorded.get('listings', {})}:
        raise ValueError('directory listing differs')
    if set(recorded.get('outputs', {})) != set(contract.outputs):
        raise ValueError('output inventory differs')
    for path, digest in recorded['outputs'].items():
        if file_sha(ROOT / path) != digest:
            raise ValueError('output digest differs: ' + path)
    if set(recorded.get('external_outputs', {})) != set(contract.external_outputs):
        raise ValueError('install-time output inventory differs')


def verify_release(tree, addons, workshop, waive_unavailable=False, world=worlds.DEFAULT_WORLD):
    """Run the pinned checker before any release-tree injection or packaging.

    Strict by default. waive_unavailable is for local test builds only: an
    artefact whose installed inputs are absent on this host (checker SKIP) is
    returned as a named waiver instead of refusing. FAIL (missing/pending
    receipt, changed inputs, stale outputs) still refuses. Callers record the
    waivers in BUILD_MANIFEST; the release gate refuses any bundle carrying them.
    """
    argv = [sys.executable, '-B', '-m', 'tools.package.generated_digests', '--check',
            '--addons', str(addons), '--workshop', str(workshop)]
    worlds.require_plain_archive(world)
    if not worlds.is_legacy(world):
        argv += ['--world', world]
    if waive_unavailable:
        argv.append('--waive-unavailable')
    else:
        argv.insert(5, '--require-installed')
    result = subprocess.run(argv, cwd=tree, capture_output=True, text=True, timeout=1800)
    waived = []
    for line in result.stdout.splitlines():
        safe = filtered(line)
        if safe:
            print(safe[:400], flush=True)
        parts = line.split(' ', 2)
        if waive_unavailable and len(parts) >= 2 and parts[0] == 'SKIP':
            waived.append({'artefact': parts[1], 'reason': filtered(parts[2])[:200] if len(parts) > 2 else ''})
    if result.returncode:
        raise ValueError('generated artefact digest verification refused release')
    for item in waived:
        print('WAIVER generated_digests ' + item['artefact'] + ' installed input unavailable (local test build only)',
              flush=True)
    return {'strict': not waive_unavailable, 'waived_unavailable': waived}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    worlds.add_world_arg(parser)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--check', action='store_true')
    mode.add_argument('--update', action='store_true')
    mode.add_argument('--compare', help=argparse.SUPPRESS)
    parser.add_argument('--all', action='store_true', help='update all artefacts (the default)')
    parser.add_argument('--full', action='store_true', help='force fresh byte reproduction')
    parser.add_argument('--reuse-verified', action='store_true', help=argparse.SUPPRESS)
    parser.add_argument('--lead-refresh', action='store_true', help=argparse.SUPPRESS)
    parser.add_argument('--artefact', action='append', help='limit receipt updates to named artefacts')
    parser.add_argument('--require-installed', action='store_true')
    parser.add_argument('--waive-unavailable', action='store_true',
                        help='local test builds and the CI profile: report skipped artefacts but exit 0')
    parser.add_argument('--addons', type=Path, default=ADDONS)
    parser.add_argument('--geometry-addons', type=Path, default=os.environ.get('HC_GENERATED_GEOMETRY_ADDONS') or None,
                        help='full DayZ client Addons for visual geometry (default: --addons)')
    parser.add_argument('--workshop', type=Path, default=Path('/mnt/g/SteamLibrary/steamapps/workshop/content/221100'))
    parser.add_argument('--source', type=Path, default=os.environ.get('HC_GENERATED_SOURCE'))
    parser.add_argument('--reader', type=Path, default=None, help=argparse.SUPPRESS)  # legacy, ignored
    parser.add_argument('--native-census', type=Path, action='append', default=[])
    for flag in ('image-to-paa', 'snafu-report', 'tactical-flava-report', 'official-ce'):
        parser.add_argument('--' + flag, type=Path,
                            default=os.environ.get('HC_GENERATED_' + flag.upper().replace('-', '_')))
    parser.add_argument('--timeout', type=int, default=60)
    args = parser.parse_args(argv)
    try:
        worlds.require_plain_archive(args.world)
    except ValueError as exc:
        print(str(exc))
        return 1
    if args.timeout <= 0:
        parser.error('--timeout must be positive')
    if not args.native_census and os.environ.get('HC_GENERATED_NATIVE_CENSUS'):
        try:
            paths = json.loads(os.environ['HC_GENERATED_NATIVE_CENSUS'])
            if not isinstance(paths, list) or not all(isinstance(p, str) for p in paths):
                raise ValueError('expected paths')
            args.native_census = [Path(p).expanduser().resolve() for p in paths]
        except ValueError:
            parser.error('HC_GENERATED_NATIVE_CENSUS must be a JSON array of local paths')
    values = {k: v for k, v in vars(args).items() if v is not None and k != 'reader'}
    for key in ('source', 'geometry_addons', 'image_to_paa', 'snafu_report', 'tactical_flava_report', 'official_ce'):
        if values.get(key) is not None:
            values[key] = Path(values[key]).expanduser().resolve()
    values['source'] = values.get('source') or args.addons.parent / 'mpmissions' / worlds.world(args.world)['mission']
    path = ROOT / manifest_path(args.world)
    try:
        manifest = json.loads(path.read_bytes())
        if not isinstance(manifest, dict) or manifest.get('schema') != 1 or not isinstance(manifest.get('artefacts'), dict):
            raise ValueError('invalid digest manifest schema')
    except (OSError, ValueError):
        if not args.update and not args.compare:
            print('FAIL generated_digests ' + ('missing or invalid digest manifest' if worlds.is_legacy(args.world)
                                                 else 'world_receipts_missing=' + args.world))
            return 1
        manifest = {'schema': 1, 'artefacts': {}}
    try:
        inventory = contracts() if worlds.is_legacy(args.world) else contracts(args.world)
    except ValueError as exc:
        print('FAIL generated_digests ' + str(exc))
        return 1
    if not worlds.is_legacy(args.world) and set(manifest['artefacts']) - {c.name for c in inventory}:
        print('FAIL generated_digests artefact inventory differs')
        return 1
    failures = skips = 0
    if args.compare and args.compare not in {c.name for c in inventory}:
        parser.error('unknown generator')
    if not args.compare and not args.update and set(manifest['artefacts']) != {c.name for c in inventory}:
        print('FAIL generated_digests artefact inventory differs')
        failures += 1
    if args.artefact and (not args.update or set(args.artefact) - {c.name for c in inventory}):
        parser.error('--artefact requires --update and known artefact names')
    for contract in inventory:
        if args.artefact and contract.name not in args.artefact:
            continue
        if args.compare and contract.name != args.compare:
            continue
        try:
            recorded = manifest['artefacts'].get(contract.name)
            installed = retry_memory(contract.name, lambda: installed_snapshot(contract, values))
            current = False
            try:
                verify_record(contract, recorded, values, installed=installed)
                current = True
            except MissingInput:
                raise
            except (ValueError, OSError, TypeError, KeyError):
                pass
            if current and not args.full:
                if args.compare:
                    # A current receipt is already a byte-verified result over this
                    # exact map. Seed the shared cache without repeating generation.
                    record = {key: value for key, value in recorded.items() if key != 'verified'}
                    try:
                        store_verified(contract, record)
                    except OSError:
                        print('cache-unavailable ' + contract.name + ' verified result not cached', flush=True)
                print('PASS ' + contract.name + ' unchanged since verified receipt')
                continue
            if not (args.update or args.compare or args.full or args.lead_refresh):
                verify_record(contract, recorded, values, installed=installed)  # publish the precise stale reason
            record = None if args.full and not args.reuse_verified else cached_record(contract, values, installed=installed)
            if record is not None:
                print('cache-hit ' + contract.name)
            else:
                record = fresh_record(contract, values, installed=installed)
            if args.update:
                manifest['artefacts'][contract.name] = dict(verified=True, **record)
            elif not args.compare and not current:
                if args.lead_refresh:
                    print('PASS ' + contract.name + ' stale-receipt (lead refresh)')
                    continue
                verify_record(contract, recorded, values, installed=installed)
            detail = 'byte-verified digest contract' if contract.outputs else 'install-time delta generation validated'
            if contract.name == 'gen_modules':
                detail = 'manifest digest contract; scripts and MODULE_STATUS rows agree'
            print('PASS ' + contract.name + ' ' + detail)
        except MissingInput as exc:
            skips += 1
            if args.update:
                try:
                    verify_local(contract, manifest['artefacts'].get(contract.name))
                except (ValueError, OSError, TypeError, KeyError) as stale:
                    # A skipped regeneration must not leave a record that --check will reject later.
                    failures += 1
                    print('FAIL ' + contract.name + ' committed record is stale (' + filtered(str(stale))[:120]
                          + ') and ' + str(exc) + '; rerun --update where it is available')
                    continue
            print(('FAIL' if args.require_installed else 'SKIP') + ' ' + contract.name + ' ' + str(exc))
        except Exception as exc:
            # CLI boundary: failed generator diagnostics must not emit private tracebacks.
            failures += 1
            reason = filtered(str(exc)).replace('\n', ' ')[:300]
            print('FAIL ' + contract.name + ' ' + (reason or 'regeneration refused'))
    if args.update:
        # Only proven records are replaced; failed or unavailable entries stay pending/stale.
        path.write_text(json.dumps(manifest, indent=2, sort_keys=True) + '\n')
    if failures or (args.require_installed and skips):
        return 1
    if skips and not (args.update or args.compare or args.waive_unavailable):
        # Host-only inputs are missing (worker checkout): a skip is never a pass here.
        from tools.release.test_queue import submit_line
        print('STATUS needs-host-check: %d artefact(s) could not be verified without host-only inputs' % skips)
        print('SUBMIT ' + submit_line(ROOT))
        return NEEDS_HOST_CHECK
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
