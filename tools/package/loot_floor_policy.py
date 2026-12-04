"""Strict clothing/exact-garbage floor admission, applied to operator-owned CE files.

Equipment uses evidence-indexed native shelf and raised/platform points. Native
coordinates are relocated rather than duplicated. Displaced capacity transfers to
compatible receivers locally, then across native usage-compatible groups. Explicit
wreck floors retain stock capacity, categories and tags. Other groups without
evidenced raised routes retain bounded native floor equipment exceptions; the legacy
Military weapon containers are preserved. Nominal/min and coordinates are never
invented; group maxima are clamped to physical capacity. Bulky Motorbike lootdispatch wheels retain native routes. Unmatched
finite demand and exceptions remain explicit in the install receipt. Counts are offline CE estimates, runtime=PENDING.
The policy is enabled by default with floor-policy.json enabled=false opt-out.
"""
import json
import math
from pathlib import Path
import re
import sys

if __package__ in (None, ''):
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.package import economy, loot_boost, xml_text  # noqa: E402

FLOOR_POLICY = Path('mission/hollow-country/loot-points/floor-policy.json')
SHELF_FIT = FLOOR_POLICY.with_name('shelf-fit.json')
SHELF_FIT_KIND = 'hollow-country-shelf-fit'
MAX_SHELF_FIT_BYTES = 2 * 1024 * 1024
KIND = 'hollow-country-loot-floor-policy'
MAX_POLICY_BYTES = 256 * 1024
NAME = re.compile(r'[A-Za-z0-9_]{1,80}')
KEYS = {'schema', 'kind', 'enabled', 'note', 'floor_categories', 'floor_classes', 'floor_class_patterns',
        'shelf_categories', 'floor_tag', 'shelf_tag', 'floor_container_names', 'floor_container_tags', 'height_checked_container_names', 'extra_floor_container_names',
        'floor_band_m', 'capacity', 'receivers', 'collision_support', 'receiver_survey', 'wreck_floor_groups'}
CAPACITY_KEYS = {'enabled', 'max_container_lootmax', 'preserve_tolerance'}
SHELF_CATEGORY_CHOICES = frozenset({'tools', 'containers', 'food', 'books', 'weapons', 'explosives', 'lootdispatch'})
FLOOR_BAND_RANGE = (0.1, 3.0)
MAX_CONTAINER_LOOTMAX = 40
MAX_LIST = 256


def _names(value, what):
    if (not isinstance(value, list) or len(value) > MAX_LIST
            or any(not isinstance(v, str) or not NAME.fullmatch(v) for v in value)):
        raise ValueError(f'floor policy {what} must be a bounded list of plain names')
    return list(value)


def validate_collision_support(value):
    """Open-structure exemptions for the loot support audit (shipped with the bundle)."""
    if (not isinstance(value, dict) or set(value) != {'open_structure_prefixes', 'open_structure_classes', 'note'}
            or not isinstance(value['note'], str) or not value['note']):
        raise ValueError('collision_support policy shape')
    for key in ('open_structure_prefixes', 'open_structure_classes'):
        if (not isinstance(value[key], list) or len(value[key]) > 256
                or any(not isinstance(n, str) or not loot_boost.NAME.fullmatch(n) for n in value[key])):
            raise ValueError('collision_support policy names')
    return value


