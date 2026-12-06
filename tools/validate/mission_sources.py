"""Every authored mission source must be on the reviewed bundle list (pbo.MISSION_FILES).

Run ``python3 -B -m tools.validate.mission_sources``. Exit 0 when the tree under
mission/hollow-country and pbo.MISSION_FILES agree, 1 otherwise. friend_bundle refuses an
unreviewed mission source at build time; this check finds the gap before landing, not at
friendcycle time (build 160 refused ce/hc-site-measurements.json).

Two more offline mission invariants share this entry point so preland can print one
summary line each (the producers emit a 10-20 KB JSON line):

``--events``        hc_events authored-policy validation, including the measured-y
                    anchor invariants (finite y on every anchor, no zero CE zone).
``--ce-slots MISSION``
                    CE slot pressure on a staged mission (stock files plus the
                    installed overlays). Preland gates on the joint Military/Police/Prison
                    weapon reservation with LIMIT headroom. ``friend_install --check``
                    uses the separate legacy route pressure estimate from ``problems()``.
                    The all-categories static bound is informational because unmodified
                    vanilla also fails it (docs/tools/CE_FILL_PROBE.md). Exit 0 pass,
                    1 fail, 2 unreadable inputs. Native placement requires a live check.
"""
import argparse
import json
import math
from pathlib import Path
import re
import struct
import xml.etree.ElementTree as ET

from tools.package import pbo
from tools.package import world as worlds

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / 'mission/hollow-country'
SHELTER_CATALOG = ROOT / 'mods/HollowCountry/scripts/4_World/Travel/HCShelterCatalog.c'
POOL_MAX = 6
# Measured farm-set classes allowed as wide shelter Sites (#384), plus the owning
# shelter's own class. Barn_Metal_Big, military, garage, industrial, water and
# Shed_W*/Shed_M* are excluded: slot reach near the SaneVector limit or AI-site overlap.
FARM_CLASSES = ('Land_Barn_Wood1', 'Land_Barn_Brick1', 'Land_Barn_Brick2', 'Land_Farm_CowshedA',
                'Land_Farm_CowshedB', 'Land_Farm_CowshedC', 'Land_Shed_Closed')
SITE_FIELDS = ('BuildingClass', 'Position', 'ClipMin', 'ClipMax', 'AccessMin', 'AccessMax',
               'YardMin', 'YardMax', 'Slots')
SITE_VECTORS = ('Position', 'ClipMin', 'ClipMax', 'AccessMin', 'AccessMax', 'YardMin', 'YardMax')
SITE_VECTOR_LIMIT = 30
SITE_BOX_LIMIT = 512
AI_HOUSE_CLEARANCE_M = 1.0
CANDIDATE = re.compile(r'^\s*HCCandidate\("([^"]*)", "([^"]*)", "([^"]*)", "([^"]*)"', re.M)


# Mirrors tools.setup.friend_bundle.world_reviewed (kept local: that module pulls in the installer).
WORLD_ONLY_RELS = frozenset({'infected/lod-seeds.json'})


def world_rel_reviewed(rel):
    """A worlds/<world>/<rel> file is reviewed when the world is a non-legacy configured world and
    <rel> is world-bound (pbo.WORLD_BOUND) or a per-world-only data file."""
    if not rel.startswith(pbo.WORLDS_DIR):
        return False
    world, _, inner = rel[len(pbo.WORLDS_DIR):].partition('/')
    return (world in worlds.WORLDS and not worlds.is_legacy(world)
            and (inner in pbo.WORLD_BOUND or inner in WORLD_ONLY_RELS))


def findings(source=SOURCE, reviewed=pbo.MISSION_FILES):
    files = {p.relative_to(source).as_posix() for p in source.rglob('*') if p.is_file()}
    return ([('unreviewed', rel) for rel in sorted(files - reviewed) if not world_rel_reviewed(rel)]
            + [('missing', rel) for rel in sorted(reviewed - files)])


def _vector(value):
    return (isinstance(value, list) and len(value) == 3
            and all(isinstance(v, (int, float)) and not isinstance(v, bool) and math.isfinite(v) for v in value))


