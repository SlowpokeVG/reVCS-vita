#!/usr/bin/env python3
"""Builds reVCS for the Vita: build.py <repository root> <work directory> <version> [-DNAME ...]
A version that ends in -trace has the launcher, the recorder and the tests in it, any other one is the build for playing.
Paths of the toolchain come from the environment: VITASDK, REVCS_VITAGL (directory with libvitaGL.a, and its vitaGL.h under source/), REVCS_ZLIB (sources of zlib 1.3.1)."""
import glob, os, re, subprocess, sys, json
import struct, zipfile, zlib
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
R, W, VERSION = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2]), sys.argv[3]
TRACE = VERSION.endswith('-trace')
EXTRA = sys.argv[4:] + ['-DREVCS_TRACE'] + ([] if TRACE else ['-DREVCS_RELEASE']) + [ '-iquote', HERE + '/platform']
SDK = os.environ['VITASDK']
GL, ZLIB = os.environ['REVCS_VITAGL'], os.environ['REVCS_ZLIB']
BIN = SDK + '/bin/arm-vita-eabi-'
# An incomplete port can still link without calling the Vita platform hooks.
for source, hook in [('skel/audio/host.cpp', 'VitaAudioOpen'), ('rw/gfx.cpp', 'VitaDrawFPS')]:
	with open(R + '/src/' + source) as f:
		if hook not in f.read():
			sys.exit('Missing Vita hook %s in %s; use this repository source tree.' % (hook, source))
os.makedirs(W + '/o', exist_ok=True)
listed = lambda name: [l.strip() for l in open(R + '/' + name) if l.strip() and l[0] != '#']
base = os.path.basename

# ----- which files
game = listed('cmake/game_files.txt')
unwanted = {n + '.cpp' for n in listed('pc/not_linked.txt')} | {n + '.cpp' for n in 'VertexProgram RslLight RslSkin RslMaterial DmaController DrawingBuffers'.split()}
replaced = {'SdlWindow.cpp', 'SdlInput.cpp', 'SdlSound.cpp', 'DeviceState.cpp', 'EmptyDevice.cpp', 'Crash.cpp', 'shaders.cpp'}	# by revcs-vita/vita
own = [os.path.relpath(f, R + '/src') for d in ('fakersl', 'rw', 'skel', 'extras') for f in sorted(glob.glob(R + '/src/' + d + '/**/*.cpp', recursive=True))]
own = [f for f in own if f not in game and '/test/' not in f and '/audio/' not in f and '/film/' not in f and base(f) not in replaced and base(f) not in unwanted]
unwanted |= {base(f) for f in own if f.startswith('fakersl/')}	# those files of the original have a twin there
original = [f for f in game if f.endswith('.cpp') and base(f) not in unwanted]
order = {n: i for i, n in enumerate(listed('cmake/ctor_order.txt'))}	# constructors of global variables run in the order of the original
original.sort(key=lambda f: order.get(base(f), len(order)))

directories = ['rsl', 'fakersl']
for f in game + ['rw/x', 'skel/x', 'extras/x']:
	if os.path.dirname(f) not in directories: directories.append(os.path.dirname(f))
quoted = sum((['-iquote', R + '/src/' + d] for d in directories), []) + ['-iquote', R + '/pc', '-I' + R + '/vendor/librw']

# ----- flags
# The 32-bit disc layout uses 4-byte enums. Keep all consumers of shared headers consistent.
machine = '-mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -mtune=cortex-a9 -Wl,-q -fsigned-char -ffp-contract=off -fno-pie -fno-short-enums'.split() + ['-ffixed-s%d' % i for i in range(26, 32)]
abi = '-fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-stack-protector -fno-strict-aliasing -fwrapv -fno-delete-null-pointer-checks -fcheck-new -O2 -fno-tree-vectorize -fno-tree-slp-vectorize -w'.split()
names = ['-DGTA_VCS', '-DLCS_PC', '-DLCS_SDL', '-DLCS_LIBRW', '-DSDL_MAIN_HANDLED', '-DGAME_ENV="VCS_"']
forced = ['-include', R + '/cmake/game_names.h']
old = ['-std=gnu++98', '-fpermissive', '-ftrivial-auto-var-init=zero', '-fno-aggressive-loop-optimizations']
new = ['-std=gnu++17', '-fpermissive', '-fno-sized-deallocation']
floats = ['-freciprocal-math', '-fdisable-tree-recip']	# products of constants as the compiler of the PS2 made them, but no division by multiplication
exact = ['-fno-math-errno'] + ['-fno-builtin-%sf' % f for f in 'sin cos tan asin acos atan atan2 exp fmod pow floor ceil'.split()]
librw = ['-I' + R + '/vendor/librw', '-DRW_GL3', '-DRW_VULKAN', '-DLIBRW_SDL2', '-DLODEPNG_NO_COMPILE_CPP']
vita = ['-I' + HERE + '/platform', '-I' + GL + '/source', '-I' + SDK + '/arm-vita-eabi/include']
system = ['-DLCS_SYSTEM_NEW']