def parse_policy(data):
    """Validated exact-class policy; refuses unknown or unbounded values."""
    if len(data) > MAX_POLICY_BYTES:
        raise ValueError('floor policy exceeds its byte bound')
    doc = json.loads(data, object_pairs_hook=loot_boost._unique_object)
    if (not isinstance(doc, dict) or not set(doc) <= KEYS or doc.get('schema') != 1 or doc.get('kind') != KIND
            or type(doc.get('enabled')) is not bool):
        raise ValueError('not a loot floor policy')
    if not KEYS - {'note', 'receivers', 'collision_support', 'receiver_survey', 'wreck_floor_groups'} <= set(doc):
        raise ValueError('floor policy is missing a named field')
    if 'collision_support' in doc:
        validate_collision_support(doc['collision_support'])
    if 'receiver_survey' in doc:
        survey = doc['receiver_survey']
        if (not isinstance(survey, dict) or survey.get('build') != '1.30.164423'
                or survey.get('band_m') != [.30, 1.65]
                or not isinstance(survey.get('groups'), dict) or len(survey['groups']) != 15):
            raise ValueError('receiver survey shape')
        for name, row in survey['groups'].items():
            if (not NAME.fullmatch(name) or not isinstance(row, dict)
                    or row.get('outcome') not in ('restored', 'kept stock', 'blocked')
                    or not isinstance(row.get('reason'), str)
                    or not re.fullmatch('[0-9a-f]{64}', str(row.get('stock_sha256')))):
                raise ValueError('receiver survey group shape')
    wrecks = doc.setdefault('wreck_floor_groups', {})
    if (not isinstance(wrecks, dict) or len(wrecks) > MAX_LIST
            or any(not NAME.fullmatch(name) or not isinstance(reason, str)
                   or not 1 <= len(reason) <= 500 for name, reason in wrecks.items())):
        raise ValueError('floor policy wreck floor evidence shape')
    floor_categories = _names(doc['floor_categories'], 'floor_categories')
    shelf_categories = _names(doc['shelf_categories'], 'shelf_categories')
    if not set(floor_categories) <= {'clothes'} or not set(shelf_categories) <= SHELF_CATEGORY_CHOICES:
        raise ValueError('floor categories must be clothing; equipment belongs on shelves')
    if set(floor_categories) & set(shelf_categories):
        raise ValueError('a category cannot be both floor and shelf')
    patterns = doc['floor_class_patterns']
    if not isinstance(patterns, list) or len(patterns) > MAX_LIST or any(
            not isinstance(p, str) or not 1 <= len(p) <= 80 for p in patterns):
        raise ValueError('floor policy patterns must be a bounded list of short strings')
    if patterns:
        raise ValueError('garbage eligibility requires exact class names, not patterns')
    for key in ('floor_tag', 'shelf_tag'):
        if not isinstance(doc[key], str) or not NAME.fullmatch(doc[key]):
            raise ValueError(f'floor policy {key} must be a plain name')
    _names(doc['floor_classes'], 'floor_classes')
    _names(doc['floor_container_names'], 'floor_container_names')
    _names(doc['floor_container_tags'], 'floor_container_tags')
    if doc['floor_tag'] == doc['shelf_tag']:
        raise ValueError('floor and shelf tags must differ')
    _names(doc['height_checked_container_names'], 'height_checked_container_names')
    if not set(_names(doc['extra_floor_container_names'], 'extra_floor_container_names')) <= set(
            doc['floor_container_names']):
        raise ValueError('extra floor containers must also be floor containers')
    band = doc['floor_band_m']
    if (isinstance(band, bool) or not isinstance(band, (int, float)) or not math.isfinite(band)
            or not FLOOR_BAND_RANGE[0] <= band <= FLOOR_BAND_RANGE[1]):
        raise ValueError('floor_band_m outside its range')
    cap = doc['capacity']
    if not isinstance(cap, dict) or set(cap) != CAPACITY_KEYS or type(cap['enabled']) is not bool:
        raise ValueError('floor policy capacity block shape')
    top, tol = cap['max_container_lootmax'], cap['preserve_tolerance']
    if (type(top) is not int or not 1 <= top <= MAX_CONTAINER_LOOTMAX or isinstance(tol, bool)
            or not isinstance(tol, (int, float)) or not math.isfinite(tol) or not 0.0 <= tol <= 0.5):
        raise ValueError('floor policy capacity bounds')
    receivers = doc.setdefault('receivers', {})
    if not isinstance(receivers, dict) or len(receivers) > 256:
        raise ValueError('floor policy receivers must be a bounded group map')
    for group, spec in receivers.items():
        if (not NAME.fullmatch(group) or not isinstance(spec, dict)
                or set(spec) != {'evidence', 'sources', 'widen', 'floor_exception'}
                or not isinstance(spec['evidence'], str) or not 1 <= len(spec['evidence']) <= 1200):
            raise ValueError('floor policy receiver evidence shape')
        _names(spec['widen'], 'receiver containers')
        if not isinstance(spec['sources'], dict) or len(spec['sources']) > 8:
            raise ValueError('floor policy receiver sources shape')
        for cname, points in spec['sources'].items():
            if not NAME.fullmatch(cname) or not isinstance(points, list) or len(points) > 256:
                raise ValueError('floor policy receiver points bound')
            if any(not isinstance(point, str) for point in points):
                raise ValueError('receiver source point must be native xyz text')
            if len(set(points)) != len(points):
                raise ValueError('duplicate receiver source point')
            for point in points:
                if not isinstance(point, str):
                    raise ValueError('receiver source point must be native xyz text')
                loot_boost._point([float(v) for v in point.split()])
        exception = spec['floor_exception']
        if exception is not None:
            if (not isinstance(exception, dict) or set(exception) not in ({'source', 'points', 'max_slots', 'reason'},
                                              {'source', 'points', 'max_slots', 'reason', 'categories'})
                    or not NAME.fullmatch(str(exception['source']))
                    or not isinstance(exception['points'], list)
                    or type(exception['max_slots']) is not int or not 1 <= exception['max_slots'] <= 2
                    or len(exception['points']) != exception['max_slots']
                    or not isinstance(exception['reason'], str) or not 1 <= len(exception['reason']) <= 500):
                raise ValueError('floor exception bounds')
            if 'categories' in exception:
                _names(exception['categories'], 'floor exception categories')
                if not exception['categories']:
                    raise ValueError('floor exception categories empty')
            if any(not isinstance(point, str) for point in exception['points']):
                raise ValueError('exception point must be native xyz text')
            for point in exception['points']:
                loot_boost._point([float(v) for v in point.split()])
            if len(set(exception['points'])) != len(exception['points']):
                raise ValueError('duplicate exception point')
    doc['_classes'] = {c.lower() for c in doc['floor_classes']}
    return doc


def shipped_policy(repo=None):
    """Committed policy bytes, or None when this tree does not carry the file (the plain boost then applies)."""
    path = Path(repo or loot_boost.REPO_ROOT) / FLOOR_POLICY
    return path.read_bytes() if path.is_file() else None


def parse_shelf_fit(data):
    """Refuse corrupt admission evidence; reason alone never authorizes a retag."""
    if len(data) > MAX_SHELF_FIT_BYTES:
        raise ValueError('shelf-fit exceeds its byte bound')
    try:
        doc = json.loads(data, object_pairs_hook=loot_boost._unique_object)
    except (ValueError, UnicodeError) as exc:
        raise ValueError('invalid shelf-fit JSON') from exc
    if (not isinstance(doc, dict) or type(doc.get('schema')) is not int or doc['schema'] != 1
            or doc.get('kind') != SHELF_FIT_KIND):
        raise ValueError('not a shelf-fit document')
    threshold = doc.get('threshold')
    if (type(threshold) not in (int, float) or not math.isfinite(threshold)
            or not 0 < threshold <= 1 or threshold != 0.30):
        raise ValueError('shelf-fit threshold must be the owner threshold 0.30')
    classes = doc.get('classes')
    if not isinstance(classes, dict):
        raise ValueError('shelf-fit classes must be a name table')
    for name, row in classes.items():
        if not NAME.fullmatch(name) or not isinstance(row, dict) or set(row) != {
                'fit_share', 'candidate_points', 'longest_m', 'reason'}:
            raise ValueError('shelf-fit class row shape')
        share, points, longest, reason = (row[k] for k in
                                         ('fit_share', 'candidate_points', 'longest_m', 'reason'))
        if (type(share) not in (int, float) or not math.isfinite(share) or not 0 <= share <= 1
                or type(points) is not int or points < 0
                or (longest is not None and (type(longest) not in (int, float)
                    or not math.isfinite(longest) or longest <= 0))
                or reason not in ('fits', 'below_threshold', 'bounds_unknown', 'no_shelf_points')):
            raise ValueError('shelf-fit class values outside bounds')
        if ((reason == 'fits' and (share < threshold or points == 0 or longest is None))
                or (reason == 'below_threshold' and (share >= threshold or points == 0 or longest is None))
                or (reason == 'bounds_unknown' and (longest is not None or share != 0))
                or (reason == 'no_shelf_points' and (points != 0 or share != 0))):
            raise ValueError('shelf-fit reason contradicts evidence')
    return doc


