"""Pinned, deterministic per-world dead drop candidate generation (no terrain verdict)."""
import argparse
from collections import defaultdict
import hashlib
import json
import math
from pathlib import Path
import re
import xml.etree.ElementTree as ET

from tools.audit.gapcov_regions import components, center, distance
from tools.package import world as worlds

ROOT = Path(__file__).resolve().parents[2]
MAX_XML_BYTES = 32 * 1024 * 1024
MAX_PLACEMENTS = 100000
STOCK_PINS = {
    'chernarusplus': '3eeaad9786a73c339f61f6e6ad203f0732e36b88f27333978cc8b4beece9cec4',
    'enoch': 'fe43df7addf71f8c67eea9df63f6195a1a230d1ec1f8fe34a739b9c5dee302d6',
}
AUTHORED = dict(balota=(4086, 3005), pavlovo=(2008, 4230), zeleno=(2470, 5795),
                vybor=(3405, 9380), stary=(5675, 7990), gorka=(9065, 9115),
                severo=(7450, 13040), berezino=(11710, 10285))


def output(world):
    return 'mission/hollow-country/' + worlds.world(world)['data_root'] + 'world/dead-drop-candidates.json'


def stock(world, mission):
    if world not in STOCK_PINS:
        raise ValueError('world_stock_pin_missing=' + world)
    path = Path(mission) / 'mapgrouppos.xml'
    if not path.is_file():
        raise FileNotFoundError('needs-host-check stock mission unavailable')
    with path.open('rb') as stream:
        raw = stream.read(MAX_XML_BYTES + 1)
    if hashlib.sha256(raw).hexdigest() != STOCK_PINS[world]:
        raise ValueError('world_stock_pin_mismatch=' + world)
    if len(raw) > MAX_XML_BYTES or b'\0' in raw or re.search(br'<!\s*(DOCTYPE|ENTITY)', raw, re.I):
        raise ValueError('invalid stock XML')
    root = ET.fromstring(raw)
    groups = root.findall('group')
    if root.tag != 'map' or not 1 <= len(groups) <= MAX_PLACEMENTS:
        raise ValueError('stock placement budget')
    rows = []
    for index, group in enumerate(groups):
        pos = [float(v) for v in group.attrib['pos'].split()]
        if len(pos) != 3 or not all(math.isfinite(v) for v in pos):
            raise ValueError('invalid stock transform')
        rows.append(dict(Id=index, Position=pos))
    return rows


def candidates(world, rows):
    size = worlds.world(world)['size']
    grid = defaultdict(list)
    for row in rows:
        p = row['Position']
        grid[p[0] // 100, p[2] // 100].append(p)
    points = set()
    for cluster in components(rows, 120):
        if len(cluster) < 25:
            continue
        origin = center(cluster)
        radius = math.sqrt(max(distance(origin, r['Position']) for r in cluster))
        for offset in (150, 300):
            for bearing in range(12):
                angle = bearing * math.tau / 12
                x = round(origin[0] + (radius + offset) * math.sin(angle))
                z = round(origin[2] + (radius + offset) * math.cos(angle))
                if not (200 <= x <= size - 200 and 200 <= z <= size - 200):
                    continue
                p = [x, 0, z]
                if any(distance(p, b) < 250 ** 2
                       for gx in range(x // 100 - 3, x // 100 + 4)
                       for gz in range(z // 100 - 3, z // 100 + 4) for b in grid[gx, gz]):
                    continue
                points.add((x, z))
    result = []
    if worlds.is_legacy(world):
        result = [dict(Id=k, Origin='authored', Position=[x, 0, z]) for k, (x, z) in AUTHORED.items()]
    for x, z in sorted(points):
        p = [x, 0, z]
        if all(distance(p, r['Position']) >= 400 ** 2 for r in result):
            result.append(dict(Id=f'derived-{x}-{z}', Origin='derived', Position=p))
        if len(result) == 256:
            break
    return result


def generate(world, mission):
    return dict(SchemaVersion=1, WorldName=world, Generator='dead_drop_candidates',
                SourceSha256=STOCK_PINS.get(world), WorldSize=worlds.world(world)['size'],
                Candidates=candidates(world, stock(world, mission)))


def encode(doc):
    return (json.dumps(doc, sort_keys=True, separators=(',', ':'), allow_nan=False) + '\n').encode()


def receipt_contract(world):
    from tools.package.generated_digests import Contract
    return Contract('dead_drop_candidates', 'tools.audit.dead_drop_candidates', (output(world),))


def receipt_installed(world, values):
    from tools.package.generated_digests import MissingInput
    try:
        stock(world, values['source'])
    except FileNotFoundError as exc:
        raise MissingInput(str(exc)) from None
    return {'stock/mapgrouppos.xml': STOCK_PINS[world]}


def receipt_regenerate(world, values, scratch):
    return {output(world): encode(generate(world, values['source']))}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    worlds.add_world_arg(parser)
    parser.add_argument('--mission', type=Path, required=True)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--check', action='store_true')
    mode.add_argument('--write', action='store_true')
    args = parser.parse_args(argv)
    try:
        doc = generate(args.world, args.mission)
        raw = encode(doc)
        target = ROOT / output(args.world)
        if args.write:
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(raw)
        elif not target.is_file() or target.read_bytes() != raw:
            raise ValueError('candidate bytes drift world=' + args.world)
        print(f'PASS dead_drop_candidates world={args.world} candidates={len(doc["Candidates"])}')
        return 0
    except (ValueError, OSError, ET.ParseError, KeyError) as exc:
        print(str(exc) if isinstance(exc, (ValueError, FileNotFoundError)) else 'invalid stock input')
        return 1


if __name__ == '__main__':
    raise SystemExit(main())
