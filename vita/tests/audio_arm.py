#!/usr/bin/env python3
"""Compare SPU2 output and state in a Vita ELF against the mixer that takes one frame after the other.

Execute the same generated ADPCM blocks, key events and register writes on both
ARM routines; the mixer of the ELF gets pieces of random length. No game files or
sound device are used. --count measures executed instructions, not wall time or
console FPS.
"""
import argparse
import math
import os
from pathlib import Path
import random
import struct
import subprocess
import tempfile

from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_THUMB
from unicorn.arm_const import (UC_CPU_ARM_CORTEX_A9, UC_ARM_REG_FPEXC,
                               UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP,
                               UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2)


class Mixer:
    def __init__(self, path, reference=False):
        self.reference = reference
        cpu = self.cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A9)
        cpu.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
        with open(path, 'rb') as stream:
            elf = ELFFile(stream)
            self.sym = {s.name: s['st_value'] for s in elf.get_section_by_name('.symtab').iter_symbols()}
            for seg in elf.iter_segments('PT_LOAD'):
                cpu.mem_map(seg['p_vaddr'], (seg['p_memsz'] + 4095) & ~4095)
                cpu.mem_write(seg['p_vaddr'], seg.data())
        self.spu = self.sym['gSpu']
        self.ram = 0x10000000
        self.end = self.ram + 0x210000
        cpu.mem_map(self.ram, self.end - self.ram)
        cpu.mem_write(self.spu, struct.pack('<I', self.ram))
        if not reference:  # tSpu::size, behind the others; the reference has none
            cpu.mem_write(self.spu + 4 + 48*120 + 16, struct.pack('<I', 0x200000))
        # Same weights for the two ELFs, including the quantization in SpuInit.
        for i in range(256):
            w = [math.exp(-1.56 * (k - 1 - i / 256)**2) for k in range(4)]
            kernel = struct.pack('<4h', *(int(x * 32767 / sum(w) + 0.5) for x in w))
            cpu.mem_write(self.sym['_ZL7gKernel'] + 8*i, kernel)
        self.count = 0

    def call(self, name, a, b):
        cpu = self.cpu
        cpu.reg_write(UC_ARM_REG_R0, a)
        cpu.reg_write(UC_ARM_REG_R1, b)
        cpu.reg_write(UC_ARM_REG_SP, self.end - 256)
        cpu.reg_write(UC_ARM_REG_LR, (self.end - 4) | 1)
        cpu.emu_start(self.sym[name] | 1, self.end - 4, count=10000000)
        assert cpu.reg_read(UC_ARM_REG_PC) == self.end - 4, name

    def setup(self, voices, limiter):
        cpu = self.cpu
        rng = random.Random(4237)
        cpu.mem_write(self.sym['gSpuLimiter'], bytes([limiter]))
        # tSpu on Vita: memory pointer, 48 voices of 120 bytes, master
        # levels of both cores, then IRQ address and two flags.
        cpu.mem_write(self.spu + 4 + 48*120, struct.pack('<4HI??', 0x3fff, 0x3850, 0x3200, 0x3fff,
                                                        24*256 + 16, True, False))
        for i in range(48):
            adsr = (0x0f0f, 0x1fc7) if i % 2 else (0x000f, 0x1fc0)
            if voices == 48 and i % 3 == 0:
                adsr = (0x0554, 0x4225)  # nonstationary envelopes
            pitch = [0xaaa, 0x1000, 0x756, 0x102b, 0x3fff, 0xffff, 0][i % 7]
            vol = (0, 0) if i % 11 == 0 else (rng.randrange(65536), rng.randrange(65536))
            registers = struct.pack('<5H2xI', *vol, pitch, *adsr, i*256)
            cpu.mem_write(self.spu + 4 + i*120, registers)
            for j in range(5):
                flags = 4 if j == 0 else (1 if i % 5 == 3 else 3) if j == 4 else 0
                data = bytes([rng.randrange(96), flags]) + bytes(rng.randrange(256) for _ in range(14))
                cpu.mem_write(self.ram + i*256 + j*16, data)
        for core in range(2):
            self.call('_Z8SpuKeyOnij', core, (1 << (voices//2)) - 1)

    def tick(self):  # one frame: only the reference has it
        at = self.end - 128
        self.call('_Z7SpuTickPiS_', at, at + 4)
        return struct.pack('<2H', *(x & 0xffff for x in struct.unpack('<2I', self.cpu.mem_read(at, 8))))

    def mix(self, frames):
        self.call('_Z11SpuUntilIrqi', frames, 0)
        frames = self.cpu.reg_read(UC_ARM_REG_R0)
        at = self.ram + 0x208000
        self.call('_Z6SpuMixPsi', at, frames)
        return frames, bytes(self.cpu.mem_read(at, 4 * frames))

    def irq(self, address=None):
        at = self.spu + 4 + 48*120 + 8
        if address is not None:
            self.cpu.mem_write(at, struct.pack('<I??', address, True, False))
        return struct.unpack('<I??', self.cpu.mem_read(at, 6))

    def state(self):
        """What the next frames depend on. A voice that is off starts anew."""
        result = [bytes(self.cpu.mem_read(self.spu + 4 + 48*120, 14))]
        for i in range(48):
            v = bytes(self.cpu.mem_read(self.spu + 4 + i*120, 120))
            fraction, envelope, phase, wait = struct.unpack_from('<Iiii', v, 104)
            if phase == 0:
                result.append(envelope)
                continue
            if self.reference:  # samples, index, history
                index = struct.unpack_from('<i', v, 92)[0]
                line = v[96:104] + v[36 + 2*index:92]
            else:  # the last four of the block before and the block, index
                index = struct.unpack_from('<i', v, 100)[0]
                line = v[36 + 2*index:100]
            result.append((v[:10], v[12:36], line, index, fraction, envelope, phase, wait))
        return result

    def begin_count(self):
        def record(cpu, address, length, user):
            self.count += 1
        self.hook = self.cpu.hook_add(UC_HOOK_CODE, record)
        self.cpu.ctl_flush_tb()

    def end_count(self):
        self.cpu.hook_del(self.hook)
        self.cpu.ctl_flush_tb()


def compare(stock, candidate, count):
    rng = random.Random(9124)
    for voices, limiter in ((0, True), (2, True), (10, True), (48, True), (48, False)):
        old, new = Mixer(stock, reference=True), Mixer(candidate)
        for mixer in (old, new):
            mixer.setup(voices, limiter)
            if count:
                mixer.begin_count()
        at = irqs = pieces = 0
        events = [('_Z9SpuKeyOffij', 0, 0xffffff), ('_Z8SpuKeyOnij', 1, 0x90000003),  # high bits ignored
                  ('_Z9SpuKeyOffij', 1, 0xffffff), ('_Z8SpuKeyOnij', 0, 0xffffff & ((1 << voices//2) - 1))]
        while at < 1536:
            frames, sound = new.mix(rng.choice((1, 2, 3, 4, 5, 7, 31, 64, 200, 256)))
            for i in range(frames):
                assert old.tick() == sound[4*i:4*i + 4], ('PCM mismatch', voices, limiter, at + i)
                assert old.irq()[2] <= (i == frames - 1), ('an interrupt inside a piece', voices, at + i, frames)
            assert new.state() == old.state(), ('SPU state mismatch', voices, limiter, at)
            at += frames
            pieces += 1
            irqs += old.irq()[2]
            if old.irq()[2] or rng.random() < 0.1:
                address = (24 + rng.randrange(max(voices//2, 1)))*256 + rng.randrange(5)*16
                old.irq(address), new.irq(address)
            if voices and rng.random() < 0.15:
                for mixer in (old, new):
                    mixer.call(*events[0])
                events.append(events.pop(0))
        if count:
            for mixer in (old, new):
                mixer.end_count()
        result = f'SPU2: {voices} voices, limiter {limiter}, {at} frames in {pieces} pieces, {irqs} interrupts, PCM and state match'
        if count:
            result += f' (ARM instructions a frame: {old.count//at} -> {new.count//at})'
        print(result)


def timing(path):
    m = Mixer(path)
    cpu = m.cpu
    ticks = m.sym['_ZN6CTimer13ms_nTickCountE']

    def read32(addr):
        return struct.unpack('<I', cpu.mem_read(addr, 4))[0]

    # Inactive stations resume at recorded position + 1500 * ticks + 100.
    # Use one second of original ticks at four update cadences.
    music = m.ram
    for schedule in ([1]*30, [2]*15, [0, 1]*30, [1, 2]*10):
        cpu.mem_write(music + 0x18, struct.pack('<3I', 1000000, 321, 0) * 54)
        for n in schedule:
            cpu.mem_write(ticks, struct.pack('<I', n))
            m.call('_ZN13cMusicManager17UpdateTrackTimersEv', music, 0)
        assert all(read32(music + 0x20 + 12*i) == 30 for i in range(53))
        assert read32(music + 0x20 + 12*53) == 0
        m.call('_ZN13cMusicManager16GetTrackStartPosEh', music, 0)
        assert cpu.reg_read(UC_ARM_REG_R0) == 321 + 30*1500 + 100

    # memcpy normally calls a firmware stub. A sentinel sample index prevents
    # re-queueing the test voice after the release update.
    def copy(cpu, address, length, user):
        dst, src, size = (cpu.reg_read(r) for r in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2))
        cpu.mem_write(dst, bytes(cpu.mem_read(src, size)))
        cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

    addr = m.sym['memcpy'] & ~1
    cpu.hook_add(UC_HOOK_CODE, copy, begin=addr, end=addr)
    audio = m.ram + 0x1000
    cpu.mem_write(audio + 0x90, b'\1')  # m_nActiveQueue
    cpu.mem_write(audio + 0x1caa, b'\1')  # one release in queue 0
    sample = audio + 0xa0
    cpu.mem_write(sample + 8, b'\xff'*4)
    for n, frames, volume, expected in ((0, 4, 40, (4, 40)), (1, 4, 40, (3, 30)),
                                       (2, 4, 40, (2, 20)), (2, 1, 40, (0, 20)),
                                       (2, 4, 18, (0, 18))):
        cpu.mem_write(ticks, struct.pack('<I', n))
        cpu.mem_write(sample + 0x18, bytes([volume]))
        cpu.mem_write(sample + 0x44, struct.pack('<I', frames))
        cpu.mem_write(sample + 0x50, bytes([10]))
        m.call('_ZN13cAudioManager18AddReleasingSoundsEv', audio, 0)
        assert (read32(sample + 0x44), cpu.mem_read(sample + 0x18, 1)[0]) == expected
    print('audio: 53 station clocks and saturating sample releases OK')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('elf')
    parser.add_argument('--count', action='store_true')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as temporary:
        stock = Path(temporary) / 'scalar.elf'
        root = Path(__file__).resolve().parents[2]
        compiler = Path(os.environ['VITASDK']) / 'bin/arm-vita-eabi-g++'
        subprocess.run([compiler, '-O3', '-fwrapv', '-ffp-contract=off',
                        '-mcpu=cortex-a9', '-mfpu=neon', '-mfloat-abi=hard',
                        '-fno-tree-vectorize', '-fno-tree-slp-vectorize',
                        *[f'-ffixed-s{i}' for i in range(26, 32)],
                        '-ffunction-sections', '-fdata-sections', '-nostdlib',
                        '-Wl,--gc-sections,-e,_Z7SpuTickPiS_,-u,_Z8SpuKeyOnij,-u,_Z9SpuKeyOffij',
                        root / 'vita/tests/spu_reference.cpp', '-o', stock], check=True)
        compare(stock, args.elf, args.count)
        timing(args.elf)
