"""Synthetic install coverage; these checks do not establish DayZ behavior."""
import json
from pathlib import Path
import tempfile
import unittest
from unittest import mock
import xml.etree.ElementTree as ET

from tools.package import optional_overlays as overlays


class OptionalOverlaysTests(unittest.TestCase):
    def test_ambient_install_excludes_snake_and_preserves_healthy_species(self):
        with tempfile.TemporaryDirectory(prefix='hc-synthetic-ambient-') as temporary:
            root = Path(temporary)
            mission, workshop = root / 'mission', root / 'workshop'
            animals = workshop / overlays.ANIMALS_ID

            def put(base, relative, data):
                path = base / relative
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(data, encoding='utf-8')

            def snapshot(base):
                return {p.relative_to(base).as_posix(): p.read_bytes()
                        for p in base.rglob('*') if p.is_file()}

            for relative, data in {
                'cfgeconomycore.xml': '<economycore/>',
                'cfgeventspawns.xml': '<eventposdef/>',
                'cfgenvironment.xml': '<env><territories/></env>',
                'cfglimitsdefinition.xml': '<lists><categories><category name="lootdispatch"/></categories></lists>',
                'db/events.xml': '<events/>',
                'db/types.xml': '<types/>',
            }.items():
                put(mission, relative, data)
            for species in overlays.AMBIENT_SPECIES:
                folder = species + '_territories'
                name = 'Synthetic_' + species
                put(animals, folder + '/' + species + '_README.txt',
                    f'<territory name="{name}"><file usable="upstream"/>'
                    '<item name="globalCountMax" val="8"/></territory>\n'
                    f'<event name="{name}"><nominal>8</nominal><min>0</min><max>8</max>'
                    f'<children><child type="{name}" min="0" max="8"/></children></event>\n'
                    f'<event name="{name}"><pos x="10" z="10" a="0"/></event>\n'
                    f'<type name="{name}"><nominal>0</nominal></type>')
                put(animals, folder + '/chernarus/' + folder + '.xml', '<territory-type/>')
            # If Snake is consulted at all, malformed instructions must fail parsing.
            put(animals, 'snake_territories/Snake_TypesEvents.txt', '<!DOCTYPE forbidden>')
            policy = json.loads(overlays.POLICY.read_text())
            policy['Ecology']['EnableCompositionVariety'] = False
            policy_path = root / 'policy.json'
            policy_path.write_text(json.dumps(policy), encoding='utf-8')
            original_mission, original_pack = snapshot(mission), snapshot(animals)
            candidate = overlays.plan(workshop, mission, [animals], policy_path)
            self.assertEqual(snapshot(mission), original_mission)
            self.assertEqual(snapshot(animals), original_pack)
            self.assertFalse(any('snake' in Path(path).name.casefold() for path in candidate['sources']))
            self.assertFalse(any('snake' in name.casefold() or b'snake' in data.lower()
                                 for name, data in candidate['files'].items()))
            expected = {'Synthetic_' + species for species in overlays.AMBIENT_SPECIES}
            for filename, tag in (('types.xml', 'type'), ('events.xml', 'event')):
                generated = ET.fromstring(candidate['files'][overlays.MANAGED + '/' + filename])
                self.assertEqual({node.get('name') for node in generated.findall(tag)}, expected)
            environment = ET.fromstring(candidate['files']['cfgenvironment.xml'])
            self.assertEqual({node.get('name') for node in environment.findall('territories/territory')}, expected)
            spawns = ET.fromstring(candidate['files']['cfgeventspawns.xml'])
            self.assertEqual({node.get('name') for node in spawns.findall('event')}, expected)
            for species in overlays.AMBIENT_SPECIES:
                self.assertIn(overlays.MANAGED + '/' + species + '_territories.xml', candidate['files'])
            caps = overlays.ambient_caps(policy['ambient'])
            self.assertEqual(caps['snake'], 0)
            self.assertLessEqual(sum(caps.values()), policy['ambient']['total_cap'])
            overlays.install(candidate, mission)
            self.assertEqual(snapshot(animals), original_pack)
            overlays.rollback(mission)
            self.assertEqual(snapshot(mission), original_mission)

    def test_legacy_snake_receipt_can_still_roll_back(self):
        with tempfile.TemporaryDirectory(prefix='hc-synthetic-snake-rollback-') as temporary:
            mission = Path(temporary)
            relative = overlays.MANAGED + '/snake_territories.xml'
            candidate = {'files': {relative: b'<territory-type/>'},
                         'before': {relative: None}, 'sources': {}, 'mission': str(mission)}
            overlays.install(candidate, mission)
            self.assertTrue((mission / relative).exists())
            overlays.rollback(mission)
            self.assertFalse((mission / relative).exists())

    def test_comms_post_uses_antenna_in_former_radar_slot(self):
        compositions = json.loads((overlays.ROOT / 'config/map-overlays/compositions.json').read_text())
        for name, composition in compositions['compositions'].items():
            with self.subTest(composition=name):
                self.assertNotIn('Land_Mil_Radar_Mobile1', {piece['class'] for piece in composition['pieces']})
        pieces = compositions['compositions']['comms-post']['pieces']
        self.assertNotIn('Land_Mil_Radar_Mobile1', {piece['class'] for piece in pieces})
        replacement = next(piece for piece in pieces if (piece['dx'], piece['dz']) == (-6, -3))
        self.assertEqual(replacement['class'], 'StaticObj_Misc_Antenna')
        self.assertEqual(replacement['loot'], 'none')


