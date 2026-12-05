"""HC-E061: world-bound mission data and Chernarus literals in authored Enforce scripts (map-agnostic P2-C).

Scans mods/*/scripts/**/*.c (the enforce_lint sources) for:
- a read of a world-bound mission rel (tools/package/pbo.WORLD_BOUND, design A.5) that does not go
  through HCWorldProfile.MissionData: a "$mission:hollow-country/<rel>" literal whose <rel> is a
  world-bound rel or a prefix of one, or a bare world-bound rel literal not passed to MissionData(;
- the literals "chernarusplus" (inside any string, any case), 15360 and 16000 anywhere outside
  mods/HollowCountry/scripts/3_Game/HCWorldProfile.c, which owns them.

Existing hits are listed in enforce_lint_world_baseline.json; only new hits fail. Stale entries are
printed (fixed? remove them) but do not fail. A missing or corrupt baseline fails with
world_baseline_missing / world_baseline_invalid. enforce_lint main runs this check with its own
sources; ``python3 -B -m tools.validate.enforce_lint_world`` runs it alone and
``--write-baseline NOTE`` rewrites the baseline from the current hits after review.
Static text only: no finding or pass here establishes DayZ behaviour.
"""
import argparse
from collections import Counter
from dataclasses import asdict
import json
from pathlib import Path
import re
import sys

from tools.package import pbo
from tools.validate import enforce_source as es
from tools.validate.enforce_lint import RULES as LINT_RULES, Finding

RULE = 'HC-E061'
RULES = {RULE: 'world-bound mission data read without HCWorldProfile.MissionData, or a chernarusplus, '
               '15360 or 16000 literal outside HCWorldProfile.c'}
if RULE in LINT_RULES:
    raise RuntimeError(RULE + ' is registered in enforce_lint.RULES as well; pick the next free number')
ROOT = Path(__file__).resolve().parents[2]
BASELINE = Path(__file__).with_name('enforce_lint_world_baseline.json')
EXEMPT = 'mods/HollowCountry/scripts/3_Game/HCWorldProfile.c'
MISSION_ROOT = '$mission:hollow-country/'
LEGACY_WORLD = 'chernarusplus'
LITERAL_NUMBERS = ('15360', '16000')
SCOPE = 'authored mods/*/scripts; ' + RULE + ' world-bound reads and Chernarus literals; reviewed pre-existing hits only'

# Quotes survive es.clean with their contents blanked, so a quoted span in .code maps to the literal in .text.
_STRING = re.compile(r'"[^"\n]*"')
_NUMBER = re.compile(r'(?<![\w.])(%s)(?:\.0*)?(?![\w.])' % '|'.join(LITERAL_NUMBERS))
_MISSION_DATA_ARG = re.compile(r'\bMissionData\s*\(\s*$')


class BaselineError(ValueError):
    """The world baseline is missing or corrupt: the check cannot pass."""

    def __init__(self, reason, detail=''):
        super().__init__(reason + (' ' + detail if detail else ''))
        self.reason = reason


def _world_bound_prefix(rest):
    """True when rest names a world-bound rel or a directory/name prefix of one."""
    return bool(rest) and any(rel.startswith(rest) for rel in pbo.WORLD_BOUND)


def _symbol(source, offset):
    for method in source.methods:
        if method.body_start <= offset <= method.body_end:
            owner = method.owner.name if method.owner is not None else '<file>'
            return f'{owner}.{method.name}'
    for definition in source.classes:
        if definition.body_start <= offset <= definition.body_end:
            return definition.name
    return '<file>'


def _finding(source, offset, key, message):
    return Finding(RULE, source.rel, source.line_of(offset), _symbol(source, offset), key, message)


def scan_source(source):
    """HC-E061 findings for one es.Source; HCWorldProfile.c is exempt."""
    if source.rel == EXEMPT:
        return []
    findings = []
    for match in _STRING.finditer(source.code):
        offset = match.start()
        literal = source.text[offset + 1:match.end() - 1]
        if literal.startswith(MISSION_ROOT):
            rest = literal[len(MISSION_ROOT):]
            if _world_bound_prefix(rest):
                findings.append(_finding(source, offset, 'world_bound:' + rest,
                                         'world-bound mission data %s is read from the shared root; use '
                                         'HCWorldProfile.MissionData("%s")' % (rest, rest)))
        elif literal in pbo.WORLD_BOUND and not _MISSION_DATA_ARG.search(source.code[:offset]):
            findings.append(_finding(source, offset, 'world_bound:' + literal,
                                     'world-bound mission rel %s is not passed to HCWorldProfile.MissionData'
                                     % literal))
        if LEGACY_WORLD in literal.lower():
            findings.append(_finding(source, offset, 'literal:' + LEGACY_WORLD,
                                     'chernarusplus literal outside HCWorldProfile.c; ask HCWorldProfile '
                                     '(IsLegacy, WorldName, AtmosphereOwner)'))
    for match in _NUMBER.finditer(source.code):
        findings.append(_finding(source, match.start(), 'literal:' + match.group(1),
                                 '%s literal outside HCWorldProfile.c; use HCWorldProfile.Size/LooseMax/InBounds'
                                 % match.group(1)))
    return findings


