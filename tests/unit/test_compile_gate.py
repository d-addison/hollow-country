"""--world plumbing for the compile gate, the Wine probe and the native adapter; nothing native starts."""
import contextlib
import io
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

from tools.release import compile_gate as gate
from tools.setup import wine_compile_probe as probe
from tools.testing import native_server as server

LEGACY_CONFIG = ('hostname="Hollow Country disposable compiler";\n'
                 'password="local-compiler-probe"; maxPlayers=6;\n'
                 'instanceId=1; guaranteedUpdates=1; shardId="hcdev1";\n'
                 'verifySignatures=0; forceSameBuild=1; BattlEye=0; disableVoN=1; steamQueryPort=2405;\n'
                 'class Missions { class DayZ { template="dayzOffline.chernarusplus"; }; };\n')


class Root(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name) / 'server'
        self.prefix = Path(temporary.name) / 'prefix'
        (self.root / 'battleye').mkdir(parents=True)
        (self.root / 'DayZServer_x64.exe').write_bytes(b'MZ')
        (self.root / 'battleye/BEServer_x64.dll').write_bytes(b'MZ')
        (self.prefix / 'drive_c').mkdir(parents=True)
        (self.prefix / 'system.reg').write_text('')
        self.experiment = Path(temporary.name) / 'experiment'

    def mission(self, name):
        mission = self.root / 'mpmissions' / name
        mission.mkdir(parents=True)
        (mission / 'init.c').write_text('void main() {}\n')


class ProbeWorldTests(Root):
    def test_default_configuration_is_byte_identical(self):
        self.assertEqual(probe.configuration(), LEGACY_CONFIG)
        self.assertEqual(probe.configuration('chernarusplus'), LEGACY_CONFIG)
        self.assertEqual(probe.configuration('enoch'),
                         LEGACY_CONFIG.replace('dayzOffline.chernarusplus', 'dayzOffline.enoch'))

    def test_enoch_without_stock_init_refuses_before_staging(self):
        self.mission('dayzOffline.chernarusplus')
        with self.assertRaisesRegex(ValueError, '^refused world_mission_missing=dayzOffline.enoch$'):
            probe.run(self.root, self.root / 'none.pbo', self.experiment, self.prefix, world='enoch')
        self.assertFalse(self.experiment.exists())

    def test_legacy_missing_init_keeps_the_old_refusal(self):
        self.mission('dayzOffline.enoch')
        with self.assertRaisesRegex(ValueError, '^complete isolated server required$'):
            probe.run(self.root, self.root / 'none.pbo', self.experiment, self.prefix)
        self.assertFalse(self.experiment.exists())

    def test_fixture_missions_refuse_other_worlds(self):
        with self.assertRaisesRegex(ValueError, 'world_mode_unsupported=enoch'):
            probe.run(self.root, self.root / 'none.pbo', self.experiment, self.prefix, diagnostic=True,
                      diagnostic_selftests=True, world='enoch')
        self.assertFalse(self.experiment.exists())


class PrerequisiteTests(Root):
    def test_legacy_requires_the_chernarus_mission_as_before(self):
        self.mission('dayzOffline.enoch')
        self.assertEqual(gate.prerequisites(self.root, self.prefix),
                         (None, None, 'complete isolated server root absent'))

    def test_enoch_without_stock_init_is_world_mission_missing(self):
        self.mission('dayzOffline.chernarusplus')
        self.assertEqual(gate.prerequisites(self.root, self.prefix, world='enoch'),
                         (None, None, 'world_mission_missing=dayzOffline.enoch'))


class GateMainTests(unittest.TestCase):
    def main(self, *argv):
        with mock.patch.object(sys, 'argv', ['compile_gate', *argv]):
            return gate.main()

    def test_no_world_calls_prerequisites_exactly_as_before(self):
        with mock.patch.object(gate, 'prerequisites', return_value=(None, None, 'absent')) as prerequisites, \
                contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as error:
            self.main()
        self.assertEqual(error.exception.code, 2)
        prerequisites.assert_called_once_with(None, None)

    def test_explicit_chernarus_is_the_legacy_path(self):
        with mock.patch.object(gate, 'prerequisites', return_value=(None, None, 'absent')) as prerequisites, \
                contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            self.main('--world', 'chernarusplus')
        prerequisites.assert_called_once_with(None, None)

    def test_unknown_world_exits_2(self):
        with mock.patch.object(gate, 'prerequisites') as prerequisites, \
                contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as error:
            self.main('--world', 'atlantis')
        self.assertEqual(error.exception.code, 2)
        prerequisites.assert_not_called()

    def test_enoch_without_stock_mission_refuses_before_staging(self):
        reason = 'world_mission_missing=dayzOffline.enoch'
        with mock.patch.object(gate, 'prerequisites', return_value=(None, None, reason)) as prerequisites, \
                mock.patch.object(gate, 'compatibility_inputs', side_effect=AssertionError('staged')), \
                mock.patch.object(gate, 'source_tree', side_effect=AssertionError('staged')), \
                contextlib.redirect_stdout(io.StringIO()) as out, \
                contextlib.redirect_stderr(io.StringIO()) as err:
            code = self.main('--world', 'enoch')
        self.assertEqual(code, 1)
        prerequisites.assert_called_once_with(None, None, world='enoch')
        self.assertEqual(err.getvalue(), 'compile_gate: refused world_mission_missing=dayzOffline.enoch\n')
        self.assertEqual(out.getvalue(), '')


class NativeServerWorldTests(Root):
    def test_guard_paths_default_unchanged(self):
        files, _ = server.stock_guard_paths(self.root)
        self.assertEqual(files['mission_init'], self.root / 'mpmissions/dayzOffline.chernarusplus/init.c')
        files, _ = server.stock_guard_paths(self.root, 'enoch')
        self.assertEqual(files['mission_init'], self.root / 'mpmissions/dayzOffline.enoch/init.c')

    def test_enoch_without_stock_mission_refuses_before_launch(self):
        self.mission('dayzOffline.chernarusplus')
        popen = mock.Mock(side_effect=AssertionError('launched'))
        with mock.patch.dict('os.environ', {'CI': '', 'GITHUB_ACTIONS': ''}), \
                mock.patch.object(gate.shutil, 'which', return_value='/usr/bin/xvfb-run'), \
                self.assertRaisesRegex(ValueError, '^world_mission_missing=dayzOffline.enoch$'):
            server.run_wine(self.root, self.experiment, server_root=self.root, prefix=self.prefix,
                            popen=popen, world='enoch')
        popen.assert_not_called()
        self.assertFalse(self.experiment.exists())

    def test_unknown_world_exits_2(self):
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as error:
            server.main(['run', '--world', 'atlantis'])
        self.assertEqual(error.exception.code, 2)


if __name__ == '__main__':
    unittest.main()
