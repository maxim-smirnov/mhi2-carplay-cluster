#!/usr/bin/env python3
"""The TT card packager, on stand-in build outputs (SKIP_BUILD, temp BUILD_DIR)."""
from pathlib import Path
import hashlib
import os
import subprocess
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[1]
WIRELESS = ('wireless-daemon', 'wireless_autoconf', 'btstack_graft.bin', 'btstack_graft.json',
            'libcarplay_receiver.so')


class PackageTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.build = Path(self.tmp.name)
        (self.build / 'mhi2_tt').mkdir()
        (self.build / 'carplay_hook_mhi2_tt.jar').write_bytes(b'jar')
        (self.build / 'mhi2_tt/libcarplay_iap2_capture.so').write_bytes(b'lib')
        (self.build / 'mhi2_tt/maneuver_render').write_bytes(b'renderer')
        (self.build / 'mhi2_tt/touch_cursor').write_bytes(b'cursor')
        for name in WIRELESS:
            (self.build / 'mhi2_tt' / name).write_bytes(name.encode())

    def package(self, **extra):
        env = dict(os.environ, SKIP_BUILD='1', BUILD_DIR=str(self.build), **extra)
        for name in ('NO_CAPTURE', 'NO_RENDERER', 'NO_WIRELESS'):
            if name not in extra:
                env.pop(name, None)
        return subprocess.run(['bash', str(ROOT / 'scripts/prepare_mhi2_tt_install.sh')],
                              env=env, text=True, capture_output=True, timeout=60)

    def test_cards(self):
        result = self.package()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        with zipfile.ZipFile(self.build / 'install_mhi2_tt.zip') as z:
            names = set(z.namelist())
            sums = z.read('mod/carplay/SHA256SUMS').decode()
            renderer = z.read('mod/carplay/maneuver_render')
        self.assertEqual(names, {
            'mod/custom.sh', 'mod/command.sh', 'mod/mm-ipod-wrapper.sh',
            'mod/carplay/carplay_hook_mhi2_tt.jar', 'mod/carplay/libcarplay_iap2_capture.so',
            'mod/carplay/maneuver_render', 'mod/carplay/flag_atlas.rgba',
            'mod/carplay/touch_cursor', 'mod/btstack-wrapper.sh', 'mod/dio-wrapper.sh',
            'mod/wireless-start.sh', 'mod/wireless-firewall.sed', 'mod/carplay/wireless_install.py',
            'mod/carplay/btstack_patcher.py', *(f'mod/carplay/{name}' for name in WIRELESS),
            'mod/carplay/VERSION', 'mod/carplay/SHA256SUMS'})
        self.assertEqual(renderer, b'renderer')
        self.assertIn(f'{hashlib.sha256(b"renderer").hexdigest()}  maneuver_render', sums)
        self.assertEqual(len(sums.splitlines()), 13)
        card = ROOT / 'install_MoreIncredibleBash_mhi2_tt/mod/custom.sh'
        self.assertEqual((self.build / 'install_mhi2_tt/mod/custom.sh').read_bytes(),
                         card.read_bytes())
        with zipfile.ZipFile(self.build / 'uninstall_mhi2_tt.zip') as z:
            self.assertEqual(set(z.namelist()), {'mod/custom.sh', 'mod/command.sh'})
        with zipfile.ZipFile(self.build / 'tools_mhi2_tt.zip') as z:
            self.assertEqual(set(z.namelist()),
                             {'mod/custom.sh', 'mod/command.sh', 'mod/markers.txt'})
        with zipfile.ZipFile(self.build / 'card_mhi2_tt.zip') as z:
            one = set(z.namelist())
        self.assertEqual({n for n in one if n.startswith('mod/install/')},
                         {n.replace('mod/', 'mod/install/', 1) for n in names})
        self.assertLessEqual({'README.txt', 'mod/custom.sh', 'mod/command.sh', 'mod/action.txt',
                              'mod/tools/custom.sh', 'mod/uninstall/custom.sh',
                              'rescue/Swdlautorun.txt', 'rescue/Launcher/stuff.sh'}, one)

    def test_parts_left_out(self):
        result = self.package(NO_CAPTURE='1', NO_RENDERER='1', NO_WIRELESS='1')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        carplay = {p.name for p in (self.build / 'install_mhi2_tt/mod/carplay').iterdir()}
        self.assertEqual(carplay, {'carplay_hook_mhi2_tt.jar', 'VERSION', 'SHA256SUMS'})

    def test_missing_output_fails(self):
        for name in ('wireless-daemon', 'touch_cursor', 'maneuver_render'):
            (self.build / 'mhi2_tt' / name).unlink()
            result = self.package()
            self.assertNotEqual(result.returncode, 0)
            self.assertIn(name, result.stderr)
            self.assertFalse((self.build / 'install_mhi2_tt.zip').exists())


if __name__ == '__main__':
    unittest.main()