class BundleApplyRoot(unittest.TestCase):
    def test_loot_boost_is_applied_from_the_bundle_being_applied(self):
        from tools.package import hc_events, loot_boost, travel
        with tempfile.TemporaryDirectory(prefix='hc-synthetic-bundle-') as temporary:
            bundle, mission = Path(temporary) / 'bundle', Path(temporary) / 'mission'
            bundle.mkdir()
            mission.mkdir()
            steps = []
            with mock.patch.object(overlays, 'mission_target', side_effect=lambda m: Path(m)), \
                    mock.patch.object(overlays, 'bundle_candidate', return_value={'diagnostics': []}), \
                    mock.patch.object(overlays, 'install', return_value=None), \
                    mock.patch.object(overlays, 'plan', return_value={'diagnostics': []}), \
                    mock.patch.object(overlays, 'unloaded_default_packs', return_value=[]), \
                    mock.patch.object(overlays, 'apply_stack', side_effect=lambda m, s: steps.extend(s)), \
                    mock.patch.object(travel, 'validate'), mock.patch.object(travel, 'install'), \
                    mock.patch.object(hc_events, 'validate'), mock.patch.object(hc_events, 'install'), \
                    mock.patch.object(loot_boost, 'default_multiplier', return_value=2.5), \
                    mock.patch.object(loot_boost, 'shipped_points', return_value=b'points'), \
                    mock.patch.object(loot_boost, 'install') as install:
                overlays.bundle_apply(bundle, mission, Path(temporary) / 'workshop', [])
                for step in steps:
                    step()
            roots = [call.kwargs.get('root') for call in install.call_args_list]
            self.assertEqual(len(roots), 2)  # the scratch rehearsal and the real mission
            self.assertEqual(roots, [bundle, bundle])
            for call in install.call_args_list:
                self.assertEqual(call.args[1:3], (2.5, b'points'))