def load_shelf_fit(repo=None):
    """Enabled policy requires the companion file, including in installer bundles."""
    path = Path(repo or loot_boost.REPO_ROOT) / SHELF_FIT
    try:
        with path.open('rb') as handle:
            data = handle.read(MAX_SHELF_FIT_BYTES + 1)
    except OSError:
        raise ValueError('enabled floor policy requires readable loot-points/shelf-fit.json') from None
    return parse_shelf_fit(data)


def would_gain_shelf(name, cats, tags, nominal, policy):
    """The old movable rule, restricted to rows gaining shelves; vanilla shelves stay untouched."""
    return (policy['shelf_tag'] not in tags and (not tags or policy['floor_tag'] in tags)
            and not _shelf_exempt(name, cats) and (bool(cats) or policy['floor_tag'] in tags or nominal > 0)
            and not all(floor_eligible(name, category, policy) for category in (cats or [''])))


def kept_vanilla(rows, policy, shelf_fit):
    return sorted({name for name, cats, before, after, nominal, _ in rows
                   if would_gain_shelf(name, cats, before, nominal, policy)
                   and shelf_fit['classes'].get(name, {}).get('reason') != 'fits'})


def floor_eligible(name, category, policy):
    """Only clothing and explicitly named garbage may retain floor eligibility."""
    return category in policy['floor_categories'] or name.lower() in policy['_classes']


# ------------------------------------------------------------------------------------------------ types

_TAG = re.compile(r'<tag\s+name="([^"]*)"\s*/>')


def _shelf_exempt(name, categories):
    # Vehicle wheels retain their native Industrial/garage routes and quantities.
    # A category-wide lootdispatch exemption would also bypass small equipment.
    return ('lootdispatch' in categories
            and re.fullmatch(r'Motorbike_[A-Za-z0-9_]+_Wheel_[A-Za-z0-9_]+', name, re.I) is not None)


def retag_types(data, policy, roster=frozenset(), shelf_fit=None):
    """Return (bytes, rows). rows: (name, categories, tags_before, tags_after, nominal, usage)."""
    shelf_fit = load_shelf_fit() if shelf_fit is None else shelf_fit
    economy.xml(data, 'types')
    text = data.decode('utf-8-sig')
    masked = loot_boost._mask(text)
    edits, rows, expected = [], [], {}
    floor_tag, shelf_tag = policy['floor_tag'], policy['shelf_tag']
    for opening in re.finditer(r'<type\b[^>]*>', masked):
        if opening.group(0).endswith('/>'):
            continue
        close = masked.find('</type>', opening.end())
        if close < 0:
            raise ValueError('unclosed type row')
        name = loot_boost._attr(opening.group(0), 'name') or ''
        body = masked[opening.end():close]
        cats = re.findall(r'<category\s+name="([^"]*)"', body)
        tags = [m.group(1) for m in _TAG.finditer(body)]
        nominal = re.search(r'<nominal>\s*(\d+)\s*</nominal>', body)
        value = int(nominal.group(1)) if nominal else 0
        after = list(tags)
        movable = would_gain_shelf(name, cats, tags, value, policy)
        entry = shelf_fit['classes'].get(name, {})
        if (movable and entry.get('reason') == 'fits'
                and entry.get('fit_share', 0) >= shelf_fit['threshold']):
            after = [t for t in tags if t != floor_tag]
            after.append(shelf_tag)
            edits.extend(_retag_edits(masked, opening.end(), body, tags, floor_tag, shelf_tag))
            expected[name] = set(after)
        usages = tuple(re.findall(r'<usage\s+name="([^"]*)"', body))
        rows.append((name, tuple(cats), tuple(tags), tuple(after), value, usages))
    output = loot_boost._encode(loot_boost._apply(text, edits), data)
    _verify_retag(data, output, expected)
    return output, rows


def _retag_edits(masked, base, body, tags, floor_tag, shelf_tag):
    found = list(_TAG.finditer(body))
    floor = next((m for m in found if m.group(1) == floor_tag), None)
    has_shelf = shelf_tag in tags
    if floor is not None and not has_shelf:
        start, end = base + floor.start(), base + floor.end()
        return [(start, end, floor.group(0).replace('name="%s"' % floor_tag, 'name="%s"' % shelf_tag))]
    if floor is not None:
        start = base + floor.start()
        while start > base and masked[start - 1] in ' \t':
            start -= 1
        if start > base and masked[start - 1] == '\n':
            start -= 1
            if start > base and masked[start - 1] == '\r':
                start -= 1
        return [(start, base + floor.end(), '')]
    last = list(re.finditer(r'<category\s+name="[^"]*"\s*/>', body))
    if not last:
        # Uncategorized stock rows still must not gain unrestricted floor eligibility.
        return [(base, base, '<tag name="%s"/>' % shelf_tag)]
    anchor = last[-1]
    line = body.rfind('\n', 0, anchor.start())
    lead = body[line + 1:anchor.start()] if line >= 0 else ''
    eol = '\r\n' if '\r\n' in body else '\n'
    spaced = ' />' if anchor.group(0).endswith(' />') else '/>'
    element = '<tag name="%s"%s' % (shelf_tag, spaced)
    insert = (eol + lead + element) if (line >= 0 and not lead.strip()) else element
    return [(base + anchor.end(), base + anchor.end(), insert)]


def _verify_retag(before, after, expected):
    old, new = economy.xml(before, 'types'), economy.xml(after, 'types')
    rows_old, rows_new = old.findall('type'), new.findall('type')
    if [t.get('name') for t in rows_old] != [t.get('name') for t in rows_new]:
        raise ValueError('floor policy verification failed: row order changed')
    for a, b in zip(rows_old, rows_new):
        name = a.get('name')
        strip = ('tag',) if name in expected else ()
        shape = lambda t: [(c.tag, sorted(c.attrib.items()), (c.text or '').strip())
                           for c in t if c.tag not in strip]
        if shape(a) != shape(b) or a.attrib != b.attrib:
            raise ValueError(f'floor policy verification failed: {name} changed beyond its tags')
        if name in expected and {t.get('name') for t in b.findall('tag')} != expected[name]:
            raise ValueError(f'floor policy verification failed: {name} tags')


def type_table(rows_by_file):
    """{name: (categories, tags_before, tags_after, nominal, usage)}; later files win like a loaded override."""
    table = {}
    for rows in rows_by_file:
        for name, cats, before, after, nominal, usages in rows:
            table[name] = (frozenset(cats), frozenset(before), frozenset(after), nominal, frozenset(usages))
    return table


