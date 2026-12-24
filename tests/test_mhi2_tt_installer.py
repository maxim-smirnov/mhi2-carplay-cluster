#!/usr/bin/env python3
"""Exercise the TT card scripts against a temporary root and fake E2P reader."""
from pathlib import Path
import json
import os
import re
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from prepare_mhi2_iap2_config import prepare  # noqa: E402

WRAPPER = ROOT / 'install_MoreIncredibleBash_mhi2_tt/mod/mm-ipod-wrapper.sh'
STOCK_CFG = ('[accessory]\nname=AUDI MMI\n\n[transport]\nid=1234\n[location]\n'
             ';types=GPGGA,GPRMC,GPGSV\ntypes=GPGGA,GPRMC\n[power]\ntypes=BatteryChargeLevel\n')
BT_WRAPPER = WRAPPER.with_name('btstack-wrapper.sh')
START = WRAPPER.with_name('wireless-start.sh')
DIO_WRAPPER = WRAPPER.with_name('dio-wrapper.sh')
FIREWALL = WRAPPER.with_name('wireless-firewall.sed')
ELF = b'\x7fELF stock mm-ipod'
BTSTACK = b'\x7fELF stock btstack'
DIO = b'\x7fELF stock dio_manager'
PF = ('pass in quick on $wlan_if from any to 239.255.255.0/24 allow-opts\n'
      'block in quick on $wlan_if from any to ($wlan_if)\n'
      'pass out quick on $wlan_if all keep state allow-opts\n')
