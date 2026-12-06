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
            'mission': 'dayzOffline.chernarusplus', 'archive': 'addons/worlds_chernarusplus.pbo',
            'archive_kind': 'pbo', 'wrp': 'ChernarusPlus.wrp', 'roads': 'ChernarusPlus.roads', 'size': 15360, 'data_root': ''})

    def test_all_four_official_worlds_resolve(self):
        self.assertEqual(sorted(worlds.WORLDS), ['chernarusplus', 'enoch', 'nasdara', 'sakhal'])
        keys = set(worlds.WORLDS['chernarusplus'])
        for name in worlds.WORLDS:
            with self.subTest(world=name):
                self.assertEqual(set(worlds.WORLDS[name]), keys)
                self.assertEqual(worlds.mission(name), 'dayzOffline.' + name)
                self.assertEqual(worlds.mission_init('/srv', name),
                                 Path('/srv/mpmissions/dayzOffline.%s/init.c' % name))
                self.assertIn(worlds.WORLDS[name]['archive_kind'], ('pbo', 'ebo'))
                self.assertTrue(worlds.WORLDS[name]['archive'].endswith('.' + worlds.WORLDS[name]['archive_kind']))

    def test_measured_sizes_and_unverified_values_are_none(self):
        self.assertEqual({name: row['size'] for name, row in worlds.WORLDS.items()},
                         {'chernarusplus': 15360, 'enoch': 12800, 'sakhal': 15360, 'nasdara': 16384})
        # Nothing downstream may assume 16000 m is the largest world.
        self.assertGreater(worlds.WORLDS['nasdara']['size'], 16000)
        for name in ('enoch', 'sakhal', 'nasdara'):
            for key in ('wrp', 'roads'):
                self.assertIsNone(worlds.WORLDS[name][key], (name, key))

    def test_encrypted_world_archives_refuse_offline_reads(self):
        self.assertEqual(worlds.require_plain_archive('chernarusplus'), 'addons/worlds_chernarusplus.pbo')
        self.assertEqual(worlds.require_plain_archive('enoch'), 'addons/worlds_enoch.pbo')
        for name in ('sakhal', 'nasdara'):
            with self.subTest(world=name), self.assertRaisesRegex(
                    ValueError, '^refused world_archive_encrypted=%s/addons/worlds_%s.ebo$' % (name, name)):
                worlds.require_plain_archive(name)
        self.assertEqual(worlds.archive_path('/game', 'sakhal'), Path('/game/sakhal/addons/worlds_sakhal.ebo'))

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
        for name in ('enoch', 'sakhal', 'nasdara'):
            args = self.parser().parse_args(['--world', name])
            self.assertEqual((args.world, args.world_explicit), (name, True))
        args = self.parser().parse_args(['--world', 'chernarusplus'])
        self.assertEqual((args.world, args.world_explicit), ('chernarusplus', True))

    def test_unknown_world_exits_2(self):
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as error:
            self.parser().parse_args(['--world', 'livonia'])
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

    def test_repo_configs_are_valid_and_legacy_is_empty(self):
        for name in sorted(worlds.WORLDS):
            with self.subTest(world=name):
                waivers = worlds.load_waivers(name)
                if worlds.is_legacy(name):
                    self.assertEqual(waivers, frozenset())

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




class GeneratorCapabilityTests(unittest.TestCase):
    def test_capability_is_read_without_importing_generator(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            module = root / 'tools/package/fixture.py'
            module.parent.mkdir(parents=True)
            for declaration in ('worlds.add_world_arg(parser)', "parser.add_argument('--world')"):
                module.write_text("raise RuntimeError('must not import')\n" + declaration)
                self.assertEqual(['--world', 'enoch'], worlds.generator_world_args(
                    'fixture', 'tools.package.fixture', 'enoch', root))
            module.write_text("parser.add_argument('--source')")
            with self.assertRaisesRegex(ValueError, 'world_generator_unsupported=fixture'):
                worlds.generator_world_args('fixture', 'tools.package.fixture', 'enoch', root)
            self.assertEqual([], worlds.generator_world_args('fixture', 'missing.module', 'chernarusplus', root))


if __name__ == '__main__':
    unittest.main()
