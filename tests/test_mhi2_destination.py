#!/usr/bin/env python3
"""TT "Share with Audi": Identify, start request, destination, reply and bus event."""
from pathlib import Path
import errno
import os
import socket
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
EVT_DESTINATION = 0x4A


class DestinationTest(unittest.TestCase):
    def test_session(self):
        with tempfile.TemporaryDirectory(prefix='mhi2-destination-') as tmp:
            executable = str(Path(tmp) / 'fixture')
            sources = ['tests/mhi2_destination_fixture.c', 'hook/mhi2/capture.c',
                       'hook/mhi2/subscription.c', 'hook/destination/dest_hook.c',
                       'hook/vehicle/vehicle_hook.c', 'hook/telephony/tel_hook.c',
                       'hook/routeguidance/rgd_hook.c', 'hook/routeguidance/rgd_tlv.c',
                       'hook/framework/iap2_protocol.c', 'hook/framework/bus.c',
                       'hook/framework/signal_guard.c', 'hook/mhi2/cover.c',
                       'hook/coverart/coverart_hook.c', 'hook/coverart/coverart_stream.c',
                       'hook/coverart/jpeg_safety.c', '-lz']
            # macOS has no monotonic condition clock; dest_hook.c then uses the wall clock.
            clock = ['-Dpthread_condattr_setclock(a,c)=(-1)'] if sys.platform == 'darwin' else []
            subprocess.run([os.environ.get('CC', 'cc'), '-std=gnu99', '-O1', '-g', '-Wall',
                            '-Wextra', '-Werror', '-Wno-unused-parameter', '-Wno-unused-variable',
                            '-Wno-unused-but-set-variable', '-Wno-unused-function',
                            '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                            '-DENABLE_LOGGING=0', '-Ihook', *clock, *sources, '-lpthread', '-lm',
                            '-o', executable], cwd=ROOT, check=True)
            with socket.socket() as listener:
                listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                try:
                    listener.bind(('127.0.0.1', 19810))
                except OSError as error:
                    if error.errno == errno.EADDRINUSE:
                        self.skipTest(f'native bus port already in use: {error}')
                    raise
                listener.listen()
                listener.settimeout(10)
                env = dict(os.environ, MHI2_DEST_SHARE='1')
                process = subprocess.Popen([executable], stdin=subprocess.PIPE, env=env,
                                           stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                try:
                    connection, _ = listener.accept()
                    with connection:
                        connection.settimeout(10)
                        data = self.destination(connection)
                    _, stderr = process.communicate(b'\n', timeout=15)
                    self.assertEqual(process.returncode, 0, stderr.decode())
                finally:
                    if process.poll() is None:
                        process.kill()
                        process.communicate()
                self.assertEqual(data['uid'], 'UID-1')
                self.assertEqual(data['name'], 'Potsdamer Platz')
                self.assertEqual((data['lat'], data['lon']), ('52.5000000', '13.3750000'))

    def destination(self, connection):
        def exactly(size):
            data = b''
            while len(data) < size:
                chunk = connection.recv(size - len(data))
                self.assertTrue(chunk, 'bus closed before the destination arrived')
                data += chunk
            return data
        while True:
            _, _, kind, _, _, size = struct.unpack('>IIHBBI', exactly(16))
            payload = exactly(size)
            if kind == EVT_DESTINATION:
                return dict(line.split(':', 2)[::2] for line in payload.decode().splitlines()
                            if line.count(':') >= 2)


if __name__ == '__main__':
    unittest.main()
