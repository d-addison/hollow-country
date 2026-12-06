"""Aggregate checks and disposable regeneration; alternate worlds write their own receipts."""
import argparse
from dataclasses import dataclass
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from tools.package import world as worlds
from tools.validate import dayz_build
from tools.release.rpt_summary import filtered
from tools.release.ship_inputs import ADDONS
from tools.validate import native_symbols

ROOT = Path(__file__).resolve().parents[2]
WORKSHOP = Path('/mnt/g/SteamLibrary/steamapps/workshop/content/221100')
NATIVE_SCRIPTS = dayz_build.native_scripts_dir()
NAMES_INDEX_CHECK = 'vanilla_names_index'
LOOT_OUTPUT = 'mission/hollow-country/loot-points/additions-interiors.json'
# Preserve the complete integration baseline, then audit the geometry-generated
# #348 candidates. None denotes a repo input, never an installed mission snapshot.
LOOT_REVISIONS = (('prior', 'd5ff0870c71c'), ('candidate', None))
LOOT_CANDIDATE = 'tools/package/interior_points_townshelf.json'
# Full-client checks took 671 s and 393 s on the release host. Allow about 3x headroom when opted in.
GEOMETRY_COMPARE_TIMEOUTS = {'loot_point_preserve': 2100, 'new_buildings': 1200}

# These CLIs only reproduce the same bytes/deltas as their receipt adapter.
# Keep the other CLIs: they include independent retention, inventory or wiring checks.
REPRODUCTION_CHECKS = frozenset({
    'ai_route_precompute', 'loot_slack', 'inventory_sizes', 'variety_packs',
    'firearms', 'snafu_optional', 'tactical_flava_optional',
})


@dataclass(frozen=True)
class Generator:
    name: str
    arguments: tuple[str, ...]
    inputs: tuple[str, ...] = ()
    success: str = 'existing offline check passed'
    package: str = 'tools.package'
    # Generators whose outputs are bound in config/generated-digests.json; a repo-local derived
    # document set (the pitfall cards) is compared by its own --check and has no digest contract.
    digest: bool = True
    # Seconds per child when the global --timeout is lower (0 = use the global value). Set only from a
    # measured worst case with 3x headroom, never as a blanket raise.
    timeout: int = 0


