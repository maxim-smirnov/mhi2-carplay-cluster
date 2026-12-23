#!/usr/bin/env python3
"""The TT tools card against a temporary root: markers, saved logs, on-screen summary."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
CARD = ROOT / 'tools_MoreIncredibleBash_mhi2_tt/mod'


class ToolsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        root = Path(self.tmp.name)
        self.app = root / 'app'
        self.persist = root / 'persist'
        self.persist.mkdir()
        (self.app / 'eso/hmi/lsd/jars').mkdir(parents=True)
        (self.app / 'eso/hmi/lsd/jars/carplay_hook_mhi2_tt.jar').write_bytes(b'jar')
        sbin = self.app / 'armle/usr/sbin'
        sbin.mkdir(parents=True)
        (sbin / 'mm-ipod').write_text('#!/bin/sh\n# carplay-tt mm-ipod wrapper\n')
        (sbin / 'mm-ipod.orig').write_bytes(b'\x7fELF')
        (self.app / 'root/hooks').mkdir(parents=True)
        (self.app / 'root/hooks/maneuver_render').write_bytes(b'r')
        self.logs = root / 'tmp'
        self.logs.mkdir()
        (self.logs / 'carplay_mm_ipod.log').write_text(
            'x\nMU1339 passive iAP2 capture installed at driver+0x1340C\n')
        (self.logs / 'maneuver_render.log').write_text('platform_kd: window "98" 328x181 realized\n')
        (self.logs / 'unrelated_shmem_object').write_text('no')
        self.bin = root / 'bin'
        self.bin.mkdir()
        for name, body in {'mount': 'exit 0', 'sync': 'exit 0', 'on': 'exit 1',
                           'sloginfo': 'echo slog',
                           'pidin': "echo ' 1 mm-ipod.orig -d iap2,config=/x/iap2-rgi.cfg,probe'"}.items():
            (self.bin / name).write_text('#!/bin/sh\n' + body + '\n')
            (self.bin / name).chmod(0o755)
        apps = self.app / 'eso/bin/apps'
        apps.mkdir(parents=True)
        (apps / 'dmdt').write_text('#!/bin/sh\necho "dmdt $*"\n')
        (apps / 'dmdt').chmod(0o755)
        self.etc = root / 'etc'
        (self.etc / 'mm').mkdir(parents=True)
        (self.etc / 'mm/iap2.cfg').write_text('[accessory]\n')
        (self.etc / 'eso/production').mkdir(parents=True)
        (self.etc / 'eso/production/displaymanager.json').write_text('{}')
        self.card = root / 'card'
        (self.card / 'mod').mkdir(parents=True)
        text = (CARD / 'custom.sh').read_text().replace('/mnt/app', str(self.app))
        text = text.replace('/mnt/persist', str(self.persist))
        text = text.replace('SRC=/tmp', f'SRC={self.logs}')
        text = text.replace('ETC=/mnt/system/etc', f'ETC={self.etc}')
        text = text.replace('PATH=/proc/boot:', f'PATH={self.bin}:/proc/boot:')
        self.script = self.card / 'mod/custom.sh'
        self.script.write_text(text)

    def run_card(self, markers=None, shell='sh'):
        if markers is not None:
            (self.card / 'mod/markers.txt').write_text(markers)
        result = subprocess.run([shell, str(self.script)], text=True, capture_output=True,
                                timeout=20)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stdout

    def test_markers_logs_and_summary(self):
        (self.app / 'carplay_verbose').touch()
        out = self.run_card('# comment\n+carplay_tt_rgi\n-carplay_verbose\n+evil\n'
                            '+../escape\n*carplay_tt_norgi\n+carplay_tt_keys\n+carplay_tt_cursor\n'
                            '+carplay_tt_cover\n+carplay_tt_calls\n+carplay_tt_siri\n'
                            '+carplay_tt_wireless\n')
        self.assertTrue((self.persist / 'carplay_tt' / 'carplay_tt_cursor').exists())
        self.assertTrue((self.persist / 'carplay_tt' / 'carplay_tt_cover').exists())
        self.assertTrue((self.persist / 'carplay_tt' / 'carplay_tt_calls').exists())
        self.assertTrue((self.persist / 'carplay_tt' / 'carplay_tt_siri').exists())
        self.assertTrue((self.persist / 'carplay_tt' / 'carplay_tt_wireless').exists())
        self.assertTrue((self.persist / 'carplay_tt' / 'carplay_tt_rgi').exists())
        self.assertTrue((self.persist / 'carplay_tt' / 'carplay_tt_keys').exists())
        self.assertFalse((self.app / 'carplay_verbose').exists())
        self.assertFalse((self.app / 'evil').exists())
        self.assertFalse((self.app.parent / 'escape').exists())
        self.assertFalse((self.app / 'carplay_tt_norgi').exists())
        self.assertEqual(out.count('skipped unknown line'), 3)
        self.assertFalse((self.app / 'carplay_tt_rgi').exists())
        self.run_card('-carplay_tt_keys\n')
        self.assertFalse((self.persist / 'carplay_tt/carplay_tt_keys').exists())

        saved = self.card / 'tt_logs/001'
        self.assertEqual((saved / 'tmp/carplay_mm_ipod.log').read_text(),
                         (self.logs / 'carplay_mm_ipod.log').read_text())
        self.assertTrue((saved / 'tmp/maneuver_render.log').exists())
        self.assertFalse((saved / 'tmp/unrelated_shmem_object').exists())
        self.assertIn('slog', (saved / 'sloginfo.txt').read_text())
        self.assertEqual((saved / 'dmdt_gd.txt').read_text(), 'dmdt gd\n')
        self.assertEqual((saved / 'dmdt_ts.txt').read_text(), f'dmdt ts 0 {saved}/screen0\n')
        self.assertTrue((saved / 'config/iap2.cfg').exists())
        self.assertTrue((saved / 'config/displaymanager.json').exists())
        self.assertIn('ipod node:', out)

        self.assertIn('mm-ipod:   wrapper (mm-ipod.orig: yes)', out)
        self.assertIn('capture:   no  renderer: yes', out)
        self.assertIn('markers:   carplay_tt_rgi', out)
        self.assertIn('config:    /x/iap2-rgi.cfg', out)
        self.assertIn('> MU1339 passive iAP2 capture installed', out)
        self.assertIn('> platform_kd: window "98" 328x181 realized', out)
        self.assertIn('DONE: saved to', out)

    def test_numbering_and_ksh(self):
        for shell in ('sh', 'ksh'):
            self.run_card(shell=shell)
        self.assertTrue((self.card / 'tt_logs/002').is_dir())
        (self.card / 'tt_logs/009').mkdir()   # octal trap
        self.run_card()
        self.assertTrue((self.card / 'tt_logs/010').is_dir())


if __name__ == '__main__':
    unittest.main()