# Fail before compiling the game if the target ABI or the source patch is stale.
subprocess.check_call([BIN + 'g++'] + machine + abi + new + names + forced + quoted + EXTRA +
                      ['-fsyntax-only', HERE + '/tests/disc_layout.cpp'])

jobs = []	# source, object, flags, in the order of the link
def add(path, flags, name=None):
	jobs.append((path, W + '/o/' + (name or os.path.relpath(path, R)).replace('/', '_').replace('..', '') + '.o', flags))
for f in original: add(R + '/src/' + f, abi + old + floats + exact + names + forced + quoted)
for f in ('small', 'pending'): add(R + '/pc/%s.cpp' % f, abi + old + floats + exact + names + forced + quoted)
add(R + '/pc/vu0.cpp', abi + old + floats + exact + names + forced + quoted)
for f in sorted(glob.glob(R + '/src/libm/*.cpp')): add(f, abi + old + exact + names + forced + quoted)
for f in own: add(R + '/src/' + f, abi + new + exact + names + forced + librw + vita + (system if f.startswith(('fakersl/', 'rw/')) else []) + quoted)
sound = abi + ['-std=gnu++17', '-O3', '-DGAME_ENV="VCS_"', '-iquote', R + '/src/leeds', '-iquote', R + '/src/skel', '-iquote', R + '/src/skel/audio', '-I' + R + '/src/skel', '-DO_CLOEXEC=0', '-DLCS_PC', '-DGTA_VCS']
for f in sorted(glob.glob(R + '/src/skel/audio/*.cpp')): add(f, sound)
for f in sorted(glob.glob(R + '/src/skel/film/*.cpp')): add(f, sound + ['-ftree-vectorize', '-ftree-slp-vectorize'])
V = HERE + '/platform/'
revision = subprocess.check_output(['git', 'rev-parse', '--short=12', 'HEAD'], cwd=R, text=True).strip()
for f in ('skel_vita', 'program_log') + (('trace_menu', 'trace_series', 'trace_vita') if TRACE else ('release_vita',)):
	add(V + f + '.cpp', new + abi + ['-DREVCS_VITA_VERSION="%s"' % VERSION, '-DREVCS_REVISION="%s"' % revision] + sound[len(abi):] + librw + vita + ['-iquote', R + '/src/rw'], 'vita_' + f)
for f in ('gl3_vita', 'shaders_vita', 'render_threads', 'pass_timers'): add(V + f + '.cpp', new + abi + ['-O2'] + librw + vita + ['-iquote', R + '/src/rw', '-iquote', R + '/src/fakersl', '-iquote', R + '/src/skel', '-DGAME_ENV="VCS_"'], 'vita_' + f)
add(V + 'fast_mem.cpp', new + abi + ['-fno-builtin'], 'vita_fast_mem')
rw = R + '/vendor/librw/src/'
for f in sorted(glob.glob(rw + '*.cpp') + glob.glob(rw + 'd3d/*.cpp') + glob.glob(rw + 'ps2/*.cpp') + [rw + 'gl/gl3.cpp', rw + 'gl/wdgl.cpp', rw + 'lodepng/lodepng.cpp']):
	add(f, ['-std=gnu++17', '-w', '-O2', '-fno-exceptions', '-fno-rtti', '-fno-strict-aliasing', '-fwrapv'] + librw + vita)
for f in 'adler32 crc32 inffast inflate inftrees'.split(): add(	# zutil has only what the game brings itself
	ZLIB + '/%s.c' % f, ['-w', '-O2', '-DHAVE_UNISTD_H'], 'zlib_' + f)

