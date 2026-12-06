"""Map-agnostic P2-D: friend_bundle world filter, herd rows and the friendcycle --world refusal.

Builds run against the repo mission source with the native inputs (stock economy, PBOs, repo
cleanliness, git history) mocked identically; nothing here establishes DayZ behaviour.
"""
import argparse
import json
from pathlib import Path
import tempfile
import unittest
from unittest import mock

from tools.package import pbo
from tools.release import friendcycle
from tools.setup import friend_bundle as fb

LEGACY_TEMPLATE = 'class Missions { class DayZ { template = "dayzOffline.chernarusplus"; }; };\n'


def args_for(root, mission='dayzOffline.chernarusplus', template=LEGACY_TEMPLATE, out='out', **extra):
    root = Path(root)
    (root / 'mpmissions' / mission).mkdir(parents=True, exist_ok=True)
    for name in ('profiles', '@HollowCountry'):
        (root / name).mkdir(exist_ok=True)
    cfg = root / 'serverDZ.cfg'
    cfg.write_text(template, encoding='utf-8')
    ns = argparse.Namespace(mission=str(root / 'mpmissions' / mission), profiles=str(root / 'profiles'),
                            ce_coverage_result=None, mod=str(root / '@HollowCountry'), addon=None,
                            build_manifest=None, server_cfg=str(cfg), out=str(root / out))
    for key, value in extra.items():
        setattr(ns, key, value)
    return ns


def build(ns):
    with mock.patch.object(fb, 'fresh_economy', return_value=({}, b'', b'')), \
            mock.patch.object(fb, 'mission_patches', return_value=b'{}\n'), \
            mock.patch.object(fb, 'mod_files', return_value=([], [])), \
            mock.patch.object(fb, 'check_repo_inputs'), \
            mock.patch.object(fb, 'profile_history', return_value=set()), \
            mock.patch('builtins.print'):
        fb.build(ns)
    out = Path(ns.out)
    return ((out / 'bundle-manifest.json').read_bytes(),
            sorted(p.relative_to(out).as_posix() for p in out.rglob('*') if p.is_file()))


def blobs(sources):
    return {rel: source if isinstance(source, bytes) else source.read_bytes() for rel, source in sources.items()}


class LegacyIdentityTest(unittest.TestCase):
    def test_default_and_explicit_chernarus_builds_are_identical(self):
        with tempfile.TemporaryDirectory() as a, tempfile.TemporaryDirectory() as b:
            default = build(args_for(a))
            explicit = build(args_for(b, world='chernarusplus', world_explicit=True))
        self.assertEqual(default, explicit)
        manifest = json.loads(default[0])
        self.assertNotIn('world', manifest)
        self.assertFalse([p for p in default[1] if p.startswith('mission/hollow-country/worlds/')])
        # Every world-bound rel still ships for chernarusplus.
        shipped = set(default[1])
        missing = [rel for rel in pbo.WORLD_BOUND
                   if (fb.SOURCE / rel).is_file() and 'mission/hollow-country/' + rel not in shipped]
        self.assertEqual(missing, [])

    def test_legacy_catalogues_ignore_the_world_parameter(self):
        self.assertEqual(blobs(fb.repo_profile_sources()), blobs(fb.repo_profile_sources('chernarusplus')))
        self.assertEqual(fb.mission_images({}), fb.mission_images({}, 'chernarusplus'))
        lod = json.loads(blobs(fb.repo_profile_sources())[fb.LOD_PROFILE])
        self.assertEqual(lod['HerdWorld'], 'chernarusplus')
        self.assertEqual(len(lod['Herds']), 8)

    def test_world_keeps_table(self):
        bound = sorted(pbo.WORLD_BOUND)[0]
        self.assertTrue(fb.world_keeps(bound))
        self.assertTrue(fb.world_keeps('settings.json'))
        self.assertFalse(fb.world_keeps('worlds/enoch/ai/sites.json'))
        self.assertFalse(fb.world_keeps(bound, 'enoch'))
        self.assertTrue(fb.world_keeps('worlds/enoch/ai/sites.json', 'enoch'))
        self.assertFalse(fb.world_keeps('worlds/sakhal/ai/sites.json', 'enoch'))
        self.assertTrue(fb.world_reviewed('worlds/enoch/ai/sites.json', 'enoch'))
        self.assertTrue(fb.world_reviewed('worlds/enoch/' + fb.LOD_SEEDS, 'enoch'))
        self.assertFalse(fb.world_reviewed('worlds/enoch/notes.txt', 'enoch'))
        self.assertFalse(fb.world_reviewed('worlds/enoch/ai/sites.json'))


