"""Read-only aggregate orchestration, inventory coverage and privacy contracts."""
import ast
import contextlib
import io
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from tools.package import regenerate_all as regen
from tools.release.ship_inputs import ADDONS


def setUpModule():
    (Path(__file__).resolve().parents[2] / '.scratch').mkdir(exist_ok=True)


class RegenerateAllTests(unittest.TestCase):
    def invoke(self, args=(), **patches):
        patches.setdefault('check_names_index', {'return_value': ('PASS', 'names index current')})
        with contextlib.ExitStack() as stack:
            for name, value in patches.items():
                stack.enter_context(patch.object(regen, name, **value))
            output = stack.enter_context(contextlib.redirect_stdout(io.StringIO()))
            code = regen.main(list(args))
        return code, output.getvalue()

    def test_every_argparse_check_module_is_accounted_for(self):
        expected = set()
        for path in (regen.ROOT / 'tools/package').rglob('*.py'):
            tree = ast.parse(path.read_text())
            for call in ast.walk(tree):
                if not isinstance(call, ast.Call) or not isinstance(call.func, ast.Attribute):
                    continue
                strings = {arg.value for arg in call.args if isinstance(arg, ast.Constant) and isinstance(arg.value, str)}
                flag = call.func.attr == 'add_argument' and '--check' in strings
                subcommand = call.func.attr == 'add_parser' and 'check' in strings
                choices = any(k.arg == 'choices' and any(isinstance(n, ast.Constant) and n.value == 'check'
                              for n in ast.walk(k.value)) for k in call.keywords)
                if flag or subcommand or (call.func.attr == 'add_argument' and choices):
                    expected.add('.'.join(path.relative_to(regen.ROOT / 'tools/package').with_suffix('').parts))
        names = [g.name for g in regen.GENERATORS]
        excluded = regen.EXCLUDED_CHECK_MODULES
        self.assertEqual(len(names), len(set(names)))
        self.assertFalse(set(names) & excluded.keys())
        self.assertTrue(all(reason.strip() for reason in excluded.values()))
        packaged = [g for g in regen.GENERATORS if g.package == 'tools.package']
        self.assertEqual(expected, {g.name for g in packaged if g.arguments} | excluded.keys())
        from tools.package.generated_digests import contracts
        self.assertEqual({g.name for g in regen.GENERATORS if g.digest}, {c.name for c in contracts()})
        self.assertEqual(set(names) - {c.name for c in contracts()}, {g.name for g in regen.GENERATORS if not g.digest})
        for generator in regen.GENERATORS:
            if not generator.digest:
                self.assertTrue((regen.ROOT / (generator.package.replace('.', '/') + '/' + generator.name + '.py')).is_file())

    def test_default_checks_run_every_generator_and_continue_after_failure(self):
        calls = []
        def check(generator, values, timeout):
            calls.append((generator.name, values, timeout))
            return ('FAIL', 'stale input') if generator.name == 'military_loot' else ('PASS', 'current')
        code, output = self.invoke(check_generator={'side_effect': check})
        self.assertEqual(1, code)
        self.assertEqual([g.name for g in regen.GENERATORS], [c[0] for c in calls])
        self.assertEqual(ADDONS, calls[0][1]['addons'])
        self.assertIn(f'checked={len(calls) + 1} failed=1 skipped=0', output)
        self.assertEqual(len(calls) + 2, len(output.splitlines()))
        self.assertIn('PASS vanilla_names_index names index current', output)

    def test_skip_never_counts_as_checked_and_strict_mode_fails(self):
        skipped = {'return_value': ('SKIP', 'installed input unavailable')}
        for args, expected in (([], 0), (['--require-installed'], 1)):
            code, output = self.invoke(args, check_generator=skipped, check_names_index=skipped)
            self.assertEqual(expected, code)
            self.assertIn(f'checked=0 failed=0 skipped={len(regen.GENERATORS) + 1}', output)
            self.assertNotIn('PASS ', output)

    def test_names_index_is_checked_and_a_stale_index_fails_the_aggregate(self):
        passed = {'return_value': ('PASS', 'current')}
        code, output = self.invoke(check_generator=passed, check_names_index={'return_value': ('FAIL', 'stale')})
        self.assertEqual(1, code)
        self.assertIn('FAIL vanilla_names_index stale', output)
        self.assertIn(f'checked={len(regen.GENERATORS) + 1} failed=1 skipped=0', output)

    def test_names_index_without_the_cache_is_needs_host_check_not_a_pass(self):
        with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / '.scratch') as temp:
            status, reason = regen.check_names_index({'native_scripts': Path(temp) / 'absent'})
        self.assertEqual('SKIP', status)
        self.assertIn('needs-host-check', reason)
        code, output = self.invoke(['--require-installed'], check_generator={'return_value': ('PASS', 'current')},
                                   check_names_index={'return_value': ('SKIP', 'needs-host-check')})
        self.assertEqual(1, code)

    def test_missing_installed_input_skips_without_launching(self):
        with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / '.scratch') as temp, patch.object(regen.subprocess, 'run') as run:
            values = {'addons': Path(temp) / 'absent'}
            generator = next(g for g in regen.GENERATORS if g.name == 'inventory_sizes')
            self.assertEqual('SKIP', regen.check_generator(generator, values, 2)[0])
            run.assert_not_called()
        generator = next(g for g in regen.GENERATORS if g.name == 'snafu_optional')
        self.assertIn('snafu report', regen.missing_inputs(generator, {'source': regen.ROOT, 'snafu_report': None}))

    def test_child_commands_use_real_check_clis_and_bounded_subprocesses(self):
        with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / '.scratch') as temp:
            values = dict(addons=Path(temp), workshop=Path(temp), source=Path(temp),
                          snafu_report=Path(temp) / 'snafu.json', tactical_flava_report=Path(temp) / 'tf.json')
            current = [None]
            def run(command, **kwargs):
                self.assertEqual(max(7, current[0].timeout), kwargs['timeout'])
                self.assertEqual(regen.ROOT, kwargs['cwd'])
                self.assertTrue(kwargs['capture_output'])
                if command[:2] == ['git', 'show']:
                    return subprocess.CompletedProcess(command, 0, '{}', '')
                self.assertIn('-B', command)
                self.assertNotIn('--write', command)
                if 'tools.package.loot_point_preserve' in command:
                    for flag in ('--prior', '--candidate'):
                        expected_input = '{}' if flag == '--prior' else (regen.ROOT / regen.LOOT_CANDIDATE).read_text()
                        self.assertEqual(expected_input, Path(command[command.index(flag) + 1]).read_text())
                    self.assertEqual(regen.LOOT_OUTPUT, command[-1])
                self.assertTrue('--check' in command or '--check-plan' in command or 'check' in command or '--compare' in command)
                return subprocess.CompletedProcess(command, 0, 'ok', '')
            with patch.object(regen, 'missing_inputs', return_value=None), patch.object(regen.subprocess, 'run', side_effect=run) as child:
                for generator in regen.GENERATORS:
                    current[0] = generator
                    self.assertEqual('PASS', regen.check_generator(generator, values, 7)[0])
            expected = sum((bool(g.arguments) and g.name not in regen.REPRODUCTION_CHECKS) + bool(g.digest) for g in regen.GENERATORS) + sum(
                revision is not None for _, revision in regen.LOOT_REVISIONS)
            self.assertEqual(expected, child.call_count)

    def test_reproduction_only_clis_use_one_receipt_check(self):
        for generator in regen.GENERATORS:
            if generator.name not in regen.REPRODUCTION_CHECKS:
                continue
            with self.subTest(generator=generator.name), \
                    patch.object(regen, 'missing_inputs', return_value=None), \
                    patch.object(regen.subprocess, 'run', return_value=subprocess.CompletedProcess(
                        [], 0, 'PASS ' + generator.name + ' unchanged since verified receipt\n', '')) as child:
                self.assertEqual('PASS', regen.check_generator(generator, {}, 60)[0])
                child.assert_called_once()
                self.assertIn('--compare', child.call_args.args[0])

    def test_memory_exit_retries_only_the_failed_artefact_once(self):
        generator = next(g for g in regen.GENERATORS if g.name == 'economy')
        results = [subprocess.CompletedProcess([], 137, '', ''),
                   subprocess.CompletedProcess([], 0, 'PASS economy verified', '')]
        with patch.object(regen, 'missing_inputs', return_value=None), \
                patch.object(regen.subprocess, 'run', side_effect=results) as child, \
                contextlib.redirect_stdout(io.StringIO()) as output:
            self.assertEqual('PASS', regen.check_generator(generator, {}, 60)[0])
        self.assertEqual(2, child.call_count)
        self.assertIn('RETRY economy exit 137', output.getvalue())

    def test_memory_exit_in_existing_validation_retries_before_digest_check(self):
        generator = next(g for g in regen.GENERATORS if g.name == 'military_loot')
        results = [subprocess.CompletedProcess([], 137, '', ''),
                   subprocess.CompletedProcess([], 0, '', ''),
                   subprocess.CompletedProcess([], 0, 'PASS military_loot verified', '')]
        with patch.object(regen, 'missing_inputs', return_value=None), \
                patch.object(regen.subprocess, 'run', side_effect=results) as child, \
                contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual('PASS', regen.check_generator(generator, {}, 60)[0])
        self.assertEqual(3, child.call_count)

    def test_cache_diagnostic_before_skip_never_turns_skip_into_pass(self):
        generator = next(g for g in regen.GENERATORS if g.name == 'economy')
        result = subprocess.CompletedProcess([], 0, 'cache-miss reason=corrupt economy\nSKIP economy fixture unavailable\n', '')
        with patch.object(regen, 'missing_inputs', return_value=None), \
                patch.object(regen.subprocess, 'run', return_value=result):
            self.assertEqual(('SKIP', 'fixture unavailable'), regen.check_generator(generator, {}, 60))

    def test_generator_timeout_only_raises_the_global_default(self):
        measured = [g for g in regen.GENERATORS if g.timeout]
        self.assertTrue(measured)
        for generator in measured:
            self.assertGreater(generator.timeout, 60)
            values = {name: Path('/nonexistent') for name in ('addons', 'workshop', 'source')}
            with patch.object(regen, 'missing_inputs', return_value=None), \
                    patch.object(regen.subprocess, 'run', return_value=subprocess.CompletedProcess([], 0, 'ok', '')) as run:
                regen.check_generator(generator, values, 60)
                self.assertEqual({generator.timeout}, {call.kwargs['timeout'] for call in run.call_args_list})
                run.reset_mock()
                regen.check_generator(generator, values, 900)
                self.assertEqual({900}, {call.kwargs['timeout'] for call in run.call_args_list})

    def test_failed_history_is_failure_not_skip(self):
        generator = next(g for g in regen.GENERATORS if g.name == 'loot_point_preserve')
        result = subprocess.CompletedProcess([], 128, '', 'revision unavailable')
        with patch.object(regen.subprocess, 'run', return_value=result):
            status, reason = regen.check_generator(generator, {}, 2)
        self.assertEqual('FAIL', status)
        self.assertIn('historical prior input unavailable', reason)

    def test_preservation_candidate_reads_repo_bytes_without_git(self):
        with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / '.scratch') as temp:
            root = Path(temp)
            path = root / regen.LOOT_CANDIDATE
            path.parent.mkdir(parents=True)
            path.write_bytes(b'{"candidate": true}\n')
            with patch.object(regen, 'ROOT', root), patch.object(regen.subprocess, 'run') as child:
                self.assertEqual(path.read_bytes(), regen.preservation_input('candidate', None, 2))
                child.assert_not_called()

    def test_failure_output_is_private_and_one_line(self):
        generator = regen.GENERATORS[0]
        sensitive = '/home/' + 'private-person/file'
        result = subprocess.CompletedProcess([], 1, 'stale generated artifact\n',
                                             sensitive + '\n' + 'Steam ID: ' + '7' * 17)
        with patch.object(regen.subprocess, 'run', return_value=result):
            status, reason = regen.check_generator(generator, {}, 2)
        self.assertEqual('FAIL', status)
        self.assertNotIn(sensitive, reason)
        self.assertNotIn('7' * 17, reason)
        self.assertNotIn('\n', reason)
        self.assertNotIn('private-person', regen.diagnostic(subprocess.CompletedProcess([], 1, '', sensitive)))

    def test_timeout_and_launch_errors_fail_without_exposing_exception(self):
        for error in (subprocess.TimeoutExpired('private command', 1), OSError('unavailable')):
            code, output = self.invoke(check_generator={'side_effect': error})
            self.assertEqual(1, code)
            self.assertIn(f'failed={len(regen.GENERATORS)} skipped=0', output)
            self.assertNotIn('private command', output)

    def test_write_is_not_supported(self):
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as raised:
            regen.main(['--write'])
        self.assertEqual(2, raised.exception.code)




