#!/usr/bin/env python3
"""Exercise the TT card scripts against a temporary root and fake E2P reader."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class InstallerTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.app = self.root / 'app'
        self.jars = self.app / 'eso/hmi/lsd/jars'
        self.jars.mkdir(parents=True)
        self.card = self.root / 'mod'
        (self.card / 'carplay').mkdir(parents=True)
        self.payload = self.card / 'carplay/carplay_hook_mhi2_tt.jar'
        self.payload.write_bytes(b'new jar')
        self.dest = self.jars / self.payload.name
        self.dest.write_bytes(b'previous jar')
        self.conflict = self.jars / 'carplay_hook.jar'
        self.conflict.write_bytes(b'conflict')
        self.bin = self.root / 'bin'
        self.bin.mkdir()
        self.command('mount', 'exit "${FAIL_MOUNT:-0}"')
        self.command('sync', 'exit 0')
        self.command('sleep', 'exec /bin/sleep 0.01')
        self.command('e2p', "printf '%s\\n' \"$E2P_BYTES\"")
        self.env = dict(os.environ, E2P_READ=str(self.bin / 'e2p'))

    def command(self, name, body):
        path = self.bin / name
        path.write_text('#!/bin/sh\n' + body + '\n')
        path.chmod(0o755)

    def run_card(self, train='MHI2_ER_AU43x_P5098', uninstall=False):
        source = ROOT / ('uninstall_MoreIncredibleBash_mhi2_tt' if uninstall else
                         'install_MoreIncredibleBash_mhi2_tt') / 'mod/custom.sh'
        # Redirect only external paths; execute the actual decision/copy logic.
        text = source.read_text().replace('/mnt/app', str(self.app))
        text = text.replace('/tmp/carplay_e2p', str(self.root / 'e2p'))
        text = text.replace('PATH=/proc/boot:', f'PATH={self.bin}:/proc/boot:')
        script = self.card / 'custom.sh'
        script.write_text(text)
        self.env['E2P_BYTES'] = '0x3A0 ' + train.encode().hex()
        return subprocess.run(['bash', str(script)], env=self.env,
                              text=True, capture_output=True, timeout=10)

    def test_install_and_uninstall(self):
        result = self.run_card()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(self.dest.read_bytes(), b'new jar')
        self.assertFalse(self.conflict.exists())
        result = self.run_card(uninstall=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertFalse(self.dest.exists())

    def test_other_platforms_leave_jars_untouched(self):
        for train in ('MHI2Q_ER_AU43x_P5098', 'MHI2_ER_AU37x_P5089', ''):
            with self.subTest(train=train):
                result = self.run_card(train)
                self.assertNotEqual(result.returncode, 0)
                self.assertEqual(self.dest.read_bytes(), b'previous jar')
                self.assertTrue(self.conflict.exists())

    def test_missing_payload_leaves_jars_untouched(self):
        self.payload.unlink()
        self.assertNotEqual(self.run_card().returncode, 0)
        self.assertTrue(self.conflict.exists())
        self.assertEqual(self.dest.read_bytes(), b'previous jar')

    def test_remount_failure_leaves_jars_untouched(self):
        self.env['FAIL_MOUNT'] = '1'
        for uninstall in (False, True):
            with self.subTest(uninstall=uninstall):
                self.assertNotEqual(self.run_card(uninstall=uninstall).returncode, 0)
                self.assertEqual(self.dest.read_bytes(), b'previous jar')
                self.assertTrue(self.conflict.exists())

    def test_copy_failure_keeps_conflicting_jar(self):
        self.command('cp', 'exit 1')
        self.assertNotEqual(self.run_card().returncode, 0)
        self.assertTrue(self.conflict.exists())
        self.assertEqual(self.dest.read_bytes(), b'previous jar')
        self.assertFalse(list(self.jars.glob('*.carplay-new.*')))

    def test_remove_failure_does_not_report_success(self):
        self.command('rm', 'exit 1')
        for uninstall in (False, True):
            with self.subTest(uninstall=uninstall):
                result = self.run_card(uninstall=uninstall)
                self.assertNotEqual(result.returncode, 0)
                self.assertNotIn('DONE', result.stdout)
                self.assertEqual(self.dest.read_bytes(), b'previous jar')


if __name__ == '__main__':
    unittest.main()
