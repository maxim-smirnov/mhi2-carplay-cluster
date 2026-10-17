#!/usr/bin/env python3
"""Optional ARM ABI test: needs arm-none-eabi-binutils and Python unicorn.

Assembles the actual shipping template, calls a deliberately destructive C-ABI
callback in ARM emulation, and checks the displaced instructions and return.
"""
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import unittest

try:
    from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
    from unicorn import arm_const as arm
except ImportError:
    Uc = None

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(Uc and shutil.which('arm-none-eabi-as') and
                     shutil.which('arm-none-eabi-objcopy') and shutil.which('arm-none-eabi-nm'),
                     'optional ARM binutils and unicorn are required')
class TrampolineTest(unittest.TestCase):
    def test_preserves_abi_and_replays_displaced_instructions(self):
        with tempfile.TemporaryDirectory() as tmp:
            obj, binary = Path(tmp) / 'trampoline.o', Path(tmp) / 'trampoline.bin'
            subprocess.run(['arm-none-eabi-as', '-march=armv7-a', '-mfpu=neon',
                            str(ROOT / 'hook/mhi2/trampoline.S'), '-o', str(obj)], check=True)
            subprocess.run(['arm-none-eabi-objcopy', '-O', 'binary', '-j', '.text',
                            str(obj), str(binary)], check=True)
            symbols = subprocess.check_output(['arm-none-eabi-nm', '-n', str(obj)], text=True)
            offsets = {parts[2]: int(parts[0], 16) for line in symbols.splitlines()
                       if len(parts := line.split()) == 3}
            template = bytearray(binary.read_bytes())
            struct.pack_into('<I', template, offsets['mhi2_trampoline_callback'], 0x200000)
            struct.pack_into('<I', template, offsets['mhi2_trampoline_resume'], 0x300000)

            cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
            for address in (0x100000, 0x200000, 0x300000, 0x400000, 0x500000):
                cpu.mem_map(address, 0x10000)
            cpu.mem_write(0x100000, bytes(template))
            cpu.mem_write(0x400024, struct.pack('<I', 0x600000))
            cpu.reg_write(arm.UC_ARM_REG_C1_C0_2, 0xF << 20)
            cpu.reg_write(arm.UC_ARM_REG_FPEXC, 1 << 30)
            cpu.reg_write(arm.UC_ARM_REG_CPSR, 0x10)  # choose bank before setting SP/LR
            regs = [getattr(arm, f'UC_ARM_REG_R{i}') for i in range(13)]
            initial = {reg: 0x100 + i for i, reg in enumerate(regs)}
            initial[arm.UC_ARM_REG_R8] = 0x400000
            initial[arm.UC_ARM_REG_SP] = 0x508000
            initial[arm.UC_ARM_REG_LR] = 0x12345678
            initial[arm.UC_ARM_REG_CPSR] = 0xA8050010  # NZCVQ, GE, user ARM mode
            initial[arm.UC_ARM_REG_FPSCR] = 0x00400000
            for i in range(32):
                initial[getattr(arm, f'UC_ARM_REG_D{i}')] = 0x1234567890000000 + i
            for reg, value in initial.items():
                cpu.reg_write(reg, value)
            seen = []

            def callback(machine, address, size, unused):
                if address != 0x200000:
                    return
                seen.append(machine.reg_read(arm.UC_ARM_REG_R0))
                self.assertEqual(machine.reg_read(arm.UC_ARM_REG_R1), initial[arm.UC_ARM_REG_R5])
                self.assertEqual(machine.reg_read(arm.UC_ARM_REG_SP) % 8, 0)
                resume = machine.reg_read(arm.UC_ARM_REG_LR)
                for reg in [*regs[:4], arm.UC_ARM_REG_R12, arm.UC_ARM_REG_LR]:
                    machine.reg_write(reg, 0xDEAD)
                for i in [*range(8), *range(16, 32)]:
                    machine.reg_write(getattr(arm, f'UC_ARM_REG_D{i}'), 0xBAD)
                machine.reg_write(arm.UC_ARM_REG_CPSR, 0x500A0010)
                machine.reg_write(arm.UC_ARM_REG_FPSCR, 0)
                machine.reg_write(arm.UC_ARM_REG_PC, resume)

            cpu.hook_add(UC_HOOK_CODE, callback)
            cpu.emu_start(0x100000, 0x300000, count=100)
            self.assertEqual(seen, [0x400000])
            self.assertEqual(cpu.reg_read(arm.UC_ARM_REG_PC), 0x300000)
            # Original ldr r4,[r8,#0x24]; mov r2,r4 must still execute.
            initial[arm.UC_ARM_REG_R4] = initial[arm.UC_ARM_REG_R2] = 0x600000
            for reg, value in initial.items():
                self.assertEqual(cpu.reg_read(reg), value, f'ARM register {reg}')


if __name__ == '__main__':
    unittest.main()