# ------------------------------------------------------------------------------------------------ prototype


def _matches(row, container, which):
    categories, before, after, nominal, usages = row
    tags = before if which == 'before' else after
    return (nominal > 0 and bool(categories & container['cats'])
            and (not tags or bool(tags & set(container['tags'])))
            and (not usages or not container['usages'] or bool(usages & container['usages'])))


def _scan(text, masked, default_lootmax):
    """Per group: list of container dicts with offsets, from the (comment-masked) prototype text."""
    groups = []
    default_group = next((d.get('lootmax') for d in economy.xml(text.encode(), 'prototype').iter('default')
                          if d.get('name') == 'group'), '0')
    for group in re.finditer(r'<group\b[^>]*>', masked):
        if group.group(0).endswith('/>'):
            continue  # a self-closing group has no containers
        close = masked.find('</group>', group.end())
        if close < 0:
            raise ValueError('unclosed prototype group')
        gname = loot_boost._attr(group.group(0), 'name') or ''
        group_body = masked[group.end():close]
        group_prefix = group_body.split('<container', 1)[0]
        group_usages = set(re.findall(r'<usage\s+name="([^"]*)"', group_prefix))
        containers = []
        for opening in re.finditer(r'<container\b[^>]*>', masked[group.end():close]):
            tag_open = opening.group(0)
            if tag_open.endswith('/>'):
                continue
            start = group.end() + opening.start()
            end_body = masked.find('</container>', start)
            if end_body < 0 or end_body > close:
                raise ValueError('unclosed prototype container')
            body = masked[start + len(tag_open):end_body]
            lootmax = loot_boost._attr(tag_open, 'lootmax')
            ys = []
            for p in re.finditer(r'<point\b[^>]*>', body):
                pos = loot_boost._attr(p.group(0), 'pos')
                try:
                    ys.append(float(pos.split()[1]))
                except (AttributeError, IndexError, ValueError):
                    continue
            containers.append({
                'group': gname, 'name': loot_boost._attr(tag_open, 'name') or '', 'open': (start, start + len(tag_open)),
                'body': (start + len(tag_open), end_body), 'tag_open': tag_open,
                'lootmax': int(lootmax) if lootmax is not None and lootmax.isdigit() else default_lootmax,
                'usages': {m.group(1) for m in re.finditer(r'<usage\s+name="([^"]*)"', body)} or group_usages,
                'cats': {m.group(1) for m in re.finditer(r'<category\s+name="([^"]*)"', body)},
                'tags': [m.group(1) for m in _TAG.finditer(body)], 'ys': ys})
        group_max = loot_boost._attr(group.group(0), 'lootmax')
        groups.append((gname, int(group_max if group_max is not None else default_group or 0), containers))
    return groups


def _is_floor(container, group_floor, policy):
    spec = policy.get('receivers', {}).get(container.get('group'), {})
    if container['name'] in spec.get('sources', {}):
        return True  # native source remainder; its evidenced raised points are relocated after allocation
    # Mixed floor/shelf tags are not evidence that all points are raised surfaces.
    if (container['name'] in policy['floor_container_names']
            or set(container['tags']) & set(policy['floor_container_tags'])):
        return True
    if container['name'] in policy['height_checked_container_names'] and container['ys']:
        return min(container['ys']) <= group_floor + policy['floor_band_m']
    return False


def _floor_tag_edits(masked, container, floor_tag, shelf_tag):
    start, end = container['body']
    body = masked[start:end]
    edits = []
    found = list(_TAG.finditer(body))
    for m in found:
        if m.group(1) != floor_tag:
            cut = start + m.start()
            while cut > start and masked[cut - 1] in ' \t':
                cut -= 1
            if cut > start and masked[cut - 1] == '\n':
                cut -= 1
                if cut > start and masked[cut - 1] == '\r':
                    cut -= 1
            edits.append((cut, start + m.end(), ''))
    if floor_tag not in container['tags']:
        cats = list(re.finditer(r'<category\s+name="[^"]*"\s*/>', body))
        if cats:
            anchor = cats[-1]
            line = body.rfind('\n', 0, anchor.start())
            lead = body[line + 1:anchor.start()] if line >= 0 else ''
            eol = '\r\n' if '\r\n' in body else '\n'
            spaced = ' />' if anchor.group(0).endswith(' />') else '/>'
            element = '<tag name="%s"%s' % (floor_tag, spaced)
            insert = (eol + lead + element) if (line >= 0 and not lead.strip()) else element
            edits.append((start + anchor.end(), start + anchor.end(), insert))
    return edits


SURFACE_RECEIVER = 'lootHCReceiver'
WEAPON_EXCEPTION = 'lootHCWeaponException'
FLOOR_EXCEPTION = 'lootHCFloorException'
EXCEPTIONS = (WEAPON_EXCEPTION, FLOOR_EXCEPTION)


