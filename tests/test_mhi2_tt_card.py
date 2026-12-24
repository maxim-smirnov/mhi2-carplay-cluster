#!/usr/bin/env python3
"""The single TT card: what each run decides to do, with stand-ins for its three parts."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'card_MoreIncredibleBash_mhi2_tt/mod'


class CardTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.app = self.root / 'app'
        self.jar = self.app / 'eso/hmi/lsd/jars/carplay_hook_mhi2_tt.jar'
        self.jar.parent.mkdir(parents=True)
        self.stamp = self.root / 'persist/carplay_tt/installed'
        self.stamp.parent.parent.mkdir()
        (self.root / 'tmp').mkdir()
        self.originals = {'app/armle/usr/sbin/mm-ipod': b'\x7fELF ipod',
                          'app/eso/bin/apps/btstack': b'\x7fELF bt',
                          'app/eso/bin/apps/dio_manager': b'\x7fELF dio',
                          'system/etc/pf.conf': b'block\n', 'system/etc/pf.mlan0.conf': b'block 2\n'}
        for name, data in self.originals.items():
            (self.root / name).parent.mkdir(parents=True, exist_ok=True)
            (self.root / name).write_bytes(data)
        self.calls = self.root / 'calls'
        self.mod = self.root / 'card/mod'
        shutil.copytree(SOURCE, self.mod)
        text = (SOURCE / 'custom.sh').read_text()
        for old, new in (('/mnt/app', self.app), ('/mnt/system', self.root / 'system'), ('/mnt/persist', self.root / 'persist'),
                         ('LOG=/tmp', f'LOG={self.root}/tmp'),
                         ('PATH=/proc/boot:', f'PATH={self.root}/bin:/proc/boot:')):
            self.assertIn(old, text)
            text = text.replace(old, str(new))
        (self.mod / 'custom.sh').write_text(text)
        (self.root / 'bin').mkdir()
        for name in ('mount', 'sync'):
            (self.root / 'bin' / name).write_text('#!/bin/sh\nexit 0\n')
            (self.root / 'bin' / name).chmod(0o755)
        note = f'echo %s >> "{self.calls}"\n'
        self.part('tools', note % 'tools' + 'echo "SUMMARY card=$CARPLAY_CARD"\n')
        self.part('install', note % 'install' + f'echo installing; : > "{self.jar}"\n')
        self.part('uninstall', note % 'uninstall' +
                  f'rm -rf "{self.jar}" "{self.stamp.parent}"\n')
        (self.mod / 'install/carplay').mkdir()
        self.version('one')

    def part(self, name, body):
        (self.mod / name).mkdir(exist_ok=True)
        (self.mod / name / 'custom.sh').write_text(body)

    def version(self, text):
        (self.mod / 'install/carplay/VERSION').write_text(text + ' 2026\n')

    def run_card(self, code=0, action=None, start='custom.sh'):
        if action is not None:
            (self.mod / 'action.txt').write_text(action)
        self.calls.write_text('')
        result = subprocess.run(['ksh', str(self.mod / start)], text=True,
                                capture_output=True, timeout=10)
        self.assertEqual(result.returncode, code, result.stdout + result.stderr)
        return self.calls.read_text().split(), result.stdout

    def test_installs_once_then_saves_logs(self):
        calls, out = self.run_card(start='command.sh')
        self.assertEqual(calls, ['tools', 'install', 'tools'])
        self.assertIn('INSTALLED', out)
        self.assertEqual(out.count('SUMMARY'), 1)
        self.assertIn(f'card={self.root / "card"}'.replace('/private', ''),
                      out.replace('/private', ''))
        self.assertTrue((self.app / 'carplay_verbose').exists())
        self.assertIn('installing', (self.root / 'tmp/carplay_tt_install.log').read_text())
        self.assertEqual(self.run_card()[0], ['tools'])
        self.version('two')
        self.assertEqual(self.run_card()[0], ['tools', 'install', 'tools'])

    def test_failed_install_is_tried_again(self):
        self.part('install', 'echo "FAILED: why"; exit 1\n')
        for _ in range(2):
            calls, out = self.run_card(code=1)
            self.assertEqual(calls, ['tools', 'tools'])
            self.assertIn('FAILED: why', out)
            self.assertNotIn('INSTALLED', out)
            self.assertFalse(self.stamp.exists())

    def test_installs_again_when_wireless_was_left_out(self):
        self.part('install', 'echo "note: no M.I.B. micropython on the card; left out"\n'
                             f'echo install >> "{self.calls}"\n')
        for _ in range(2):
            self.assertEqual(self.run_card()[0], ['tools', 'install', 'tools'])

    def test_no_reinstall_by_itself_after_the_rescue_card(self):
        self.run_card()
        self.jar.unlink()
        calls, out = self.run_card()
        self.assertEqual(calls, ['tools'])
        self.assertIn('jar was removed', out)
        self.assertEqual(self.run_card(action='install\r\n')[0], ['tools', 'install', 'tools'])

    def test_uninstall(self):
        self.run_card()
        (self.app / 'carplay_tt_nocapture').touch()
        self.assertEqual(self.run_card(action='uninstall')[0], ['tools', 'uninstall'])
        self.assertEqual(sorted(p.name for p in self.app.iterdir()), ['armle', 'eso'])
        self.assertFalse(self.stamp.exists())

    def backup(self):
        return {p.name: p.read_bytes() for p in (self.root / 'card/backup').iterdir()}

    def wrap(self):
        """What an install leaves: the wrappers, the kept programs, the marked lines."""
        kept = self.app / 'root/hooks/wireless/stock'
        kept.mkdir(parents=True)
        ipod = self.app / 'armle/usr/sbin/mm-ipod'
        ipod.rename(ipod.with_name('mm-ipod.orig'))
        ipod.write_text('# carplay-tt mm-ipod wrapper\n')
        for name in ('btstack', 'dio_manager'):
            path = self.app / 'eso/bin/apps' / name
            path.rename(kept / name)
            path.write_text(f'# carplay-tt {name} wrapper\n')
        with (self.root / 'system/etc/pf.conf').open('a') as f:
            f.write('pass # carplay-tt\n')
        return kept

    def test_backup_of_the_originals(self):
        want = {Path(name).name: data for name, data in self.originals.items()}
        self.run_card()
        self.assertEqual(self.backup(), want)
        # Installed already: a new card still gets the stock files, not ours.
        shutil.rmtree(self.root / 'card/backup')
        self.wrap()
        self.version('two')
        self.run_card()
        self.assertEqual(self.backup(), want)

    def test_backup_is_never_replaced(self):
        self.run_card()
        (self.app / 'eso/bin/apps/btstack').write_bytes(b'something else')
        self.version('two')
        self.run_card()
        self.assertEqual(self.backup()['btstack'], b'\x7fELF bt')

    def test_repairs_what_another_tool_undid(self):
        self.run_card()
        self.wrap()
        firewall = [self.root / 'system/etc' / n for n in ('pf.conf', 'pf.mlan0.conf')]
        for path in firewall:
            path.write_text('block\npass # carplay-tt\n')
        self.assertEqual(self.run_card()[0], ['tools'])
        firewall[1].write_text('block\n')
        calls, out = self.run_card()
        self.assertEqual(calls, ['tools', 'install', 'tools'])
        self.assertIn('pf.mlan0.conf', out)
        firewall[1].write_text('block\npass # carplay-tt\n')
        self.jar.with_name('NavActiveIgnore.jar').touch()
        self.assertIn('NavActiveIgnore.jar', self.run_card()[1])

    def test_no_install_without_a_backup(self):
        (self.root / 'card/backup').write_text('a file in the way')
        calls, out = self.run_card(code=1)
        self.assertEqual(calls, [])
        self.assertIn('nothing was installed', out)

    def test_uninstall_takes_a_lost_original_from_the_card(self):
        self.run_card()
        kept = self.wrap()
        (kept / 'btstack').unlink()
        self.part('uninstall', '')
        self.run_card(action='uninstall')
        self.assertEqual((kept / 'btstack').read_bytes(), b'\x7fELF bt')
        self.assertEqual((kept / 'dio_manager').read_bytes(), b'\x7fELF dio')

    def test_rescue_puts_the_programs_back(self):
        self.jar.write_bytes(b'jar')
        self.wrap()
        text = (ROOT / 'rescue_MoreIncredibleBash_mhi2_tt/Launcher/stuff.sh').read_text()
        text = text[text.index('# CarPlay TT rescue:'):text.index('echo -ne "\\n--- Load PNG')]
        text = text.replace('/net/mmx', '').replace('/mnt/app', str(self.app))
        (self.root / 'bin/on').write_text('#!/bin/sh\nshift 2\nexec "$@"\n')
        (self.root / 'bin/on').chmod(0o755)
        script = self.root / 'rescue.sh'
        script.write_text(f'PATH={self.root}/bin:$PATH TEE=tee LOG=/dev/null\n' + text)
        subprocess.run(['ksh', str(script)], check=True, capture_output=True, timeout=10)
        self.assertFalse(self.jar.exists())
        for name, data in self.originals.items():
            if name.startswith('app/'):
                self.assertEqual((self.root / name).read_bytes(), data, name)

    def test_bad_action_or_incomplete_card_does_nothing(self):
        self.assertEqual(self.run_card(code=1, action='instal')[0], [])
        (self.mod / 'install/carplay/VERSION').unlink()
        self.assertEqual(self.run_card(code=1, action='auto')[0], [])


if __name__ == '__main__':
    unittest.main()