# ----- floats of the PS2: no infinity and no NaN from a division, the root of the absolute value, negative numbers to unsigned as to signed.
# The compiler can keep live values in s26-s31 despite -ffixed-s26..s31 (it allocates
# their overlapping d registers). Preserve those registers around each trampoline.
# The branch in place of the original instruction keeps the compiler's layout intact.
FLOAT = re.compile(r'^\t(vdiv\.f32|vsqrt\.f32|vcvt\.u32\.f32)\t(s\d+), (s\d+)(?:, (s\d+))?$')
RULES = 3
def ps2(text):
	section, ends, out = '.text', {}, []
	for line in text.split('\n'):
		m = FLOAT.match(line)
		if m is None:
			if line.startswith(('\t.text', '\t.section\t.text')): section = line.strip()
			elif line.startswith(('\t.section', '\t.data', '\t.bss')): section = None
			out.append(line)
			continue
		op, a, b, c = m.groups()
		# Reserve source and result slots before saving the scratch registers.
		# This also handles source or destination operands that alias a scratch.
		slots = 12 if c else 8
		new = ['sub.w\tsp, sp, #%d' % slots, 'vstr\t%s, [sp, #0]' % b]
		if c: new.append('vstr\t%s, [sp, #4]' % c)
		new.append('vpush\t{d13-d15}')
		if op == 'vdiv.f32':
			new += ['vldr\ts28, [sp, #24]', 'vldr\ts30, [sp, #28]',
				'vdiv.f32\ts30, s28, s30', 'vstr\ts30, [sp, #32]',
				'vldr\ts28, [sp, #24]', 'vldr\ts30, [sp, #28]',
				'veor\td14, d14, d15', 'vldr\ts30, [sp, #32]',
				'vmvn.i32\td13, #0x80000000', 'vbic.i32\td13, #0x00800000',
				'vabs.f32\td15, d15', 'vmin.u32\td15, d15, d13',
				'vshr.u32\td14, d14, #31', 'vsli.32\td15, d14, #31',
				'vstr\ts30, [sp, #32]']
		elif op == 'vsqrt.f32':
			new += ['vldr\ts30, [sp, #24]', 'vabs.f32\ts30, s30',
				'vsqrt.f32\ts30, s30', 'vstr\ts30, [sp, #28]']
		else:
			new += ['vldr\ts28, [sp, #24]', 'vcvt.u32.f32\ts28, s28',
				'vldr\ts30, [sp, #24]', 'vcvt.s32.f32\ts30, s30',
				'vmax.u32\td14, d14, d15', 'vstr\ts28, [sp, #28]']
		new += ['vpop\t{d13-d15}', 'vldr\t%s, [sp, #%d]' % (a, slots - 4), 'add.w\tsp, sp, #%d' % slots]
		n = sum(map(len, ends.values()))
		ends.setdefault(section, []).append(['.LPS2_%d:' % n] + ['\t' + l for l in new] + ['\tb.w\t.LPS2_BACK_%d' % n])
		out += ['\tb.w\t.LPS2_%d' % n, '.LPS2_BACK_%d:' % n]
	for s, parts in ends.items():
		out += ['\t' + s, '\t.align\t2', '\t.thumb', '\t.syntax unified'] + sum(parts, [])
	return '\n'.join(out) + '\n'

def fresh(source, out, key):
	try:
		if open(out + '.key').read() != key: return False
		t = os.path.getmtime(out)
		for d in open(out + '.d').read().replace('\\\n', ' ').split(':', 1)[1].split():
			if os.path.getmtime(d) > t: return False
		return True
	except OSError: return False
def compile(job):
	source, out, flags = job
	cc = BIN + ('gcc' if source.endswith('.c') else 'g++')
	command = [cc] + machine + flags + EXTRA
	key = json.dumps(command) + str(RULES)
	if fresh(source, out, key): return None
	p = subprocess.run(command + ['-MMD', '-MF', out + '.d', '-MT', 'x', '-S', source, '-o', out + '.s'], capture_output=True, text=True)
	if p.returncode: return source + '\n' + '\n'.join([l for l in p.stderr.splitlines() if 'error' in l][:12] or p.stderr.splitlines()[-5:])
	text = open(out + '.s').read()
	if source.startswith(R + '/src/') and '/audio/' not in source or source.startswith(R + '/pc/'): open(out + '.s', 'w').write(ps2(text))
	p = subprocess.run([cc] + machine[:4] + ['-c', '-x', 'assembler', out + '.s', '-o', out], capture_output=True, text=True)
	os.remove(out + '.s')
	if p.returncode: return source + '\n' + p.stderr[:800]
	open(out + '.key', 'w').write(key)
	return ''
