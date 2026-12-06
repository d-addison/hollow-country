"""World selection for the offline site generator; no native qualification."""
import contextlib
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tools.package import ai_patrols as patrols


class PatrolWorldTests(unittest.TestCase):
    def test_explicit_legacy_keeps_output_and_receipt(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            pos, proto, out = (root / name for name in ('pos.xml', 'proto.xml', 'sites.json'))
            pos.write_text('<map><group name="Land_House_Test" pos="100 0 200"/></map>')
            proto.write_text('<map/>')
            argv = ['--mapgrouppos', str(pos), '--mapgroupproto', str(proto), '--out', str(out)]
            receipts, outputs = [], []
            with patch.object(patrols, 'SITE_SPEC', {}):
                for extra in ([], ['--world', 'chernarusplus']):
                    receipt = io.StringIO()
                    with contextlib.redirect_stdout(receipt):
                        self.assertEqual(patrols.main_sites(argv + extra), 0)
                    receipts.append(receipt.getvalue())
                    outputs.append(out.read_bytes())
            self.assertEqual(outputs[0], outputs[1])
            self.assertEqual(receipts[0], receipts[1])
            self.assertEqual(json.loads(outputs[0])['WorldName'], 'chernarusplus')

    def test_missing_roads_refuses_before_read_or_write(self):
        with tempfile.TemporaryDirectory() as temporary:
            out = Path(temporary) / 'sites.json'
            receipt = io.StringIO()
            with contextlib.redirect_stdout(receipt):
                self.assertEqual(patrols.main_sites(['--world', 'enoch', '--out', str(out)]), 2)
            self.assertIn('world_roads_missing=enoch', receipt.getvalue())
            self.assertFalse(out.exists())


if __name__ == '__main__':
    unittest.main()
