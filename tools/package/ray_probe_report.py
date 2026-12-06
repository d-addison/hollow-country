"""Convert a diag rayprobe/result.json snapshot to Markdown (stdlib only).

Usage: python3 -B -m tools.package.ray_probe_report result.json [-o report.md]
Input rows use building_class (the engine DTO cannot name a field 'class').
Matrix order and the nine production cell indexes are carried in header. '~'
means uncast; '-' means cast with no contact. Incomplete/stale/ambiguous rows
cannot establish 100% coverage. Costs are native counter ticks, not milliseconds.
"""
from __future__ import annotations

import argparse
from collections import defaultdict
import json
from pathlib import Path
import sys


def escape(value: object) -> str:
    return str(value).replace('|', r'\|').replace('\n', ' ').replace('\r', ' ')


def report(data: dict) -> str:
    header = data['header']
    order = header['cell_order']
    current = header['current_cells']
    if len(order) != 144 or len(set(order)) != len(order):
        raise ValueError('expected 144 distinct matrix cells')
    if len(current) != 9 or any(not isinstance(i, int) or not 0 <= i < len(order) for i in current):
        raise ValueError('invalid current_cells')
    rows = data['rows']
    if len(rows) != header['done'] or not 0 <= len(rows) <= header['total']:
        raise ValueError('snapshot row count disagrees with header')
    groups: dict[str, list[dict]] = defaultdict(list)
    for row in rows:
        matrix = row['matrix']
        if len(matrix) != len(order) or set(matrix) - set('Ho-~'):
            raise ValueError('invalid matrix')
        if len(row['ticks']) != len(order) or len(row['hit_counts']) != len(order):
            raise ValueError('invalid per-cell measurements')
        groups[row['building_class']].append(row)

    def current_miss(row: dict) -> bool:
        return not any(row['matrix'][i] == 'H' for i in current)

    lines = [f"# Ray probe {escape(header['run_id'])}", '',
             f"Snapshot: {header['done']}/{header['total']} rows. "
             f"Truth found: {header['truth_found']}; ambiguous: {header['ambiguous']}.", '',
             f"Sources before deduplication: furnishings {header['furnish_rows']}, "
             f"shelters {header['shelter_rows']}, input {header['input_rows']}. "
             f"Holdouts {header['holdout_rows']}: {escape(header['holdouts'])}.", '',
             'Costs are maximum observed native counter ticks. Coverage applies only '
             'to completed rows in this snapshot; ~ cells were not cast. '
             'Missing, ambiguous or stale truth prevents a 100% claim.', '',
             '| Class | Rows | Current-probe misses | Cheapest cell covering 100% | Max ticks |',
             '| --- | ---: | ---: | --- | ---: |']
    for cls, members in sorted(groups.items()):
        eligible = all(r['truth'] == '1' and not r['stale'] for r in members)
        candidates = []
        if eligible:
            for i, name in enumerate(order):
                if all(r['matrix'][i] == 'H' and r['ticks'][i] >= 0 for r in members):
                    candidates.append((max(r['ticks'][i] for r in members), i, name))
        cell, cost = 'none', '—'
        if candidates:
            ticks, _, cell = min(candidates)
            cost = str(ticks)
        misses = sum(current_miss(r) for r in members)
        lines.append(f'| {escape(cls)} | {len(members)} | {misses} | {escape(cell)} | {cost} |')
    lines += ['', '## Failing rows', '',
              'Occluders show the first returned contact for each production cell '
              '(object / parent, height above authored origin). Empty types mean an '
              'unnamed contact. Native result order is not guaranteed; the nearest '
              'contact among the first 32 is also shown.', '',
              '| Class / position | Truth | Cells finding truth | Production occluders |',
              '| --- | --- | --- | --- |']
    for row in rows:
        if not current_miss(row) and row['truth'] == '1' and not row['stale']:
            continue
        cells = ', '.join(name for i, name in enumerate(order) if row['matrix'][i] == 'H') or 'none'
        occluders = []
        for hit in row['occluders']:
            if hit['cell'] not in current:
                continue
            first = f"{hit['object_type'] or '(unnamed)'} / {hit['parent_type'] or '(none)'} @ {hit['height']:.3f} m"
            nearest = f"{hit['nearest_type'] or '(unnamed)'} / {hit['nearest_parent'] or '(none)'} @ {hit['nearest_height']:.3f} m"
            occluders.append(f"{order[hit['cell']]}: {first}; nearest: {nearest}")
        truth = row['truth'] + (' stale' if row['stale'] else '')
        position = row['position']
        lines.append(f"| {escape(row['building_class'])} / {escape(position)} | {truth} | "
                     f"{escape(cells)} | {escape('; '.join(occluders) or 'no returned contact')} |")
    if header.get('cold_first'):
        lines += cold_section(groups, current)
    lines += ['', '## Cell order', '', 'Segment major, then type, then flag. '
              'Surface heights: origin, X−48, X+48, Z−48, Z+48. '
              'Short vertical offsets are ±0.5 × min(half-X, half-Z) on both local axes.', '']
    lines += [f'{i}. `{name}`' for i, name in enumerate(order)]
    return '\n'.join(lines) + '\n'


def cold_section(groups: dict, current: list) -> list:
    """Production cells cast before any sphere touched the row, against the same cells after it."""
    out = ['', '## Cold first (production cells before the truth sphere)', '',
           'Cold misses: rows whose nine production cells found nothing before the first sphere. '
           'Rescued after touch: of those, rows the same nine cells found after the sphere. '
           'Sphere ticks: median of the first and the second sphere at the same row.', '',
           '| Class | Rows | Cold misses | Rescued after touch | Median sphere 1st | Median sphere 2nd |',
           '| --- | ---: | ---: | ---: | ---: | ---: |']

    def median(values: list) -> str:
        values = sorted(v for v in values if isinstance(v, int) and v >= 0)
        return str(values[len(values) // 2]) if values else '—'

    for cls, members in sorted(groups.items()):
        cold = [r for r in members if len(r.get('cold', '')) == 9]
        if len(cold) != len(members) or any(set(r['cold']) - set('Ho-') for r in cold):
            raise ValueError('invalid cold matrix')
        misses = [r for r in cold if 'H' not in r['cold']]
        rescued = sum(any(r['matrix'][i] == 'H' for i in current) for r in misses)
        out.append(f"| {escape(cls)} | {len(members)} | {len(misses)} | {rescued} | "
                   f"{median([r['sphere_ticks'] for r in members])} | "
                   f"{median([r.get('sphere_ticks_second', -1) for r in members])} |")
    return out


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('result', type=Path)
    parser.add_argument('-o', '--output', type=Path)
    args = parser.parse_args()
    try:
        rendered = report(json.loads(args.result.read_text(encoding='utf-8')))
    except (OSError, ValueError, KeyError, TypeError, IndexError) as exc:
        parser.exit(2, f'ray_probe_report: {exc}\n')
    if args.output:
        args.output.write_text(rendered, encoding='utf-8')
    else:
        sys.stdout.write(rendered)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