# Stands in for M.I.B.'s MicroPython running btstack_patcher.py and wireless_install.py.
PATCHER = '''[ "${BT_LAYOUT:-0}" = 0 ] || exit $BT_LAYOUT
case $4 in
check) exit 0 ;;
check-airplay) [ -z "${AIRPLAY_OTHER:-}" ] || exit 4; echo profile > "$6" ;;
patch) [ -z "${FAIL_PATCH:-}" ] || exit 1; { cat "$6"; echo grafted; } > "$7" ;;
esac'''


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
        self.cached = self.root / 'CachedTrain.txt'
        self.env = dict(os.environ, E2P_READ=str(self.bin / 'e2p'),
                        CACHED_TRAIN=str(self.cached))
        self.env.pop('IGNORE_CONFLICTS', None)
        self.off = self.jars / 'carplay_hook.jar.carplay-off'
        self.sbin = self.app / 'armle/usr/sbin'
        self.sbin.mkdir(parents=True)
        self.ipod = self.sbin / 'mm-ipod'
        self.ipod.write_bytes(ELF)
        self.orig = self.sbin / 'mm-ipod.orig'
        self.hooks = self.app / 'root/hooks'
        self.stock_cfg = self.root / 'iap2.cfg'
        self.stock_cfg.write_text(STOCK_CFG)
        self.env['STOCK_IAP2'] = str(self.stock_cfg)
        (self.card / 'mm-ipod-wrapper.sh').write_bytes(WRAPPER.read_bytes())
        self.btstack = self.app / 'eso/bin/apps/btstack'
        self.btstack.parent.mkdir(parents=True)
        self.btstack.write_bytes(BTSTACK)
        self.wireless = self.hooks / 'wireless'
        self.dio = self.btstack.with_name('dio_manager')
        self.dio.write_bytes(DIO)
        self.etc = self.root / 'system/etc'
        self.etc.mkdir(parents=True)
        for name in ('pf.conf', 'pf.mlan0.conf'):
            (self.etc / name).write_text(PF)

    def assert_wireless_removed(self):
        self.assertEqual(self.btstack.read_bytes(), BTSTACK)
        self.assertEqual(self.dio.read_bytes(), DIO)
        self.assertFalse(self.wireless.exists())
        self.assertFalse((self.hooks / 'airplay210.profile').exists())
        self.assertEqual({p.name: p.read_text() for p in self.etc.iterdir()},
                         {'pf.conf': PF, 'pf.mlan0.conf': PF})

    def add_wireless(self):
        for name in ('wireless-daemon', 'wireless_autoconf', 'btstack_graft.bin',
                     'btstack_graft.json', 'btstack_patcher.py', 'libcarplay_receiver.so',
                     'wireless_install.py'):
            (self.card / 'carplay' / name).write_bytes(name.encode())
        for path in (BT_WRAPPER, START, DIO_WRAPPER, FIREWALL):
            (self.card / path.name).write_bytes(path.read_bytes())
        self.command('micropython', PATCHER)
        self.env['CARPLAY_MICROPYTHON'] = str(self.bin / 'micropython')

    def command(self, name, body):
        path = self.bin / name
        path.write_text('#!/bin/sh\n' + body + '\n')
        path.chmod(0o755)

    def run_card(self, train='MHI2_ER_AU43x_P5098', uninstall=False, action=None):
        source = ROOT / ('uninstall_MoreIncredibleBash_mhi2_tt' if uninstall else
                         'install_MoreIncredibleBash_mhi2_tt') / 'mod/custom.sh'
        # Redirect only external paths; execute the actual decision/copy logic.
        text = source.read_text().replace('/mnt/app', str(self.app))
        text = text.replace('/mnt/persist', str(self.root / 'persist'))
        text = text.replace('/mnt/system', str(self.root / 'system'))
        text = text.replace('/tmp/carplay_e2p', str(self.root / 'e2p'))
        text = text.replace('PATH=/proc/boot:', f'PATH={self.bin}:/proc/boot:')
        script = self.card / 'custom.sh'
        script.write_text(text)
        self.env['E2P_BYTES'] = '0x3A0 ' + train.encode().hex()
        # The unit's /bin/sh is a ksh; the scripts use its print builtin.
        return subprocess.run(['ksh', str(script)] + ([action] if action else []), env=self.env,
                              text=True, capture_output=True, timeout=10)

    def test_no_printf_in_unit_scripts(self):
        # The unit has no printf: no ksh builtin and no binary on any PATH.
        for card in ('card', 'install', 'uninstall', 'tools', 'rescue'):
            for path in (ROOT / f'{card}_MoreIncredibleBash_mhi2_tt').rglob('*.sh'):
                for number, line in enumerate(path.read_text().splitlines(), 1):
                    code = line.split('#', 1)[0] if line.lstrip().startswith('#') else line
                    self.assertNotIn('printf', code, f'{path.relative_to(ROOT)}:{number}')

    def test_install_and_uninstall(self):
        result = self.run_card()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(self.dest.read_bytes(), b'new jar')
        self.assertFalse(self.conflict.exists())
        self.assertEqual(self.off.read_bytes(), b'conflict')
        result = self.run_card(uninstall=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertFalse(self.dest.exists())
        self.assertEqual(self.conflict.read_bytes(), b'conflict')
        self.assertFalse(self.off.exists())

    def test_switches_survive_an_install_only(self):
        switch = self.root / 'persist/carplay_tt/carplay_tt_rgi'
        other = self.root / 'persist/savedpreset.json'
        for how in ({'uninstall': True}, {'action': 'uninstall'}):
            with self.subTest(how=how):
                switch.parent.mkdir(parents=True)
                switch.touch()
                pairing = self.root / 'persist/carplay/pairing'
                pairing.mkdir(parents=True)
                other.touch()
                self.assertEqual(self.run_card().returncode, 0)
                self.assertTrue(switch.exists())
                self.assertEqual(self.run_card(**how).returncode, 0)
                self.assertFalse(switch.parent.exists())
                self.assertFalse(pairing.exists())
                self.assertTrue(other.exists())

    def test_card_uninstaller_switches_jars_back_on(self):
        self.assertEqual(self.run_card().returncode, 0)
        result = self.run_card(uninstall=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertFalse(self.dest.exists())
        self.assertEqual(self.conflict.read_bytes(), b'conflict')
        self.assertFalse(self.off.exists())

    def test_install_action_uninstall_switches_jars_back_on(self):
        self.assertEqual(self.run_card().returncode, 0)
        result = self.run_card(action='uninstall')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertFalse(self.dest.exists())
        self.assertEqual(self.conflict.read_bytes(), b'conflict')

    def test_stock_jars_are_known(self):
        for name in ('AppDevelopment.jar', 'backup_AppDevelopment.jar', 'lang_data.zip', 'xTcpLog.jar'):
            (self.jars / name).write_bytes(b'stock')
        result = self.run_card()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_unknown_jars_stop_before_changes(self):
        for extra in ('other_mod.jar', 'sub/nested.zip'):
            with self.subTest(extra=extra):
                path = self.jars / extra
                path.parent.mkdir(exist_ok=True)
                path.write_bytes(b'other')
                result = self.run_card()
                self.assertNotEqual(result.returncode, 0)
                self.assertIn('unknown', result.stdout)
                self.assertEqual(self.dest.read_bytes(), b'previous jar')
                self.assertTrue(self.conflict.exists())
                path.unlink()

    def test_ignore_conflicts_file_installs(self):
        (self.jars / 'other_mod.jar').write_bytes(b'other')
        (self.card / 'carplay/IGNORE_CONFLICTS').write_bytes(b'')
        result = self.run_card()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(self.dest.read_bytes(), b'new jar')
        self.assertTrue((self.jars / 'other_mod.jar').exists())

    def test_activation_failure_switches_jars_back_on(self):
        self.command('mv', 'for a; do last=$a; done\n'
                     'case $last in *carplay_hook_mhi2_tt.jar) exit 1 ;; esac\n'
                     'exec /bin/mv "$@"')
        result = self.run_card()
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(self.dest.read_bytes(), b'previous jar')
        self.assertEqual(self.conflict.read_bytes(), b'conflict')
        self.assertFalse(self.off.exists())
        self.assertFalse(list(self.jars.glob('*.carplay-new.*')))

    def test_cached_train_fallback(self):
        self.cached.write_bytes(b'MHI2_ER_AU43x_P5098\r\n')
        result = self.run_card(train='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('CachedTrain', result.stdout)
        self.cached.write_bytes(b'MHI2_ER_AU37x_P5089\n')
        self.dest.write_bytes(b'previous jar')
        self.assertNotEqual(self.run_card(train='').returncode, 0)
        self.assertEqual(self.dest.read_bytes(), b'previous jar')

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

    def test_file_failure_does_not_report_success(self):
        for uninstall in (False, True):
            with self.subTest(uninstall=uninstall):
                self.command('rm' if uninstall else 'mv', 'exit 1')
                result = self.run_card(uninstall=uninstall)
                self.assertNotEqual(result.returncode, 0)
                self.assertNotIn('DONE', result.stdout)
                self.assertEqual(self.dest.read_bytes(), b'previous jar')


    def add_lib(self):
        (self.card / 'carplay/libcarplay_iap2_capture.so').write_bytes(b'capture lib')

    def test_native_install_and_uninstall(self):
        self.add_lib()
        for uninstall in ('card', 'action'):
            with self.subTest(uninstall=uninstall):
                for _ in range(2):  # a second install refreshes the wrapper only
                    result = self.run_card()
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertEqual(self.ipod.read_bytes(), WRAPPER.read_bytes())
                    self.assertEqual(self.orig.read_bytes(), ELF)
                self.assertEqual((self.hooks / 'libcarplay_iap2_capture.so').read_bytes(),
                                 b'capture lib')
                self.assertEqual((self.hooks / 'iap2-rgi.cfg').read_text(), prepare(STOCK_CFG))
                self.assertEqual((self.hooks / 'iap2-dest.cfg').read_text(),
                                 STOCK_CFG + '\n[ident]\nrecvmsgs=0x10DB\n'
                                 'sendmsgs=0x10DA,0x10DC,0x10DD\n')
                self.assertEqual((self.hooks / 'iap2-rgi-dest.cfg').read_text(),
                                 STOCK_CFG + '\n[ident]\nrecvmsgs=0x5201,0x5202,0x5204,0x10DB\n'
                                 'sendmsgs=0x5200,0x5203,0x10DA,0x10DC,0x10DD\n')
                speed_cfg = STOCK_CFG.replace('\ntypes=GPGGA,GPRMC', '\ntypes=GPGGA,GPRMC,PASCD')
                self.assertNotEqual(speed_cfg, STOCK_CFG)
                self.assertEqual((self.hooks / 'iap2-vehicle.cfg').read_text(),
                                 speed_cfg + '\n[ident]\nrecvmsgs=0xA100,0xA102\nsendmsgs=0xA101\n')
                self.assertEqual((self.hooks / 'iap2-rgi-dest-vehicle.cfg').read_text(),
                                 speed_cfg + '\n[ident]\n'
                                 'recvmsgs=0x5201,0x5202,0x5204,0x10DB,0xA100,0xA102\n'
                                 'sendmsgs=0x5200,0x5203,0x10DA,0x10DC,0x10DD,0xA101\n')
                self.assertEqual(len(list(self.hooks.glob('iap2-*.cfg'))), 7)
                result = (self.run_card(uninstall=True) if uninstall == 'card'
                          else self.run_card(action='uninstall'))
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertEqual(self.ipod.read_bytes(), ELF)
                self.assertFalse(self.orig.exists())
                self.assertFalse((self.hooks / 'libcarplay_iap2_capture.so').exists())
                self.assertEqual(list(self.hooks.glob('iap2-*')), [])

    def test_native_refuses_unknown_mm_ipod_state(self):
        self.add_lib()
        for ipod, orig in ((b'#!/bin/sh\nexec other-mod\n', None), (ELF, b'someone else'),
                           (WRAPPER.read_bytes(), None)):
            with self.subTest(ipod=ipod[:12], orig=orig):
                self.ipod.write_bytes(ipod)
                if orig is None:
                    self.orig.unlink(missing_ok=True)
                else:
                    self.orig.write_bytes(orig)
                result = self.run_card()
                self.assertNotEqual(result.returncode, 0)
                self.assertIn('nothing was changed', result.stdout)
                self.assertEqual(self.ipod.read_bytes(), ipod)
                self.assertEqual(self.dest.read_bytes(), b'previous jar')
                self.assertTrue(self.conflict.exists())

    def test_wrapper_failure_keeps_stock_mm_ipod(self):
        self.add_lib()
        self.command('mv', 'for a; do last=$a; done\n'
                     'case $last in */mm-ipod) exit 1 ;; esac\n'
                     'exec /bin/mv "$@"')
        result = self.run_card()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('the native parts are not', result.stdout)
        self.assertEqual(self.ipod.read_bytes(), ELF)
        self.assertFalse(self.orig.exists())
        self.assertFalse(list(self.sbin.glob('*.carplay-new.*')))

    def test_renderer_parts_follow_the_card(self):
        renderer = self.card / 'carplay/maneuver_render'
        atlas = self.card / 'carplay/flag_atlas.rgba'
        renderer.write_bytes(b'renderer')
        atlas.write_bytes(b'atlas')
        cursor = self.card / 'carplay/touch_cursor'
        cursor.write_bytes(b'cursor')
        result = self.run_card()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual((self.hooks / 'maneuver_render').read_bytes(), b'renderer')
        self.assertTrue(os.access(self.hooks / 'maneuver_render', os.X_OK))
        self.assertEqual((self.hooks / 'flag_atlas.rgba').read_bytes(), b'atlas')
        self.assertTrue(os.access(self.hooks / 'touch_cursor', os.X_OK))
        self.assertFalse((self.hooks / 'libcarplay_iap2_capture.so').exists())
        self.assertEqual(self.ipod.read_bytes(), WRAPPER.read_bytes())

        # Capture only: the renderer is removed, the wrapper stays.
        renderer.unlink()
        atlas.unlink()
        cursor.unlink()
        self.add_lib()
        result = self.run_card()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertFalse((self.hooks / 'maneuver_render').exists())
        self.assertFalse((self.hooks / 'flag_atlas.rgba').exists())
        self.assertFalse((self.hooks / 'touch_cursor').exists())
        self.assertTrue((self.hooks / 'libcarplay_iap2_capture.so').exists())
        self.assertEqual(self.ipod.read_bytes(), WRAPPER.read_bytes())

        # Jar only: the stock mm-ipod comes back.
        (self.card / 'carplay/libcarplay_iap2_capture.so').unlink()
        result = self.run_card()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(self.ipod.read_bytes(), ELF)
        self.assertFalse(self.orig.exists())
        self.assertFalse((self.hooks / 'libcarplay_iap2_capture.so').exists())
        self.assertEqual(self.dest.read_bytes(), b'new jar')

    def test_wireless_install_update_and_uninstall(self):
        self.add_wireless()
        for how in ({'uninstall': True}, {'action': 'uninstall'}):
            for run in ('install', 'update'):
                with self.subTest(how=how, run=run):
                    result = self.run_card()
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertEqual(self.btstack.read_bytes(), BT_WRAPPER.read_bytes())
                    self.assertTrue(os.access(self.btstack, os.X_OK))
                    self.assertEqual((self.wireless / 'stock/btstack').read_bytes(), BTSTACK)
                    self.assertEqual((self.wireless / 'btstack').read_bytes(), BTSTACK + b'grafted\n')
                    self.assertTrue(os.access(self.wireless / 'btstack', os.X_OK))
                    self.assertEqual({p.name for p in self.wireless.iterdir()},
                                     {'stock', 'btstack', 'wireless-daemon', 'wireless_autoconf',
                                      'wireless-start.sh', 'libcarplay_receiver.so'})
                    self.assertEqual({p.name for p in self.hooks.iterdir()},
                                     {'wireless', 'airplay210.profile'})
                    self.assertEqual(self.dio.read_bytes(), DIO_WRAPPER.read_bytes())
                    self.assertTrue(os.access(self.dio, os.X_OK))
                    self.assertEqual((self.wireless / 'stock/dio_manager').read_bytes(), DIO)
                    self.assertEqual({p.name for p in self.btstack.parent.iterdir()},
                                     {'btstack', 'dio_manager'})
                    for name in ('pf.conf', 'pf.mlan0.conf'):
                        rules = (self.etc / name).read_text().splitlines()
                        added = [r for r in rules if r.endswith('# carplay-tt')]
                        self.assertEqual(len(added), 5)
                        # In front of the rule that blocks everything else.
                        self.assertEqual(rules[1:6], added)
                        self.assertEqual([r for r in rules if r not in added], PF.splitlines())
            result = self.run_card(**how)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assert_wireless_removed()

    def test_firewall_that_cannot_change_leaves_bluetooth_alone(self):
        self.add_wireless()
        self.command('mount', 'case $2 in */system) exit 1 ;; esac')
        result = self.run_card()
        self.assertEqual(result.returncode, 1)
        self.assertIn('FAILED remount system', result.stdout)
        self.assert_wireless_removed()

    def test_uninstall_cleans_the_ssh_installers_firewall_copy(self):
        self.add_wireless()
        for how in ({'uninstall': True}, {'action': 'uninstall'}):
            with self.subTest(how=how):
                self.assertEqual(self.run_card().returncode, 0)
                copy = self.etc / 'pf.conf.bu'      # SSH was installed after this build
                copy.write_bytes((self.etc / 'pf.conf').read_bytes())
                self.assertEqual(self.run_card(**how).returncode, 0)
                self.assertEqual(copy.read_text(), PF)
                copy.unlink()
                self.assert_wireless_removed()

    def test_card_without_wireless_restores_btstack(self):
        self.add_wireless()
        self.assertEqual(self.run_card().returncode, 0)
        (self.card / 'carplay/wireless-daemon').unlink()
        result = self.run_card()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assert_wireless_removed()

    def test_wireless_left_out_where_it_does_not_fit(self):
        self.add_wireless()
        for case, setup in (('layout', lambda: self.env.update(BT_LAYOUT='4')),
                            ('receiver', lambda: self.env.update(BT_LAYOUT='0', AIRPLAY_OTHER='1')),
                            ('other dio_manager', lambda: self.dio.write_bytes(b'#!/bin/sh\n')),
                            ('other mod', lambda: self.btstack.write_bytes(b'#!/bin/sh\n'))):
            with self.subTest(case=case):
                setup()
                before = self.btstack.read_bytes()
                result = self.run_card()
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn('wireless CarPlay left out', result.stdout)
                self.assertEqual(self.btstack.read_bytes(), before)
                self.assertFalse(self.wireless.exists())
                self.assertEqual(self.dest.read_bytes(), b'new jar')

    def test_failed_patch_keeps_bluetooth(self):
        self.add_wireless()
        self.env['FAIL_PATCH'] = '1'
        result = self.run_card()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('Bluetooth and CarPlay are unchanged', result.stdout)
        self.assertEqual(self.btstack.read_bytes(), BTSTACK)
        del self.env['FAIL_PATCH']
        self.assertEqual(self.run_card().returncode, 0)
        # The same during an update: the installed one keeps running.
        self.env['FAIL_PATCH'] = '1'
        self.assertNotEqual(self.run_card().returncode, 0)
        self.assertEqual(self.btstack.read_bytes(), BT_WRAPPER.read_bytes())
        self.assertEqual((self.wireless / 'stock/btstack').read_bytes(), BTSTACK)
        self.assertEqual({p.name for p in self.hooks.iterdir()}, {'wireless', 'airplay210.profile'})

    def test_uninstall_without_a_stock_binary_stops(self):
        self.add_wireless()
        for name in ('btstack', 'dio_manager'):
            self.assertEqual(self.run_card().returncode, 0)
            stock = self.wireless / 'stock' / name
            content = stock.read_bytes()
            stock.unlink()
            for how in ({'uninstall': True}, {'action': 'uninstall'}):
                with self.subTest(name=name, how=how):
                    self.assertNotEqual(self.run_card(**how).returncode, 0)
                    # Nothing half restored: both wrappers still start their programs.
                    self.assertEqual(self.btstack.read_bytes(), BT_WRAPPER.read_bytes())
                    self.assertEqual(self.dio.read_bytes(), DIO_WRAPPER.read_bytes())
            stock.write_bytes(content)

    def test_existing_ident_section_leaves_requests_off(self):
        self.add_lib()
        self.stock_cfg.write_text(STOCK_CFG + '[ident]\nsendmsgs=0x1234\n')
        result = self.run_card()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('already has an [ident] section', result.stdout)
        self.assertFalse((self.hooks / 'iap2-rgi.cfg').exists())
        self.assertEqual(self.ipod.read_bytes(), WRAPPER.read_bytes())


FIRMWARE = os.environ.get('MHI2_TT_FIRMWARE')


@unittest.skipUnless(FIRMWARE, 'set MHI2_TT_FIRMWARE to an extracted MU1339 firmware')
class FirmwareDryRunTest(unittest.TestCase):
    """The installer on the unit's own files: stock mm-ipod, iap2.cfg and jars/ names."""
    command = InstallerTest.command
    run_card = InstallerTest.run_card
    add_lib = InstallerTest.add_lib
    add_wireless = InstallerTest.add_wireless

    def setUp(self):
        InstallerTest.setUp(self)
        fw = Path(FIRMWARE)
        self.stock_ipod = (fw / 'app50/armle/usr/sbin/mm-ipod').read_bytes()
        self.ipod.write_bytes(self.stock_ipod)
        # Copies only: nothing here may write into the firmware tree.
        self.stock_cfg.write_bytes((fw / 'efs-system/mnt/system/etc/mm/iap2.cfg').read_bytes())
        self.dest.unlink()
        self.conflict.unlink()
        for jar in (fw / 'app50/eso/hmi/lsd/jars').iterdir():
            (self.jars / jar.name).write_bytes(b'stock')
        self.add_lib()
        (self.card / 'carplay/maneuver_render').write_bytes(b'renderer')

    def test_install_and_uninstall_on_unit_files(self):
        result = self.run_card()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn('unknown', result.stdout)
        self.assertNotIn('note:', result.stdout)
        self.assertEqual(self.orig.read_bytes(), self.stock_ipod)
        self.assertEqual(self.ipod.read_bytes(), WRAPPER.read_bytes())
        self.assertEqual((self.hooks / 'iap2-rgi.cfg').read_text(),
                         prepare(self.stock_cfg.read_text()))
        result = self.run_card(uninstall=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(self.ipod.read_bytes(), self.stock_ipod)
        self.assertFalse(self.orig.exists())


    def test_wireless_on_the_unit_btstack(self):
        graft = ROOT / 'wireless/graft/out'
        if not (graft / 'btstack_graft.bin').exists():
            self.skipTest('build the graft first: wireless/graft/build_universal_blob.py')
        self.add_wireless()
        for path in (graft / 'btstack_graft.bin', graft / 'btstack_graft.json',
                     ROOT / 'deploy/binpatch/btstack_patcher.py',
                     ROOT / 'deploy/binpatch/wireless_install.py'):
            (self.card / 'carplay' / path.name).write_bytes(path.read_bytes())
        self.env['CARPLAY_MICROPYTHON'] = sys.executable
        stock = (Path(FIRMWARE) / 'app50/eso/bin/apps/btstack').read_bytes()
        self.btstack.write_bytes(stock)
        dio = (Path(FIRMWARE) / 'app50/eso/bin/apps/dio_manager').read_bytes()
        self.dio.write_bytes(dio)
        (self.app / 'eso/lib').mkdir()
        (self.app / 'eso/lib/libairplay.so').write_bytes(
            (Path(FIRMWARE) / 'app50/eso/lib/libairplay.so').read_bytes())
        rules = {p.name: p.read_bytes() for p in
                 (Path(FIRMWARE) / 'efs-system/mnt/system/etc').glob('pf.*conf')}
        self.assertEqual(len(rules), 4)
        for name, content in rules.items():
            (self.etc / name).write_bytes(content)
        result = self.run_card()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn('note:', result.stdout)
        self.assertEqual((self.wireless / 'stock/btstack').read_bytes(), stock)
        self.assertGreater((self.wireless / 'btstack').stat().st_size, len(stock))
        self.assertIn('airplay210-profile 1', (self.hooks / 'airplay210.profile').read_text())
        for name in rules:
            self.assertEqual((self.etc / name).read_text().count('# carplay-tt\n'), 5)
        self.assertEqual(self.run_card(uninstall=True).returncode, 0)
        self.assertEqual(self.btstack.read_bytes(), stock)
        self.assertEqual(self.dio.read_bytes(), dio)
        self.assertEqual({p.name: p.read_bytes() for p in self.etc.iterdir()}, rules)


class BtstackWrapperTest(unittest.TestCase):
    """The installed btstack wrapper and daemon loop, with their paths moved to a temp root."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        root = Path(self.tmp.name)
        self.wireless = root / 'app/root/hooks/wireless'
        (self.wireless / 'stock').mkdir(parents=True)
        self.switch = root / 'persist/carplay_tt/carplay_tt_wireless'
        self.switch.parent.mkdir(parents=True)
        self.tmpdir = root / 'tmp'
        self.tmpdir.mkdir()
        self.wrapper = root / 'btstack'
        self.dio = root / 'dio_manager'
        for source, target in ((BT_WRAPPER, self.wrapper), (DIO_WRAPPER, self.dio), (START, self.wireless / 'wireless-start.sh')):
            target.write_text(source.read_text().replace('/mnt/app', str(root / 'app'))
                              .replace('/mnt/persist', str(root / 'persist'))
                              .replace('/tmp/', str(self.tmpdir) + '/').replace('sleep ', 'sleep 0.0'))
        self.program('stock/btstack', 'echo stock $*')
        self.program('btstack', 'echo patched $*')
        self.program('wireless-daemon', 'exit 0')
        self.program('wireless_autoconf', 'exit 78')

    def program(self, name, body):
        path = self.wireless / name
        path.write_text('#!/bin/sh\n' + body + '\n')
        path.chmod(0o755)

    def start(self):
        return subprocess.run(['ksh', str(self.wrapper), 'btstack', '1'], text=True, timeout=10,
                              stdout=subprocess.PIPE, check=True).stdout.strip()

    def test_stock_without_the_switch_or_the_parts(self):
        self.assertEqual(self.start(), 'stock btstack 1')
        self.switch.touch()
        (self.wireless / 'wireless-daemon').unlink()
        self.assertEqual(self.start(), 'stock btstack 1')
        self.assertEqual(list(self.tmpdir.iterdir()), [])

    def test_patched_with_the_switch_then_stock_after_three_starts(self):
        self.switch.touch()
        self.addCleanup(lambda: self.switch.unlink(missing_ok=True))
        self.assertEqual([self.start() for _ in range(5)],
                         ['patched btstack 1'] * 3 + ['stock btstack 1'] * 2)

    def loop(self, env=()):
        cfg = Path(self.tmp.name) / 'iap2.cfg'
        cfg.write_text('# comment\n[accessory]\nname=AUDI MMI\nmanufacturer=HARMAN\n'
                       'firmware_version=2.0\n\n[transport]\nname=Lightning Connector\n')
        process = subprocess.Popen(['ksh', str(self.wireless / 'wireless-start.sh')], text=True,
                                   env=dict(os.environ, STOCK_IAP2=str(cfg), **dict(env)), stdout=subprocess.PIPE)
        self.addCleanup(process.kill)
        return process

    def test_loop_runs_the_daemon_with_the_unit_settings(self):
        self.switch.touch()
        self.program('wireless_autoconf', f'''[ "$1" = --output ] || exit 2
n=$(cat {self.tmpdir}/n 2>/dev/null); echo x$n > {self.tmpdir}/n
[ "$n" = xx ] || exit 75
echo "export CP_SSID='Audi 1' CP_MODEL='MHI2Q' CP_SERIAL='MHI2Q-024D'" > "$2"''')
        self.program('wireless-daemon', f'''echo "$CP_SSID|$CP_MODEL|$CP_SERIAL|$CP_AIRPLAY_PORT|$CP_WIFI_TX_POWER" > {self.tmpdir}/env
cp "$IPL_CONFIG_DIR_DIO_MANAGER/dio_manager.json" {self.tmpdir}/identity
rm -f {self.switch}''')
        out, _ = self.loop().communicate(timeout=10)
        self.assertEqual((self.tmpdir / 'env').read_text(), 'Audi 1|MHI2-TT|MHI2-TT-024D|5000|off\n')
        identity = json.loads((self.tmpdir / 'identity').read_text())['iap2']['accessoryIdentification']
        self.assertEqual(identity, {'displayName': 'AUDI MMI', 'manufacturer': 'HARMAN',
                                    'firmwareVersion': '2.0'})
        self.assertEqual(out.count('no hotspot settings yet (75)'), 1)
        self.assertIn('switched off', out)
        self.assertFalse((self.tmpdir / 'carplay_wireless.pid').exists())

    def test_settings_reach_the_daemon_and_the_receiver(self):
        """The switches of the cable, and a change of them between two sessions."""
        self.switch.touch()
        self.addCleanup(lambda: self.switch.unlink(missing_ok=True))
        switches, session = self.switch.parent, self.tmpdir / 'carplay_wireless_session'
        (self.wireless / 'libcarplay_receiver.so').touch()
        library = self.wireless.parent / 'libcarplay_iap2_capture.so'
        library.touch()
        (switches / 'wireless.env').write_text('ready\n')
        config = Path(self.tmp.name) / 'dio.json'
        config.write_text('{}')
        cable = Path(self.tmp.name) / 'app/armle/usr/sbin/mm-ipod'
        cable.parent.mkdir(parents=True)
        cable.write_text(f'#!/bin/sh\n# carplay-tt mm-ipod wrapper\necho "$@" >> {self.tmpdir}/windows\n')
        self.program('wireless_autoconf', 'echo > "$2"')
        daemon, receiver = self.tmpdir / 'daemon', self.tmpdir / 'receiver'
        names = ('IAP2_DESTINATION_SHARING', 'CP_ROUTE_GUIDANCE', 'CP_VEHICLE_DATA', 'IAP2_VEHICLE_ENGINE')
        self.program('wireless-daemon', f'echo "{"|".join("$" + n for n in names)}" >> {daemon}\nexec sleep 20')
        names = ('MHI2_RGI_SUBSCRIBE', 'MHI2_DEST_SHARE', 'MHI2_VEHICLE_DATA', 'IAP2_VEHICLE_ENGINE',
                 'MHI2_COVER_ART', 'MHI2_CALLS', 'CARPLAY_PHONE_LIBRARY')
        # The unit's own does not end either when asked to while no phone is connected.
        self.program('stock/dio_manager', f'''trap "" 15
[ "${{CARPLAY_DIO_OWNER_MODE:-}}" = wireless ] || {{ until [ -e {self.tmpdir}/unplug ]; do sleep 0.05; done; exit; }}
echo "{"|".join("${" + n + ":-}" for n in names)}" >> {receiver}
exec sleep 20''')

        def wait(file, count):
            for _ in range(300):
                lines = file.read_text().splitlines() if file.exists() else []
                if len(lines) >= count:
                    break
                time.sleep(0.02)
            self.assertEqual(len(lines), count)
            return lines[-1]
        loop = self.loop({'STOCK_DIO_JSON': str(config)})
        self.assertEqual(wait(daemon, 1), 'off|off|off|gasoline')
        self.assertEqual(wait(receiver, 1), f'||||||{library}')
        self.assertEqual((self.tmpdir / 'windows').read_text(), 'carplay-tt-windows\n')
        session.touch()                 # CarPlay runs: nothing is restarted
        for name in ('rgi', 'dest', 'vehicle', 'diesel', 'cover', 'calls'):
            (switches / f'carplay_tt_{name}').touch()
        time.sleep(0.4)
        wait(receiver, 1)
        session.unlink()
        self.assertEqual(wait(receiver, 2), f'1|1|1|diesel|1|1|{library}')
        self.assertEqual(wait(daemon, 2), 'on|on|on|diesel')
        library.unlink()                # not installed: nothing the car could not answer
        (switches / 'carplay_tt_diesel').unlink()
        self.assertEqual(wait(receiver, 3), '1|1|1|gasoline|1|1|')
        self.assertEqual(wait(daemon, 3), 'off|off|off|gasoline')
        cable = subprocess.Popen(['ksh', str(self.dio)])
        time.sleep(1)                   # a change while the cable is in use reaches the daemon too
        (switches / 'carplay_tt_diesel').touch()
        library.touch()
        (self.tmpdir / 'unplug').touch()
        cable.wait(timeout=10)
        self.assertEqual(wait(daemon, 4), 'on|on|on|diesel')
        self.switch.unlink()
        pid = int((self.tmpdir / 'carplay_daemon.pid').read_text())
        os.kill(pid, 15)
        loop.communicate(timeout=10)

    def test_cable_takes_over_from_the_wireless_receiver(self):
        self.switch.touch()
        (self.wireless / 'libcarplay_receiver.so').touch()
        (self.switch.parent / 'wireless.env').write_text('ready\n')
        config = Path(self.tmp.name) / 'dio.json'
        config.write_text('{"mdnsd":{"env":{"directLink":"MDNS_DIRECTLINK_IFACE=carplay0"}}}')
        starts = self.tmpdir / 'starts'
        # The wireless copy waits, the one on the cable ends when told to.
        self.program('stock/dio_manager', f'''[ "${{CARPLAY_DIO_OWNER_MODE:-}}" = wireless ] || {{ echo cable >> {starts}; until [ -e {self.tmpdir}/unplug ]; do sleep 0.05; done; exit 7; }}
cp "$IPL_CONFIG_DIR_DIO_MANAGER/dio_manager.json" {self.tmpdir}/receiver.json
echo "$LD_PRELOAD" > {self.tmpdir}/preload
echo wireless >> {starts}
exec sleep 20''')

        def wait_starts(expected):
            for _ in range(200):
                if starts.exists() and starts.read_text().split() == expected:
                    return
                time.sleep(0.02)
            self.assertEqual(starts.read_text().split() if starts.exists() else None, expected)
        loop = self.loop({'STOCK_DIO_JSON': str(config)})
        self.addCleanup(lambda: self.switch.unlink(missing_ok=True))
        wait_starts(['wireless'])
        self.assertIn('=uap0', (self.tmpdir / 'receiver.json').read_text())
        self.assertIn('libcarplay_receiver.so', (self.tmpdir / 'preload').read_text())
        cable = subprocess.Popen(['ksh', str(self.dio)])
        self.addCleanup(cable.kill)
        wait_starts(['wireless', 'cable'])
        time.sleep(0.3)   # the loop leaves the ports alone while the cable is in
        wait_starts(['wireless', 'cable'])
        (self.tmpdir / 'unplug').touch()
        self.assertEqual(cable.wait(timeout=5), 7)
        wait_starts(['wireless', 'cable', 'wireless'])
        self.switch.unlink()
        loop.communicate(timeout=10)

    def test_one_loop_at_a_time(self):
        self.switch.touch()
        (self.tmpdir / 'carplay_wireless.pid').write_text(f'{os.getpid()}\n')
        proc = Path(self.tmp.name) / 'proc'
        (proc / str(os.getpid())).mkdir(parents=True)
        subprocess.run(['ksh', str(self.wireless / 'wireless-start.sh')], timeout=5, check=True,
                       env=dict(os.environ, CARPLAY_PROC=str(proc)))
        self.assertEqual((self.tmpdir / 'carplay_wireless.pid').read_text(), f'{os.getpid()}\n')


class WrapperTest(unittest.TestCase):
    """The installed mm-ipod wrapper, with its /mnt/app paths moved to a temp root."""
    ARGS = ['-d', 'iap2,config=/etc/mm/iap2.cfg,probe,ppsdir=/ramdisk/pps/iap2',
            '-a', 'i2c,addr=0x11,path=/dev/i2c8,speed=50000',
            '-t', 'usbdevice,path=/dev/io-usb/otg_dev', '-l', '/dev/shmem/iap2.log', '-vvvvvv']

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.app = Path(self.tmp.name) / 'app'
        self.switches = Path(self.tmp.name) / 'persist/carplay_tt'
        self.switches.mkdir(parents=True)
        sbin = self.app / 'armle/usr/sbin'
        sbin.mkdir(parents=True)
        self.hooks = self.app / 'root/hooks'
        self.hooks.mkdir(parents=True)
        real = sbin / 'mm-ipod.orig'
        real.write_text('#!/bin/sh\n'
                        'echo "env=${MHI2_MM_IPOD_CAPTURE:-}|${LD_PRELOAD:-}|'
                        '${MHI2_RGI_SUBSCRIBE:-}|${MHI2_IAP2_DEVICE:-}|${MHI2_DEST_SHARE:-}"\n'
                        'for a; do echo "arg=$a"; done\n')
        real.chmod(0o755)
        self.tmpdir = Path(self.tmp.name) / 'tmp'
        self.tmpdir.mkdir()
        self.proc = Path(self.tmp.name) / 'proc'
        self.wrapper = sbin / 'mm-ipod'
        self.wrapper.write_text(WRAPPER.read_text().replace('/mnt/app', str(self.app))
                                .replace('/mnt/persist', str(self.switches.parent))
                                .replace('/tmp/', str(self.tmpdir) + '/'))
        self.wrapper.chmod(0o755)
        self.pids = []
        self.addCleanup(self.kill_renderers)

    def kill_renderers(self):
        for pid in self.pids:
            try:
                os.kill(pid, 9)
            except OSError:
                pass

    def run_wrapper(self, args=None, shell='sh'):
        env = {k: v for k, v in os.environ.items() if not k.startswith('MHI2_')}
        env.pop('LD_PRELOAD', None)
        env['CARPLAY_PROC'] = str(self.proc)
        out = subprocess.run([shell, str(self.wrapper), *(args or self.ARGS)], env=env,
                             text=True, capture_output=True, timeout=10, check=True).stdout
        lines = out.splitlines()
        return lines[0][4:].split('|'), [l[4:] for l in lines[1:]]

    def test_without_library_runs_stock(self):
        env, args = self.run_wrapper()
        self.assertEqual(env, ['', '', '', '', ''])
        self.assertEqual(args, self.ARGS)

    def test_only_the_windows(self):
        """wireless-start.sh asks for them; no phone is on the cable."""
        (self.hooks / 'libcarplay_iap2_capture.so').write_bytes(b'lib')
        out = subprocess.run(['sh', str(self.wrapper), 'carplay-tt-windows'], text=True, timeout=10,
                             env=dict(os.environ, CARPLAY_PROC=str(self.proc)), stdout=subprocess.PIPE, check=True)
        self.assertEqual(out.stdout, '')

    def test_capture_and_subscription(self):
        lib = self.hooks / 'libcarplay_iap2_capture.so'
        lib.write_bytes(b'lib')
        for shell in ('sh', 'ksh'):
            with self.subTest(shell=shell):
                env, args = self.run_wrapper(shell=shell)
                self.assertEqual(env, ['1', str(lib), '', '', ''])
                self.assertEqual(args, self.ARGS)

                (self.switches / 'carplay_tt_rgi').touch()
                env, args = self.run_wrapper(shell=shell)
                self.assertEqual(env, ['1', str(lib), '', '', ''])
                self.assertEqual(args, self.ARGS)  # no prepared config: requests stay off
                cfg = self.hooks / 'iap2-rgi.cfg'
                cfg.write_text('x')
                env, args = self.run_wrapper(shell=shell)
                self.assertEqual(env, ['1', str(lib), '1', '/dev/ipod0', ''])
                self.assertEqual(args[1], f'iap2,config={cfg},probe,ppsdir=/ramdisk/pps/iap2')
                self.assertEqual(args[:1] + args[2:], self.ARGS[:1] + self.ARGS[2:])
                carlife = ['-d', 'iap2,config=/etc/mm/iap2-carlife.cfg,probe']
                self.assertEqual(self.run_wrapper(carlife, shell)[1], carlife)

                (self.app / 'carplay_tt_nocapture').touch()
                env, args = self.run_wrapper(shell=shell)
                self.assertEqual(env, ['', '', '', '', ''])
                self.assertEqual(args, self.ARGS)
                (self.switches / 'carplay_tt_rgi').unlink()
                (self.app / 'carplay_tt_nocapture').unlink()
                cfg.unlink()

    def test_destination_sharing(self):
        lib = self.hooks / 'libcarplay_iap2_capture.so'
        lib.write_bytes(b'lib')
        for name in ('iap2-rgi.cfg', 'iap2-dest.cfg', 'iap2-rgi-dest.cfg'):
            (self.hooks / name).write_text('x')
        (self.switches / 'carplay_tt_dest').touch()
        for shell in ('sh', 'ksh'):
            with self.subTest(shell=shell):
                env, args = self.run_wrapper(shell=shell)
                self.assertEqual(env, ['1', str(lib), '', '/dev/ipod0', '1'])
                self.assertIn(f'config={self.hooks}/iap2-dest.cfg,', args[1])
                (self.switches / 'carplay_tt_rgi').touch()
                env, args = self.run_wrapper(shell=shell)
                self.assertEqual(env, ['1', str(lib), '1', '/dev/ipod0', '1'])
                self.assertIn(f'config={self.hooks}/iap2-rgi-dest.cfg,', args[1])
                (self.switches / 'carplay_tt_rgi').unlink()

    def test_vehicle_data(self):
        (self.hooks / 'libcarplay_iap2_capture.so').write_bytes(b'lib')
        for name in ('vehicle', 'dest-vehicle', 'rgi-dest-vehicle'):
            (self.hooks / f'iap2-{name}.cfg').write_text('x')
        real = self.app / 'armle/usr/sbin/mm-ipod.orig'
        real.write_text(real.read_text().replace('${MHI2_DEST_SHARE:-}"', '${MHI2_DEST_SHARE:-}|'
                        '${MHI2_VEHICLE_DATA:-}|${IAP2_VEHICLE_STATUS:-}|${IAP2_VEHICLE_SPEED:-}|'
                        '${IAP2_VEHICLE_ENGINE:-}"'))
        for shell in ('sh', 'ksh'):
            for markers, rgi, dest, engine, cfg in (
                    ((), '', '', 'gasoline', 'vehicle'),
                    (('dest',), '', '1', 'gasoline', 'dest-vehicle'),
                    (('rgi', 'dest', 'diesel'), '1', '1', 'diesel', 'rgi-dest-vehicle')):
                with self.subTest(shell=shell, markers=markers):
                    files = [self.switches / f'carplay_tt_{m}' for m in ('vehicle', *markers)]
                    for f in files:
                        f.touch()
                    env, args = self.run_wrapper(shell=shell)
                    self.assertEqual(env[2:], [rgi, '/dev/ipod0', dest, '1', 'on', 'on', engine])
                    self.assertIn(f'config={self.hooks}/iap2-{cfg}.cfg,', args[1])
                    for f in files:
                        f.unlink()

    def test_album_art(self):
        (self.hooks / 'libcarplay_iap2_capture.so').write_bytes(b'lib')
        (self.hooks / 'iap2-rgi.cfg').write_text('x')
        real = self.app / 'armle/usr/sbin/mm-ipod.orig'
        real.write_text(real.read_text().replace('${MHI2_DEST_SHARE:-}"',
                                                 '${MHI2_DEST_SHARE:-}|${MHI2_COVER_ART:-}"'))
        (self.switches / 'carplay_tt_cover').touch()
        for shell in ('sh', 'ksh'):
            with self.subTest(shell=shell):
                env, args = self.run_wrapper(shell=shell)
                self.assertEqual(env[2:], ['', '/dev/ipod0', '', '1'])
                self.assertEqual(args, self.ARGS)       # needs no other driver config
                (self.switches / 'carplay_tt_rgi').touch()
                env, args = self.run_wrapper(shell=shell)
                self.assertEqual(env[2:], ['1', '/dev/ipod0', '', '1'])
                self.assertIn(f'config={self.hooks}/iap2-rgi.cfg,', args[1])
                (self.switches / 'carplay_tt_rgi').unlink()

    def test_library_knows_every_switch(self):
        """detour.c edits Identify and sends only when one of its switches is set."""
        wrapper = (ROOT / 'install_MoreIncredibleBash_mhi2_tt/mod/mm-ipod-wrapper.sh').read_text()
        detour = (ROOT / 'hook/mhi2/detour.c').read_text()
        switches = set(re.findall(r'\b(MHI2_\w+)=1', wrapper)) - {'MHI2_MM_IPOD_CAPTURE'}
        self.assertIn('MHI2_CALLS', switches)
        for name in switches:
            self.assertIn(f'"{name}"', detour)

    def test_calls(self):
        (self.hooks / 'libcarplay_iap2_capture.so').write_bytes(b'lib')
        real = self.app / 'armle/usr/sbin/mm-ipod.orig'
        real.write_text(real.read_text().replace('${MHI2_DEST_SHARE:-}"',
                                                 '${MHI2_DEST_SHARE:-}|${MHI2_CALLS:-}"'))
        for on in (False, True):
            if on:
                (self.switches / 'carplay_tt_calls').touch()
            for shell in ('sh', 'ksh'):
                with self.subTest(on=on, shell=shell):
                    env, args = self.run_wrapper(shell=shell)
                    self.assertEqual(env[2:], ['', '/dev/ipod0', '', '1'] if on else [''] * 4)
                    self.assertEqual(args, self.ARGS)   # needs no other driver config

    def test_renderer_starts_once(self):
        lib = self.hooks / 'libcarplay_iap2_capture.so'
        lib.write_bytes(b'lib')
        started = Path(self.tmp.name) / 'started'
        renderer = self.hooks / 'maneuver_render'
        renderer.write_text('#!/bin/sh\n'
                            f'echo "${{LD_PRELOAD:-}}|${{MHI2_MM_IPOD_CAPTURE:-}}|$LD_LIBRARY_PATH" >> {started}\n'
                            'exec sleep 30\n')
        renderer.chmod(0o755)
        pidfile = self.tmpdir / 'carplay_maneuver_render.pid'

        def wait_started(count):
            for _ in range(200):
                if started.exists() and len(started.read_text().splitlines()) == count:
                    return started.read_text().splitlines()
                time.sleep(0.01)
            self.fail(f'renderer did not start {count} time(s)')

        env, args = self.run_wrapper()
        self.assertEqual(env[0], '1')        # mm-ipod still gets the capture
        self.assertEqual(args, self.ARGS)
        lines = wait_started(1)
        preload, capture, path = lines[0].split('|')
        self.assertEqual((preload, capture), ('', ''))
        self.assertIn('root/lib-target', path)
        pid = int(pidfile.read_text())
        self.pids.append(pid)

        # Running and really ours: not started again.
        (self.proc / str(pid)).mkdir(parents=True)
        (self.proc / str(pid) / 'exefile').write_text(str(renderer))
        self.run_wrapper()
        time.sleep(0.2)
        self.assertEqual(len(started.read_text().splitlines()), 1)

        # A reused pid that is not the renderer: started again, previous log kept.
        (self.proc / str(pid) / 'exefile').write_text('/bin/other')
        self.run_wrapper()
        wait_started(2)
        self.pids.append(int(pidfile.read_text()))
        self.assertTrue((self.tmpdir / 'maneuver_render.log.1').exists())

        (self.app / 'carplay_tt_norender').touch()
        os.kill(self.pids[-1], 9)
        self.run_wrapper()
        time.sleep(0.2)
        self.assertEqual(len(started.read_text().splitlines()), 2)

    def test_cursor_starts_with_its_switch(self):
        (self.hooks / 'libcarplay_iap2_capture.so').write_bytes(b'lib')
        cursor = self.hooks / 'touch_cursor'
        cursor.write_text('#!/bin/sh\nexec sleep 30\n')
        cursor.chmod(0o755)
        pidfile = self.tmpdir / 'carplay_touch_cursor.pid'
        self.run_wrapper()
        self.assertFalse(pidfile.exists())

        (self.switches / 'carplay_tt_cursor').touch()
        for shell in ('sh', 'ksh'):
            with self.subTest(shell=shell):
                env, args = self.run_wrapper(shell=shell)
                self.assertEqual((env[0], args), ('1', self.ARGS))
                pid = int(pidfile.read_text())
                self.pids.append(pid)
                os.kill(pid, 0)
                (self.proc / str(pid)).mkdir(parents=True)
                (self.proc / str(pid) / 'exefile').write_text(str(cursor))
                self.run_wrapper(shell=shell)
                self.assertEqual(int(pidfile.read_text()), pid)
                pidfile.unlink()

        (self.app / 'carplay_tt_norender').touch()
        self.run_wrapper()
        self.assertFalse(pidfile.exists())


if __name__ == '__main__':
    unittest.main()
