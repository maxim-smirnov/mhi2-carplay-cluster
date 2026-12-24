#!/usr/bin/env python3
"""TT wireless: the phone's messages from the daemon, into the status files and the capture library."""
from pathlib import Path
import os
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
LIBRARY = r'''
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
static int (*sender)(const uint8_t*, size_t);
void mhi2_capture_link_enable(int (*send)(const uint8_t*, size_t)) { sender = send; }
int mhi2_capture_link(unsigned kind, const uint8_t* data, size_t len) {
    FILE* f = fopen(getenv("LINK_LOG"), "a");
    fprintf(f, "%u ", kind);
    for (size_t i = 0; i < len; ++i) fprintf(f, "%02x", data[i]);
    fputs("\n", f);
    fclose(f);
    if (kind == 1 && len == 6) sender(data, len);   /* echo */
    return 1;
}
'''


def tlv(key, value=b''):
    return struct.pack('>HH', len(value) + 4, key) + value


def frame(msg, *parts):
    body = b''.join(parts)
    return b'@@' + struct.pack('>HH', len(body) + 6, msg) + body


def text(key, value):
    return tlv(key, value.encode() + b'\0')


def call(status, direction=1, name='Alice'):
    return frame(0x4155, text(0, '+15551'), text(1, name), tlv(2, bytes([status])),
                 tlv(3, bytes([direction])), text(4, 'uuid-A'))


class PhoneLinkTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='mhi2-link-')
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.dir = Path(cls.tmp.name)
        cls.executable, cls.library = str(cls.dir / 'fixture'), str(cls.dir / 'library.so')
        (cls.dir / 'library.c').write_text(LIBRARY)
        cc = os.environ.get('CC', 'cc')
        subprocess.run([cc, '-shared', '-fPIC', str(cls.dir / 'library.c'), '-o', cls.library], check=True)
        flat = ['-undefined', 'dynamic_lookup'] if sys.platform == 'darwin' else ['-ldl']
        subprocess.run([cc, '-std=gnu99', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                        '-Wno-unused-variable', '-Wno-unused-function', '-fsanitize=address,undefined',
                        '-fno-omit-frame-pointer', '-DENABLE_LOGGING=0', '-Ihook',
                        f'-DPHONE_STATUS_DIR="{cls.dir / "pps"}"', 'tests/mhi2_phone_link_fixture.c',
                        'hook/mhi2/phone_link.c', 'hook/mhi2/phone_status.c', 'hook/framework/iap2_protocol.c',
                        '-lpthread', *flat, '-o', cls.executable], cwd=ROOT, check=True)

    def start(self, library=None):
        self.log = self.dir / 'link.log'
        self.log.unlink(missing_ok=True)
        env = dict(os.environ, LINK_LOG=str(self.log))
        env.pop('CARPLAY_PHONE_LIBRARY', None)
        if library:
            env['CARPLAY_PHONE_LIBRARY'] = library
        self.process = subprocess.Popen([self.executable], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                        stderr=subprocess.PIPE, env=env, text=True)
        self.addCleanup(self.stop)
        self.sequence = 0

    def stop(self):
        out, err = self.process.communicate(timeout=10)
        self.assertEqual(self.process.returncode, 0, err)

    def ask(self, line):
        self.process.stdin.write(line + '\n')
        self.process.stdin.flush()
        return self.process.stdout.readline().rstrip('\n')

    def give(self, kind, data, sequence=None):
        if sequence is None:
            self.sequence += 1
            sequence = self.sequence
        return self.ask('input ' + (bytes([kind]) + struct.pack('<I', sequence) + data).hex())

    def status(self, name):
        """The changes a reader sees since the last look. PPS keeps the attributes, a file the lines."""
        path = self.dir / 'pps' / name
        lines = path.read_text().splitlines()
        new = lines[getattr(self, '_seen', {}).get(name, 0):]
        self.__dict__.setdefault('_seen', {})[name] = len(lines)
        return dict(line.split('::', 1) for line in new)

    def test_song(self):
        self.start()
        self.assertEqual(self.give(0, frame(0x1D01)), '1')
        song = frame(0x5001, tlv(0, tlv(0, bytes(7) + b'\1') + text(1, 'Два\nслова') + tlv(4, struct.pack('>I', 215000)) +
                                 text(6, 'Album') + text(12, 'Band')),
                     tlv(1, tlv(0, b'\1') + tlv(1, struct.pack('>I', 3000)) + tlv(2, b'\1') + tlv(3, b'\2') +
                         text(7, 'Musik')))
        self.assertEqual(self.give(1, song), '1')
        self.assertEqual(self.status('nowplaying'), {
            'MediaItemTitle': 'Два слова', 'MediaItemArtist': 'Band', 'MediaItemAlbumTitle': 'Album',
            'MediaItemGenre': '', 'MediaItemComposer': '', 'MediaItemPlaybackDurationInMilliseconds': '215000',
            'PlaybackStatus': 'Playing', 'PlaybackElapsedTimeInMilliseconds': '3000',
            'PlaybackShuffleMode': 'Songs', 'PlaybackRepeatMode': 'All', 'PlaybackAppName': 'Musik'})
        # Only the position, through the daemon's other way for songs.
        self.assertEqual(self.ask('song ' + frame(0x5001, tlv(1, tlv(1, struct.pack('>I', 8000)))).hex()), '1')
        self.assertEqual(self.status('nowplaying'), {'PlaybackElapsedTimeInMilliseconds': '8000'})
        # The next song has no album: the old one must go.
        self.give(1, frame(0x5001, tlv(0, tlv(0, bytes(7) + b'\2') + text(1, 'B'))))
        after = self.status('nowplaying')
        self.assertEqual((after['MediaItemTitle'], after['MediaItemAlbumTitle'], after['MediaItemArtist']), ('B', '', ''))
        self.assertEqual(self.status('telephony'), {})

    def test_call_and_network(self):
        self.start()
        self.give(0, frame(0x1D01))
        self.give(1, frame(0x4158, tlv(0, b'\4'), tlv(1, b'\5'), tlv(2, b'\0'), text(4, 'Telekom.de')))
        self.assertEqual(self.status('telephony'), {
            'TelephonySignalStrength': '4 bars', 'TelephonyRegistrationStatus': 'Roaming',
            'TelephonyAirplaneModeStatus': '0', 'MobileOperator': 'Telekom.de'})
        self.give(1, call(2))
        self.assertEqual(self.status('telephony'), {
            'CallStatePhoneNumber': '+15551', 'CallStateCallerName': 'Alice', 'CallStateStatus': 'Connecting',
            'CallStateDirection': 'Incoming', 'UniqueCallID': 'uuid-A'})
        for value, name in ((1, 'Connecting'), (3, 'Connecting'), (4, 'Active'), (5, 'Holding'), (6, 'Disconnected'),
                            (0, 'Disconnected'), (9, 'Unknown')):
            self.give(1, call(value, direction=2))
            got = self.status('telephony')
            self.assertEqual((got['CallStateStatus'], got['CallStateDirection']), (name, 'Outgoing'))
        # A new link: only a call whose end got lost needs one.
        self.give(1, call(0))
        self.status('telephony')
        self.give(0, frame(0x1D01))
        self.assertEqual(self.status('telephony'), {})
        self.give(1, call(4))
        self.status('telephony')
        self.give(0, frame(0x1D01))
        self.assertEqual(self.status('telephony'), {'CallStateStatus': 'Disconnected'})

    def test_order_and_bad_input(self):
        self.start(self.library)
        begin = frame(0x1D01, text(0, 'AUDI'))
        self.assertEqual(self.give(0, begin), '1')
        self.assertEqual(self.give(0, begin, 1), '1')           # the daemon tried again
        self.assertEqual(self.give(0, frame(0x1D01), 1), '0')   # not the same
        self.assertEqual(self.give(1, call(4), 3), '0')         # one is missing
        self.assertEqual(self.give(1, b'@@\0\x20\x41\x55', 2), '0')   # cut off
        self.assertEqual(self.give(1, frame(0x5001, b'\0\3\0\0'), 2), '1')   # wrong inside: not fatal
        self.assertEqual(self.give(2, b'\x81\4', 3), '1')
        self.assertEqual(self.ask('input 01'), '0')
        self.assertEqual(self.log.read_text().split('\n')[:3],
                         ['0 ' + begin.hex(), '1 ' + frame(0x5001, b'\0\3\0\0').hex(), '2 8104'])
        # A new session counts from the start.
        self.assertEqual(self.ask('reset'), 'ok')
        self.assertEqual(self.give(0, begin, 1), '1')

    def test_messages_to_the_phone(self):
        self.start(self.library)
        self.give(0, frame(0x1D01))
        self.assertEqual(self.ask('poll 0'), '0 ')
        self.give(1, frame(0x415B))
        self.give(1, frame(0x415D))
        self.assertEqual(self.ask('poll 0'), '1 ' + frame(0x415B).hex())
        self.assertEqual(self.ask('poll 0'), '1 ' + frame(0x415B).hex())   # the answer got lost
        self.assertEqual(self.ask('poll 7'), '-1 ')
        self.assertEqual(self.ask('poll 1'), '2 ' + frame(0x415D).hex())
        self.assertEqual(self.ask('poll 2'), '2 ')
        for _ in range(40):                                     # more than fits: dropped, no harm
            self.give(1, frame(0x415B))
        self.give(0, frame(0x1D01))                             # not for the new link
        self.assertEqual(self.ask('poll 2'), '2 ')

    def test_driver_and_position(self):
        self.start()
        self.assertEqual(self.ask('connect 0'), '0 0')
        self.assertEqual(self.ask('connect 1'), '1 1')
        self.give(0, frame(0x1D01))
        sentence = '$GPGGA,120000,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47'
        self.assertEqual(self.ask('gps ' + sentence), '0')
        self.assertEqual(self.ask('poll 0'), '0 ')              # the phone did not ask
        self.give(1, frame(0xFFFA, tlv(1)))
        self.ask('gps ' + sentence)
        self.assertEqual(self.ask('poll 0'), '1 ' + frame(0xFFFB, text(0, sentence)).hex())
        self.give(1, frame(0xFFFC))
        self.ask('gps ' + sentence)
        self.assertEqual(self.ask('poll 1'), '1 ')
        self.assertEqual(self.ask('disconnect'), '0 0')


if __name__ == '__main__':
    unittest.main()
