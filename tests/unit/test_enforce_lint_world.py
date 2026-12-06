"""HC-E061 (map-agnostic P2-C): world-bound mission reads and Chernarus literals, with a reviewed baseline.

Fixtures are inline Enforce snippets (tests/unit/test_enforce_lint_corpus.py only accepts fixture folders of
rules registered in enforce_lint.RULES). Static text only; nothing here establishes DayZ behaviour.
"""
import contextlib
import io
import json
from pathlib import Path
import tempfile
import unittest

from tools.package import pbo
from tools.validate import enforce_lint, enforce_lint_world as world
from tools.validate import enforce_source as es

ROOT = Path(__file__).resolve().parents[2]
REL = 'mods/HollowCountry/scripts/4_World/HCFixture.c'

BAD = '''class HCFixtureReader
{
    void Load()
    {
        string a = "$mission:hollow-country/ai/sites.json";
        string b = "$mission:hollow-country/travel/";
        string c = "ai/zones.json";
        string d = "dayzOffline.ChernarusPlus";
        float e = 15360;
        float f = 16000.0;
    }
}
'''

GOOD = '''class HCFixtureReader
{
    void Load()
    {
        string a = HCWorldProfile.MissionData("ai/sites.json");
        string b = HCWorldProfile.MissionData( "travel/routes-manifest.json" );
        string c = "$mission:hollow-country/operator/settings.json";
        string d = "chernarus";
        // "chernarusplus" 15360 in a comment is not code
        int e = 153600;
        float f = 1.16000;
        int g = 216000;
    }
}
'''


def source(text, rel=REL):
    return es.Source(ROOT / rel, text, ROOT, 'HollowCountry')


def keys(findings):
    return sorted(f.key for f in findings)


class ScanTest(unittest.TestCase):
    def test_flags_world_bound_reads_and_literals(self):
        findings = world.scan_source(source(BAD))
        self.assertEqual(keys(findings), sorted([
            'world_bound:ai/sites.json', 'world_bound:travel/', 'world_bound:ai/zones.json',
            'literal:chernarusplus', 'literal:15360', 'literal:16000']))
        self.assertTrue(all(f.rule == 'HC-E061' and f.symbol == 'HCFixtureReader.Load' for f in findings))
        self.assertEqual({f.line for f in findings if f.key == 'literal:15360'}, {9})

    def test_mission_data_shared_rels_comments_and_lookalikes_pass(self):
        self.assertEqual(world.scan_source(source(GOOD)), [])

    def test_world_profile_is_exempt(self):
        self.assertEqual(world.scan_source(source(BAD, world.EXEMPT)), [])

    def test_world_bound_is_a_reviewed_subset_of_mission_files(self):
        self.assertTrue(pbo.WORLD_BOUND <= pbo.MISSION_FILES)
        self.assertTrue(pbo.world_bound('ai/sites.json'))
        self.assertFalse(pbo.world_bound('operator/settings.json'))
        self.assertNotIn(world.RULE, enforce_lint.RULES)


class BaselineTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.path = Path(self.tmp.name) / 'baseline.json'
        self.sources = [source(BAD)]

    def run_check(self):
        out = io.StringIO()
        failed, summary = world.check(self.sources, self.path, out=out)
        return failed, summary, out.getvalue()

    def test_missing_baseline_fails_with_a_reason(self):
        failed, summary, text = self.run_check()
        self.assertTrue(failed)
        self.assertEqual(summary['reason'], 'world_baseline_missing')
        self.assertIn('FAIL world_baseline_missing', text)
        with contextlib.redirect_stdout(io.StringIO()) as printed:
            self.assertEqual(world.main(['--root', self.tmp.name, '--baseline', str(self.path)]), 1)
        self.assertIn('world_baseline_missing', printed.getvalue())

    def test_corrupt_baseline_fails_with_a_reason(self):
        for data, detail in (('{', 'not_json'), ('[]', 'shape'),
                             (json.dumps({'schema': 1, 'entries': [{'rule': 'HC-E061', 'path': 'x'}]}), 'entry')):
            self.path.write_text(data)
            failed, summary, text = self.run_check()
            self.assertTrue(failed)
            self.assertEqual(summary['reason'], 'world_baseline_invalid')
            self.assertIn('detail=' + detail, text)

    def test_only_new_hits_fail_and_stale_entries_are_reported(self):
        findings = world.scan(self.sources)
        self.path.write_text(json.dumps(world.baseline_from(findings, 'fixture review')))
        failed, summary, text = self.run_check()
        self.assertFalse(failed)
        self.assertEqual((summary['new'], summary['stale']), ([], 0))
        self.sources = [source(BAD.replace('float f = 16000.0;', 'float f = 16000.0; float g = 15360;'))]
        failed, summary, text = self.run_check()
        self.assertTrue(failed)
        self.assertEqual([row['key'] for row in summary['new']], ['literal:15360'])
        self.assertIn('NEW  ', text)
        self.sources = [source(GOOD)]
        failed, summary, text = self.run_check()
        self.assertFalse(failed)
        self.assertEqual(summary['stale'], len(findings))
        self.assertIn('STALE ', text)

    def test_line_moves_are_not_new(self):
        findings = world.scan(self.sources)
        self.path.write_text(json.dumps(world.baseline_from(findings, 'fixture review')))
        self.sources = [source('\n\n' + BAD)]
        self.assertFalse(self.run_check()[0])


class RepoBaselineTest(unittest.TestCase):
    def test_committed_baseline_has_no_new_hits(self):
        mods = tuple(sorted(p.parent.name for p in (ROOT / 'mods').glob('*/scripts') if p.is_dir()))
        failed, summary = world.check(es.mod_sources(ROOT, mods=mods), quiet=True)
        self.assertFalse(failed, summary.get('new') or summary.get('reason'))


if __name__ == '__main__':
    unittest.main()
