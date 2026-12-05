"""World table, --world argument and config/worlds waiver validation (map-agnostic P1-C); no game files."""
import argparse
import contextlib
import io
import json
from pathlib import Path
import tempfile
import unittest

from tools.package import world as worlds


class WorldTableTests(unittest.TestCase):
    def test_legacy_row_is_the_chernarus_literals(self):
        self.assertEqual(worlds.DEFAULT_WORLD, 'chernarusplus')
        self.assertEqual(worlds.WORLDS['chernarusplus'], {
            'mission': 'dayzOffline.chernarusplus', 'pbo': 'worlds_chernarusplus.pbo',
            'wrp': 'ChernarusPlus.wrp', 'roads': 'ChernarusPlus.roads', 'size': 15360, 'data_root': ''})

    def test_unverified_enoch_values_are_none_not_guesses(self):
        enoch = worlds.WORLDS['enoch']
        self.assertEqual(enoch['mission'], 'dayzOffline.enoch')
        for key in ('wrp', 'roads', 'size'):
            self.assertIsNone(enoch[key], key)

    def test_require_mission_refuses_world_mission_missing(self):
        with tempfile.TemporaryDirectory() as root:
            with self.assertRaisesRegex(ValueError, '^refused world_mission_missing=dayzOffline.enoch$'):
                worlds.require_mission(root, 'enoch')
            mission = Path(root) / 'mpmissions/dayzOffline.enoch'
            mission.mkdir(parents=True)
            (mission / 'init.c').write_text('void main() {}\n')
            self.assertEqual(worlds.require_mission(root, 'enoch'), mission)


class WorldArgTests(unittest.TestCase):
    def parser(self):
        return worlds.add_world_arg(argparse.ArgumentParser(prog='x'))

    def test_default_is_chernarusplus_and_not_explicit(self):
        args = self.parser().parse_args([])
        self.assertEqual((args.world, args.world_explicit), ('chernarusplus', False))

    def test_explicit_world_is_recorded(self):
        args = self.parser().parse_args(['--world', 'enoch'])
        self.assertEqual((args.world, args.world_explicit), ('enoch', True))
        args = self.parser().parse_args(['--world', 'chernarusplus'])
        self.assertEqual((args.world, args.world_explicit), ('chernarusplus', True))

    def test_unknown_world_exits_2(self):
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as error:
            self.parser().parse_args(['--world', 'sakhal'])
        self.assertEqual(error.exception.code, 2)


class WaiverConfigTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)

    def write(self, name, config):
        (self.root / (name + '.json')).write_text(config if isinstance(config, str) else json.dumps(config))

    def row(self, **extra):
        return dict({'module': 'Ecology', 'reason': 'world_data_missing', 'issue': '#400'}, **extra)

    def test_repo_configs_are_valid_and_empty(self):
        for name in sorted(worlds.WORLDS):
            with self.subTest(world=name):
                self.assertEqual(worlds.load_waivers(name), frozenset())

    def test_listed_rows_load(self):
        self.write('enoch', {'world': 'enoch', 'expected_missing': [
            self.row(), self.row(module='Places', reason='world_unreviewed', note='town list pending')]})
        waivers = worlds.load_waivers('enoch', self.root)
        self.assertEqual(waivers, {('Ecology', 'world_data_missing'), ('Places', 'world_unreviewed')})
        self.assertTrue(worlds.waived(waivers, 'Ecology', 'world_data_missing'))
        self.assertFalse(worlds.waived(waivers, 'Ecology', 'world_unreviewed'))
        self.assertFalse(worlds.waived(waivers, 'Other', 'world_data_missing'))
        self.assertEqual(worlds.waived_line('Ecology', 'world_data_missing'),
                         'waived module=Ecology reason=world_data_missing')

    def test_invalid_configs_refuse_world_config_invalid(self):
        cases = {
            'missing': None,
            'not_json': '{',
            'world_mismatch': {'world': 'chernarusplus', 'expected_missing': []},
            'not_a_list': {'world': 'enoch', 'expected_missing': {}},
            'unknown_key': {'world': 'enoch', 'expected_missing': [], 'extra': 1},
            'other_reason': {'world': 'enoch', 'expected_missing': [self.row(reason='source_pages')]},
            'no_issue': {'world': 'enoch', 'expected_missing': [{'module': 'X', 'reason': 'world_data_missing'}]},
            'bad_module': {'world': 'enoch', 'expected_missing': [self.row(module='a b')]},
            'duplicate': {'world': 'enoch', 'expected_missing': [self.row(), self.row()]},
        }
        for label, config in cases.items():
            with self.subTest(case=label):
                path = self.root / 'enoch.json'
                path.unlink(missing_ok=True)
                if config is not None:
                    self.write('enoch', config)
                with self.assertRaises(worlds.WorldConfigInvalid) as error:
                    worlds.load_waivers('enoch', self.root)
                self.assertTrue(str(error.exception).startswith('world_config_invalid world=enoch '))

    def test_legacy_world_takes_no_waivers(self):
        self.write('chernarusplus', {'world': 'chernarusplus', 'expected_missing': [self.row()]})
        with self.assertRaisesRegex(worlds.WorldConfigInvalid, 'legacy_world_takes_no_waivers'):
            worlds.load_waivers('chernarusplus', self.root)


if __name__ == '__main__':
    unittest.main()
