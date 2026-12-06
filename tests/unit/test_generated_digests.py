"""Receipt checks use synthetic files, never an installed game or translated Enforce."""
import contextlib
import io
import glob
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from tools.package import generated_digests as digests
from tools.package import regenerate_all


def setUpModule():
    (Path(__file__).resolve().parents[2] / '.scratch').mkdir(exist_ok=True)


class DigestTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / '.scratch')
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.contract = digests.Contract('fixture', 'tools.package.fixture', ('output.txt',), ('input.txt',))
        files = {'output.txt': b'fresh', 'input.txt': b'policy',
                 'tools/package/fixture.py': b'from tools.package import helper\n',
                 'tools/package/helper.py': b'VALUE = 1\n',
                 'tools/package/generated_digests.py': b'# adapter\n',
                 'tools/package/regenerate_all.py': b'# aggregate\n'}
        for name, data in files.items():
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        self.addCleanup(patch.stopall)
        patch.object(digests, 'ROOT', self.root).start()
        patch.object(digests, 'CACHE', self.root / '.cache').start()
        # Explicit root preserves test isolation despite Python's bound defaults.
        original = digests.local_snapshot
        patch.object(digests, 'local_snapshot', side_effect=lambda c: original(c, self.root)).start()
        self.real_installed_snapshot = digests.installed_snapshot
        patch.object(digests, 'installed_snapshot', return_value={'build': 'fixture-build'}).start()
        patch.object(digests, 'regenerate', return_value={'output.txt': b'fresh'}).start()

    def record(self):
        return dict(verified=True, **digests.fresh_record(self.contract, {}))

    def invoke(self, *args):
        with patch.object(digests, 'contracts', return_value=(self.contract,)), contextlib.redirect_stdout(io.StringIO()) as output:
            code = digests.main(list(args))
        return code, output.getvalue()

    def manifest(self, record):
        path = self.root / digests.MANIFEST
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps({'schema': 1, 'artefacts': {self.contract.name: record}}))
        return path

    def test_fresh_record_binds_inputs_transitive_sources_and_outputs(self):
        record = self.record()
        # Module names may be banned text under config/; only their hash is stored.
        self.assertNotIn(self.contract.module, json.dumps(record))
        for name in ('input.txt', 'tools/package/fixture.py', 'tools/package/helper.py'):
            self.assertEqual(digests.sha((self.root / name).read_bytes()), record['inputs'][name])
        digests.verify_record(self.contract, record, {})
        for name in ('input.txt', 'output.txt', 'tools/package/helper.py'):
            path = self.root / name
            original = path.read_bytes()
            path.write_bytes(b'changed')
            with self.assertRaises(ValueError):
                digests.verify_record(self.contract, record, {})
            path.write_bytes(original)

    def test_changed_input_cannot_be_blessed_with_stale_output(self):
        old = self.record()
        path = self.manifest(old)
        (self.root / 'input.txt').write_bytes(b'new policy')
        with patch.object(digests, 'regenerate', return_value={'output.txt': b'new output'}):
            code, output = self.invoke('--update')
        self.assertEqual(1, code)
        self.assertIn('output.txt', output)
        self.assertEqual(old, json.loads(path.read_bytes())['artefacts'][self.contract.name])
        self.assertEqual(b'fresh', (self.root / 'output.txt').read_bytes())

    def test_update_accepts_only_matching_bytes_and_check_is_read_only(self):
        path = self.manifest({'verified': False})
        self.assertEqual(0, self.invoke('--update')[0])
        before = path.read_bytes()
        self.assertEqual(0, self.invoke('--check')[0])
        self.assertEqual(before, path.read_bytes())

    def test_missing_installed_is_skip_only_for_permissive_cli(self):
        path = self.manifest(self.record())
        before = path.read_bytes()
        with patch.object(digests, 'installed_snapshot', side_effect=digests.MissingInput('fixture unavailable')):
            code, output = self.invoke('--check')
            self.assertEqual(digests.NEEDS_HOST_CHECK, code)
            self.assertIn('SKIP fixture', output)
            self.assertIn('STATUS needs-host-check', output)
            self.assertIn('SUBMIT python3 -B -m tools.release.test_queue submit --commit', output)
            self.assertEqual(0, self.invoke('--check', '--waive-unavailable')[0])
            self.assertEqual(1, self.invoke('--check', '--require-installed')[0])
            self.assertEqual(0, self.invoke('--update')[0])
        self.assertEqual(json.loads(before), json.loads(path.read_bytes()))

    def test_installed_identity_and_output_inventory_drift_refused(self):
        record = self.record()
        with patch.object(digests, 'installed_snapshot', return_value={'build': 'changed'}), self.assertRaises(ValueError):
            digests.verify_record(self.contract, record, {})
        record['outputs'] = {}
        with self.assertRaises(ValueError):
            digests.verify_record(self.contract, record, {})

    def test_unread_json_is_not_an_input(self):
        record = self.record()
        self.manifest(record)
        (self.root / 'config').mkdir(exist_ok=True)
        (self.root / 'config/new-policy.json').write_text('{}')
        digests.verify_record(self.contract, record, {})

    def test_traced_reads_and_listings_invalidate_precisely(self):
        directory = self.root / 'data'
        directory.mkdir()
        policy = directory / 'policy.json'
        policy.write_bytes(b'policy')
        unread = directory / 'unread.json'
        unread.write_bytes(b'unread')
        def generate(*_):
            policy.read_bytes()
            list(directory.iterdir())
            return {'output.txt': b'fresh'}
        with patch.object(digests, 'regenerate', side_effect=generate):
            record = self.record()
        self.assertIn('data/policy.json', record['inputs'])
        self.assertIn('data', record['listings'])
        digests.verify_record(self.contract, record, {})
        policy.write_bytes(b'changed')
        with self.assertRaises(ValueError):
            digests.verify_record(self.contract, record, {})
        policy.write_bytes(b'policy')
        added = directory / 'new.json'
        added.write_bytes(b'{}')
        with self.assertRaisesRegex(ValueError, 'listing'):
            digests.verify_record(self.contract, record, {})
        added.unlink()
        digests.verify_record(self.contract, record, {})
        unread.unlink()
        with self.assertRaisesRegex(ValueError, 'listing'):
            digests.verify_record(self.contract, record, {})
        unread.write_bytes(b'unread')
        digests.verify_record(self.contract, record, {})
        policy.unlink()
        with self.assertRaises(ValueError):
            digests.verify_record(self.contract, record, {})

    def test_globs_use_the_actual_root_and_literal_globs_bind_presence(self):
        directory = self.root / 'globbed'
        directory.mkdir()
        (directory / 'policy.json').write_bytes(b'{}')
        def generate(*_):
            glob.glob('*.json', root_dir=directory)
            glob.glob('policy.json', root_dir=directory)
            glob.glob(b'*.json', root_dir=os.fsencode(directory))
            return {'output.txt': b'fresh'}
        with patch.object(digests, 'regenerate', side_effect=generate):
            record = self.record()
        self.assertIn('globbed', record['listings'])
        self.assertNotIn('.', record['listings'])
        (self.root / 'unrelated.json').write_bytes(b'{}')
        digests.verify_record(self.contract, record, {})
        (directory / 'policy.json').unlink()
        with self.assertRaises(ValueError):
            digests.verify_record(self.contract, record, {})

    def test_repository_symlink_retarget_invalidates_the_receipt(self):
        first, second = self.root / 'first.txt', self.root / 'second.txt'
        first.write_bytes(b'first')
        second.write_bytes(b'second')
        link = self.root / 'policy-link.txt'
        link.symlink_to(first.name)
        def generate(*_):
            link.read_bytes()
            return {'output.txt': b'fresh'}
        with patch.object(digests, 'regenerate', side_effect=generate):
            record = self.record()
        self.assertIn('policy-link.txt', record['inputs'])
        link.unlink()
        link.symlink_to(second.name)
        with self.assertRaises(ValueError):
            digests.verify_record(self.contract, record, {})

    def test_parent_components_cannot_hide_a_read_in_scratch(self):
        policy = self.root / 'policy.json'
        policy.write_bytes(b'policy')
        staging = self.root / '.scratch'
        staging.mkdir()
        def generate(*_):
            (staging / '..' / 'policy.json').read_bytes()
            return {'output.txt': b'fresh'}
        with patch.object(digests, 'regenerate', side_effect=generate):
            record = self.record()
        self.assertIn('.scratch/../policy.json', record['inputs'])
        policy.write_bytes(b'changed')
        with self.assertRaises(ValueError):
            digests.verify_record(self.contract, record, {})

    def test_symlink_parent_components_hash_the_file_actually_opened(self):
        elsewhere = self.root / 'elsewhere'
        (elsewhere / 'child').mkdir(parents=True)
        (elsewhere / 'policy.json').write_bytes(b'actual')
        (self.root / 'policy.json').write_bytes(b'lexical')
        (self.root / 'alias').symlink_to(elsewhere / 'child', target_is_directory=True)
        def generate(*_):
            (self.root / 'alias' / '..' / 'policy.json').read_bytes()
            return {'output.txt': b'fresh'}
        with patch.object(digests, 'regenerate', side_effect=generate):
            record = self.record()
        self.assertEqual(digests.sha(b'actual'), record['inputs']['alias/../policy.json'])
        (elsewhere / 'policy.json').write_bytes(b'changed')
        with self.assertRaises(ValueError):
            digests.verify_record(self.contract, record, {})

    def test_directory_descriptor_listings_are_traced(self):
        directory = self.root / 'listed'
        directory.mkdir()
        def generate(*_):
            descriptor = os.open(directory, os.O_RDONLY | os.O_DIRECTORY)
            try:
                os.listdir(descriptor)
            finally:
                os.close(descriptor)
            return {'output.txt': b'fresh'}
        with patch.object(digests, 'regenerate', side_effect=generate):
            record = self.record()
        self.assertIn('listed', record['listings'])
        (directory / 'new.txt').write_bytes(b'new')
        with self.assertRaises(ValueError):
            digests.verify_record(self.contract, record, {})

    def test_fast_check_never_generates_and_checks_output_bytes(self):
        self.manifest(self.record())
        with patch.object(digests, 'regenerate', side_effect=AssertionError('must not regenerate')):
            code, output = self.invoke('--check')
            self.assertEqual(0, code)
            self.assertIn('unchanged since verified receipt', output)
            (self.root / 'output.txt').write_bytes(b'bad')
            self.assertEqual(1, self.invoke('--check')[0])

    def test_compare_reuses_current_receipt_and_seeds_missing_shared_cache(self):
        record = self.record()
        self.manifest(record)
        for cached in digests.CACHE.glob('fixture-*.json'):
            cached.unlink()
        with patch.object(digests, 'regenerate', side_effect=AssertionError('must reuse verified receipt')):
            code, output = self.invoke('--compare', 'fixture')
        self.assertEqual(0, code)
        self.assertIn('unchanged since verified receipt', output)
        cached = next(digests.CACHE.glob('fixture-*.json'))
        self.assertEqual({k: v for k, v in record.items() if k != 'verified'},
                         json.loads(cached.read_bytes()))

    def test_old_schema_refresh_and_second_update_is_byte_identical(self):
        path = self.manifest({'verified': True, 'schema': 1})
        self.assertIn('stale-receipt-schema', self.invoke('--check')[1])
        self.assertEqual(0, self.invoke('--update', '--all')[0])
        before = path.read_bytes()
        with patch.object(digests, 'regenerate', side_effect=AssertionError('must not regenerate')):
            self.assertEqual(0, self.invoke('--update', '--all')[0])
        self.assertEqual(before, path.read_bytes())

    def test_cross_tree_cache_hit_and_corruption_recovery(self):
        record = self.record()
        path = self.manifest({'verified': False})
        with patch.object(digests, 'regenerate', side_effect=AssertionError('must use cache')):
            code, output = self.invoke('--update', '--all')
        self.assertEqual(0, code)
        self.assertIn('cache-hit', output)
        self.assertEqual(record, json.loads(path.read_bytes())['artefacts']['fixture'])
        self.manifest({'verified': False})
        cached = next(digests.CACHE.glob('fixture-*.json'))
        cached.write_text('{partial')
        code, output = self.invoke('--update')
        self.assertEqual(0, code)
        self.assertIn('cache-miss reason=corrupt', output)

    def test_cache_output_mismatch_cannot_bless_receipt(self):
        self.record()
        self.manifest({'verified': False})
        (self.root / 'output.txt').write_bytes(b'changed')
        self.assertEqual(1, self.invoke('--update')[0])

    def test_full_forces_generation_and_nondeterminism_refuses_receipt(self):
        self.manifest(self.record())
        with patch.object(digests, 'regenerate', wraps=lambda *_: {'output.txt': b'fresh'}) as generate:
            self.assertEqual(0, self.invoke('--check', '--full')[0])
            # Committed bytes are the earlier run; one regeneration compares against them.
            self.assertEqual(1, generate.call_count)
        with patch.object(digests, 'regenerate', return_value={'output.txt': b'other'}):
            with self.assertRaisesRegex(ValueError, 'committed bytes differ'):
                self.record()
        delta = digests.Contract('fixture', self.contract.module, (), ('input.txt',), ('delta.xml',))
        with patch.object(digests, 'regenerate', side_effect=[{'external/delta.xml': b'a'},
                                                               {'external/delta.xml': b'b'}]) as generate:
            with self.assertRaisesRegex(ValueError, 'second-run diff'):
                digests.fresh_record(delta, {})
        self.assertEqual(2, generate.call_count)
        self.assertFalse(any('delta.xml' in c.read_text() for c in digests.CACHE.glob('fixture-*.json')))

    def test_update_skip_with_locally_stale_record_fails(self):
        self.manifest(self.record())
        (self.root / 'input.txt').write_bytes(b'new policy')
        with patch.object(digests, 'installed_snapshot', side_effect=digests.MissingInput('fixture unavailable')):
            code, output = self.invoke('--update')
        self.assertEqual(1, code)
        self.assertIn('committed record is stale', output)

    def test_subprocess_contract_keeps_declared_untraced_inputs(self):
        contract = digests.Contract('fixture', self.contract.module, ('output.txt',), ('input.txt',),
                                   subprocess_reads=True)
        record = dict(verified=True, **digests.fresh_record(contract, {}))
        self.assertIn('input.txt', record['inputs'])
        (self.root / 'input.txt').write_bytes(b'changed')
        with self.assertRaises(ValueError):
            digests.verify_record(contract, record, {})

    def test_lead_refresh_requires_reproduced_outputs_and_full_still_fails_stale(self):
        self.manifest(self.record())
        (self.root / 'input.txt').write_bytes(b'new policy')
        code, output = self.invoke('--check', '--lead-refresh')
        self.assertEqual(0, code)
        self.assertIn('stale-receipt (lead refresh)', output)
        self.assertEqual(1, self.invoke('--check', '--full')[0])
        (self.root / 'output.txt').write_bytes(b'bad')
        self.assertEqual(1, self.invoke('--check', '--lead-refresh')[0])

    def test_inventory_import_time_reads_join_only_the_importing_closure(self):
        policy = self.root / 'import-policy.json'
        policy.write_bytes(b'policy')
        namespace = {'__name__': 'tools.package.helper', 'policy': policy}
        def inventory():
            exec('policy.read_bytes()', namespace)
            return (self.contract,)
        with patch.object(digests, '_IMPORT_TRACES', {}), patch.object(digests, '_contracts', side_effect=inventory):
            digests.contracts()
            record = self.record()
            self.assertIn('import-policy.json', record['inputs'])
            unrelated = digests.Contract('other', 'tools.other', ())
            self.assertNotIn('import-policy.json', digests.local_snapshot(unrelated))
            policy.write_bytes(b'changed')
            with self.assertRaises(ValueError):
                digests.verify_record(self.contract, record, {})

    def test_imported_package_initializers_and_their_reads_are_bound(self):
        package = self.root / 'tools' / 'policy_package'
        package.mkdir()
        initializer = package / '__init__.py'
        initializer.write_text('from . import helper\n')
        (package / 'helper.py').write_text('VALUE = 1\n')
        (self.root / 'tools/package/fixture.py').write_text('import tools.policy_package\n')
        policy = self.root / 'package-policy.json'
        policy.write_bytes(b'policy')
        namespace = {'__name__': 'tools.policy_package', 'policy': policy}
        def inventory():
            exec('policy.read_bytes()', namespace)
            return (self.contract,)
        with patch.object(digests, '_IMPORT_TRACES', {}), patch.object(digests, '_contracts', side_effect=inventory):
            digests.contracts()
            record = self.record()
            for name in ('tools/policy_package/__init__.py', 'tools/policy_package/helper.py',
                         'package-policy.json'):
                self.assertIn(name, record['inputs'])
            initializer.write_text('VALUE = 2\n')
            with self.assertRaises(ValueError):
                digests.verify_record(self.contract, record, {})

    def test_lazy_import_constants_remain_inputs_of_later_generators(self):
        policy = self.root / 'lazy-policy.json'
        policy.write_bytes(b'policy')
        namespace = {'__name__': 'tools.package.helper', 'policy': policy}
        def generate(*_):
            exec('policy.read_bytes()', namespace)
            return {'output.txt': b'fresh'}
        with patch.object(digests, '_IMPORT_TRACES', {}):
            with patch.object(digests, 'regenerate', side_effect=generate):
                self.record()
            record = self.record()  # module constant is already loaded; no policy open
            self.assertIn('lazy-policy.json', record['inputs'])
            policy.write_bytes(b'changed')
            with self.assertRaises(ValueError):
                digests.verify_record(self.contract, record, {})

    def test_memory_failure_retries_the_artefact_once(self):
        with patch.object(digests, '_fresh_record', side_effect=[MemoryError(), {'fixture': True}]) as fresh:
            with contextlib.redirect_stdout(io.StringIO()) as output:
                self.assertEqual({'fixture': True}, digests.fresh_record(self.contract, {}))
        self.assertEqual(2, fresh.call_count)
        self.assertIn('RETRY fixture', output.getvalue())

    def test_installed_allocation_failure_retries_once_and_other_errors_do_not(self):
        self.manifest(self.record())
        with patch.object(digests, 'installed_snapshot', side_effect=[OSError(12, 'allocation'), {'build': 'fixture-build'}]) as snapshot:
            code, output = self.invoke('--check')
        self.assertEqual(0, code)
        self.assertEqual(2, snapshot.call_count)
        self.assertIn('RETRY fixture', output)
        with patch.object(digests, 'installed_snapshot', side_effect=OSError(5, 'I/O')) as snapshot:
            self.assertEqual(1, self.invoke('--check')[0])
        self.assertEqual(1, snapshot.call_count)

    def test_admin_offline_source_requires_pinned_bytes_and_restores_network_reader(self):
        from tools.package import admin_world_catalog as admin
        source = self.root / 'stock'
        source.mkdir()
        data = b'<eventposdef/>'
        (source / 'cfgeventspawns.xml').write_bytes(data)
        catalog = self.root / admin.CATALOG
        catalog.parent.mkdir(parents=True)
        catalog.write_text('// Stock CE sha256: ' + digests.sha(data) + '\n')
        self.assertEqual(data, digests.official_ce_bytes({'source': source}))
        with patch.object(admin.urllib.request, 'urlopen', side_effect=AssertionError('network forbidden')) as network:
            with digests.offline_official_ce(admin, data):
                with admin.urllib.request.urlopen(admin.UPSTREAM, timeout=45) as response:
                    self.assertEqual(data, response.read())
            self.assertIs(network, admin.urllib.request.urlopen)
            network.assert_not_called()
        (source / 'cfgeventspawns.xml').write_bytes(b'other stock')
        with self.assertRaises(digests.MissingInput):
            digests.official_ce_bytes({'source': source})

    def test_pinned_official_ce_can_be_supplied_separately_from_current_stock(self):
        from tools.package import admin_world_catalog as admin
        source = self.root / 'stock'
        source.mkdir()
        (source / 'cfgeventspawns.xml').write_bytes(b'new stock')
        pinned = self.root / 'official.xml'
        pinned.write_bytes(b'pinned CE')
        catalog = self.root / admin.CATALOG
        catalog.parent.mkdir(parents=True)
        catalog.write_text('// Stock CE sha256: ' + digests.sha(pinned.read_bytes()) + '\n')
        self.assertEqual(b'pinned CE', digests.official_ce_bytes({'source': source, 'official_ce': pinned}))
        with patch.dict(os.environ, {'HC_GENERATED_OFFICIAL_CE': str(pinned)}):
            self.assertEqual(b'pinned CE', digests.official_ce_bytes({'source': source}))

    def test_input_race_during_generation_refused(self):
        def generate(*_):
            (self.root / 'input.txt').write_bytes(b'changed during generation')
            return {'output.txt': b'fresh'}
        with patch.object(digests, 'regenerate', side_effect=generate), self.assertRaises(ValueError):
            self.record()

    def test_external_deltas_record_hashes_and_do_not_claim_committed_bytes(self):
        contract = digests.Contract('fixture', self.contract.module, (), ('input.txt',), ('ce/types.xml',))
        with patch.object(digests, 'regenerate', return_value={'external/ce/types.xml': b'delta'}):
            record = digests.fresh_record(contract, {})
        self.assertEqual({}, record['outputs'])
        self.assertEqual({'ce/types.xml': digests.sha(b'delta')}, record['external_outputs'])

    def test_manifest_inventory_removal_and_unverified_receipts_fail(self):
        path = self.manifest({'verified': False})
        self.assertEqual(1, self.invoke('--check')[0])
        path.write_text(json.dumps({'schema': 1, 'artefacts': {}}))
        self.assertEqual(1, self.invoke('--check')[0])

    def test_stock_xml_identity_includes_carriers_and_core_extensions(self):
        from tools.package.economy import INPUTS
        source = self.root / 'stock'
        for rel in (*INPUTS, 'cfgspawnabletypes.xml', 'custom/registered-types.xml'):
            path = source / rel
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b'<fixture/>')
        contract = digests.Contract('economy', 'tools.package.economy', ())
        values = {'source': source}
        before = self.real_installed_snapshot(contract, values)
        for rel in ('cfgspawnabletypes.xml', 'custom/registered-types.xml'):
            path = source / rel
            path.write_bytes(b'<changed/>')
            self.assertNotEqual(before, self.real_installed_snapshot(contract, values))
            path.write_bytes(b'<fixture/>')
        (source / 'custom/new.xml').write_bytes(b'<fixture/>')
        self.assertNotEqual(before, self.real_installed_snapshot(contract, values))

    def test_release_refuses_and_names_artefact_without_packaging(self):
        result = subprocess.CompletedProcess([], 1, 'FAIL fixture stale input\n', '')
        with patch.object(digests.subprocess, 'run', return_value=result) as run, contextlib.redirect_stdout(io.StringIO()) as output:
            with self.assertRaises(ValueError):
                digests.verify_release(self.root, self.root / 'addons', self.root / 'workshop')
        self.assertIn('FAIL fixture', output.getvalue())
        command = run.call_args.args[0]
        self.assertIn('--require-installed', command)
        self.assertEqual(self.root, run.call_args.kwargs['cwd'])

    def test_local_test_waivers_list_skips_but_still_refuse_failures(self):
        skipped = subprocess.CompletedProcess([], 0, 'PASS a ok\nSKIP b stock mission unavailable\n', '')
        with patch.object(digests.subprocess, 'run', return_value=skipped) as run, contextlib.redirect_stdout(io.StringIO()):
            result = digests.verify_release(self.root, self.root / 'addons', self.root / 'workshop', waive_unavailable=True)
        self.assertNotIn('--require-installed', run.call_args.args[0])
        self.assertEqual({'strict': False, 'waived_unavailable': [{'artefact': 'b', 'reason': 'stock mission unavailable'}]}, result)
        failed = subprocess.CompletedProcess([], 1, 'FAIL a stale\nSKIP b stock mission unavailable\n', '')
        with patch.object(digests.subprocess, 'run', return_value=failed), contextlib.redirect_stdout(io.StringIO()):
            with self.assertRaises(ValueError):
                digests.verify_release(self.root, self.root / 'addons', self.root / 'workshop', waive_unavailable=True)
        strict = subprocess.CompletedProcess([], 0, 'PASS a ok\n', '')
        with patch.object(digests.subprocess, 'run', return_value=strict), contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual({'strict': True, 'waived_unavailable': []},
                             digests.verify_release(self.root, self.root / 'addons', self.root / 'workshop'))

    def test_geometry_identity_is_the_in_repo_reader_and_needs_no_reader_input(self):
        reader = self.root / 'tools/audit/odol56.py'
        reader.parent.mkdir(parents=True)
        reader.write_bytes(b'# reader\n')
        source, addons = self.root / 'stock', self.root / 'addons'
        source.mkdir()
        addons.mkdir()
        for name in ('mapgrouppos.xml', 'mapgroupproto.xml'):
            (source / name).write_bytes(b'<x/>')
        contract = digests.Contract('new_buildings', 'tools.package.new_buildings', ())
        values = {'source': source, 'addons': addons}
        with self.assertRaisesRegex(digests.MissingInput, 'geometry Addons'):
            self.real_installed_snapshot(contract, values)
        (addons / 'a.pbo').write_bytes(b'pbo')
        (self.root / 'DayZServer_x64.exe').write_bytes(b'')
        with self.assertRaisesRegex(digests.MissingInput, 'full DayZ client Addons'):
            self.real_installed_snapshot(contract, values)
        (self.root / 'DayZ_x64.exe').write_bytes(b'')
        identities = self.real_installed_snapshot(contract, values)
        self.assertEqual(digests.file_sha(reader), identities['geometry_reader'])
        reader.write_bytes(b'# changed reader\n')
        self.assertNotEqual(identities['geometry_reader'],
                            self.real_installed_snapshot(contract, values)['geometry_reader'])

    def test_recorded_native_census_is_a_required_geometry_input(self):
        census = self.root / 'census.json'
        census.write_bytes(b'{}')
        (self.root / 'tools/audit').mkdir(parents=True)
        (self.root / 'tools/audit/odol56.py').write_bytes(b'#\n')
        (self.root / 'new.json').write_text(json.dumps(
            {'sources': {'native_censuses': [{'native_run_id': 'x', 'sha256': digests.file_sha(census)}]}}))
        source, addons = self.root / 'stock', self.root / 'addons'
        source.mkdir()
        addons.mkdir()
        for name in ('mapgrouppos.xml', 'mapgroupproto.xml'):
            (source / name).write_bytes(b'<x/>')
        (addons / 'a.pbo').write_bytes(b'pbo')
        contract = digests.Contract('new_buildings', 'tools.package.new_buildings', ('new.json',))
        values = {'source': source, 'addons': addons}
        with self.assertRaisesRegex(digests.MissingInput, 'native census'):
            self.real_installed_snapshot(contract, values)
        identities = self.real_installed_snapshot(contract, dict(values, native_census=[census]))
        self.assertEqual(digests.file_sha(census), identities['native_census/0'])


