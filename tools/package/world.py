"""World table, the shared --world argument and per-world boot waivers (map-agnostic phase 1, P1-C).

Harness tools take --world (default chernarusplus). Without --world every tool keeps its
legacy Chernarus behaviour byte for byte; `world_explicit` tells a tool whether the
operator named a world. config/worlds/<world>.json lists the B.5 expected-missing
waivers; the legacy world takes none. A waiver is never acceptance.
"""
import argparse
import json
from pathlib import Path
import re

REPO = Path(__file__).resolve().parents[2]
CONFIG_DIR = REPO / 'config/worlds'
DEFAULT_WORLD = 'chernarusplus'

# None marks a value not yet verified for that world; never guess. Tools that need a
# None value must refuse rather than fall back to the Chernarus number.
WORLDS = {
    'chernarusplus': {
        'mission': 'dayzOffline.chernarusplus',
        'pbo': 'worlds_chernarusplus.pbo',
        'wrp': 'ChernarusPlus.wrp',
        'roads': 'ChernarusPlus.roads',
        'size': 15360,
        'data_root': '',
    },
    'enoch': {
        # Verified by listing the installed server: mpmissions/dayzOffline.enoch/init.c
        # and addons/worlds_enoch.pbo exist (no file was read or copied).
        'mission': 'dayzOffline.enoch',
        'pbo': 'worlds_enoch.pbo',
        # Unverified: the WRP path inside worlds_enoch.pbo was not decoded.
        'wrp': None,
        # Unverified: no enoch road file exists; Expansion generates it at runtime and
        # where Save() lands is unobserved.
        'roads': None,
        # Unverified: no mapSize in config; comes later from a pinned measurement.
        'size': None,
        # Our own layout decision (design B.2), not a measurement.
        'data_root': 'worlds/enoch/',
    },
}

WAIVABLE_REASONS = frozenset({'world_data_missing', 'world_unreviewed'})
MODULE_NAME = re.compile(r'^[A-Za-z0-9_.-]{1,96}$')
ISSUE = re.compile(r'^#[0-9]{1,6}$')
TOP_KEYS = frozenset({'world', 'expected_missing', 'note'})
ROW_KEYS = frozenset({'module', 'reason', 'issue', 'note'})
REQUIRED_ROW_KEYS = frozenset({'module', 'reason', 'issue'})
MAX_CONFIG_BYTES = 65536
MAX_ROWS = 256


class WorldConfigInvalid(ValueError):
    """config/worlds/<world>.json is missing or invalid: refuse the verdict, never pass."""

    def __init__(self, world, detail):
        super().__init__('world_config_invalid world=%s %s' % (world, detail))
        self.world = world
        self.detail = detail


class _WorldAction(argparse.Action):
    """Records that the operator named a world, so legacy defaults stay untouched."""

    def __call__(self, parser, namespace, value, option_string=None):
        setattr(namespace, self.dest, value)
        namespace.world_explicit = True


def add_world_arg(parser, default=DEFAULT_WORLD):
    """--world with the known worlds as choices; argparse refuses any other (exit 2).

    Sets args.world (default chernarusplus) and args.world_explicit (False unless given)."""
    parser.add_argument('--world', choices=sorted(WORLDS), default=default,
                        action=_WorldAction,
                        help='DayZ world (default: %s; without --world the legacy behaviour is unchanged)'
                             % DEFAULT_WORLD)
    parser.set_defaults(world_explicit=False)
    return parser


def world(name):
    if name not in WORLDS:
        raise ValueError('unknown world: ' + str(name))
    return WORLDS[name]


def mission(name):
    return world(name)['mission']


def is_legacy(name):
    return name == DEFAULT_WORLD


def mission_init(server_root, name):
    """Path of the stock mission's init.c for this world under a server root."""
    return Path(server_root) / 'mpmissions' / mission(name) / 'init.c'


def require_mission(server_root, name):
    """The stock mission folder for this world, or refuse world_mission_missing before staging."""
    init = mission_init(server_root, name)
    if not init.is_file():
        raise ValueError('refused world_mission_missing=' + mission(name))
    return init.parent


def config_path(name, root=None):
    return Path(root or CONFIG_DIR) / (name + '.json')


def load_waivers(name, root=None):
    """Validated {(module, reason)} waivers for a world; raise WorldConfigInvalid otherwise.

    Rules (design B.5): every row names a module, a reason in WAIVABLE_REASONS and a
    tracking issue; no duplicates; the legacy world takes no waivers at all."""
    world(name)
    path = config_path(name, root)
    try:
        with path.open('rb') as stream:
            data = stream.read(MAX_CONFIG_BYTES + 1)
    except OSError:
        raise WorldConfigInvalid(name, 'detail=missing') from None
    if len(data) > MAX_CONFIG_BYTES:
        raise WorldConfigInvalid(name, 'detail=oversized')
    try:
        config = json.loads(data.decode('utf-8'))
    except (UnicodeDecodeError, ValueError):
        raise WorldConfigInvalid(name, 'detail=not_json') from None
    if not isinstance(config, dict) or set(config) - TOP_KEYS:
        raise WorldConfigInvalid(name, 'detail=unknown_keys')
    if config.get('world') != name:
        raise WorldConfigInvalid(name, 'detail=world_mismatch')
    rows = config.get('expected_missing')
    if not isinstance(rows, list) or len(rows) > MAX_ROWS:
        raise WorldConfigInvalid(name, 'detail=expected_missing_not_a_list')
    if 'note' in config and not isinstance(config['note'], str):
        raise WorldConfigInvalid(name, 'detail=note_not_text')
    if rows and is_legacy(name):
        raise WorldConfigInvalid(name, 'detail=legacy_world_takes_no_waivers')
    waivers = set()
    for index, row in enumerate(rows):
        if not isinstance(row, dict) or set(row) - ROW_KEYS or not REQUIRED_ROW_KEYS <= set(row):
            raise WorldConfigInvalid(name, 'detail=row_shape index=%d' % index)
        module, reason, issue = row['module'], row['reason'], row['issue']
        if not isinstance(module, str) or not MODULE_NAME.match(module):
            raise WorldConfigInvalid(name, 'detail=module_name index=%d' % index)
        if reason not in WAIVABLE_REASONS:
            raise WorldConfigInvalid(name, 'detail=reason_not_waivable index=%d' % index)
        if not isinstance(issue, str) or not ISSUE.match(issue):
            raise WorldConfigInvalid(name, 'detail=issue index=%d' % index)
        if 'note' in row and not isinstance(row['note'], str):
            raise WorldConfigInvalid(name, 'detail=note_not_text index=%d' % index)
        if (module, reason) in waivers:
            raise WorldConfigInvalid(name, 'detail=duplicate index=%d' % index)
        waivers.add((module, reason))
    return frozenset(waivers)


def waived(waivers, module, reason):
    """True only for a listed (module, reason) whose reason is waivable."""
    return reason in WAIVABLE_REASONS and (module, reason) in waivers


def waived_line(module, reason):
    return 'waived module=%s reason=%s' % (module, reason)
