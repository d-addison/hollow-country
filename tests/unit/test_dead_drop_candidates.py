"""Offline generator contracts; these tests do not establish engine placement behaviour."""
import contextlib
import hashlib
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tools.audit import dead_drop_candidates as dd
from tools.package import new_buildings, world


class CandidateGenerator(unittest.TestCase):
    def test_pins_match_independent_sources(self):
        self.assertEqual(dd.STOCK_PINS['chernarusplus'], new_buildings.STOCK_POS_SHA256)
        sidecar = json.loads((dd.ROOT / 'tools/audit/data/hc43/regions.json').read_bytes())
        self.assertEqual(dd.STOCK_PINS['enoch'], sidecar['AdditionalWorlds'][0]['Sources']['mapgrouppos.xml'])

    def test_unpinned_worlds_write_nothing(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(dd, 'ROOT', Path(tmp)):
            for name in ('sakhal', 'nasdara'):
                with contextlib.redirect_stdout(io.StringIO()) as out:
                    self.assertEqual(dd.main(['--world', name, '--mission', tmp, '--write']), 1)
                self.assertIn('world_stock_pin_missing=' + name, out.getvalue())
            self.assertEqual(list(Path(tmp).iterdir()), [])

    def test_missing_mission_and_mismatched_pin_preserve_output(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(dd, 'ROOT', Path(tmp)):
            path = Path(tmp) / dd.output('enoch')
            path.parent.mkdir(parents=True)
            path.write_bytes(b'preserve')
            with contextlib.redirect_stdout(io.StringIO()) as out:
                self.assertEqual(dd.main(['--world', 'enoch', '--mission', tmp, '--write']), 1)
            self.assertIn('needs-host-check', out.getvalue())
            (Path(tmp) / 'mapgrouppos.xml').write_bytes(b'<map/>')
            with contextlib.redirect_stdout(io.StringIO()) as out:
                self.assertEqual(dd.main(['--world', 'enoch', '--mission', tmp, '--write']), 1)
            self.assertIn('world_stock_pin_mismatch=enoch', out.getvalue())
            self.assertEqual(path.read_bytes(), b'preserve')

    def test_pinned_parser_caps_and_transform_validation(self):
        for raw in (b'<map/>', b'<map><group pos="nan 0 1"/></map>', b'<!DOCTYPE map><map/>',
                    b'<map><group pos="1 0 1"/></map>'):
            with tempfile.TemporaryDirectory() as tmp:
                (Path(tmp) / 'mapgrouppos.xml').write_bytes(raw)
                with patch.dict(dd.STOCK_PINS, enoch=hashlib.sha256(raw).hexdigest()):
                    if raw == b'<map><group pos="1 0 1"/></map>':
                        self.assertEqual(len(dd.stock('enoch', tmp)), 1)
                        with patch.object(dd, 'MAX_PLACEMENTS', 0), self.assertRaises(ValueError):
                            dd.stock('enoch', tmp)
                    else:
                        with self.assertRaises(ValueError):
                            dd.stock('enoch', tmp)
                    with patch.object(dd, 'MAX_XML_BYTES', 4), self.assertRaises(ValueError):
                        dd.stock('enoch', tmp)

    @staticmethod
    def buildings(count=25):
        return [dict(Id=i, Position=[4000 + (i % 5) * 5, 0, 4000 + (i // 5) * 5]) for i in range(count)]

    def test_cluster_threshold_rings_gap_thinning_authored_and_determinism(self):
        self.assertEqual(dd.candidates('enoch', self.buildings(24)), [])
        rows = self.buildings()
        result = dd.candidates('enoch', rows)
        self.assertEqual([c['Position'] for c in result], [
            [3696, 0, 4010], [4010, 0, 3696], [4010, 0, 4324], [4324, 0, 4010]])
        self.assertEqual(result, dd.candidates('enoch', rows))
        for i, candidate in enumerate(result):
            pos = candidate['Position']
            self.assertTrue(all(isinstance(v, int) for v in pos))
            self.assertTrue(200 <= pos[0] <= 12600 and 200 <= pos[2] <= 12600)
            self.assertTrue(all(dd.distance(pos, b['Position']) >= 250**2 for b in rows))
            self.assertTrue(all(dd.distance(pos, c['Position']) >= 400**2 for c in result[:i]))
        authored = dd.candidates('chernarusplus', rows)[:8]
        self.assertEqual({c['Id'] for c in authored}, set(dd.AUTHORED))
        for c in authored:
            self.assertEqual(c['Origin'], 'authored')
            self.assertEqual(c['Position'][::2], list(dd.AUTHORED[c['Id']]))

    def test_map_margin_and_maximum_candidate_count(self):
        edge = [dict(Id=i, Position=[10 + i % 5, 0, 10 + i // 5]) for i in range(25)]
        self.assertTrue(all(c['Position'][0] >= 200 and c['Position'][2] >= 200
                            for c in dd.candidates('enoch', edge)))
        rows = []
        for x in range(700, 12100, 800):
            for z in range(700, 12100, 800):
                for i in range(25):
                    rows.append(dict(Id=len(rows), Position=[x + i % 5, 0, z + i // 5]))
        pool = dd.candidates('enoch', rows)
        self.assertEqual(len(pool), 256)
        self.assertEqual(pool, dd.candidates('enoch', rows))

    def test_write_check_byte_comparison(self):
        raw = b'<map>' + b'<group pos="4000 0 4000"/>' * 25 + b'</map>'
        with tempfile.TemporaryDirectory() as tmp, patch.object(dd, 'ROOT', Path(tmp)):
            (Path(tmp) / 'mapgrouppos.xml').write_bytes(raw)
            with patch.dict(dd.STOCK_PINS, enoch=hashlib.sha256(raw).hexdigest()), contextlib.redirect_stdout(io.StringIO()):
                args = ['--world', 'enoch', '--mission', tmp]
                self.assertEqual(dd.main(args + ['--write']), 0)
                target = Path(tmp) / dd.output('enoch')
                before = target.read_bytes()
                self.assertTrue(before.endswith(b'\n'))
                self.assertEqual(dd.main(args + ['--check']), 0)
                self.assertEqual(dd.main(args + ['--write']), 0)
                self.assertEqual(before, target.read_bytes())
                target.write_bytes(before + b' ')
                self.assertEqual(dd.main(args + ['--check']), 1)

    def test_committed_pool_shape_and_fixture_spacing(self):
        # A fixed offline order checks pool capacity at the requested spacing.
        # Hash ordering/persistence and actual runtime draws still need the native gate.
        for name in ('chernarusplus', 'enoch'):
            doc = json.loads((dd.ROOT / dd.output(name)).read_bytes())
            rows = doc['Candidates']
            self.assertTrue(1 <= len(rows) <= 256)
            self.assertEqual(doc['WorldName'], name)
            self.assertEqual(doc['SourceSha256'], dd.STOCK_PINS[name])
            self.assertEqual(len({r['Id'] for r in rows}), len(rows))
            spacing = max(1000, world.world(name)['size'] / 10)
            chosen = []
            for candidate in rows:
                if all(dd.distance(candidate['Position'], c['Position']) >= spacing**2 for c in chosen):
                    chosen.append(candidate)
                if len(chosen) == 8:
                    break
            self.assertEqual(len(chosen), 8, (name, spacing))
