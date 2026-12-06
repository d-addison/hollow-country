"""World isolation for the authored travel overlay tooling."""
import contextlib
import io
import json
from pathlib import Path
import tempfile
import unittest

from tools.package import travel


class TravelWorldTests(unittest.TestCase):
    def test_explicit_legacy_keeps_validation_and_receipt(self):
        self.assertEqual(travel.validate(), travel.validate(world_name='chernarusplus'))
        receipts = []
        for extra in ([], ['--world', 'chernarusplus']):
            receipt = io.StringIO()
            with contextlib.redirect_stdout(receipt):
                self.assertEqual(travel.main(['validate'] + extra), 0)
            receipts.append(receipt.getvalue())
        self.assertEqual(receipts[0], receipts[1])

    def test_explicit_legacy_keeps_installed_bytes_and_rollback_receipt(self):
        with tempfile.TemporaryDirectory() as temporary:
            snapshots = []
            for index, extra in enumerate(([], ['--world', 'chernarusplus'])):
                target = Path(temporary) / str(index)
                target.mkdir()
                (target / 'cfgeconomycore.xml').write_text('<economycore/>')
                (target / 'cfgeventspawns.xml').write_text('<eventposdef/>')
                with contextlib.redirect_stdout(io.StringIO()):
                    self.assertEqual(travel.main(['install', '--target', str(target)] + extra), 0)
                snapshots.append({p.relative_to(target): p.read_bytes()
                                  for p in target.rglob('*') if p.is_file()})
            self.assertEqual(snapshots[0], snapshots[1])

    def test_missing_roads_refuses_before_install_writes(self):
        with tempfile.TemporaryDirectory() as temporary:
            target = Path(temporary) / 'mission'
            receipt = io.StringIO()
            with contextlib.redirect_stderr(receipt):
                self.assertEqual(travel.main(['install', '--world', 'enoch', '--target', str(target)]), 1)
            self.assertIn('world_roads_missing=enoch', receipt.getvalue())
            self.assertFalse(target.exists())

    def test_recorded_world_mismatch_refuses(self):
        with tempfile.TemporaryDirectory() as temporary:
            source = Path(temporary)
            (source / 'vehicles').mkdir()
            (source / travel.EXPANSION_ROSTER).write_text(json.dumps({'WorldName': 'enoch'}))
            with self.assertRaisesRegex(ValueError, 'world_data_mismatch=chernarusplus'):
                travel.validate(source)


if __name__ == '__main__':
    unittest.main()