with ThreadPoolExecutor(int(os.environ.get('JOBS', '4'))) as e: results = list(e.map(compile, jobs))
bad = [r for r in results if r]
print('%d files, %d compiled, %d failed' % (len(jobs), sum(r == '' for r in results), len(bad)))
for b in bad: print(b)
if bad: sys.exit(1)

# ----- link and pack
elf = W + '/reVCS-%s.elf' % VERSION
stubs = 'SceShaccCg SceKernelDmacMgr SceGxm SceDisplay SceCtrl SceTouch SceRtc SceAudio ScePower SceAppMgr SceAppUtil SceCommonDialog SceSysmodule SceIofilemgr SceLibKernel SceKernelThreadMgr'.split()
open(W + '/objects.txt', 'w').write('\n'.join(j[1] for j in jobs))
link = [BIN + 'g++'] + machine[:4] + ['-Wl,-q', '-Wl,--defsym,__sce_headroom=0x10000', '-Wl,--no-enum-size-warning', '-Wl,-Map,' + W + '/reVCS.map', '@' + W + '/objects.txt', '-o', elf, '-L' + GL,
	'-lvitaGL', '-lvitashark', '-lSceShaccCgExt', '-lmathneon', '-ltaihen_stub_weak'] + ['-l%s_stub' % s for s in stubs] + ['-Wl,--whole-archive', '-lpthread', '-Wl,--no-whole-archive', '-lstdc++', '-lm']
p = subprocess.run(link, capture_output=True, text=True)
if p.returncode:
	missing = sorted(set(re.findall(r"undefined reference to `([^']*)'", p.stderr)))
	print('undefined: %d' % len(missing)); print('\n'.join(missing[:120]))
	print('\n'.join([l for l in p.stderr.splitlines() if 'undefined' not in l and 'in function' not in l][:40]))
	sys.exit(1)
subprocess.check_call([BIN + 'size', elf])
def run(tool, *a): subprocess.check_call([SDK + '/bin/' + tool, *a])
run('vita-elf-create', elf, W + '/reVCS.velf')
run('vita-make-fself', '-c', W + '/reVCS.velf', W + '/eboot.bin')
app_version = open(HERE + ('/APP_VERSION' if TRACE else '/RELEASE_APP_VERSION')).read().strip()
if not re.fullmatch(r'[0-9]{2}\.[0-9]{2}', app_version):
	sys.exit('The version of the package must have the Vita package format NN.NN')
title, name = ('REVCS0002', 'reVCS TRACE ' + VERSION) if TRACE else ('REVCS0001', 'reVCS')
run('vita-mksfoex', '-s', 'TITLE_ID=' + title, '-s', 'APP_VER=' + app_version, '-d', 'ATTRIBUTE2=12', name, W + '/param.sfo')
art = HERE + '/sce_sys/'
vpk = W + '/reVCS-vita-%s.vpk' % VERSION
if os.path.exists(vpk): os.remove(vpk)
pictures = ['icon0.png', 'pic0.png'] + ['livearea/contents/' + n for n in ('bg.png', 'startup.png', 'template.xml')]
run('vita-pack-vpk', '-s', W + '/param.sfo', '-b', W + '/eboot.bin', *sum((['-a', art + n + '=sce_sys/' + n] for n in pictures), []),
	*sum((['-a', f + '=loading/' + os.path.basename(f)] for f in sorted(glob.glob(HERE + '/loading/*.png'))), []), vpk)	# loading_edges.py

# As in tools/quick_rebuild.sh, verify the version in the packed SELF itself.
with zipfile.ZipFile(vpk) as package:
	data = package.read('eboot.bin')
	header = struct.unpack_from('<9Q', data, 0x20)
	elf_off, info_off = header[2], header[5]
	phnum, = struct.unpack_from('<H', data, elf_off + 0x2c)
	version = ('reVCS for the Vita ' + VERSION + ', built ').encode()
	for i in range(phnum):
		offset, length, compression, _ = struct.unpack_from('<4Q', data, info_off + 32 * i)
		segment = data[offset:offset + length]
		if version in (zlib.decompress(segment) if compression == 2 else segment):
			break
	else:
		sys.exit('Wrong or missing reVCS version in packaged eboot.bin')
print(vpk, os.path.getsize(vpk))
