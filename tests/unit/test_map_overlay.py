"""World selection fixtures only; no engine placement claims."""
import contextlib
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tools.package import map_overlay as overlay


class WorldSelection(unittest.TestCase):
    def fixture(self, root, world=None):
        root.mkdir(parents=True, exist_ok=True)
        profile = {'kind': overlay.PROFILE_KIND, 'enabled': []}
        if world is not None:
            profile['world'] = world
        (root / 'profile.json').write_text(json.dumps(profile))
        (root / 'classes.json').write_text(json.dumps(
            {'kind': overlay.CLASSES_KIND, 'classes': {}, 'provenance': {}}))

    def test_default_and_explicit_legacy_output_bytes(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            self.fixture(root)
            outputs = []
            for selection in ([], ['--world', 'chernarusplus']):
                out = root / ('out%d' % len(outputs))
                with contextlib.redirect_stdout(io.StringIO()):
                    self.assertEqual(overlay.main(['compose', '--source', str(root), '--out', str(out)]
                                                  + selection), 0)
                outputs.append({p.name: p.read_bytes() for p in out.iterdir()})
            self.assertEqual(*outputs)

    def test_missing_profile_or_pin_refused_before_output(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for profile_exists in (False, True):
                if profile_exists:
                    self.fixture(root, 'enoch')
                out = root / 'out'
                stream = io.StringIO()
                with contextlib.redirect_stdout(stream), contextlib.redirect_stderr(stream):
                    self.assertEqual(overlay.main(['compose', '--world', 'enoch', '--source', str(root),
                                                  '--out', str(out)]), 1)
                self.assertIn('world_stock_pin_missing=enoch' if profile_exists else
                              'world_overlay_profile_missing=enoch', stream.getvalue())
                self.assertFalse(out.exists())

    def test_world_mismatch_and_bounds(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            self.fixture(root)
            with self.assertRaisesRegex(ValueError, 'world_data_mismatch=enoch'):
                overlay.load_source(root, 'enoch')
        self.assertEqual(overlay.limits_of({'world': 'enoch'})['map_size'], 12800)
        self.assertEqual(overlay.limits_of({'world': 'nasdara'})['map_size'], 16384)

    def test_recorded_layer_pin_and_mission_pin_must_match_world(self):
        from tools.package import world
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            self.fixture(root, 'enoch')
            (root / 'layers').mkdir()
            layer = {'world': 'enoch', 'basis': {'inventory': {'mapgrouppos_sha256': 'b' * 64}}}
            (root / 'layers/test.json').write_text(json.dumps(layer))
            with patch.dict(world.WORLDS['enoch'], {'stock_pos_sha256': 'a' * 64}):
                with self.assertRaisesRegex(ValueError, 'world_stock_pin_mismatch=enoch'):
                    overlay.load_source(root, 'enoch')
                source = overlay.Source({'world': 'enoch'}, {}, [])
                (root / overlay.POS).write_bytes(b'<map/>')
                with self.assertRaisesRegex(ValueError, 'world_stock_pin_mismatch=enoch'):
                    overlay.require_stock_mission(source, root)

    def test_default_profile_path_is_world_specific(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            self.fixture(root)
            self.fixture(root / 'enoch', 'enoch')
            with patch.object(overlay, 'SOURCE', root):
                overlay.load_source()
                with self.assertRaisesRegex(ValueError, 'world_stock_pin_missing=enoch'):
                    overlay.load_source(world_name='enoch')


if __name__ == '__main__':
    unittest.main()