def provision_receivers(data, policy):
    """Stage exact native points for transfer. Sources remain until allocation is verified.

    No invented heights or duplicate final positions: finish_receivers removes each
    staged point from its original container. Existing pure shelf containers only
    gain contextual categories. Missing source geometry refuses installation.
    """
    import copy
    import xml.etree.ElementTree as ET
    root = economy.xml(data, 'prototype')
    default_lootmax = _default(root)
    report = {'groups': {}, 'absent': [], 'surface_points': 0, 'exception_points': 0,
              'runtime_acceptance': 'pending'}
    groups = {g.get('name'): g for g in root.findall('group')}
    text = data.decode('utf-8-sig')
    scanned = {name: cs for name, _, cs in _scan(text, loot_boost._mask(text), default_lootmax)}
    for name in policy.get('wreck_floor_groups', {}):
        if name not in groups:
            raise ValueError('unknown wreck floor group: ' + name)
    for name, spec in sorted(policy.get('receivers', {}).items()):
        if name in policy.get('wreck_floor_groups', {}):
            continue
        group = groups.get(name)
        if group is None:
            report['absent'].append(name)
            continue
        existing = {c.get('name'): c for c in group.findall('container')}
        if {SURFACE_RECEIVER, *EXCEPTIONS} & existing.keys():
            raise ValueError('receiver already present: ' + name)
        row = {'surface_points': 0, 'exception_points': 0, 'widened': [], 'relocations': [],
               'evidence': spec['evidence']}
        for cname in spec['widen']:
            c = existing.get(cname)
            if c is None or {t.get('name') for t in c.findall('tag')} - {policy['shelf_tag']}:
                raise ValueError('receiver shelf source changed: ' + name + '/' + cname)
            if not c.findall('tag'):
                ET.SubElement(c, 'tag', {'name': policy['shelf_tag']})
            cats = {c.get('name') for c in c.findall('category')}
            for cat in policy['shelf_categories']:
                if cat not in cats:
                    ET.SubElement(c, 'category', {'name': cat})
            row['widened'].append(cname)
        selections = [(SURFACE_RECEIVER, spec['sources'], policy['shelf_categories'])]
        exception = spec['floor_exception']
        if exception:
            if 'categories' not in exception and 'Military' not in {u.get('name') for u in group.findall('usage')}:
                raise ValueError('weapon floor exceptions require native Military usage: ' + name)
            source = existing.get(exception['source'])
            native_categories = [c.get('name') for c in source.findall('category')] if source is not None else []
            if 'categories' in exception and exception['categories'] != native_categories:
                raise ValueError('floor exception native categories changed: ' + name)
            if 'categories' in exception:
                cs = scanned[name]
                floor_y = min((y for c in cs for y in c['ys']), default=0.0)
                if not any(c['name'] == exception['source'] and _is_floor(c, floor_y, policy) for c in cs):
                    raise ValueError('floor exception source is not a native floor: ' + name)
                # Preserve any source-level native usage restriction as well as the group's usage.
                native_usages = [u.attrib.copy() for u in source.findall('usage')]
            else:
                native_usages = []
            target = FLOOR_EXCEPTION if 'categories' in exception else WEAPON_EXCEPTION
            selections.append((target, {exception['source']: exception['points']},
                               exception.get('categories', ['weapons'])))
        used = set()
        for target, sources, categories in selections:
            receiver = ET.Element('container', {'name': target})
            source_capacity = 0
            if target == FLOOR_EXCEPTION:
                for usage in native_usages:
                    ET.SubElement(receiver, 'usage', usage)
            for cat in categories:
                ET.SubElement(receiver, 'category', {'name': cat})
            ET.SubElement(receiver, 'tag', {'name': policy['shelf_tag']})
            for cname, points in sources.items():
                source = existing.get(cname)
                if source is None:
                    raise ValueError('receiver source missing: ' + name + '/' + cname)
                source_capacity += min(len(points), int(source.get('lootmax', str(default_lootmax))))
                for xyz in points:
                    found = [p for p in source.findall('point') if p.get('pos') == xyz]
                    if len(found) != 1 or xyz in used:
                        raise ValueError('receiver geometry changed or duplicated: ' + name + '/' + cname)
                    used.add(xyz)
                    receiver.append(copy.deepcopy(found[0]))
                    row['relocations'].append({'source': cname, 'pos': xyz, 'target': target})
            count = len(receiver.findall('point'))
            if count:
                # Native containers have an explicit limit or inherit the prototype
                # default. Relocating their points must not create an inert shell
                # whose admission depends on unrelated displaced demand/headroom.
                limit = min(count, policy['capacity']['max_container_lootmax'], max(1, source_capacity))
                if target in EXCEPTIONS:
                    limit = min(limit, exception['max_slots'])
                receiver.set('lootmax', str(limit))
                group.append(receiver)
                key = 'exception_points' if target in EXCEPTIONS else 'surface_points'
                row[key] += count
                report[key] += count
        report['groups'][name] = row
    return xml_text.document(root), report


def finish_receivers(data, report, policy, floor_report):
    """Remove staged source coordinates and verify the final finite geometry."""
    import xml.etree.ElementTree as ET
    root = economy.xml(data, 'prototype')
    groups = {g.get('name'): g for g in root.findall('group')}
    exception_slots = 0
    for name, row in report['groups'].items():
        group = groups[name]
        containers = {c.get('name'): c for c in group.findall('container')}
        for move in row['relocations']:
            source = containers[move['source']]
            found = [p for p in source.findall('point') if p.get('pos') == move['pos']]
            if len(found) != 1:
                raise ValueError('receiver relocation verification failed: ' + name)
            source.remove(found[0])
        for cname in (SURFACE_RECEIVER, *EXCEPTIONS):
            if cname not in containers:
                continue
            c = containers[cname]
            if c.findall('point') and int(c.get('lootmax')) <= 0:
                raise ValueError('receiver has points but no capacity: ' + name + '/' + cname)
            if int(c.get('lootmax')) > len(c.findall('point')):
                raise ValueError('receiver capacity exceeds its physical points: ' + name)
            if cname in EXCEPTIONS:
                maximum = policy['receivers'][name]['floor_exception']['max_slots']
                if int(c.get('lootmax')) > maximum:
                    raise ValueError('floor exception bounds exceeded: ' + name)
                exception_slots += int(c.get('lootmax'))
            # Every introduced position has exactly one final owner, including stock shelves.
            for point in c.findall('point'):
                xyz = tuple(float(v) for v in point.get('pos').split())
                count = sum(tuple(float(v) for v in p.get('pos').split()) == xyz
                            for p in group.iter('point'))
                if count != 1:
                    raise ValueError('receiver overlaps another native point: ' + name)
    introduced_names = {SURFACE_RECEIVER, *EXCEPTIONS, *policy['extra_floor_container_names']}
    introduced = [c for g in root.findall('group') for c in g.findall('container')
                  if c.get('name') in introduced_names and c.findall('point')]
    zero_capacity = [c for c in introduced if int(c.get('lootmax', str(_default(root)))) <= 0]
    report['containers_after'] = len(introduced)
    report['points_after'] = sum(len(c.findall('point')) for c in introduced)
    report['zero_capacity_containers_after'] = len(zero_capacity)
    report['zero_capacity_points_after'] = sum(len(c.findall('point')) for c in zero_capacity)
    if zero_capacity:
        raise ValueError('floor policy introduced containers with points but no capacity')
    output = loot_boost._clamp_proto(xml_text.document(root))
    loot_boost._verify_proto_caps(economy.xml(output, 'prototype'))
    text = output.decode('utf-8')
    scanned = _scan(text, loot_boost._mask(text), _default(root))
    floor_report['slots_after'] = sum(min(limit, sum(min(c['lootmax'], len(c['ys'])) for c in cs))
                                    for _, limit, cs in scanned)
    floor_report['floor_exception_slots'] = exception_slots
    floor_report['weapon_exception_slots_after'] = sum(
        int(c.get('lootmax')) for g in root.findall('group')
        for c in g.findall('container') if c.get('name') == WEAPON_EXCEPTION)
    floor_report['floor_nonclothing_slots_after'] = round(
        floor_report['floor_nonclothing_slots_after'] + exception_slots, 2)
    return output