# All check-capable generators live here, including positional check subcommands.
GENERATORS = (
    Generator('activity_check', ('--check-plan',), package='tools.release', digest=False,
              success='every registered use counter has a smoke plan row'),
    Generator('admin_world_catalog', ('--check',)),
    Generator('ai_route_precompute', ('--check', '--workshop', '{workshop}'), ('ai_roads',)),
    Generator('military_loot', ('--check',)),
    Generator('loot_boost', ('check', '--source', '{source}'), ('source',),
              'every stock weapons-category row is hoarder-flagged or listed as not a firearm', digest=False),
    # One staged plan (stock mission copy, travel layer, loot boost, pack rows, feasibility graph). Measured cost is
    # set after the first host run; until then the global timeout applies.
    Generator('loot_slack', ('--check', '--source', '{source}'), ('source',),
              'committed table is a fixpoint of the staged plan'),
    # Measured 2026-11-22 on this WSL host with other workers loading /mnt/d and /mnt/g (118 vanilla
    # PBOs, 13 Workshop dirs; every PBO open costs about 12 ms there). Direct --check child: 6-7 s.
    # Digest compare child (regenerate + installed snapshot, both reading the PBOs once now): quiet
    # host 14-22 s, loaded host up to 45.5 s (inventory_sizes) and 25.7 s (variety_packs).
    # Timeout = 3 x the loaded worst case, rounded: 150 s and 80 s.
    Generator('inventory_sizes', ('--check', '--addons', '{addons}', '--workshop', '{workshop}'),
              ('addons', 'inventory_stack'), timeout=150),
    Generator('variety_packs', ('--check', '--addons', '{addons}', '--workshop', '{workshop}', '--source', '{source}'),
              ('addons', 'source', 'variety_packs'), timeout=80),
    Generator('firearms', ('generate', '--check', '--source', '{source}'), ('source',),
              'committed bytes match fresh generation'),
    Generator('loot_point_preserve', ('--check', '--prior', '{prior}', '--candidate', '{candidate}',
                                     '--out', LOOT_OUTPUT)),
    Generator('loot_support_audit', ('--survey-164423', 'check', '--addons', '{addons}',
                                     '--stock-proto', '{source}/mapgroupproto.xml'),
              ('geometry_addons', 'source'), '164423 receiver survey matches installed stock collision and reach',
              digest=False, timeout=180),
    Generator('snafu_optional', ('generate', '--check', '--source', '{source}', '--report', '{snafu_report}'),
              ('source', 'snafu_report'), 'committed bytes match fresh generation'),
    Generator('tactical_flava_optional', ('generate', '--check', '--source', '{source}', '--report', '{tactical_flava_report}'),
              ('source', 'tactical_flava_report'), 'committed bytes match fresh generation'),
    Generator('gui_icons', ('check',)),
    Generator('gen_modules', ('--check',), (), 'module manifests match the code and the MODULE_STATUS rows'),
    Generator('economy', (), ('source',)),
    Generator('ai_patrols', (), ('source',)),
    Generator('anims_config', (), ('addons',)),
    Generator('new_buildings', ('check', '--mission', '{source}'), ('source',),
              'shipped layer dry-run passed; CLI does not regenerate geometry'),
    Generator('dead_drop_candidates', ('--check', '--mission', '{source}'), ('source',), package='tools.audit'),
    Generator('pitfall_cards', ('--check',), (), 'committed docs/pitfalls cards match fresh generation',
              package='tools.validate', digest=False),
    # Composed-sites groundwork (wh-sites): repo-local derived tables compared by their own check, no digest contract.
    Generator('site_geometry', ('--check', '--addons', '{addons}'), ('addons',),
              'committed class geometry matches fresh measurement', digest=False),
    Generator('site_survey', ('check',), (), 'committed survey candidates and format match fresh generation',
              digest=False),
)
# The aggregate has --check but is an orchestrator, not a generator. Never recurse.
EXCLUDED_CHECK_MODULES = {
    'regenerate_all': 'aggregate orchestrator; would recursively invoke itself',
    'generated_digests': 'digest orchestrator; checked separately before release packaging',
    'hc_events': 'install-time CE scene installer with no committed outputs; friend_bundle runs hc_events.validate on every bundle build',
    'site_composer': 'no committed composed layers exist yet: they are built only after the native survey import '
                     '(config/sites/survey/roads.json and cells.json); until then its check refuses by design and '
                     'site_rules validates the inputs',
    'shelf_fit': 'host-only calibration over installed models (shorter of Geometry and first visual LOD bounds); intentionally not a '
                 'required preland step; shelf-fit.json is reproduced with shelf_fit check on a host with the game',
}


def check_names_index(values):
    """The committed names-only vanilla index against the native scripts cache.

    Compared in-process (no child): SKIP, reported as needs-host-check, where the cache is missing."""
    return native_symbols.check_names_index(values['native_scripts'])


def diagnostic(result):
    """One bounded, privacy-filtered reason, never raw child output."""
    lines = (result.stderr + '\n' + result.stdout).splitlines()
    for line in reversed(lines):
        safe = filtered(line)
        if safe and safe.strip():
            return safe.strip()[:300]
    return 'no publishable diagnostic'


def preservation_input(label, revision, timeout):
    """Exact historical baseline or the committed, geometry-evidenced candidates."""
    if revision is None:
        return (ROOT / LOOT_CANDIDATE).read_bytes()
    result = subprocess.run(['git', 'show', f'{revision}:{LOOT_OUTPUT}'], cwd=ROOT,
                            capture_output=True, text=True, errors='replace', timeout=timeout)
    if result.returncode:
        raise ValueError(f'historical {label} input unavailable: ' + diagnostic(result))
    return result.stdout.encode() if isinstance(result.stdout, str) else result.stdout


def missing_inputs(generator, values):
    for name in generator.inputs:
        if name == 'ai_roads':
            if not worlds.is_legacy(values.get('world', worlds.DEFAULT_WORLD)):
                # The world-aware producer owns its road pin and source lookup.
                # Never probe the legacy road_bytes adapter for another world.
                continue
            from tools.package.ai_route_precompute import road_bytes
            try:
                road_bytes(ROOT, values['workshop'])
            except FileNotFoundError:
                return 'installed Expansion AI road source unavailable'
        elif name == 'inventory_stack':
            # Match the generator's declared provider selection and folder aliases.
            from tools.package import inventory_sizes, inventory_sources
            rules = json.loads((ROOT / 'config/inventory-sizes.json').read_bytes())
            active = inventory_sizes.declared_sources(rules, ROOT / 'tools/setup/workshop_mods.json')
            for folder in sorted(active - {'vanilla'}):
                path = values['workshop'] / inventory_sources.WORKSHOP_FOLDERS.get(folder, folder) / 'addons'
                if not path.is_dir():
                    return 'installed inventory provider Addons directory unavailable'
        elif name == 'variety_packs':
            from tools.package import variety_packs
            if any(path is None for path in variety_packs.pack_directories(values['workshop']).values()):
                return 'installed variety pack Addons directory unavailable'
        else:
            path = values[name]
            is_file = name.endswith('_report')
            if path is None or not (path.is_file() if is_file else path.is_dir()):
                return f'required {name.replace("_", " ")} {"file" if is_file else "directory"} unavailable'
    return None