class OtherWorldTest(unittest.TestCase):
    def test_enoch_build_drops_world_bound_rows_and_records_the_world(self):
        with tempfile.TemporaryDirectory() as root:
            ns = args_for(root, mission='dayzOffline.enoch', template='template = "dayzOffline.enoch";\n')
            data, files = build(ns)
            lod = json.loads((Path(root) / 'out/profiles' / fb.LOD_PROFILE).read_bytes())
        manifest = json.loads(data)
        self.assertEqual(manifest['world'], 'enoch')
        shipped = set(files)
        self.assertFalse([rel for rel in pbo.WORLD_BOUND if 'mission/hollow-country/' + rel in shipped])
        self.assertFalse([rel for rel in pbo.WORLD_BOUND if 'mission-overlay/hollow-country/' + rel in shipped])
        self.assertNotIn('profiles/HollowCountry/expansion-ai-sites.json', shipped)
        self.assertIn('mission/hollow-country/loot-points/floor-policy.json', shipped)
        self.assertEqual((lod['HerdWorld'], lod['Herds']), ('enoch', []))

    def test_herd_rows_come_from_the_world_seed_file(self):
        with tempfile.TemporaryDirectory() as root:
            source = Path(root)
            seeds = source / 'worlds/enoch' / fb.LOD_SEEDS
            seeds.parent.mkdir(parents=True)
            seed = {'Id': 'topolin-woods', 'X': 1200.5, 'Z': 7300, 'Radius': 60, 'HeadCount': 8}
            seeds.write_text(json.dumps({'SchemaVersion': 1, 'WorldName': 'enoch', 'Herds': [seed]}))
            with mock.patch.object(fb, 'SOURCE', source):
                lod = fb.lod_profile('enoch')
                self.assertEqual(list(lod), list(fb.BASELINE_PROFILES[fb.LOD_PROFILE]))
                self.assertEqual(lod['HerdWorld'], 'enoch')
                self.assertEqual(lod['Herds'], [seed])
                self.assertTrue(fb.world_reviewed('worlds/enoch/' + fb.LOD_SEEDS, 'enoch'))
                good = {'SchemaVersion': 1, 'WorldName': 'enoch'}
                for bad in ({'SchemaVersion': 1, 'WorldName': 'chernarusplus', 'Herds': []},
                            {'SchemaVersion': 2, 'WorldName': 'enoch', 'Herds': []},
                            {'HerdWorld': 'enoch', 'Herds': []},
                            dict(good, Herds=[dict(seed, X=13000)]),
                            dict(good, Herds=[dict(seed, Radius=5)]),
                            dict(good, Herds=[{'Id': 'no-radius', 'X': 1, 'Z': 1, 'HeadCount': 4}]),
                            dict(good, Herds=[seed, seed]),
                            dict(good, Herds=[dict(seed, Id='h%d' % i) for i in range(17)])):
                    seeds.write_text(json.dumps(bad))
                    with self.assertRaisesRegex(fb.Refused, 'world lod seeds invalid world=enoch'):
                        fb.lod_seeds('enoch')

    def test_world_profiles_replace_world_bound_sources(self):
        with tempfile.TemporaryDirectory() as root:
            own = Path(root) / 'worlds/enoch/ai'
            own.mkdir(parents=True)
            (own / 'sites.json').write_text('{"Sites": []}\n')
            with mock.patch.object(fb, 'SOURCE', Path(root)):
                sources = fb.repo_profile_sources('enoch')
            self.assertEqual(sources['HollowCountry/expansion-ai-sites.json'], own / 'sites.json')