def rebalance_proto(data, rows_by_file, policy):
    """Strict floor tags plus bounded shelf transfers; receipt includes per-class supply gaps.

    Slots are allocated to displaced classes by nominal-weighted largest remainder,
    then to compatible existing shelf points. This is a finite capacity estimate,
    not a promise of CE counts, distribution or native geometry qualification.
    """
    data = loot_boost._clamp_proto(data)
    text = data.decode('utf-8-sig')
    masked = loot_boost._mask(text)
    block = re.search(r'<default\b[^>]*\bname="container"[^>]*>', masked)
    default_lootmax = int(loot_boost._attr(block.group(0), 'lootmax') or 0) if block else 0
    table = type_table(rows_by_file)
    floor_tag, shelf_tag = policy['floor_tag'], policy['shelf_tag']
    cap = policy['capacity']
    report = {'enabled': True, 'floor_containers': 0, 'converted': 0, 'kept_without_shelf_room': 0,
              'tags_rewritten': 0, 'displaced': 0, 'transferred': 0, 'unplaced': 0,
              'floor_nonclothing_slots_before': 0.0, 'floor_nonclothing_slots_after': 0.0,
              'slots_before': 0, 'slots_after': 0, 'supply': {}, 'supply_gaps': {}}
    supply = report['supply']
    for name, row in sorted(table.items()):
        if (row[3] > 0 and not _shelf_exempt(name, row[0])
                and not all(floor_eligible(name, category, policy) for category in (row[0] or {''}))):
            supply[name] = {'nominal': row[3], 'compatible_shelf_points': 0,
                            'displaced_slot_estimate': 0.0, 'requested_slots': 0,
                            'transferred_slots': 0, 'unplaced_slots': 0,
                            'groups_without_receiver': []}
    edits = []
    spare_receivers = []
    for gname, group_max, containers in _scan(text, masked, default_lootmax):
        report['slots_before'] += min(group_max, sum(min(c['lootmax'], len(c['ys'])) for c in containers))
        if gname in policy.get('wreck_floor_groups', {}):
            continue
        ys = [y for c in containers for y in c['ys']]
        group_floor = min(ys) if ys else 0.0
        floors, shelves = [], []
        for c in containers:
            if _is_floor(c, group_floor, policy):
                floors.append(c)
            elif shelf_tag in c['tags']:
                shelves.append(c)
        room = [max(0, min(len(c['ys']),
                           policy['receivers'][gname]['floor_exception']['max_slots']
                           if c['name'] in EXCEPTIONS else cap['max_container_lootmax'])
                    - c['lootmax']) if cap['enabled'] else 0 for c in shelves]
        gained = [0] * len(shelves)
        compatible = {name: [i for i, receiver in enumerate(shelves) if _matches(table[name], receiver, 'after')]
                      for name in supply}
        for name, indexes in compatible.items():
            if group_max > 0:
                supply[name]['compatible_shelf_points'] += sum(
                    min(len(shelves[i]['ys']), shelves[i]['lootmax'] + room[i]) for i in indexes
                    if shelves[i]['name'] not in EXCEPTIONS)
        removed_by_container = {}
        for c in floors:
            report['floor_containers'] += 1
            report['converted'] += 1
            if set(c['tags']) != {floor_tag}:
                report['tags_rewritten'] += 1
                edits.extend(_floor_tag_edits(masked, c, floor_tag, shelf_tag))
            accepted = {name: row for name, row in table.items() if _matches(row, c, 'before')}
            before = sum(row[3] for row in accepted.values())
            displaced = sorted(name for name in accepted if name in supply)
            if not before or not displaced:
                continue
            slots = min(c['lootmax'], len(c['ys']), group_max)
            estimates = {name: slots * table[name][3] / before for name in displaced}
            estimate = sum(estimates.values())
            # Every added floor with points keeps a usable slot even when rounded
            # displaced demand would otherwise drain its entire small budget; #274
            # floors carry their building's own story, not only clothing, and an
            # inert receiver is refused by finish_receivers.
            reserve = int(c['name'] in policy['extra_floor_container_names'] and bool(c['ys']))
            need = min(max(0, c['lootmax'] - reserve), slots, int(math.floor(estimate + 0.5)))
            allocation = {name: estimates[name] * need / estimate if reserve and estimate else estimates[name]
                          for name in displaced}
            requests = {name: int(math.floor(allocation[name])) for name in displaced}
            order = sorted(displaced, key=lambda name: (-(allocation[name] - requests[name]), name))
            for name in order[:need - sum(requests.values())]:
                requests[name] += 1
            report['floor_nonclothing_slots_before'] += estimate
            placed = 0
            # Most constrained demand first; no slot can be transferred twice.
            for name in sorted(displaced, key=lambda name: (len(compatible[name]), name)):
                record = supply[name]
                record['displaced_slot_estimate'] += estimates[name]
                record['requested_slots'] += requests[name]
                indexes = compatible[name]
                if not any(shelves[i]['lootmax'] + room[i] > 0 and shelves[i]['ys'] for i in indexes):
                    if gname not in record['groups_without_receiver']:
                        record['groups_without_receiver'].append(gname)
                remaining = requests[name]
                for index in indexes:
                    transfer = min(remaining, room[index] - gained[index])
                    gained[index] += transfer
                    remaining -= transfer
                    placed += transfer
                    record['transferred_slots'] += transfer
                    if not remaining:
                        break
                record['unplaced_slots'] += remaining
            if need:
                edits.append((c['open'][0], c['open'][1],
                              loot_boost._with_lootmax(c['tag_open'], c['lootmax'] - need)))
            removed_by_container[c['name']] = need
            report['displaced'] += need
            report['transferred'] += placed
            report['unplaced'] += need - placed
        # Preserve remaining demand elsewhere within the same native CE usage.
        # Shared group headroom prevents counting receiver capacity beyond lootmax.
        spec = policy.get('receivers', {}).get(gname, {})
        moved_points = {n: len(ps) for n, ps in spec.get('sources', {}).items()}
        exception = spec.get('floor_exception')
        if exception:
            source = exception['source']
            moved_points[source] = moved_points.get(source, 0) + len(exception['points'])
        used = sum(min(c['lootmax'] - removed_by_container.get(c['name'], 0),
                       len(c['ys']) - moved_points.get(c['name'], 0)) for c in containers) + sum(gained)
        spare_receivers.append((shelves, room, gained, [max(0, group_max - used)]))
    report['transferred_between_groups'] = 0
    # Firearm routes take priority; the remaining nominal/min and category rules stay intact.
    for name in sorted(supply, key=lambda n: ('weapons' not in table[n][0], n)):
        record = supply[name]
        remaining = record['unplaced_slots']
        for shelves, room, gained, headroom in spare_receivers:
            if not remaining:
                break
            for i, c in enumerate(shelves):
                if c['name'] in EXCEPTIONS or not _matches(table[name], c, 'after'):
                    continue
                amount = min(remaining, room[i] - gained[i], headroom[0])
                gained[i] += amount
                headroom[0] -= amount
                remaining -= amount
                record['transferred_slots'] += amount
                record['unplaced_slots'] -= amount
                report['transferred'] += amount
                report['transferred_between_groups'] += amount
                report['unplaced'] -= amount
        # Local missing-receiver names remain visible even when another group receives the demand.
    for shelves, room, gained, headroom in spare_receivers:
        for c, gain in zip(shelves, gained):
            if gain:
                edits.append((c['open'][0], c['open'][1], loot_boost._with_lootmax(c['tag_open'], c['lootmax'] + gain)))
    for name, record in supply.items():
        record['displaced_slot_estimate'] = round(record['displaced_slot_estimate'], 4)
        if record['unplaced_slots'] or record['groups_without_receiver'] or not record['compatible_shelf_points']:
            report['supply_gaps'][name] = record
    for key in ('floor_nonclothing_slots_before', 'floor_nonclothing_slots_after'):
        report[key] = round(report[key], 2)
    output = loot_boost._clamp_proto(loot_boost._encode(loot_boost._apply(text, edits), data))
    output_text = output.decode('utf-8-sig')
    after_groups = _scan(output_text, loot_boost._mask(output_text), default_lootmax)
    report['slots_after'] = sum(min(limit, sum(min(c['lootmax'], len(c['ys'])) for c in containers))
                                for _, limit, containers in after_groups)
    unexpected_floor_route = False
    for gname, limit, containers in after_groups:
        if gname in policy.get('wreck_floor_groups', {}):
            continue
        floor_y = min((y for c in containers for y in c['ys']), default=0.0)
        for c in containers:
            if not _is_floor(c, floor_y, policy):
                continue
            accepted_after = {name: row for name, row in table.items() if _matches(row, c, 'after')}
            total = sum(row[3] for row in accepted_after.values())
            prohibited = sum(row[3] for name, row in accepted_after.items() if name in supply)
            # Shelf-fit refusals deliberately retain vanilla floor eligibility.
            # Only a changed row still using a floor container is a policy failure.
            unexpected_floor_route |= any(name in supply and row[1] != row[2]
                                          for name, row in accepted_after.items())
            if total:
                report['floor_nonclothing_slots_after'] += min(limit, c['lootmax'], len(c['ys'])) * prohibited / total
    if unexpected_floor_route:
        raise ValueError('floor policy verification failed: equipment can still use a floor container')
    _verify_proto(data, output, report, policy)
    return output, report