def check_generator(generator, values, timeout):
    name_world = values.get('world', worlds.DEFAULT_WORLD)
    world_args = worlds.generator_world_args(generator.name, generator.package + '.' + generator.name,
                                             name_world, ROOT)
    timeout = max(timeout, generator.timeout)
    missing = missing_inputs(generator, values)
    if missing:
        return 'SKIP', missing
    # Historical inputs and regenerated outputs stay in disposable directories.
    scratch_root = ROOT / '.scratch'
    scratch_root.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='regenerate-check-', dir=scratch_root) as scratch:
        arguments = dict(values)
        if generator.name == 'loot_support_audit' and values.get('geometry_addons'):
            arguments['addons'] = values['geometry_addons']
        if generator.name == 'loot_point_preserve' and worlds.is_legacy(name_world):
            for name, revision in LOOT_REVISIONS:
                try:
                    raw = preservation_input(name, revision, timeout)
                except ValueError as exc:
                    return 'FAIL', str(exc)
                path = Path(scratch) / (name + '.json')
                path.write_bytes(raw)
                arguments[name] = path
        validation = (bool(generator.arguments) and generator.name not in REPRODUCTION_CHECKS
                      and not (generator.name == 'loot_point_preserve' and not worlds.is_legacy(name_world)))
        if validation:
            command = [sys.executable, '-B', '-m', generator.package + '.' + generator.name,
                       *(arg.format_map(arguments) for arg in generator.arguments), *world_args]
            result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True,
                                    errors='replace', timeout=timeout)
            if result.returncode in (137, -9):
                print(f'RETRY {generator.name} exit {result.returncode}; rerunning artefact alone once', flush=True)
                result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True,
                                        errors='replace', timeout=timeout)
            if result.returncode:
                return 'FAIL', f'exit {result.returncode}: ' + diagnostic(result)
        if not generator.digest:
            return 'PASS', generator.success
        if values.get('geometry_addons'):
            timeout = max(timeout, GEOMETRY_COMPARE_TIMEOUTS.get(generator.name, 0))
        command = [sys.executable, '-B', '-m', 'tools.package.generated_digests', '--compare', generator.name,
                   '--timeout', str(timeout), *world_args]
        for key in ('addons', 'geometry_addons', 'workshop', 'source', 'snafu_report', 'tactical_flava_report', 'image_to_paa'):
            if values.get(key) is not None:
                command += ['--' + key.replace('_', '-'), str(values[key])]
        for census in values.get('native_census', []):
            command += ['--native-census', str(census)]
        result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True,
                                errors='replace', timeout=timeout)
        if result.returncode in (137, -9):
            print(f'RETRY {generator.name} exit {result.returncode}; rerunning artefact alone once', flush=True)
            result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True,
                                    errors='replace', timeout=timeout)
    if result.returncode:
        return 'FAIL', f'exit {result.returncode}: ' + diagnostic(result)
    skipped = next((line for line in result.stdout.splitlines()
                    if line.startswith('SKIP ' + generator.name + ' ')), None)
    if skipped:
        return 'SKIP', ('existing validation passed; byte regeneration: ' if validation else '') + skipped.split(' ', 2)[-1]
    if generator.name in {'economy', 'firearms', 'snafu_optional', 'tactical_flava_optional'}:
        return 'PASS', 'install-time delta generation validated; no committed outputs'
    if 'unchanged since verified receipt' in result.stdout:
        return 'PASS', 'unchanged since verified receipt'
    if 'cache-hit ' + generator.name in result.stdout:
        return 'PASS', 'committed bytes match verified cache'
    return 'PASS', 'committed bytes match fresh generation'


