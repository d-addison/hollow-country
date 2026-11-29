"""Interrupted installer recovery, using temporary mission trees only."""
import contextlib
import io
from pathlib import Path
import tempfile
import unittest
from unittest import mock

from tools.setup import friend_install as fi


class InstallRecoveryTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.server = Path(temporary.name)
        self.mission = self.server / 'mpmissions/test'
        self.mission.mkdir(parents=True)
        (self.mission / 'init.c').write_bytes(b'original\x00mission')
        (self.mission / 'empty').mkdir()
        self.output = io.StringIO()
        self.ctx = fi.Ctx(fi.build_parser().parse_args(['--apply', '--assume-stopped']), self.output, None)
        self.ctx.server = self.server
        fi.track_target(self.ctx, 'mpmissions/test', tree=True)
        self.root = self.ctx.backup_root
        self.before = fi.tree_inventory(self.mission)

    def boot_edits(self):
        (self.mission / 'init.c').write_bytes(b'operator edit')
        (self.mission / 'Expansion').mkdir()
        (self.mission / 'Expansion/settings.json').write_bytes(b'boot settings')
        (self.mission / 'CookZ.json').write_bytes(b'boot recipe')
        (self.mission / 'empty').rmdir()
        return fi.tree_inventory(self.mission)

    def recover(self):
        # Reload the on-disk schema-1 journal, as an older installer run would.
        data = fi.read_journal(self.ctx, fi.journal_path(self.root))
        fi.recover_runs(self.ctx, [(self.root, data)])
        return data

    def assert_stashed(self, live):
        stashes = list(self.root.glob(fi.STASH_PREFIX + '*'))
        self.assertEqual(len(stashes), 1)
        self.assertEqual(fi.tree_inventory(stashes[0] / 'mpmissions/test'), live)
        self.assertIn(stashes[0].relative_to(self.server).as_posix(), self.output.getvalue())
        self.assertNotIn(str(self.server), self.output.getvalue())

    def test_earlier_unmarked_run_stashes_post_boot_files_and_edits(self):
        live = self.boot_edits()
        data = self.recover()
        self.assertEqual(fi.tree_inventory(self.mission), self.before)
        self.assertEqual(data['state'], 'rolled-back')
        self.assert_stashed(live)
        self.assertEqual(fi.pending_runs(self.ctx), [])

    def test_rollback_pending_without_intent_stashes_then_recovers(self):
        self.ctx.journal['state'] = 'rollback_pending'
        fi.ws.write_json_atomic(fi.journal_path(self.root), self.ctx.journal)
        live = self.boot_edits()
        self.assertEqual(self.recover()['state'], 'rolled-back')
        self.assertEqual(fi.tree_inventory(self.mission), self.before)
        self.assert_stashed(live)

    def test_recovery_preview_lists_conflicts_without_authorizing_whole_restore(self):
        live = self.boot_edits()
        preview = fi.describe_pending(self.ctx, self.root, self.ctx.journal)
        self.assertIn('mpmissions/test/CookZ.json', preview)
        self.assertIn('mpmissions/test/init.c', preview)
        self.assertEqual(fi.tree_inventory(self.mission), live)
        self.assertEqual(list(self.root.glob(fi.STASH_PREFIX + '*')), [])

    def test_stash_write_failure_leaves_live_tree_untouched(self):
        live = self.boot_edits()
        with mock.patch.object(fi.shutil, 'copytree', side_effect=OSError('copy denied')):
            with self.assertRaises(fi.Refused) as caught:
                self.recover()
        self.assertEqual(caught.exception.code, 'stash_failed')
        self.assertEqual(fi.tree_inventory(self.mission), live)
        self.assertEqual(fi.read_journal(self.ctx, fi.journal_path(self.root))['state'], 'rollback_pending')
        self.assertNotIn(fi.ROLLBACK_OK, self.output.getvalue())
        self.recover()
        self.assert_stashed(live)

    def test_incomplete_stash_copy_refuses_before_restore(self):
        live = self.boot_edits()
        with mock.patch.object(fi.shutil, 'copytree'):
            with self.assertRaises(fi.Refused) as caught:
                self.recover()
        self.assertEqual(caught.exception.code, 'stash_failed')
        self.assertEqual(fi.tree_inventory(self.mission), live)

    def test_mission_replaced_by_file_refuses_instead_of_deleting_it(self):
        (self.mission / 'init.c').unlink()
        (self.mission / 'empty').rmdir()
        self.mission.rmdir()
        self.mission.write_bytes(b'operator replacement')
        with self.assertRaises(fi.Refused) as caught:
            self.recover()
        self.assertEqual(caught.exception.code, 'stash_failed')
        self.assertEqual(self.mission.read_bytes(), b'operator replacement')

    def test_in_process_refusal_restores_unfingerprinted_tree_without_stash(self):
        self.boot_edits()
        fi.rollback_run(self.ctx, self.root, self.ctx.journal, in_process=True)
        self.assertEqual(fi.tree_inventory(self.mission), self.before)
        self.assertEqual(list(self.root.glob(fi.STASH_PREFIX + '*')), [])

    def test_in_process_restore_mismatch_keeps_pending_and_backup(self):
        live = self.boot_edits()
        with mock.patch.object(fi, 'restore_change'):
            with self.assertRaises(fi.Refused) as caught:
                fi.rollback_run(self.ctx, self.root, self.ctx.journal, in_process=True)
        self.assertEqual(caught.exception.code, 'restore_mismatch')
        self.assertEqual(self.ctx.journal['state'], 'rollback_pending')
        self.assertEqual(fi.tree_inventory(self.mission), live)
        self.assertEqual(fi.tree_inventory(self.root / 'mpmissions/test'), self.before)

    def test_main_refusal_uses_in_process_restore(self):
        def refuse(ctx, apply):
            fi.track_target(ctx, 'mpmissions/test', tree=True)
            self.boot_edits()
            raise fi.Refused('overlay', 'later step refused')

        errors = io.StringIO()
        with mock.patch.object(fi, 'load_bundle', return_value={}), \
                mock.patch.object(fi, 'resolve_server', return_value=self.server), \
                mock.patch.object(fi, 'pending_runs', return_value=[]), \
                mock.patch.object(fi, 'load_run_receipt'), \
                mock.patch.object(fi, 'run_steps', side_effect=refuse), \
                contextlib.redirect_stderr(errors):
            self.assertEqual(fi.main(['--apply', '--assume-stopped'], out=self.output), 2)
        self.assertEqual(fi.tree_inventory(self.mission), self.before)
        self.assertIn(fi.ROLLBACK_OK, errors.getvalue())
        self.assertNotIn('Kept a copy', self.output.getvalue())

    def test_completed_rollback_and_its_resume_keep_drift_checks(self):
        live = self.boot_edits()
        for state in ('complete', 'rollback_pending'):
            with self.subTest(state=state):
                self.ctx.journal.update(state=state, intent='rollback')
                fi.ws.write_json_atomic(fi.journal_path(self.root), self.ctx.journal)
                with self.assertRaises(fi.Refused) as caught:
                    fi.rollback_named(self.ctx, self.root.name)
                self.assertEqual(caught.exception.code, 'rollback_conflict')
                self.assertEqual(fi.tree_inventory(self.mission), live)
        self.assertEqual(list(self.root.glob(fi.STASH_PREFIX + '*')), [])

    def test_hard_exit_still_requires_repair_then_stashes(self):
        self.ctx.journal['entries'][-1]['writing'] = 1
        live = self.boot_edits()
        with self.assertRaises(fi.Refused) as caught:
            fi.recover_runs(self.ctx, [(self.root, self.ctx.journal)])
        self.assertEqual(caught.exception.code, 'rollback_pending')
        self.assertEqual(fi.tree_inventory(self.mission), live)
        fi.recover_runs(self.ctx, [(self.root, self.ctx.journal)], force=True)
        self.assert_stashed(live)
        self.assertEqual(fi.tree_inventory(self.mission), self.before)


if __name__ == '__main__':
    unittest.main()
