#!/usr/bin/env python3
"""TT Identify/subscription state, blocked sender lifecycle, and raw QNX IPC ABI."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
# macOS has no monotonic condition clock; dest_hook.c then uses the wall clock.
CLOCK = ['-Dpthread_condattr_setclock(a,c)=(-1)'] if sys.platform == 'darwin' else []


class SubscriptionTest(unittest.TestCase):
    def compile_run(self, fixture, sources=(), headers=()):
        with tempfile.TemporaryDirectory(prefix='mhi2-subscription-') as tmp:
            for header in headers:
                path = Path(tmp) / header
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text('/* Platform declarations supplied by the fixture. */\n')
            executable = str(Path(tmp) / 'fixture')
            subprocess.run([os.environ.get('CC', 'cc'), '-std=gnu99', '-O1', '-g',
                            '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                            '-Wno-unused-variable', '-Wno-unused-but-set-variable',
                            '-Wno-unused-function', '-fsanitize=address,undefined',
                            '-fno-omit-frame-pointer', '-DENABLE_LOGGING=0',
                            '-Ihook', '-I' + tmp, *CLOCK, fixture, *sources, '-lpthread', '-lm',
                            '-o', executable], cwd=ROOT, check=True)
            subprocess.run([executable], cwd=ROOT, check=True, timeout=15)

    def test_state_and_blocked_sender(self):
        self.compile_run('tests/mhi2_subscription_fixture.c', [
            'hook/mhi2/subscription.c', 'hook/routeguidance/rgd_hook.c',
            'hook/routeguidance/rgd_tlv.c', 'hook/destination/dest_hook.c',
            'hook/vehicle/vehicle_hook.c', 'hook/telephony/tel_hook.c', 'hook/framework/iap2_protocol.c',
            'hook/framework/signal_guard.c', 'hook/mhi2/cover.c',
                       'hook/coverart/coverart_hook.c', 'hook/coverart/coverart_stream.c',
                       'hook/coverart/jpeg_safety.c', '-lz'])

    def test_transport(self):
        self.compile_run('tests/mhi2_transport_fixture.c', headers=[
            'sys/iomsg.h', 'sys/neutrino.h', 'sys/uio.h'])


if __name__ == '__main__':
    unittest.main()
