#!/usr/bin/env python3
"""TT vehicle data: Identify, the phone's requests, and values from the bus to the phone."""
from pathlib import Path
import errno
import os
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import unittest

ROOT = Path(__file__).resolve().parents[1]
CMD_VEHICLE = 0x118
# version, valid, 13.89 m/s (50 km/h), drive, 595 km, -5.0 C, fuel warning, Java ms
VALUES = struct.pack('<BBHBHhBI', 1, 0x1F, 1389, 1, 595, -50, 1, 0)


class VehicleTest(unittest.TestCase):
    def test_session(self):
        with tempfile.TemporaryDirectory(prefix='mhi2-vehicle-') as tmp:
            executable = str(Path(tmp) / 'fixture')
            sources = ['tests/mhi2_vehicle_fixture.c', 'hook/mhi2/capture.c',
                       'hook/mhi2/subscription.c', 'hook/destination/dest_hook.c',
                       'hook/vehicle/vehicle_hook.c', 'hook/telephony/tel_hook.c',
                       'hook/routeguidance/rgd_hook.c', 'hook/routeguidance/rgd_tlv.c',
                       'hook/framework/iap2_protocol.c', 'hook/framework/bus.c',
                       'hook/framework/signal_guard.c', 'hook/mhi2/cover.c',
                       'hook/coverart/coverart_hook.c', 'hook/coverart/coverart_stream.c',
                       'hook/coverart/jpeg_safety.c', '-lz']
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
                env = dict(os.environ, MHI2_VEHICLE_DATA='1', IAP2_VEHICLE_STATUS='on',
                           IAP2_VEHICLE_SPEED='on', IAP2_VEHICLE_ENGINE='diesel')
                process = subprocess.Popen([executable], stdin=subprocess.PIPE, env=env,
                                           stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                stop = threading.Event()
                try:
                    connection, _ = listener.accept()
                    with connection:
                        feeder = threading.Thread(target=self.feed, args=(connection, stop))
                        feeder.start()
                        try:
                            line = process.stdout.readline()
                            self.assertEqual(line, b'done\n', process.stderr.read().decode()
                                             if line != b'done\n' else '')
                        finally:
                            stop.set()
                            feeder.join()
                    _, stderr = process.communicate(b'\n', timeout=15)
                    self.assertEqual(process.returncode, 0, stderr.decode())
                finally:
                    stop.set()
                    if process.poll() is None:
                        process.kill()
                        process.communicate()

    @staticmethod
    def feed(connection, stop):
        """What VehicleDataModule does: a snapshot every 200 ms."""
        seq = 0
        while not stop.wait(0.2):
            seq += 1
            header = struct.pack('>IIHBBI', 0x43504842, seq, CMD_VEHICLE, 2, 0, len(VALUES))
            try:
                connection.sendall(header + VALUES)
            except OSError:
                return


if __name__ == '__main__':
    unittest.main()
