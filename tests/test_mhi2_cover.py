#!/usr/bin/env python3
"""TT cover art: the song's artwork file in the driver -> a PNG and the event for Java."""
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
import zlib

ROOT = Path(__file__).resolve().parents[1]


def tlv(key, value):
    return struct.pack('>HH', len(value) + 4, key) + value


def frame(msg, body=b''):
    return b'@@' + struct.pack('>HH', len(body) + 6, msg) + body


def song(item, title, artwork=None):
    fields = tlv(0, struct.pack('>Q', item)) + tlv(1, title.encode() + b'\0') + tlv(12, b'Band\0')
    if artwork is not None:
        fields += tlv(26, artwork)
    return frame(0x5001, tlv(0, fields))


def png(size, seed):
    """Noise, so that the file is as large as a real cover."""
    rows, value = bytearray(), seed
    for _ in range(size):
        rows.append(0)
        for _ in range(size * 3):
            value = (value * 1103515245 + 12345) & 0x7FFFFFFF
            rows.append(value >> 16 & 0xFF)

    def chunk(kind, data):
        return (struct.pack('>I', len(data)) + kind + data +
                struct.pack('>I', zlib.crc32(kind + data)))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', size, size, 8, 2, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(bytes(rows))) + chunk(b'IEND', b''))