def site_problem(site, allowed=None, world_name=worlds.DEFAULT_WORLD):
    """First broken rule of one wide Site, or '' when it passes. Mirrors the runtime
    template checks 8-17 (HCRegionalValid) on the site's own template, plus the
    class allowlist (when `allowed` is given), map bounds and the SaneVector limit."""
    if not isinstance(site, dict) or tuple(site) != SITE_FIELDS:
        return 'fields'
    if allowed is not None and site['BuildingClass'] not in allowed:
        return 'class'
    if not isinstance(site['BuildingClass'], str):
        return 'class'
    for key in SITE_VECTORS:
        if not _vector(site[key]):
            return 'shape:' + key
    slots = site['Slots']
    if not isinstance(slots, list) or len(slots) != 3 or not all(_vector(slot) for slot in slots):
        return 'shape:Slots'
    x, y, z = site['Position']
    if not (0 <= x <= worlds.world(world_name)['size'] and 0 <= z <= worlds.world(world_name)['size'] and -100 <= y <= 2000):
        return 'bounds'
    # Runtime: boxes pass SaneVector(512) per component (HCInteriorTemplates.BoxValid);
    # slots pass SaneVector(30). Slots are held to a Euclidean magnitude below 30, which
    # is stricter; box vectors cannot be (yard corners sit about 30 m out by design).
    for key in SITE_VECTORS[1:]:
        if any(abs(v) > SITE_BOX_LIMIT for v in site[key]):
            return 'sane:' + key
    if any(math.sqrt(sum(v * v for v in slot)) >= SITE_VECTOR_LIMIT for slot in slots):
        return 'magnitude:Slots'
    cmin, cmax = site['ClipMin'], site['ClipMax']
    amin, amax = site['AccessMin'], site['AccessMax']
    ymin, ymax = site['YardMin'], site['YardMax']
    for low, high in ((cmin, cmax), (amin, amax), (ymin, ymax)):
        if not all(a < b for a, b in zip(low, high)):
            return 'box'
    if amin[0] > cmin[0] - 1.999 or amax[0] < cmax[0] + 1.999:
        return 'access_x'
    if amin[2] > cmin[2] - 1.999 or amax[2] < cmax[2] + 1.999:
        return 'access_z'
    if amin[1] > -20 or amax[1] < 20:
        return 'access_y'
    for slot in slots:
        if slot[0] + 1.5 >= amin[0]:
            return 'slot_access'
        if slot[0] - 1.5 <= ymin[0] or slot[0] + 1.5 >= ymax[0]:
            return 'slot_yard_x'
        if slot[2] - 1.5 <= ymin[2] or slot[2] + 1.5 >= ymax[2]:
            return 'slot_yard_z'
    return ''


def shelter_sites_findings(source=SOURCE, world_name=worlds.DEFAULT_WORLD):
    """Wide Sites (#384): per-row template and allowlist, pool cap, no duplicate
    position, disjoint from every other pool and from AI holdout houses. A finding
    names the scene id (or legacy barn) and the Site index."""
    scenes = json.loads((source / 'travel/auditshelter_scenes.json').read_text(encoding='utf-8'))
    houses = []
    ai = source / 'ai/sites.json'
    if ai.is_file():
        houses = [row['HousePosition'] for row in json.loads(ai.read_text(encoding='utf-8')).get('Sites', [])
                  if row.get('HousePosition')]
    result = []
    owners = {}
    for row in scenes['Scenes']:
        owners.setdefault(tuple(row['Position']), []).append((row['Id'], 0))
    pools = [(row['Id'], row['BuildingClass'], row.get('Candidates') or [row['Position']], row.get('Sites'))
             for row in scenes.get('AdditionalScenes', [])]
    legacy_sites = scenes.get('LegacyBarnSites', {})
    pools += [(name, 'Land_Barn_Wood2', pool, legacy_sites.get(name))
              for name, pool in scenes.get('LegacyBarnPools', {}).items()]
    for name in legacy_sites:
        if name not in scenes.get('LegacyBarnPools', {}):
            result.append(('shelter_sites_unknown_barn', name))
    # Shared candidate-zero buildings (legacy barn and scene on one stock roof) are
    # reviewed in gapcov_habitats; only Sites must never collide with anything.
    for ident, _, pool, _ in pools:
        for point in pool:
            owners.setdefault(tuple(point), []).append((ident, 0))
    for ident, own, pool, sites in pools:
        if sites is None:
            continue
        if not isinstance(sites, list):
            result.append(('shelter_sites_shape', ident))
            continue
        if len(pool) + len(sites) > POOL_MAX:
            result.append(('shelter_sites_pool_cap', ident))
        seen = set()
        for index, site in enumerate(sites):
            where = f'{ident} index={index}'
            problem = site_problem(site, FARM_CLASSES + (own,), world_name)
            if problem:
                result.append(('shelter_sites_row', where + ' ' + problem))
                continue
            point = tuple(site['Position'])
            if point in seen:
                result.append(('shelter_sites_duplicate', where))
            seen.add(point)
            if any(math.hypot(point[0] - h[0], point[2] - h[2]) < AI_HOUSE_CLEARANCE_M for h in houses):
                result.append(('shelter_sites_ai_house', where))
            elif point in owners:
                result.append(('shelter_sites_overlap', where))
            owners.setdefault(point, []).append((ident, index + 1))
    return result