def _verify_proto(before, after, report, policy):
    old, new = economy.xml(before, 'prototype'), economy.xml(after, 'prototype')
    loot_boost._verify_proto_caps(new)
    groups_old, groups_new = old.findall('group'), new.findall('group')
    if [g.get('name') for g in groups_old] != [g.get('name') for g in groups_new]:
        raise ValueError('floor policy verification failed: group order changed')
    gain = 0
    removed = 0
    for a, b in zip(groups_old, groups_new):
        attributes = dict(a.attrib)
        defaults = loot_boost._proto_defaults(new)
        capacity = sum(min(int(c.get('lootmax', str(defaults.get('container', 0)))),
                           len(c.findall('point'))) for c in b.findall('container'))
        original_limit = int(a.get('lootmax', str(defaults.get('group', 0))))
        if original_limit > capacity:
            attributes['lootmax'] = str(capacity)
        if attributes != b.attrib:
            raise ValueError('floor policy verification failed: group attributes changed')
        cs_old, cs_new = a.findall('container'), b.findall('container')
        if len(cs_old) != len(cs_new):
            raise ValueError('floor policy verification failed: container count changed')
        for x, y in zip(cs_old, cs_new):
            same = (x.get('name') == y.get('name')
                    and [(c.tag, sorted(c.attrib.items())) for c in x if c.tag in ('category', 'point', 'usage')]
                    == [(c.tag, sorted(c.attrib.items())) for c in y if c.tag in ('category', 'point', 'usage')])
            if not same:
                raise ValueError('floor policy verification failed: container content changed')
            tags_new = {t.get('name') for t in y.findall('tag')}
            tags_old = {t.get('name') for t in x.findall('tag')}
            if not tags_new <= tags_old | {policy['floor_tag']}:
                raise ValueError('floor policy verification failed: unexpected tag')
            lm_old = x.get('lootmax')
            lm_new = y.get('lootmax')
            if lm_old != lm_new:
                delta = int(lm_new) - (int(lm_old) if lm_old is not None else _default(old))
                gain += max(0, delta)
                removed += max(0, -delta)
    if report['displaced'] != report['transferred'] + report['unplaced']:
        raise ValueError('floor policy verification failed: displaced supply accounting')
    if gain != report['transferred'] or removed != report['displaced']:
        raise ValueError('floor policy verification failed: transferred lootmax does not match the edits')


def _default(root):
    for d in root.iter('default'):
        if d.get('name') == 'container' and (d.get('lootmax') or '').isdigit():
            return int(d.get('lootmax'))
    return 0


