"""Host calibration helpers; synthetic metadata is never engine placement evidence."""
import unittest
from types import SimpleNamespace
from unittest.mock import patch

from tools.package import shelf_fit


class ShelfFit(unittest.TestCase):
    def test_threshold_and_unknowns(self):
        self.assertEqual(shelf_fit.classify(2, [.2] * 100)['reason'], 'below_threshold')
        self.assertEqual(shelf_fit.classify(.2, [.1] * 7 + [.2] * 3)['reason'], 'fits')
        self.assertEqual(shelf_fit.classify(.2, [.1] * 7004 + [.2] * 2996)['fit_share'], .299)
        self.assertEqual(shelf_fit.classify(None, [.2])['reason'], 'bounds_unknown')
        self.assertEqual(shelf_fit.classify(.1, [])['reason'], 'no_shelf_points')

    def test_unreadable_or_no_lod_model_is_unknown(self):
        models = shelf_fit.Models([])
        models.classes['tool'] = {'model': 'tool.p3d'}
        models.members['tool.p3d'] = (None, None, 'tool.p3d')
        for raw in (b'unreadable', b'ODOL' + b'8\0\0\0' + b'\0' * 20):
            models.cache.clear()
            with patch.object(shelf_fit.pbo, 'read_member', return_value=raw):
                self.assertIsNone(models.longest('Tool'))

    def _models(self):
        models = shelf_fit.Models([])
        models.classes['gun'] = {'model': 'gun.p3d'}
        models.members['gun.p3d'] = (None, None, 'gun.p3d')
        return models

    def test_shorter_lod_box_wins_then_visual_fallback(self):
        header = SimpleNamespace(resolutions=[0.0, 9999999827968.0, 999999986991104.0],
                                 lod_starts=[0, 1, 2], lod_ends=[1, 2, 3])
        sizes = {0: 2.06, 1: .19}
        for geometry, expected in ((.19, (.19, 'geometry')), (None, (2.06, 'visual')), (3.5, (2.06, 'visual'))):
            sizes[1] = geometry
            models = self._models()
            with patch.object(shelf_fit.pbo, 'read_member', return_value=b''), \
                    patch.object(shelf_fit.odol56, 'read_header', return_value=header), \
                    patch.object(models, '_lod_longest', side_effect=lambda d, m, i: sizes.get(i)):
                self.assertEqual(models.measure('Gun'), expected)

    def test_missing_model_is_unmeasured(self):
        models = shelf_fit.Models([])
        self.assertEqual(models.measure('Nothing'), (None, 'none'))

    def test_long_gun_rule_is_explicit(self):
        models = shelf_fit.Models([])
        models.classes.update({'rifle_base': {'parent': 'riflecore'}, 'ak': {'parent': 'rifle_base'},
                               'ak_black': {'parent': 'ak'}, 'glock': {'parent': 'pistol_base'}})
        self.assertTrue(models.is_long_gun('AK_Black'))
        self.assertFalse(models.is_long_gun('Glock'))
        row, detail = shelf_fit.decide(.3, 'geometry', [1.0] * 10, True)
        self.assertEqual((row['reason'], row['fit_share'], detail), ('below_threshold', 0.0, 'long_gun_rule'))
        row, detail = shelf_fit.decide(None, 'none', [1.0], True)
        self.assertEqual((row['reason'], detail), ('bounds_unknown', 'long_gun_rule'))
        self.assertEqual(shelf_fit.decide(.3, 'geometry', [1.0] * 10, False)[1], 'fits')
        self.assertEqual(shelf_fit.decide(2, 'geometry', [1.0] * 10, False)[1], 'too_long')
        self.assertEqual(shelf_fit.decide(None, 'none', [1.0], False)[1], 'unmeasured')
        self.assertEqual(shelf_fit.decide(.3, 'geometry', [], True)[0]['reason'], 'no_shelf_points')

    def test_authored_tags_restore_only_native_tags(self):
        import xml.etree.ElementTree as ET
        from tools.package import economy
        rows = ET.fromstring('<types>' + ''.join(
            '<type name="%s"><nominal>8</nominal><min>3</min><category name="tools"/>'
            '<tag name="shelves"/><usage name="Farm"/></type>' % name
            for name in ('Absent', 'Floor', 'NativeShelf', 'Fits', 'Missing')) + '</types>')
        stock = economy._unique(ET.fromstring('<types><type name="Floor"><tag name="floor"/></type>'
            '<type name="NativeShelf"><tag name="shelves"/></type></types>'))
        before = {r.get('name'): economy._retained(r, {'tag'}) for r in rows}
        evidence = {'classes': {'Absent': shelf_fit.classify(2, [.2]),
                               'Fits': shelf_fit.classify(.1, [.2])}}
        self.assertEqual(economy.authored_shelf_tags(rows, stock, evidence), ['Absent', 'Floor', 'Missing'])
        self.assertEqual([[n.get('name') for n in r.findall('tag')] for r in rows],
                         [[], ['floor'], ['shelves'], ['shelves'], []])
        self.assertEqual(before, {r.get('name'): economy._retained(r, {'tag'}) for r in rows})
        self.assertEqual(economy.authored_shelf_tags(rows, stock, evidence), [])

    def test_encoding_is_deterministic(self):
        doc = dict(schema=1, kind=shelf_fit.floor.SHELF_FIT_KIND, threshold=.3,
                   classes={'Tool': shelf_fit.classify(.1, [.2])})
        self.assertEqual(shelf_fit.encode(doc), shelf_fit.encode(dict(reversed(list(doc.items())))))


if __name__ == '__main__':
    unittest.main()
