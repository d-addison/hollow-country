"""Refusal/recovery restores synthetic missions; no server or network calls."""
import contextlib
import io
from pathlib import Path
import tempfile
import unittest
from unittest import mock

from tools.package import hc_events as hc
from tools.setup import friend_install as fi


class RefusalRestoreTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.server = Path(self.temp.name)
        self.mission = self.server / 'mpmissions/test'
        self.mission.mkdir(parents=True)
        for name in hc.PATCHED:
            (self.mission / name).write_bytes(b'original ' + name.encode())
        (self.mission / 'empty').mkdir()
        self.output = io.StringIO()
        self.ctx = fi.Ctx(fi.build_parser().parse_args(['--apply', '--assume-stopped']), self.output, None)
        self.ctx.server = self.server
        fi.track_target(self.ctx, 'mpmissions/test', tree=True)
        self.before = fi.tree_inventory(self.mission)

    def install_events(self):
        # Exercise the real receipt/atomic writer with a small prevalidated candidate.
        before = {name: (self.mission / name).read_bytes() for name in hc.PATCHED}
        before[hc.GENERATED] = None
        files = {name: b'events ' + name.encode() for name in hc.TARGETS}
        with mock.patch.object(hc, 'validate', return_value=({}, None, None, {})), \
                mock.patch.object(hc, '_digest', return_value='a' * 64), \
                mock.patch.object(hc, 'plan', return_value=dict(before=before, files=files, source='a' * 64, report={})):
            hc.install(Path('unused'), self.mission)

    def test_unfingerprinted_events_then_refusal_restores_exactly(self):
        # Model a helper escaping the writer fingerprint after the mission backup.
        self.install_events()
        with self.assertRaises(fi.Refused):
            raise fi.Refused('overlay', 'later step refused')
        fi.rollback_run(self.ctx, self.ctx.backup_root, self.ctx.journal)
        self.assertEqual(fi.tree_inventory(self.mission), self.before)
        self.assertFalse((self.mission / hc.MANAGED).exists())

    def test_fingerprinted_events_then_refusal_restores_exactly(self):
        with self.assertRaises(fi.Refused):
            with fi.tree_writer(self.ctx, self.mission):
                self.install_events()
                raise fi.Refused('overlay', 'later step refused')
        fi.rollback_run(self.ctx, self.ctx.backup_root, self.ctx.journal)
        self.assertEqual(fi.tree_inventory(self.mission), self.before)

    def test_refused_upgrade_restores_existing_encounter_receipt_and_bytes(self):
        self.install_events()
        self.ctx = fi.Ctx(self.ctx.args, self.output, None)
        self.ctx.server = self.server
        fi.track_target(self.ctx, 'mpmissions/test', tree=True)
        before = fi.tree_inventory(self.mission)
        with self.assertRaises(fi.Refused):
            with fi.tree_writer(self.ctx, self.mission):
                hc.rollback(self.mission)
                with fi.tree_writer(self.ctx, self.mission):
                    (self.mission / 'new/nested').mkdir(parents=True)
                raise fi.Refused('overlay', 'stock drift')
        fi.rollback_run(self.ctx, self.ctx.backup_root, self.ctx.journal)
        self.assertEqual(fi.tree_inventory(self.mission), before)

    def test_recovery_restores_unfingerprinted_events(self):
        self.install_events()
        data = fi.read_journal(self.ctx, fi.journal_path(self.ctx.backup_root))
        fi.recover_runs(self.ctx, [(self.ctx.backup_root, data)])
        self.assertEqual(fi.tree_inventory(self.mission), self.before)
        self.assertIn('Recovered interrupted install; ' + fi.ROLLBACK_OK, self.output.getvalue())

    def test_restore_mismatch_lists_relative_paths_and_keeps_backup(self):
        with fi.tree_writer(self.ctx, self.mission):
            self.install_events()
        with mock.patch.object(fi, 'restore_change'):
            with self.assertRaises(fi.Refused) as caught:
                fi.recover_runs(self.ctx, [(self.ctx.backup_root, self.ctx.journal)])
        self.assertEqual(caught.exception.code, 'restore_mismatch')
        self.assertIn('mpmissions/test/cfgeconomycore.xml', str(caught.exception))
        self.assertIn('mpmissions/test/hollow-country-events', str(caught.exception))
        self.assertNotIn(str(self.server), str(caught.exception))
        self.assertNotIn(fi.ROLLBACK_OK, self.output.getvalue())
        self.assertTrue(self.ctx.backup_root.exists())
        self.assertEqual(self.ctx.journal['state'], 'rollback_pending')

    def test_main_never_claims_success_when_restore_leaves_differences(self):
        def refuse(ctx, apply):
            self.ctx = ctx
            with fi.tree_writer(ctx, self.mission):
                self.install_events()
                raise fi.Refused('overlay', 'later step refused')
        errors = io.StringIO()
        with mock.patch.object(fi, 'load_bundle', return_value={}), \
                mock.patch.object(fi, 'resolve_server', return_value=self.server), \
                mock.patch.object(fi, 'pending_runs', return_value=[]), \
                mock.patch.object(fi, 'load_run_receipt'), \
                mock.patch.object(fi, 'run_steps', side_effect=refuse), \
                mock.patch.object(fi, 'restore_change'), \
                contextlib.redirect_stderr(errors):
            result = fi.main(['--apply', '--assume-stopped'], out=self.output)
        self.assertEqual(result, 2)
        self.assertIn('restore_mismatch', errors.getvalue())
        self.assertNotIn(fi.ROLLBACK_OK, errors.getvalue())

    def test_hard_exit_recovery_stashes_and_restores_with_repair(self):
        row = self.ctx.journal['entries'][-1]
        row['writing'] = 1
        self.install_events()
        fi.recover_runs(self.ctx, [(self.ctx.backup_root, self.ctx.journal)], force=True)
        self.assertEqual(fi.tree_inventory(self.mission), self.before)
        stashes = list(self.ctx.backup_root.glob(fi.STASH_PREFIX + '*'))
        self.assertEqual(len(stashes), 1)
        self.assertTrue((stashes[0] / 'mpmissions/test' / hc.GENERATED).is_file())

    def test_completed_run_preview_retains_drift_checks(self):
        self.install_events()
        self.ctx.journal['state'] = 'complete'
        current = fi.tree_inventory(self.mission)
        with self.assertRaisesRegex(ValueError, 'changed after interrupted install'):
            fi.rollback_changes(self.ctx, self.ctx.backup_root, self.ctx.journal)
        self.assertEqual(fi.tree_inventory(self.mission), current)

    def test_missing_backup_refuses_before_mutating(self):
        self.install_events()
        (self.ctx.backup_root / 'mpmissions/test/cfgeconomycore.xml').unlink()
        current = fi.tree_inventory(self.mission)
        with self.assertRaisesRegex(ValueError, 'backup missing or changed'):
            fi.rollback_run(self.ctx, self.ctx.backup_root, self.ctx.journal)
        self.assertEqual(fi.tree_inventory(self.mission), current)

    def test_persistence_is_untouched(self):
        for folder in ('storage_1', 'profiles', 'saves'):
            path = self.mission / folder / 'state'
            path.parent.mkdir()
            path.write_bytes(b'keep')
        self.install_events()
        fi.rollback_run(self.ctx, self.ctx.backup_root, self.ctx.journal)
        for folder in ('storage_1', 'profiles', 'saves'):
            self.assertEqual((self.mission / folder / 'state').read_bytes(), b'keep')


class StockBuildTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.server = self.root / 'server'
        self.mission = self.server / 'mpmissions/test'
        self.mission.mkdir(parents=True)
        self.bundle = self.root / 'bundle'
        (self.bundle / 'config').mkdir(parents=True)
        self.fresh = self.root / 'fresh'
        self.fresh.mkdir()
        self.old, self.new = {}, {}
        for name in fi.STOCK_FILES:
            for root, build, hashes in ((self.mission, 'old', self.old), (self.fresh, 'new', self.new)):
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes((build + name).encode())
                hashes[name] = fi.sha256_file(path)
        import json
        self.pin = {'build': 'new', 'stock_missions': {'old': self.old, 'new': self.new}}
        (self.bundle / 'config/dayz-build.json').write_text(json.dumps(self.pin))
        self.output = io.StringIO()
        self.ctx = fi.Ctx(fi.build_parser().parse_args(['--assume-stopped']), self.output, None)
        self.ctx.server, self.ctx.bundle = self.server, self.bundle
        self.ctx.manifest = {'mission': 'test'}
        (self.server / 'profiles').mkdir()
        (self.server / 'profiles/state').write_bytes(b'profile\x00')
        (self.mission / 'storage_1').mkdir()
        (self.mission / 'storage_1/state').write_bytes(b'save\x00\xff')

    def receipt(self, name, before, after):
        import json
        folder = self.mission / fi.loot_boost.MANAGED
        folder.mkdir(exist_ok=True)
        (folder / 'receipt.json').write_text(json.dumps({'files': [dict(name=name, before=before, after=after)]}))

    def snapshot(self):
        return {p.relative_to(self.server).as_posix(): p.read_bytes()
                for p in self.server.rglob('*') if p.is_file()}

    def rebase(self, apply=True):
        self.ctx.args.rebase_stock = str(self.fresh)
        self.ctx.args.apply = apply
        fi.stock_preflight(self.ctx)

    def test_main_refuses_before_backup_or_profile_write_in_both_modes(self):
        before = self.snapshot()
        for mode in ('--plan-only', '--apply'):
            errors = io.StringIO()
            with mock.patch.object(fi, 'load_bundle', return_value=self.ctx.manifest), \
                    mock.patch.object(fi, 'resolve_server', return_value=self.server), \
                    mock.patch.object(fi, 'ensure_journal') as backup, \
                    mock.patch.object(fi, 'run_steps') as steps, contextlib.redirect_stderr(errors):
                code = fi.main([mode, '--bundle', str(self.bundle)], out=self.output)
            self.assertEqual(code, 2)
            self.assertIn('stock_build_mismatch', errors.getvalue())
            self.assertIn('host stock build old; bundle stock build new', errors.getvalue())
            backup.assert_not_called()
            steps.assert_not_called()
            self.assertEqual(self.snapshot(), before)
            self.assertFalse((self.server / fi.BACKUP_DIR).exists())

    def test_receipted_old_stock_is_mismatch_and_new_stock_overlays_upgrade(self):
        for build, hashes in (('old', self.old), ('new', self.new)):
            for name in fi.STOCK_FILES:
                (self.mission / name).write_bytes((build + name).encode())
            name = 'mapgroupproto.xml'
            (self.mission / name).write_bytes(b'HC overlay')
            self.receipt(name, hashes[name], fi.sha256_file(self.mission / name))
            if build == 'old':
                with self.assertRaises(fi.Refused) as caught:
                    fi.stock_preflight(self.ctx)
                self.assertEqual(caught.exception.code, 'stock_build_mismatch')
            else:
                fi.stock_preflight(self.ctx)

    def test_same_build_receipt_chain_and_operator_drift_keep_existing_rules(self):
        import json
        for name in fi.STOCK_FILES:
            (self.mission / name).write_bytes(('new' + name).encode())
        name = 'mapgroupproto.xml'
        middle = fi.sha256_bytes(b'loot layer')
        final = fi.sha256_bytes(b'events layer')
        self.receipt(name, self.new[name], middle)
        folder = self.mission / fi.hc_events.MANAGED
        folder.mkdir()
        (folder / 'receipt.json').write_text(json.dumps({'files': {
            name: {'before_sha256': middle, 'after': final}}}))
        (self.mission / name).write_bytes(b'events layer')
        fi.stock_preflight(self.ctx)
        (self.mission / name).write_bytes(b'operator edit')
        fi.stock_preflight(self.ctx)  # Existing layer validation still owns drift.

    def test_main_plan_only_overrides_apply_for_rebase(self):
        before = self.snapshot()
        with mock.patch.object(fi, 'load_bundle', return_value=self.ctx.manifest), \
                mock.patch.object(fi, 'resolve_server', return_value=self.server), \
                mock.patch.object(fi, 'run_steps') as steps:
            result = fi.main(['--apply', '--plan-only', '--assume-stopped',
                              '--bundle', str(self.bundle), '--rebase-stock', str(self.fresh)], out=self.output)
        self.assertEqual(result, 0)
        steps.assert_not_called()
        self.assertEqual(self.snapshot(), before)
        self.assertFalse(self.mission.with_name('test.hc-rebase').exists())

    def test_steam_half_update_has_specific_reason_for_each_patched_file(self):
        for name in fi.STOCK_FILES:
            with self.subTest(name=name):
                self.receipt(name, self.old[name], fi.sha256_bytes(b'HC'))
                (self.mission / name).write_bytes(('new' + name).encode())
                with self.assertRaises(fi.Refused) as caught:
                    fi.stock_preflight(self.ctx)
                self.assertEqual(caught.exception.code, 'stock_overwritten_by_steam')
                self.assertNotIn('drift', str(caught.exception))
                (self.mission / name).write_bytes(('old' + name).encode())

    def test_plan_rebase_writes_nothing_and_lists_counts(self):
        before = self.snapshot()
        self.rebase(False)
        self.assertEqual(self.snapshot(), before)
        self.assertFalse(self.mission.with_name('test.hc-rebase').exists())
        self.assertIn('storage_1 files=1 bytes=6', self.output.getvalue())
        self.assertIn('test.pre-old', self.output.getvalue())

    def test_rebase_preserves_old_tree_saves_and_profiles_and_suffixes(self):
        before = self.snapshot()
        self.mission.with_name('test.pre-old').mkdir()
        self.rebase()
        archive = self.mission.with_name('test.pre-old-2')
        for name in fi.STOCK_FILES:
            self.assertEqual(fi.sha256_file(self.mission / name), self.new[name])
        self.assertEqual((self.mission / 'storage_1/state').read_bytes(), b'save\x00\xff')
        self.assertEqual((self.server / 'profiles/state').read_bytes(), b'profile\x00')
        for path, data in before.items():
            if path.startswith('mpmissions/test/'):
                self.assertEqual((archive / path.removeprefix('mpmissions/test/')).read_bytes(), data)
        fi.stock_preflight(self.ctx)

    def test_wrong_source_and_nonempty_sibling_refuse(self):
        before = self.snapshot()
        (self.fresh / 'mapgroupproto.xml').write_bytes(b'wrong')
        with self.assertRaises(fi.Refused) as caught:
            self.rebase()
        self.assertEqual(caught.exception.code, 'rebase_source_wrong_build')
        self.assertEqual(self.snapshot(), before)
        (self.fresh / 'mapgroupproto.xml').write_bytes(b'newmapgroupproto.xml')
        stage = self.mission.with_name('test.hc-rebase')
        stage.mkdir()
        (stage / 'keep').write_bytes(b'keep')
        with self.assertRaises(fi.Refused):
            self.rebase()
        self.assertEqual((stage / 'keep').read_bytes(), b'keep')

    def test_storage_copy_failure_and_corruption_never_swap(self):
        before = self.snapshot()
        real_copy = fi.shutil.copytree
        for corrupt in (False, True):
            def copy(source, target, *args, **kwargs):
                if Path(source).name == 'storage_1':
                    if not corrupt:
                        raise OSError('copy failure')
                    result = real_copy(source, target, *args, **kwargs)
                    (Path(target) / 'state').write_bytes(b'corrupt')
                    return result
                return real_copy(source, target, *args, **kwargs)
            with mock.patch.object(fi.shutil, 'copytree', side_effect=copy):
                with self.assertRaises(fi.Refused) as caught:
                    self.rebase()
            self.assertEqual(caught.exception.code, 'rebase_copy_failed')
            self.assertEqual(self.snapshot(), before)
            self.assertFalse(self.mission.with_name('test.hc-rebase').exists())

    def test_swap_failure_restores_live_name_and_old_bytes(self):
        before = self.snapshot()
        rename = Path.rename
        for failing in ('test', 'test.hc-rebase'):
            def fail(path, target):
                if path.name == failing:
                    raise OSError('rename failure')
                return rename(path, target)
            with mock.patch.object(Path, 'rename', fail):
                with self.assertRaises(fi.Refused) as caught:
                    self.rebase()
            self.assertEqual(caught.exception.code, 'rebase_swap_failed')
            self.assertEqual(self.snapshot(), before | {
                'mpmissions/test.hc-rebase/' + n: (self.fresh / n).read_bytes() for n in fi.STOCK_FILES
            } | {'mpmissions/test.hc-rebase/storage_1/state': b'save\x00\xff'})
            fi.shutil.rmtree(self.mission.with_name('test.hc-rebase'))

    def test_running_server_refuses_before_copy(self):
        self.ctx.args.assume_stopped = False
        before = self.snapshot()
        with mock.patch.object(fi.ws, 'server_running', return_value=True):
            with self.assertRaises(fi.Refused) as caught:
                self.rebase()
        self.assertEqual(caught.exception.code, 'server_running')
        self.assertEqual(self.snapshot(), before)


if __name__ == '__main__':
    unittest.main()