def scan(sources):
    findings = [finding for source in sources for finding in scan_source(source)]
    return sorted(findings, key=lambda f: (f.path, f.line, f.symbol, f.key))


def load_baseline(path=BASELINE):
    """The reviewed world baseline; raise BaselineError when it is missing or does not validate."""
    path = Path(path)
    try:
        data = json.loads(path.read_text(encoding='utf-8'))
    except FileNotFoundError:
        raise BaselineError('world_baseline_missing', 'file=' + path.name) from None
    except (OSError, UnicodeError, ValueError):
        raise BaselineError('world_baseline_invalid', 'detail=not_json') from None
    if not isinstance(data, dict) or data.get('schema') != 1 or not isinstance(data.get('entries'), list):
        raise BaselineError('world_baseline_invalid', 'detail=shape')
    for index, entry in enumerate(data['entries']):
        if (not isinstance(entry, dict) or entry.get('rule') != RULE
                or not all(isinstance(entry.get(k), str) and entry.get(k) for k in ('path', 'symbol', 'key'))
                or type(entry.get('count', 1)) is not int or entry.get('count', 1) < 1):
            raise BaselineError('world_baseline_invalid', 'detail=entry index=%d' % index)
    return data


def compare(findings, baseline):
    """(new findings, stale entries) by identity multiset; line numbers are not identity."""
    allowed, entries = Counter(), {}
    for entry in baseline['entries']:
        identity = (entry['rule'], entry['path'], entry['symbol'], entry['key'])
        allowed[identity] += entry.get('count', 1)
        entries[identity] = entry
    seen = Counter(f.identity() for f in findings)
    budget, new = Counter(allowed), []
    for finding in findings:
        if budget[finding.identity()] > 0:
            budget[finding.identity()] -= 1
        else:
            new.append(finding)
    stale = [dict(entries[i], unused=allowed[i] - seen[i]) for i in sorted(allowed) if seen[i] < allowed[i]]
    return new, stale


def baseline_from(findings, review):
    counts = Counter(f.identity() for f in findings)
    lines = {}
    for finding in findings:
        lines.setdefault(finding.identity(), finding.line)
    entries = [{'rule': rule, 'path': path, 'symbol': symbol, 'key': key, 'count': counts[(rule, path, symbol, key)],
                'line_at_review': lines[(rule, path, symbol, key)], 'review': review}
               for rule, path, symbol, key in sorted(counts)]
    return {'schema': 1, 'scope': SCOPE, 'entries': entries}


def check(sources, baseline_path=BASELINE, *, show_all=False, quiet=False, out=None):
    """Run the rule over parsed sources: (failed, summary). Prints the report unless quiet."""
    out = out or sys.stdout
    findings = scan(sources)
    try:
        baseline = load_baseline(baseline_path)
    except BaselineError as error:
        if not quiet:
            print(f'enforce_lint_world: FAIL {error}', file=out)
        return True, {'status': 'fail', 'reason': error.reason, 'total': len(findings)}
    new, stale = compare(findings, baseline)
    summary = {'status': 'fail' if new else 'pass', 'total': len(findings), 'new': [asdict(f) for f in new],
               'stale': len(stale), 'baseline': sum(e.get('count', 1) for e in baseline['entries'])}
    if not quiet:
        for finding in (findings if show_all else new):
            print(('NEW  ' if finding in new else 'base ') + finding.render(), file=out)
        for entry in stale:
            print(f"STALE {entry['path']}: {entry['rule']} {entry['symbol']}: {entry['key']} "
                  '(fixed? remove it from the world baseline)', file=out)
        print(f"enforce_lint_world: {RULE} {'FAIL' if new else 'pass'} total={len(findings)} new={len(new)} "
              f"stale={len(stale)} baseline={summary['baseline']}", file=out)
    return bool(new), summary


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('--root', type=Path, default=ROOT)
    parser.add_argument('--baseline', type=Path, default=BASELINE)
    parser.add_argument('--all', action='store_true', help='also print baselined hits')
    parser.add_argument('--json', action='store_true')
    parser.add_argument('--write-baseline', metavar='REVIEW_NOTE',
                        help='rewrite the world baseline from the current hits with this review note')
    args = parser.parse_args(argv)
    mods = tuple(sorted(p.parent.name for p in (args.root / 'mods').glob('*/scripts') if p.is_dir()))
    sources = es.mod_sources(args.root, mods=mods)
    if args.write_baseline:
        findings = scan(sources)
        args.baseline.write_text(json.dumps(baseline_from(findings, args.write_baseline), indent=1) + '\n',
                                 encoding='utf-8')
        print(f'wrote {len(findings)} {RULE} hits to {args.baseline.name}')
        return 0
    failed, summary = check(sources, args.baseline, show_all=args.all, quiet=args.json)
    if args.json:
        print(json.dumps(summary, indent=1))
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
