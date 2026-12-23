#!/usr/bin/env python3
"""MHI2 callback -> real RGD caches -> real TCP bus, under ASan/UBSan."""
from pathlib import Path
import errno
import os
import socket
import struct
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
# macOS has no monotonic condition clock; dest_hook.c then uses the wall clock.
CLOCK = ['-Dpthread_condattr_setclock(a,c)=(-1)'] if sys.platform == 'darwin' else []


def tlv(key, value):
    return struct.pack('>HH', len(value) + 4, key) + value


def u16(value):
    return struct.pack('>H', value)


def frame(msg, body=b''):
    return b'@@' + struct.pack('>HH', len(body) + 6, msg) + body


class CaptureTest(unittest.TestCase):
    def test_capture_bus_and_lifecycle(self):
        with tempfile.TemporaryDirectory(prefix='mhi2-capture-') as tmp:
            executable = str(Path(tmp) / 'capture')
            sources = ['tests/mhi2_capture_fixture.c', 'hook/mhi2/capture.c', 'hook/mhi2/subscription.c',
                       'hook/routeguidance/rgd_hook.c', 'hook/routeguidance/rgd_tlv.c',
                       'hook/destination/dest_hook.c', 'hook/vehicle/vehicle_hook.c', 'hook/telephony/tel_hook.c',
                       'hook/framework/iap2_protocol.c', 'hook/framework/bus.c',
                       'hook/framework/signal_guard.c', 'hook/mhi2/cover.c',
                       'hook/coverart/coverart_hook.c', 'hook/coverart/coverart_stream.c',
                       'hook/coverart/jpeg_safety.c', '-lz']
            subprocess.run([os.environ.get('CC', 'cc'), '-std=gnu99', '-O1', '-g',
                            '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                            '-Wno-unused-variable', '-Wno-unused-but-set-variable',
                            '-Wno-unused-function',
                            '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                            '-DENABLE_LOGGING=0', '-Ihook', *sources, *CLOCK, '-lpthread', '-lm',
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
                listener.settimeout(3)
                process = subprocess.Popen([executable], stdin=subprocess.PIPE,
                                           stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                self.process = process
                self.connection = None
                self.pending = bytearray()
                try:
                    # Neither unrelated traffic nor a bad envelope starts a bus.
                    self.feed(frame(0x5001))
                    self.feed(b'\x00\x06@@\x52\x01')  # incorrect header order
                    self.feed(frame(0x5201, b'\x00\x03\x00\x01'))
                    listener.settimeout(0.15)
                    with self.assertRaises(socket.timeout):
                        listener.accept()
                    listener.settimeout(3)

                    route = (tlv(1, b'\x01') + tlv(3, b'First road') +
                             tlv(13, u16(10) + u16(11)) + tlv(14, u16(2)))
                    self.feed(frame(0x5201, route))
                    self.connection, _ = listener.accept()
                    active = self.until(lambda d: d.get('route_state') == '1')
                    generation = active['route_generation']
                    self.assertEqual(active['current_road'], 'First road')

                    self.feed(frame(0x5202, tlv(1, u16(10)) + tlv(3, b'\x01') +
                                    tlv(4, b'Next road') + tlv(11, u16(270))))
                    maneuver = self.until(lambda d: d.get('m0_after_road') == 'Next road')
                    self.assertEqual(maneuver['m0_type'], '1')

                    lane = tlv(0, u16(0)) + tlv(1, b'\x02') + tlv(2, u16(270))
                    self.feed(frame(0x5204, tlv(1, u16(3)) + tlv(2, lane)))
                    lanes = self.until(lambda d: d.get('lg0_index') == '3')
                    self.assertEqual(lanes['lg0_lane_count'], '1')
                    self.assertEqual(lanes['lg0_lane_status'], '2')

                    # A delta keeps maneuver and lane data in the atomic snapshot.
                    self.feed(frame(0x5201, tlv(10, struct.pack('>I', 123))))
                    delta = self.until(lambda d: d.get('dist_maneuver_m') == '123')
                    self.assertEqual(delta['m0_after_road'], 'Next road')
                    self.assertEqual(delta['lg0_index'], '3')

                    # Reconnect the Java peer; no phone retransmit is needed.
                    self.connection.close()
                    self.connection, _ = listener.accept()
                    self.pending.clear()
                    replay = self.until(lambda d: d.get('dist_maneuver_m') == '123')
                    self.assertEqual(replay['m0_after_road'], 'Next road')
                    self.assertEqual(replay['lg0_index'], '3')

                    self.drain()
                    for malformed in [frame(0x5201)[:-1], frame(0x5201) + b'\0',
                                      frame(0x5201, b'\x00\x08\x00\x01\x01'),
                                      frame(0x5204, tlv(1, u16(3)) + tlv(2, b'\x00\x03\0\0'))]:
                        self.feed(malformed)
                    self.assertEqual(self.drain(), [])

                    for reset_id in (0x1D00, 0x1D03, 0xAA00, 0xAA04):
                        self.feed(frame(reset_id))
                        cleared = self.until(lambda d: d.get('route_state') == '0')
                        self.assertNotEqual(cleared['route_generation'], generation)
                        self.assertNotIn('m0_after_road', cleared)
                        self.assertNotIn('lg0_index', cleared)
                        generation = cleared['route_generation']
                        self.feed(frame(0x5201, route))
                        self.until(lambda d: d.get('route_state') == '1')
                    # A lone route-end zero must still flush on the real bus
                    # timer through the adapter's serialization wrapper.
                    self.feed(frame(0x5201, tlv(1, b'\0')))
                    self.until(lambda d: d.get('route_state') == '0')
                    self.feed(frame(0x5201, route))
                    self.until(lambda d: d.get('route_state') == '1')
                    self.feed(frame(0x5201, tlv(1, b'\0') + tlv(20, b'\0')))
                    self.until(lambda d: d.get('route_state') == '0')
                    process.stdin.write(b'q\n')
                    process.stdin.flush()
                    _, stderr = process.communicate(timeout=5)
                    self.assertEqual(process.returncode, 0, stderr.decode())
                    self.assertEqual(stderr, b'')
                finally:
                    if self.connection:
                        self.connection.close()
                    if process.poll() is None:
                        process.kill()
                    process.communicate()

    def feed(self, data):
        self.process.stdin.write(data.hex().encode() + b'\n')
        self.process.stdin.flush()
        self.assertEqual(self.process.stdout.readline(), b'ok\n')

    def receive(self, timeout):
        self.connection.settimeout(timeout)
        while True:
            if len(self.pending) >= 16:
                magic, _, kind, _, _, size = struct.unpack('>IIHBBI', self.pending[:16])
                self.assertEqual(magic, 0x43504842)
                if len(self.pending) >= 16 + size:
                    payload = bytes(self.pending[16:16 + size])
                    del self.pending[:16 + size]
                    data = dict(line.split(':', 2)[::2] for line in payload.decode().splitlines()
                                if line.count(':') >= 2)
                    return kind, data
            chunk = self.connection.recv(65536)
            self.assertTrue(chunk, 'bus disconnected unexpectedly')
            self.pending.extend(chunk)

    def until(self, predicate):
        deadline = time.monotonic() + 3
        while time.monotonic() < deadline:
            kind, data = self.receive(max(0.01, deadline - time.monotonic()))
            if kind == 0x20 and predicate(data):
                return data
        self.fail('expected route snapshot did not arrive')

    def drain(self):
        result = []
        while True:
            try:
                kind, data = self.receive(0.15)
                if kind == 0x20:
                    result.append(data)
            except socket.timeout:
                return result


if __name__ == '__main__':
    unittest.main()