class WorldRegenerationTests(unittest.TestCase):
    def invoke(self, world):
        with patch.object(regen, 'check_generator', return_value=('PASS', 'fixture')) as check, \
                patch.object(regen, 'check_names_index', return_value=('PASS', 'fixture')) as names, \
                patch.object(regen.subprocess, 'run', return_value=subprocess.CompletedProcess([], 0, '', '')) as run, \
                contextlib.redirect_stdout(io.StringIO()) as output:
            code = regen.main(world)
        return code, output.getvalue(), check, names, run

    def test_explicit_legacy_has_identical_checks_values_and_output(self):
        default, explicit = self.invoke([]), self.invoke(['--world', 'chernarusplus'])
        self.assertEqual(default[:2], explicit[:2])
        self.assertEqual(default[2].call_args_list, explicit[2].call_args_list)
        self.assertEqual(default[3].call_args_list, explicit[3].call_args_list)
        default[4].assert_not_called()
        explicit[4].assert_not_called()

    def test_enoch_selects_world_bound_generators_and_writes_own_receipts(self):
        code, _, check, names, run = self.invoke(['--world', 'enoch'])
        self.assertEqual(0, code)
        self.assertEqual([g.name for g in regen.GENERATORS if g.name not in regen.worlds.WORLD_NEUTRAL],
                         [call.args[0].name for call in check.call_args_list])
        for call in check.call_args_list:
            self.assertEqual('enoch', call.args[1]['world'])
            self.assertEqual('dayzOffline.enoch', call.args[1]['source'].name)
        names.assert_not_called()
        self.assertIn('--update', run.call_args.args[0])
        self.assertEqual('enoch', run.call_args.args[0][run.call_args.args[0].index('--world') + 1])

    def test_unsupported_refuses_before_input_reads_or_children(self):
        generator = regen.Generator('old', ('--check',))
        with tempfile.TemporaryDirectory(dir=regen.ROOT / '.scratch') as temp:
            root = Path(temp)
            (root / 'tools/package').mkdir(parents=True)
            (root / 'tools/package/old.py').write_text('print("do not import")')
            with patch.object(regen, 'ROOT', root), patch.object(regen, 'missing_inputs') as missing, \
                    patch.object(regen.subprocess, 'run') as run:
                with self.assertRaisesRegex(ValueError, 'world_generator_unsupported=old'):
                    regen.check_generator(generator, {'world': 'enoch'}, 2)
                missing.assert_not_called()
                run.assert_not_called()

    def test_supported_child_and_compare_both_receive_world(self):
        with patch.object(regen.worlds, 'generator_world_args', return_value=['--world', 'enoch']), \
                patch.object(regen, 'missing_inputs', return_value=None), \
                patch.object(regen.subprocess, 'run', return_value=subprocess.CompletedProcess([], 0, '', '')) as run:
            regen.check_generator(regen.Generator('fixture', ('--check',)), {'world': 'enoch'}, 2)
        self.assertEqual(2, run.call_count)
        for call in run.call_args_list:
            command = call.args[0]
            self.assertEqual('enoch', command[command.index('--world') + 1])

    def test_encrypted_world_refuses_before_any_generator(self):
        for world in ('sakhal', 'nasdara'):
            code, output, check, names, run = self.invoke(['--world', world])
            self.assertEqual(1, code)
            self.assertIn('world_archive_encrypted=', output)
            check.assert_not_called()
            names.assert_not_called()
            run.assert_not_called()

    def test_alternate_skip_refuses_without_writing_receipts(self):
        with patch.object(regen, 'check_generator', return_value=('SKIP', 'fixture input absent')), \
                patch.object(regen.subprocess, 'run') as run, contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(1, regen.main(['--world', 'enoch']))
        run.assert_not_called()


if __name__ == '__main__':
    unittest.main()