def shelter_catalog_findings(source=SOURCE, catalog=SHELTER_CATALOG):
    """Mirror HCShelterCatalog.HCRegionalValid checks 2, 6 and 7 offline: the
    regional JSON rows must match the source HCCandidate calls in order, or the
    runtime refuses every regional scene."""
    scenes = json.loads((source / 'travel/auditshelter_scenes.json').read_text(encoding='utf-8'))
    rows = scenes['Scenes'] + scenes.get('AdditionalScenes', [])
    calls = CANDIDATE.findall(catalog.read_text(encoding='utf-8'))
    if len(rows) != len(calls):
        return [('shelter_catalog_count', f'json={len(rows)} catalog={len(calls)}')]
    result = []
    for row, (ident, name, cls, pose) in zip(rows, calls):
        point = [float(value) for value in pose.split()]
        if (row['Id'], row['Name'], row['BuildingClass']) != (ident, name, cls):
            result.append(('shelter_catalog_identity', row['Id'] + '!=' + ident))
        elif sum((a - b) ** 2 for a, b in zip(row['Position'], point)) > 1e-4:
            result.append(('shelter_catalog_position', row['Id']))
    for row in rows:
        pool = row.get('Candidates', [])
        if pool and pool[0] != row['Position']:
            result.append(('shelter_catalog_candidate_zero', row['Id']))
        if len(pool) > 6:
            result.append(('shelter_catalog_pool_cap', row['Id']))
    for name, pool in scenes.get('LegacyBarnPools', {}).items():
        if len(pool) > 6:
            result.append(('shelter_catalog_pool_cap', name))
    return result


def events_main(source=SOURCE, world_name=worlds.DEFAULT_WORLD):
    from tools.package import hc_events
    try:
        report = hc_events.validate(source, world_name)[3]
    except (ValueError, OSError, KeyError, TypeError, ET.ParseError) as error:
        # Refusal reasons name authored events and sites, never local paths.
        print('mission_sources: events FAIL ' + (str(error) if isinstance(error, ValueError) else type(error).__name__))
        return 1
    print('mission_sources: events PASS event_types=%d positions=%d groups=%d (offline policy; runtime PENDING)'
          % (report['event_types'], report['positions'], report['groups']))
    return 0


def ce_slots_main(mission):
    from tools.package import ce_slot_pressure
    mission = Path(mission)
    if not all((mission / name).is_file() for name in ce_slot_pressure.INPUTS):
        print('mission_sources: ce_slots FAIL mission lacks the CE proxy map inputs')
        return 2
    try:
        gate = ce_slot_pressure.feasibility(mission, True, ce_slot_pressure.LIMIT)
        info = ce_slot_pressure.feasibility(mission, False, 1)
    except (OSError, ValueError, TypeError, KeyError, AttributeError, struct.error, ET.ParseError):
        print('mission_sources: ce_slots FAIL CE inputs unreadable or invalid')
        return 2
    print('mission_sources: ce_slots info all-categories demand=%d bound=%d deficit=%d '
          '(not gated: vanilla fails this static bound too)'
          % (info['demand'], info['placeable_upper_bound'], info['deficit']))
    print('mission_sources: ce_slots %s military-weapons demand=%d required=%d deficit=%d limit=%.2f '
          '(offline estimate; not native placement acceptance)'
          % (gate['status'].upper(), gate['demand'], gate['required_with_headroom'],
             max(0, gate['headroom_deficit']), ce_slot_pressure.LIMIT))
    caps = gate.get('engine_caps')
    if caps and caps['status'] != 'pass':
        # A cap violation fails the gate even with deficit=0; name it so the FAIL line is not a mystery.
        print('mission_sources: ce_slots engine_caps FAIL ' + ' '.join(
            '%s.%s=%d>%d' % (v['class'], v['field'], v['actual'], v['cap']) for v in caps['violations'][:12]))
    return 1 if gate['status'] == 'fail' else 0


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    worlds.add_world_arg(parser)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument('--events', action='store_true', help='hc_events invariant summary')
    modes.add_argument('--ce-slots', type=Path, metavar='MISSION', help='CE slot pressure on a staged mission')
    args = parser.parse_args(argv)
    if args.events:
        return events_main(SOURCE / worlds.world(args.world)['data_root'], args.world)
    if not worlds.is_legacy(args.world):
        # The bundle inventory and compiled shelter catalog are legacy pins.
        print('mission_sources: world_stock_pin_missing=' + args.world)
        return 2
    if args.ce_slots is not None:
        return ce_slots_main(args.ce_slots)
    rows = findings() + shelter_catalog_findings() + shelter_sites_findings()
    for code, rel in rows:
        print(f'mission_sources: {code} {rel}')
    print('mission_sources: ' + ('FAIL %d finding(s); update pbo.MISSION_FILES or the tree' % len(rows)
                                 if rows else 'PASS %d reviewed mission files' % len(pbo.MISSION_FILES)))
    return 1 if rows else 0


if __name__ == '__main__':
    raise SystemExit(main())