def positive_timeout(value):
    seconds = int(value)
    if seconds <= 0:
        raise argparse.ArgumentTypeError('timeout must be positive seconds')
    return seconds


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    worlds.add_world_arg(parser)
    parser.add_argument('--check', action='store_true', help='read-only checks (the default)')
    parser.add_argument('--require-installed', action='store_true', help='fail if any required input is skipped')
    parser.add_argument('--addons', type=Path, default=ADDONS)
    parser.add_argument('--workshop', type=Path, default=WORKSHOP, help='inventory provider Workshop root')
    parser.add_argument('--source', type=Path, default=os.environ.get('HC_GENERATED_SOURCE') or None,
                        help='pristine stock mission; default: sibling of Addons under mpmissions/dayzOffline.chernarusplus')
    parser.add_argument('--geometry-addons', type=Path, default=os.environ.get('HC_GENERATED_GEOMETRY_ADDONS') or None,
                        help='full DayZ client Addons for visual geometry (default: --addons)')
    parser.add_argument('--snafu-report', type=Path, default=os.environ.get('HC_GENERATED_SNAFU_REPORT') or None,
                        help='existing external verification report')
    parser.add_argument('--tactical-flava-report', type=Path,
                        default=os.environ.get('HC_GENERATED_TACTICAL_FLAVA_REPORT') or None,
                        help='existing external verification report')
    parser.add_argument('--reader', type=Path, default=None, help=argparse.SUPPRESS)  # legacy, ignored
    parser.add_argument('--native-scripts', type=Path, default=NATIVE_SCRIPTS,
                        help='extracted engine scripts the committed names index is compared with')
    parser.add_argument('--native-census', type=Path, action='append', default=[])
    parser.add_argument('--image-to-paa', type=Path, default=os.environ.get('HC_GENERATED_IMAGE_TO_PAA') or None,
                        help='installed ImageToPAA converter')
    parser.add_argument('--timeout', type=positive_timeout, default=60, help='seconds per child (default: 60)')
    args = parser.parse_args(argv)
    try:
        worlds.require_plain_archive(args.world)
    except ValueError as exc:
        print(str(exc))
        return 1
    values = {name: path.expanduser().resolve() if path is not None else None
              for name, path in vars(args).items() if name in
              {'addons', 'geometry_addons', 'workshop', 'source', 'snafu_report', 'tactical_flava_report', 'image_to_paa',
               'native_scripts'}}
    values['world'] = args.world
    values['native_census'] = [p.expanduser().resolve() for p in args.native_census]
    if values['source'] is None:
        values['source'] = values['addons'].parent / 'mpmissions' / worlds.world(args.world)['mission']
    counts = {'PASS': 0, 'FAIL': 0, 'SKIP': 0}
    for generator in GENERATORS:
        if not worlds.is_legacy(args.world) and generator.name in worlds.WORLD_NEUTRAL:
            continue
        try:
            status, reason = check_generator(generator, values, args.timeout)
        except subprocess.TimeoutExpired:
            status, reason = 'FAIL', 'child timed out'
        except (OSError, ValueError, KeyError, TypeError) as exc:
            status, reason = 'FAIL', 'check unavailable: ' + diagnostic(
                subprocess.CompletedProcess([], 1, '', str(exc)))
        counts[status] += 1
        print(f'{status} {generator.name} {reason}', flush=True)
    if worlds.is_legacy(args.world):
        try:
            status, reason = check_names_index(values)
        except (OSError, ValueError, KeyError, TypeError) as exc:
            status, reason = 'FAIL', 'check unavailable: ' + diagnostic(subprocess.CompletedProcess([], 1, '', str(exc)))
        counts[status] += 1
        print(f'{status} {NAMES_INDEX_CHECK} {reason}', flush=True)
    elif counts['FAIL'] == 0 and counts['SKIP'] == 0:
        command = [sys.executable, '-B', '-m', 'tools.package.generated_digests', '--update',
                   '--world', args.world, '--require-installed', '--timeout', str(args.timeout)]
        for key in ('addons', 'geometry_addons', 'workshop', 'source', 'snafu_report',
                    'tactical_flava_report', 'image_to_paa'):
            if values.get(key) is not None:
                command += ['--' + key.replace('_', '-'), str(values[key])]
        for census in values['native_census']:
            command += ['--native-census', str(census)]
        result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True,
                                errors='replace', timeout=1800)
        if result.returncode:
            counts['FAIL'] += 1
            print('FAIL generated_digests ' + diagnostic(result))
    failed = counts['FAIL'] > 0 or ((args.require_installed or not worlds.is_legacy(args.world))
                                     and counts['SKIP'] > 0)
    print(f'regenerate_all: {"fail" if failed else "pass"} '
          f'checked={counts["PASS"] + counts["FAIL"]} failed={counts["FAIL"]} skipped={counts["SKIP"]}')
    return 1 if failed else 0


if __name__ == '__main__':
    raise SystemExit(main())
