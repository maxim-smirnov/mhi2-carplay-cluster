#!/usr/bin/env python3
"""TT calls: Identify, call state from the phone to Java, commands from Java to the phone."""
from pathlib import Path
import errno
import os
import queue
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
CMD_TEL = 0x117
EVT_COMM, EVT_CALLS = 0x41, 0x45
COMMANDS = (0x415B, 0x415C, 0x415D, 0x415F, 0x4160)


def tlv(key, value=b''):
    return struct.pack('>HH', len(value) + 4, key) + value


def frame(msg, body=b''):
    return b'@@' + struct.pack('>HH', len(body) + 6, msg) + body


def ids(*values):
    return struct.pack(f'>{len(values)}H', *values)


def offer(sent=(0x4154, 0x4157), received=(0x4155, 0x4158)):
    """The driver's Identify, with something before and after the lists."""
    return tlv(0, b'TT\0') + tlv(6, ids(*sent)) + tlv(7, ids(*received)) + tlv(12, b'en\0')


def call(status, direction=1, uuid=b'A', number=b'+15551', name=b'Alice', *extra):
    return frame(0x4155, tlv(0, number + b'\0') + tlv(1, name + b'\0') + tlv(2, bytes([status])) +
                 tlv(3, bytes([direction])) + tlv(4, uuid + b'\0') + b''.join(extra))


class CallsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='mhi2-calls-')
        cls.executable = str(Path(cls.tmp.name) / 'fixture')
        sources = ['tests/mhi2_calls_fixture.c', 'hook/mhi2/capture.c', 'hook/mhi2/cover.c',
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
                        '-DENABLE_LOGGING=0', '-Ihook', *clock, *sources, '-lpthread', '-lm', '-lz',
                        '-o', cls.executable], cwd=ROOT, check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def start(self, calls, *args):
        env = {k: v for k, v in os.environ.items() if not k.startswith('MHI2_')}
        if calls:
            env['MHI2_CALLS'] = '1'
        process = subprocess.Popen([self.executable, *args], stdin=subprocess.PIPE, env=env, text=True,
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.addCleanup(lambda: (process.poll() is None and process.kill(), process.communicate()))
        self.answers, self.sent = queue.Queue(), queue.Queue()

        def read():
            for line in process.stdout:
                kind, _, data = line.rstrip('\n').partition(' ')
                (self.sent if kind == 'sent' else self.answers).put(bytes.fromhex(data))
        reader = threading.Thread(target=read, daemon=True)
        reader.start()
        self.process = process
        return process

    def ask(self, line):
        self.process.stdin.write(line + '\n')
        self.process.stdin.flush()
        return self.answers.get(timeout=10)

    def phone(self, *frames):
        for data in frames:
            self.ask('msg ' + data.hex())

    def identify(self, params, room=512):
        self.phone(frame(0x1D00))
        return self.ask(f'identify {room} {params.hex()}')

    def expect_sent(self, msg, body=b''):
        self.assertEqual(self.sent.get(timeout=10), frame(msg, body))

    def finish(self):
        self.process.stdin.close()
        self.process.stdin = None
        self.process.wait(timeout=15)
        self.assertEqual(self.process.returncode, 0, self.process.stderr.read())

    def test_off_leaves_everything_alone(self):
        self.start(calls=False)
        self.assertEqual(self.identify(offer()), offer())
        self.phone(frame(0x1D02), frame(0xAA05), frame(0x4158, tlv(0, b'\x03')), call(2))
        time.sleep(0.3)
        self.assertTrue(self.sent.empty())
        self.finish()

    def bus(self):
        listener = socket.socket()
        self.addCleanup(listener.close)
        listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        try:
            listener.bind(('127.0.0.1', 19810))
        except OSError as error:
            if error.errno == errno.EADDRINUSE:
                self.skipTest(f'native bus port already in use: {error}')
            raise
        listener.listen()
        listener.settimeout(10)
        return listener

    def test_wireless(self):
        """The daemon has the link: its Identify starts a session, nothing of it is changed."""
        with self.bus() as listener:
            self.start(True, 'link')
            identify = frame(0x1D01, offer(sent=(0x4154, 0x4157) + COMMANDS))
            for kind, data in ((1, b'@@\0\x09\x41\x55'), (0, b'')):
                self.assertEqual(self.ask(f'link {kind} {data.hex()}'), b'\0')
            self.assertEqual(self.ask(f'link 0 {identify.hex()}'), b'\1')
            connection, _ = listener.accept()
            with connection:
                connection.settimeout(10)
                self.stream = connection.makefile('rb')
                for data in (frame(0x4158, tlv(4, b'Carrier\0')), call(2)):
                    self.assertEqual(self.ask(f'link 1 {data.hex()}'), b'\1')
                self.expect_sent(0x4154, b''.join(tlv(i) for i in (0, 1, 2, 3, 4, 7, 9, 11)))
                self.wait(EVT_COMM, lambda d: 'Carrier' in d.values())
                self.wait(EVT_CALLS, lambda d: d.get('c.n') == '1')
                self.command(connection, 3, 0)
                self.expect_sent(0x415B, tlv(0, b'\0'))
                # The link moves from Bluetooth to Wi-Fi: a new start, the call is told again.
                self.assertEqual(self.ask(f'link 0 {identify.hex()}'), b'\1')
                self.wait(EVT_CALLS, lambda d: d.get('c.n') == '0')
                self.ask(f'link 1 {call(4).hex()}')
                self.wait(EVT_CALLS, lambda d: d.get('c.0.st') == '1')
                self.assertEqual(self.ask('link 2 8104'), b'\1')      # covers are off
                self.finish()

    def test_session(self):
        with self.bus() as listener:
            self.start(calls=True)

            # Without room, or without call state in the driver's own lists: unchanged.
            self.assertEqual(self.identify(offer(), room=9), offer())
            for params in (offer(sent=(0x4157,)), offer(received=(0x4158,))):
                self.assertEqual(self.identify(params), params)
            self.assertEqual(self.identify(offer(), room=10),
                             offer(sent=(0x4154, 0x4157) + COMMANDS))
            # An id the config already lists is not declared twice.
            self.assertEqual(self.identify(offer(sent=(0x4154, 0x415C))),
                             offer(sent=(0x4154, 0x415C, 0x415B, 0x415D, 0x415F, 0x4160)))
            self.phone(frame(0x1D02), frame(0xAA05))

            connection, _ = listener.accept()
            with connection:
                connection.settimeout(10)
                self.stream = connection.makefile('rb')
                time.sleep(0.2)
                self.assertTrue(self.sent.empty())      # the driver asks first

                self.phone(frame(0x4158, tlv(0, b'\x03') + tlv(4, b'Carrier\0')))
                want = b''.join(tlv(i) for i in (0, 1, 2, 3, 4, 7, 9, 11))
                self.expect_sent(0x4154, want)
                self.wait(EVT_COMM, lambda d: 'Carrier' in d.values())

                # iOS states: ringing, active, a second call held, ended.
                self.phone(call(2))
                state = self.wait(EVT_CALLS, lambda d: d.get('c.n') == '1')
                self.assertEqual([state[f'c.0.{k}'] for k in ('num', 'name', 'st', 'dir')],
                                 ['+15551', 'Alice', '3', '0'])
                self.command(connection, 3, 0)
                self.expect_sent(0x415B, tlv(0, b'\0'))
                self.phone(call(4))
                self.wait(EVT_CALLS, lambda d: d.get('c.0.st') == '1')
                for action, arg, msg in ((2, 1, 0x415F), (2, 0, 0x415F), (1, 1, 0x4160), (4, 0, 0x415C)):
                    self.command(connection, action, arg)
                    self.expect_sent(msg, tlv(0, bytes([arg])))
                self.phone(call(5), call(4, 2, b'B', b'+15552', b'Bob'))
                self.wait(EVT_CALLS, lambda d: d.get('c.n') == '2' and
                          {d['c.0.st'], d['c.1.st']} == {'1', '2'})
                self.command(connection, 5, 0)
                self.expect_sent(0x415D)
                self.phone(call(0), call(0, 2, b'B'))
                self.wait(EVT_CALLS, lambda d: d.get('c.n') == '0')
                self.assertTrue(self.sent.empty())      # asked once in a session

                # The phone refuses the offer: the driver's own Identify, no commands.
                self.phone(call(2))
                self.wait(EVT_CALLS, lambda d: d.get('c.n') == '1')
                self.phone(frame(0x1D03))
                self.wait(EVT_CALLS, lambda d: d.get('c.n') == '0')
                self.assertEqual(self.ask(f'identify 512 {offer().hex()}'), offer())
                self.phone(call(2), frame(0x4158, tlv(4, b'Other\0')))
                self.wait(EVT_COMM, lambda d: 'Other' in d.values(), without=EVT_CALLS)
                self.command(connection, 3, 0)
                time.sleep(0.5)
                self.assertTrue(self.sent.empty())
                self.finish()

    @staticmethod
    def command(connection, action, arg):
        connection.sendall(struct.pack('>IIHBBIBB', 0x43504842, 1, CMD_TEL, 2, 0, 2, action, arg))

    def wait(self, kind, condition, without=None):
        """The next event of a kind that has what we look for, as a dictionary."""
        while True:
            header = self.stream.read(16)
            self.assertEqual(len(header), 16)
            _, _, event, _, _, size = struct.unpack('>IIHBBI', header)
            body = self.stream.read(size).decode()
            self.assertNotEqual(event, without)
            if event != kind:
                continue
            values = {}
            for line in body.splitlines():
                parts = line.split(':', 2)
                if len(parts) == 3:
                    values[parts[0]] = parts[2]
            if condition(values):
                return values


if __name__ == '__main__':
    unittest.main()
