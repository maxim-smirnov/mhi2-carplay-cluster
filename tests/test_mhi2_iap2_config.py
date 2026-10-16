#!/usr/bin/env python3
"""Preservation and validation of iAP2 configuration edits."""
import importlib.util
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]


def module(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'scripts' / f'{name}.py')
    loaded = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(loaded)
    return loaded


prepare = module('prepare_mhi2_iap2_config').prepare


class ConfigTest(unittest.TestCase):
    def test_existing_ids_and_other_sections_survive(self):
        source = ('# saved\r\n[ident]\r\nrecvmsgs=0x5001,0x5201\r\n'
                  'sendmsgs=0x5000\r\n[location]\r\nenable=yes\r\n')
        result = prepare(source)
        self.assertIn('recvmsgs=0x5001,0x5201,0x5202,0x5204\r\n', result)
        self.assertIn('sendmsgs=0x5000,0x5200,0x5203\r\n', result)
        self.assertTrue(result.endswith('[location]\r\nenable=yes\r\n'))
        self.assertEqual(prepare(result), result)

    def test_absent_section_and_unterminated_line(self):
        for source in ('[accessory]\nname=Audi', '[ident]\nname=Audi'):
            result = prepare(source)
            self.assertIn('name=Audi\n', result)
            self.assertEqual(result.count('[ident]'), 1)
            self.assertIn('recvmsgs=0x5201,0x5202,0x5204\n', result)
            self.assertEqual(prepare(result), result)

    def test_ambiguous_or_oversized_input_is_rejected(self):
        for source in ('[ident]\n[ident]\n', '[ident]\nrecvmsgs=0x1\nrecvmsgs=0x2',
                       '[ident]\nsendmsgs=123', '[ident]\nrecvmsgs=0x1 # note',
                       '[ident]\nrecvmsgs=' + ','.join(hex(i) for i in range(65))):
            with self.subTest(source=source), self.assertRaises(ValueError):
                prepare(source)


if __name__ == '__main__':
    unittest.main()
