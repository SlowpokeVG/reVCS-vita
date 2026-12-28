#!/usr/bin/env python3
"""Execute the build's PS2 float replacements on an emulated Cortex-A9.

Requires unicorn, pyelftools, and the Vita compiler. No game data is used.
"""
import ast
import os
import re
import struct
import subprocess
import tempfile
from pathlib import Path

from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB
from unicorn.arm_const import UC_CPU_ARM_CORTEX_A9, UC_ARM_REG_FPEXC, UC_ARM_REG_LR, UC_ARM_REG_SP
from unicorn import arm_const


def bits(value):
    return struct.unpack('<I', struct.pack('<f', value))[0]


def transformer():
    source = Path(__file__).resolve().parents[1] / 'build.py'
    tree = ast.parse(source.read_text())
    selected = [n for n in tree.body if
                isinstance(n, ast.FunctionDef) and n.name == 'ps2' or
                isinstance(n, ast.Assign) and any(isinstance(t, ast.Name) and t.id == 'FLOAT'
                                                  for t in n.targets)]
    namespace = {'re': re}
    exec(compile(ast.Module(body=selected, type_ignores=[]), str(source), 'exec'), namespace)
    return namespace['ps2']


def run_one(rewrite, operation, initial, destination, expected):
    assembly = '\t.syntax unified\n\t.text\n\t.thumb\n\t.global abi_probe\n\t.thumb_func\nabi_probe:\n'
    assembly += '\t' + operation + '\n\tbx lr\n'
    compiler = os.environ['VITASDK'] + '/bin/arm-vita-eabi-gcc'
    with tempfile.TemporaryDirectory() as directory:
        source = Path(directory) / 'probe.s'
        obj = Path(directory) / 'probe.o'
        source.write_text(rewrite(assembly))
        subprocess.check_call([compiler, '-mcpu=cortex-a9', '-mfpu=neon', '-mfloat-abi=hard',
                               '-c', str(source), '-o', str(obj)])
        with obj.open('rb') as stream:
            elf = ELFFile(stream)
            code = elf.get_section_by_name('.text').data()

    cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A9)
    cpu.mem_map(0x1000, 0x2000)
    cpu.mem_write(0x1000, code)
    cpu.mem_map(0x8000, 0x2000)
    cpu.reg_write(UC_ARM_REG_SP, 0x9000)
    cpu.reg_write(UC_ARM_REG_LR, 0x2001)
    cpu.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
    for i, value in enumerate(initial):
        cpu.reg_write(getattr(arm_const, 'UC_ARM_REG_S%d' % (26 + i)), value)
    cpu.emu_start(0x1001, 0x2000, count=10000)
    assert cpu.reg_read(UC_ARM_REG_SP) == 0x9000, operation
    for i, value in enumerate(initial):
        register = 26 + i
        actual = cpu.reg_read(getattr(arm_const, 'UC_ARM_REG_S%d' % register))
        assert actual == (expected if register == destination else value), (
            operation, register, hex(actual), hex(expected if register == destination else value))
    if destination == 0:
        assert cpu.reg_read(arm_const.UC_ARM_REG_S0) == expected, operation


def main():
    rewrite = transformer()
    baseline = [bits(10.5), bits(11.5), bits(6.0), bits(13.5), bits(-2.0), bits(-9.0)]
    run_one(rewrite, 'vdiv.f32\ts0, s28, s30', baseline, 0, bits(-3.0))
    run_one(rewrite, 'vdiv.f32\ts28, s28, s30', baseline, 28, bits(-3.0))
    run_one(rewrite, 'vsqrt.f32\ts26, s31', baseline, 26, bits(3.0))
    negative = baseline.copy()
    negative[0] = bits(-3.5)
    run_one(rewrite, 'vcvt.u32.f32\ts30, s26', negative, 30, 0xfffffffd)
    print('ARM float replacements preserve s26-s31 and produce expected results')


if __name__ == '__main__':
    main()