class WorldRefusalTest(unittest.TestCase):
    def test_template_mismatch_refuses_before_anything_is_written(self):
        with tempfile.TemporaryDirectory() as root:
            for case in (dict(world='enoch', world_explicit=True),
                         dict(mission='dayzOffline.enoch'),
                         dict(mission='dayzOffline.enoch', world='chernarusplus', world_explicit=True,
                              template='template = "dayzOffline.enoch";\n')):
                ns = args_for(root, out='new/out', **case)  # args_for rewrites the cfg: build each case in turn
                with mock.patch.object(fb, 'check_repo_inputs') as repo:
                    with self.assertRaisesRegex(fb.Refused, 'world_template_mismatch'):
                        fb.build(ns)
                repo.assert_not_called()
                self.assertFalse((Path(root) / 'new').exists())

    def test_mission_suffix_selects_the_default_world(self):
        with tempfile.TemporaryDirectory() as root:
            ns = args_for(root, mission='dayzOffline.enoch', template='template = "dayzOffline.enoch";\n',
                          world='chernarusplus', world_explicit=False)
            self.assertEqual(fb.bundle_world(ns), 'enoch')
            self.assertEqual(fb.bundle_world(args_for(root, mission='custom')), 'chernarusplus')

    def test_unknown_world_is_refused_by_the_cli(self):
        with mock.patch('sys.stderr'), self.assertRaises(SystemExit) as exit_:
            fb.main(['build', '--mission', 'm', '--profiles', 'p', '--mod', 'x', '--server-cfg', 'c',
                     '--out', 'o', '--world', 'atlantis'])
        self.assertEqual(exit_.exception.code, 2)


class FriendcycleWorldTest(unittest.TestCase):
    def test_world_check_refuses_a_disagreeing_template(self):
        with tempfile.TemporaryDirectory() as root:
            ns = args_for(root)
            ns.mission, ns.server_cfg = Path(ns.mission), Path(ns.server_cfg)
            ns.world = 'chernarusplus'
            self.assertEqual(friendcycle.world_check(ns), 'chernarusplus')
            ns.world = 'enoch'
            with self.assertRaisesRegex(ValueError, 'world_template_mismatch mission=dayzOffline.chernarusplus'):
                friendcycle.world_check(ns)
            ns.world = 'atlantis'
            with self.assertRaisesRegex(ValueError, 'world_unknown'):
                friendcycle.world_check(ns)

    def test_cycle_refuses_before_resolving_or_building(self):
        with tempfile.TemporaryDirectory() as root:
            ns = args_for(root, world='enoch', build='1')
            ns.mission, ns.server_cfg = Path(ns.mission), Path(ns.server_cfg)
            ns.out = ns.bundle_out = None
            with mock.patch.object(friendcycle, 'resolve_commit') as resolve, \
                    mock.patch.object(friendcycle, 'build') as build_release:
                with self.assertRaisesRegex(ValueError, 'world_template_mismatch'):
                    friendcycle.cycle(ns)
            resolve.assert_not_called()
            build_release.assert_not_called()

    def test_bundle_world_args_keep_the_legacy_argv(self):
        self.assertEqual(friendcycle.bundle_world_args('chernarusplus', ''), [])
        self.assertEqual(friendcycle.bundle_world_args('enoch', 'usage: --world WORLD'), ['--world', 'enoch'])
        with self.assertRaisesRegex(ValueError, 'world_unsupported world=enoch'):
            friendcycle.bundle_world_args('enoch', 'usage: --mission')




class AddonLocalityWorldTests(unittest.TestCase):
    def test_addon_localities_drop_other_world_rows_and_keep_legacy_bytes(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            defaults = root / 'mods/HollowCountryExpansionAI/data/defaults'
            defaults.mkdir(parents=True)
            path = defaults / 'expansion-ai-localities.json'
            raw = b'{"WorldName":"chernarusplus","Localities":[{"Id":"legacy"},{"Id":"own","WorldName":"enoch"}]}\n'
            path.write_bytes(raw)
            with mock.patch.object(fb.lts, 'ROOT', root), mock.patch.object(fb, 'SOURCE', root / 'mission'):
                legacy = fb.repo_profile_sources()['HollowCountry/expansion-ai-localities.json']
                own = fb.repo_profile_sources('enoch')['HollowCountry/expansion-ai-localities.json']
            self.assertEqual(raw, legacy.read_bytes())
            document = json.loads(own)
            self.assertEqual('enoch', document['WorldName'])
            self.assertEqual([{'Id': 'own', 'WorldName': 'enoch'}], document['Localities'])


if __name__ == '__main__':
    unittest.main()