class WorldGateTests(unittest.TestCase):
    """Map-agnostic P2-D: a layer authored for another world is skipped with a printed reason."""

    def test_manifest_world(self):
        from tools.package import world
        self.assertEqual(overlays.KNOWN_WORLDS, tuple(sorted(world.WORLDS)))
        self.assertEqual(overlays.LEGACY_WORLD, world.DEFAULT_WORLD)
        for manifest, expected in (({'world': 'enoch'}, 'enoch'), ({'mission': 'dayzOffline.enoch'}, 'enoch'),
                                   ({'mission': 'dayzOffline.chernarusplus'}, 'chernarusplus'),
                                   ({'mission': 'myMission'}, 'chernarusplus'), ({}, 'chernarusplus'),
                                   (None, 'chernarusplus')):
            self.assertEqual(overlays.manifest_world(manifest), expected)
        with self.assertRaisesRegex(ValueError, 'world_unknown=atlantis'):
            overlays.manifest_world({'world': 'atlantis'})

    def test_layer_gate_and_skip_lines(self):
        self.assertEqual(overlays.world_skips('chernarusplus'), [])
        lines = overlays.world_skips('enoch')
        self.assertEqual(len(lines), len(overlays.BUNDLE_LAYERS) - 1)  # 'bundle' is world-neutral
        self.assertIn('overlay_world_mismatch layer=travel overlay_world=chernarusplus manifest_world=enoch: '
                      'skipped, not applied', lines)
        self.assertTrue(overlays.layer_matches('bundle', 'sakhal'))
        self.assertFalse(overlays.layer_matches('map-overlay', 'enoch'))

    def run_apply(self, manifest):
        from tools.package import hc_events, loot_boost, travel
        with tempfile.TemporaryDirectory(prefix='hc-synthetic-bundle-') as temporary:
            bundle, mission = Path(temporary) / 'bundle', Path(temporary) / 'mission'
            bundle.mkdir()
            mission.mkdir()
            if manifest is not None:
                (bundle / 'bundle-manifest.json').write_text(json.dumps(manifest))
            steps, printed = [], []
            with mock.patch.object(overlays, 'mission_target', side_effect=lambda m: Path(m)), \
                    mock.patch.object(overlays, 'bundle_candidate', return_value={'diagnostics': []}) as candidate, \
                    mock.patch.object(overlays, 'install', return_value=None), \
                    mock.patch.object(overlays, 'plan', return_value={'diagnostics': []}) as plan, \
                    mock.patch.object(overlays, 'unloaded_default_packs', return_value=[]), \
                    mock.patch.object(overlays, 'apply_stack', side_effect=lambda m, s: steps.extend(s)), \
                    mock.patch.object(travel, 'validate'), mock.patch.object(travel, 'install') as travel_install, \
                    mock.patch.object(hc_events, 'validate'), mock.patch.object(hc_events, 'install') as events, \
                    mock.patch.object(loot_boost, 'default_multiplier', return_value=2.5), \
                    mock.patch.object(loot_boost, 'shipped_points', return_value=b'points'), \
                    mock.patch.object(loot_boost, 'install') as boost, \
                    mock.patch('builtins.print', side_effect=lambda *a, **k: printed.append(' '.join(map(str, a)))):
                overlays.bundle_apply(bundle, mission, Path(temporary) / 'workshop', [])
                for step in steps:
                    step()
            calls = {'travel': travel_install.call_count, 'hc-events': events.call_count,
                     'loot-boost': boost.call_count, 'optional-packs': plan.call_count,
                     'worlds': {call.args[2] for call in candidate.call_args_list}}
            return len(steps), calls, printed

    def test_mismatching_layers_are_never_applied(self):
        count, calls, printed = self.run_apply({'schema': 1, 'mission': 'dayzOffline.enoch', 'world': 'enoch'})
        self.assertEqual(count, 1)  # only the world-neutral bundle files
        self.assertEqual(calls, {'travel': 0, 'hc-events': 0, 'loot-boost': 0, 'optional-packs': 0,
                                 'worlds': {'enoch'}})
        self.assertEqual(printed, overlays.world_skips('enoch'))

    def test_legacy_bundle_applies_every_layer(self):
        for manifest in (None, {'schema': 1, 'mission': 'dayzOffline.chernarusplus'}):
            count, calls, printed = self.run_apply(manifest)
            self.assertEqual(count, 5)
            self.assertEqual(calls, {'travel': 2, 'hc-events': 2, 'loot-boost': 2, 'optional-packs': 2,
                                     'worlds': {'chernarusplus'}})
            self.assertEqual(printed, [])

    def test_bundle_plan_prints_the_skip_reason(self):
        with tempfile.TemporaryDirectory(prefix='hc-synthetic-bundle-') as temporary:
            bundle = Path(temporary) / 'bundle'
            bundle.mkdir()
            (bundle / 'bundle-manifest.json').write_text(json.dumps({'mission': 'dayzOffline.enoch', 'world': 'enoch'}))
            printed = []
            with mock.patch.object(overlays, 'bundle_candidate',
                                   return_value={'diagnostics': [], 'files': {}, 'patches': {}}) as candidate, \
                    mock.patch('builtins.print', side_effect=lambda *a, **k: printed.append(' '.join(map(str, a)))):
                overlays.main(['bundle-plan', '--bundle', str(bundle), '--mission', str(Path(temporary) / 'm')])
            self.assertEqual(candidate.call_args.args[2], 'enoch')
            for line in overlays.world_skips('enoch'):
                self.assertIn(line, printed)


if __name__ == '__main__':
    unittest.main()