class CoverTest(unittest.TestCase):
    def test_songs(self):
        with tempfile.TemporaryDirectory(prefix='mhi2-cover-') as tmp:
            self.tmp = Path(tmp)
            art = self.tmp / 'art'
            executable = str(self.tmp / 'fixture')
            sources = ['tests/mhi2_cover_fixture.c', 'hook/mhi2/capture.c', 'hook/mhi2/cover.c',
                       'hook/mhi2/subscription.c', 'hook/destination/dest_hook.c',
                       'hook/vehicle/vehicle_hook.c', 'hook/telephony/tel_hook.c',
                       'hook/coverart/coverart_hook.c', 'hook/coverart/coverart_stream.c',
                       'hook/coverart/jpeg_safety.c',
                       'hook/routeguidance/rgd_hook.c', 'hook/routeguidance/rgd_tlv.c',
                       'hook/framework/iap2_protocol.c', 'hook/framework/bus.c',
                       'hook/framework/signal_guard.c']
            clock = ['-Dpthread_condattr_setclock(a,c)=(-1)'] if sys.platform == 'darwin' else []
            subprocess.run([os.environ.get('CC', 'cc'), '-std=gnu99', '-O1', '-g', '-Wall',
                            '-Wextra', '-Werror', '-Wno-unused-parameter', '-Wno-unused-variable',
                            '-Wno-unused-but-set-variable', '-Wno-unused-function',
                            '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                            '-DENABLE_LOGGING=0', f'-DCOVERART_DIR="{art}"', '-Ihook', *clock,
                            *sources, '-lpthread', '-lm', '-lz', '-o', executable],
                           cwd=ROOT, check=True)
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
                for name, scenario in (('driver', self.scenario), ('link', self.wireless)):
                    with self.subTest(way=name):
                        self.run_fixture([executable, name], scenario, listener, art)

    def run_fixture(self, command, scenario, listener, art):
        self.process = subprocess.Popen(command, stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                        env=dict(os.environ, MHI2_COVER_ART='1'))
        self.connection, self.pending = None, bytearray()
        try:
            scenario(listener, art)
            _, stderr = self.process.communicate(b'quit\n', timeout=10)
            self.assertEqual(self.process.returncode, 0, stderr.decode())
            self.assertEqual(stderr, b'')
        finally:
            if self.connection:
                self.connection.close()
            if self.process.poll() is None:
                self.process.kill()
                self.process.communicate()

    def wireless(self, listener, art):
        """The daemon passes the file transfer on, there is no driver to ask."""
        first, second = png(300, 5), png(200, 6)
        self.send(song(1, 'Intro', b'\x85'))
        self.connection, _ = listener.accept()
        self.transfer(0x85, first)
        self.expect(first, 'Intro', art)
        self.send(song(2, 'Second', b'\x86'))
        self.assertEqual(self.event(2)['clear'], '1')
        self.transfer(0x86, second)
        self.expect(second, 'Second', art)

    def transfer(self, file, image, size=3000):
        self.command('link ' + (bytes([file, 4]) + struct.pack('>QH', len(image), 2)).hex())
        for at in range(0, len(image), size):
            flags = (0 if at else 0x80) | (0x40 if at + size >= len(image) else 0)
            self.command('link ' + (bytes([file, flags]) + image[at:at + size]).hex())

    def scenario(self, listener, art):
        first, better, second, late = (png(size, seed) for size, seed in
                                       ((90, 1), (300, 2), (200, 3), (120, 4)))
        self.assertGreater(len(better), 65536)      # needs several payloads

        # The announcement comes first, the file grows after it.
        self.send(song(1, 'Intro', b'\x85'))
        self.connection, _ = listener.accept()
        self.hold(0x85, first, len(first) // 2)
        self.assertIsNone(self.event(0.8))
        self.hold(0x85, first)
        self.expect(first, 'Intro', art)

        # The play position leaves it alone; the same file id brings a better image.
        self.send(frame(0x5001, tlv(1, tlv(1, struct.pack('>I', 5000)))))
        self.hold(0x85, better)
        self.expect(better, 'Intro', art)

        # The next song reuses the id. Its own image must arrive, never the old one.
        self.hold(0x85, second, 0)
        self.send(song(2, 'Second', b'\x85'))
        self.assertEqual(self.event(2)['clear'], '1')
        self.assertIsNone(self.event(0.6))
        self.hold(0x85, second)
        self.expect(second, 'Second', art)

        # Skipping: only the song that plays gets a cover.
        self.hold(0x86, late, 0)
        self.send(song(3, 'Skipped', b'\x86'))
        self.send(song(4, 'Fourth', b'\x87'))
        self.assertEqual(self.event(2)['clear'], '1')
        self.hold(0x87, first)
        self.expect(first, 'Fourth', art)

        # No artwork, then a new phone session.
        self.send(song(5, 'Bare', b''))
        self.assertEqual(self.event(2)['clear'], '1')
        self.assertIsNone(self.event(0.6))
        self.send(song(6, 'Last', b'\x88'))
        self.hold(0x88, second)
        self.expect(second, 'Last', art)
        self.send(frame(0x1D00))
        self.assertEqual(self.event(2)['clear'], '1')
        self.assertIsNone(self.event(1.5))
        self.assertEqual(len(list(art.glob('coverart_*.png'))), 1)      # old ones are removed

    def expect(self, image, title, art):
        event = self.event(5)
        self.assertIsNotNone(event, title)
        self.assertEqual((event['title'], event['artist']), (title, 'Band'))
        self.assertEqual(int(event['crc']), zlib.crc32(image))
        path = Path(event['path'])
        self.assertEqual(path.parent, art)
        self.assertEqual(path.read_bytes()[16:24], struct.pack('>II', 256, 256))

    def command(self, text):
        self.process.stdin.write(text.encode() + b'\n')
        self.process.stdin.flush()
        self.assertEqual(self.process.stdout.readline(), b'ok\n')

    def send(self, data):
        self.command('msg ' + data.hex())

    def hold(self, file, image, received=None):
        path = self.tmp / 'driver.bin'
        path.write_bytes(image)
        self.command(f'file {file} {len(image)} {len(image) if received is None else received} {path}')

    def event(self, timeout):
        """The next cover event, None when there is none in time."""
        end = time.monotonic() + timeout
        while True:
            while len(self.pending) >= 16:
                size = struct.unpack('>I', self.pending[12:16])[0]
                if len(self.pending) < 16 + size:
                    break
                text = bytes(self.pending[16:16 + size]).decode('utf-8', 'replace')
                del self.pending[:16 + size]
                values = dict((line.split(':', 2)[0], line.split(':', 2)[2])
                              for line in text.splitlines() if line.count(':') >= 2)
                if 'crc' in values:
                    return values
            left = end - time.monotonic()
            if left <= 0:
                return None
            self.connection.settimeout(left)
            try:
                data = self.connection.recv(65536)
            except socket.timeout:
                return None
            self.assertTrue(data, 'bus closed')
            self.pending += data


if __name__ == '__main__':
    unittest.main()