class ListingTests(unittest.TestCase):
    def test_git_ignored_entries_do_not_change_a_listing(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            subprocess.run(['git', 'init', '-q', str(root)], check=True)
            (root / '.gitignore').write_text('__pycache__/\nlocal.yaml\n')
            data = root / 'data'
            data.mkdir()
            (data / 'policy.json').write_text('{}')
            clean = digests.listing_sha(data)
            (data / '__pycache__').mkdir()
            (data / 'local.yaml').write_text('x')
            digests._IGNORED.clear()
            self.assertEqual(clean, digests.listing_sha(data))
            (data / 'new.json').write_text('{}')
            self.assertNotEqual(clean, digests.listing_sha(data))
            ignored = root / '__pycache__' / 'inner'
            ignored.mkdir(parents=True)
            before = digests.listing_sha(ignored)
            (ignored / 'local.yaml').write_text('x')
            self.assertNotEqual(before, digests.listing_sha(ignored))

    def test_outside_a_work_tree_every_name_counts(self):
        with tempfile.TemporaryDirectory() as temp:
            data = Path(temp) / 'data'
            data.mkdir()
            (data / 'a.json').write_text('{}')
            before = digests.listing_sha(data)
            (data / '__pycache__').mkdir()
            self.assertNotEqual(before, digests.listing_sha(data))




class WorldDigestTests(unittest.TestCase):
    def test_world_manifest_paths_keep_schema_one_legacy_name(self):
        self.assertEqual(digests.MANIFEST, digests.manifest_path())
        self.assertEqual(digests.MANIFEST, digests.manifest_path('chernarusplus'))
        self.assertEqual(Path('config/generated-digests.enoch.json'), digests.manifest_path('enoch'))

    def test_missing_world_receipt_does_not_read_legacy_inventory(self):
        with tempfile.TemporaryDirectory(dir=digests.ROOT / '.scratch') as temp, \
                patch.object(digests, 'ROOT', Path(temp)), patch.object(digests, 'contracts') as inventory, \
                contextlib.redirect_stdout(io.StringIO()) as output:
            self.assertEqual(1, digests.main(['--check', '--world', 'enoch']))
        self.assertIn('world_receipts_missing=enoch', output.getvalue())
        inventory.assert_not_called()

    def test_release_verification_selects_only_requested_world(self):
        with patch.object(digests.subprocess, 'run', return_value=subprocess.CompletedProcess([], 0, '', '')) as run:
            digests.verify_release(Path('.'), Path('addons'), Path('workshop'))
            default = run.call_args.args[0]
            digests.verify_release(Path('.'), Path('addons'), Path('workshop'), world='chernarusplus')
            self.assertEqual(default, run.call_args.args[0])
            digests.verify_release(Path('.'), Path('addons'), Path('workshop'), world='enoch')
            self.assertEqual(default + ['--world', 'enoch'], run.call_args.args[0])

    def test_world_inventory_uses_producer_contract_and_omits_neutral(self):
        from types import SimpleNamespace
        bound = digests.Contract('economy', 'tools.package.economy', ())
        neutral = digests.Contract('firearms', 'tools.package.firearms', ())
        selected = digests.Contract('economy', 'tools.package.economy', ('worlds/enoch/output.json',))
        module = SimpleNamespace(receipt_contract=lambda world: selected)
        with patch.object(digests, '_contracts', return_value=(bound, neutral)), \
                patch.object(digests.worlds, 'generator_world_args', return_value=['--world', 'enoch']), \
                patch.object(digests.importlib, 'import_module', return_value=module):
            self.assertEqual((bound, neutral), digests.contracts())
            self.assertEqual((selected,), digests.contracts('enoch'))

    def test_encrypted_world_never_opens_manifest_or_installed_inputs(self):
        for name in ('sakhal', 'nasdara'):
            with patch.object(Path, 'read_bytes') as read, contextlib.redirect_stdout(io.StringIO()) as output:
                self.assertEqual(1, digests.main(['--check', '--world', name]))
                read.assert_not_called()
            self.assertIn('world_archive_encrypted=', output.getvalue())


class WorldReceiptWriteTests(unittest.TestCase):
    setUp = DigestTests.setUp
    record = DigestTests.record
    manifest = DigestTests.manifest

    def test_enoch_update_preserves_legacy_manifest_bytes(self):
        self.manifest(self.record())
        legacy = (self.root / digests.MANIFEST).read_bytes()
        with patch.object(digests, 'contracts', return_value=(self.contract,)) as inventory, \
                contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(0, digests.main(['--update', '--world', 'enoch']))
        inventory.assert_called_once_with('enoch')
        own = json.loads((self.root / digests.manifest_path('enoch')).read_bytes())
        self.assertEqual(1, own['schema'])
        self.assertEqual({'fixture'}, set(own['artefacts']))
        self.assertEqual(legacy, (self.root / digests.MANIFEST).read_bytes())

    def test_release_cli_forwards_world_to_build(self):
        from tools.release import release
        with patch.object(release, 'build') as build:
            release.main(['1', '--world', 'enoch'])
        self.assertEqual('enoch', build.call_args.args[0].world)

    def test_alternate_update_refuses_foreign_receipts_without_rewriting(self):
        path = self.root / digests.manifest_path('enoch')
        path.parent.mkdir(exist_ok=True)
        raw = b'{"schema":1,"artefacts":{"firearms":{}}}\n'
        path.write_bytes(raw)
        with patch.object(digests, 'contracts', return_value=(self.contract,)), \
                contextlib.redirect_stdout(io.StringIO()) as output:
            self.assertEqual(1, digests.main(['--update', '--world', 'enoch']))
        self.assertIn('artefact inventory differs', output.getvalue())
        self.assertEqual(raw, path.read_bytes())

    def test_release_cli_reports_encrypted_archive_before_build(self):
        from tools.release import release
        with patch.object(release, 'build') as build, contextlib.redirect_stderr(io.StringIO()) as output:
            with self.assertRaises(SystemExit) as result:
                release.main(['1', '--world', 'sakhal'])
        self.assertEqual(1, result.exception.code)
        self.assertIn('world_archive_encrypted=', output.getvalue())
        build.assert_not_called()


if __name__ == '__main__':
    unittest.main()