def check_never_zero(stock, output):
    """Refuse every stock-positive group with no effective final capacity."""
    old, new = economy.xml(stock, 'prototype'), economy.xml(output, 'prototype')
    defaults_old, defaults_new = loot_boost._proto_defaults(old), loot_boost._proto_defaults(new)
    groups = {g.get('name'): g for g in new.findall('group')}
    zeroed = []
    for group in old.findall('group'):
        if int(group.get('lootmax', defaults_old.get('group', 0))) < 1:
            continue
        name = group.get('name')
        final = groups.get(name)
        if (final is None or int(final.get('lootmax', defaults_new.get('group', 0))) < 1
                or sum(int(c.get('lootmax', defaults_new.get('container', 0)))
                       for c in final.findall('container')) < 1):
            zeroed.append(name)
    if zeroed:
        raise ValueError(' '.join('group_zeroed=' + name for name in zeroed))


def finalize_proto(data, stock, policy, report, baseline=None):
    """Restore exact stock wreck floors after capacity scaling; validate final output."""
    import copy
    root, native = economy.xml(data, 'prototype'), economy.xml(stock, 'prototype')
    groups = {g.get('name'): g for g in root.findall('group')}
    originals = {g.get('name'): g for g in native.findall('group')}
    defaults = loot_boost._proto_defaults(native)
    final_defaults = loot_boost._proto_defaults(root)
    text = stock.decode('utf-8-sig')
    scanned = {name: cs for name, _, cs in _scan(text, loot_boost._mask(text), _default(native))}
    for name in policy.get('wreck_floor_groups', {}):
        if name not in originals:
            raise ValueError('unknown wreck floor group: ' + name)
        group, original = groups[name], originals[name]
        cs = scanned[name]
        floor_y = min((y for c in cs for y in c['ys']), default=0.0)
        floors = {c['name'] for c in cs if _is_floor(c, floor_y, policy)}
        for source in original.findall('container'):
            if source.get('name') not in floors:
                continue
            old = next((c for c in group.findall('container') if c.get('name') == source.get('name')), None)
            if old is None:
                raise ValueError('wreck floor missing: ' + name + '/' + source.get('name'))
            index = list(group).index(old)
            group.remove(old)
            restored = copy.deepcopy(source)
            # The boost changes prototype defaults; pin an inherited native limit
            # explicitly so a stock floor still has its stock effective capacity.
            if restored.get('lootmax') is None:
                restored.set('lootmax', str(defaults.get('container', 0)))
            group.insert(index, restored)
        # Staged receiver copies must yield to the exact native floor geometry.
        positions = {tuple(float(v) for v in p.get('pos').split())
                     for c in group.findall('container') if c.get('name') in floors for p in c.findall('point')}
        for c in list(group.findall('container')):
            if c.get('name') == WEAPON_EXCEPTION:
                group.remove(c)
            elif c.get('name') == SURFACE_RECEIVER:
                for point in list(c.findall('point')):
                    if tuple(float(v) for v in point.get('pos').split()) in positions:
                        c.remove(point)
                c.set('lootmax', str(min(int(c.get('lootmax', '0')), len(c.findall('point')))))
        for xyz in positions:
            if sum(tuple(float(v) for v in point.get('pos').split()) == xyz
                   for point in group.iter('point')) != 1:
                raise ValueError('duplicate wreck floor point: ' + name)
        capacity = sum(min(int(c.get('lootmax', final_defaults.get('container', 0))), len(c.findall('point')))
                       for c in group.findall('container'))
        group.set('lootmax', str(min(int(original.get('lootmax', defaults.get('group', 0))), capacity)))
    exception_slots = 0
    for name, spec in policy.get('receivers', {}).items():
        exception = spec.get('floor_exception')
        if not exception or 'categories' not in exception or name not in groups:
            continue
        group = groups[name]
        c = next(c for c in group.findall('container') if c.get('name') == FLOOR_EXCEPTION)
        c.set('lootmax', str(exception['max_slots']))
        exception_slots += exception['max_slots']
        if int(group.get('lootmax', final_defaults.get('group', 0))) == 0:
            group.set('lootmax', '1')
    output = xml_text.document(root)
    check_never_zero(stock if baseline is None else baseline, output)
    loot_boost._verify_proto_caps(root)
    report['floor_exception_slots'] = exception_slots + report.get('weapon_exception_slots_after', 0)
    report['wreck_floor_groups'] = len(policy.get('wreck_floor_groups', {}))
    report['equipment_floor_slots_after'] = equipment_floor_slots(output, policy)
    return output


def equipment_floor_slots(data, policy):
    """Summed point-bounded equipment floor limits, capped once per group."""
    root = economy.xml(data, 'prototype')
    text = data.decode('utf-8-sig')
    total = 0
    for _, limit, cs in _scan(text, loot_boost._mask(text), _default(root)):
        floor_y = min((y for c in cs for y in c['ys']), default=0.0)
        total += min(limit, sum(min(c['lootmax'], len(c['ys'])) for c in cs
                               if c['cats'] & set(policy['shelf_categories'])
                               and (c['name'] in EXCEPTIONS or _is_floor(c, floor_y, policy))))
    return total


def describe(report):
    """One admission/status line; honest that nothing was observed in DayZ."""
    if not report.get('enabled'):
        return 'floor policy disabled (floor-policy.json enabled=false or file absent): plain loot boost'
    return ('floor policy retagged_types=%d floor_containers=%d converted=%d kept_without_shelf_room=%d '
            'displaced_slots=%d transferred_to_receivers=%d unplaced=%d floor_nonclothing_slots %.1f->%.1f '
            '(CE honouring the rewritten tags is unobserved until a native server session)'
            % (report.get('retagged_types', 0), report['floor_containers'], report['converted'],
               report['kept_without_shelf_room'], report['displaced'], report['transferred'], report['unplaced'],
               report['floor_nonclothing_slots_before'], report['floor_nonclothing_slots_after'])
            + ' floor_exception_slots=%d equipment_floor_slots=%d supply_gap_classes=%d shelf_fit_kept_vanilla=%d runtime=PENDING'
            % (report.get('floor_exception_slots', 0), report.get('equipment_floor_slots_after', 0),
               len(report.get('supply_gaps', {})),
               report.get('shelf_fit_kept_vanilla', 0)))
