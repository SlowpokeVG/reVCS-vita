// The gl3 platform of librw as reVCS uses it (the interface of its Vulkan backend: RW_GL3 + RW_VULKAN), on vitaGL.
// Only what gfx.cpp and fakersl call: textures, pictures that are drawn to, meshes, shaders with named uniforms, states, the end of a frame.
// The game owns librw state. The optional submit queue gives vitaGL a single CPU2 owner.
#include <rw.h>
#undef glUniform1fv
#undef glUniform2fv
#undef glUniform3fv
#undef glUniform4fv
#undef glUniformMatrix4fv
#undef glUniform1iv
#undef glUniform2iv
#undef glUniform3iv
#undef glUniform4iv
#undef glUniform1i
#undef glUniform1f
#undef glUniform4f
#undef glUniform4i
#include <vitaGL.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/clib.h>
#include <psp2/io/stat.h>
#include <string>
#include <vector>
#include <atomic>
#include <algorithm>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>
#include <arm_neon.h>
#include "gl3_vita.h"
#include "paths.h"
#include "fps_overlay.h"
#include "trace_vita.h"
#include "render_submit.h"
#include "lean_shaders.h"
#include "lean_world.h"
#include "pass_timers.h"
#include "program_log.h"
#include <psp2/display.h>

namespace rw {
namespace gl3 {

namespace gpu = revcs::gpu;

template<auto Function, class... Args>
static void QueueGL(Args... args)
{
	gpu::post([=]{ Function(args...); });
}

// The same for what may go to the tape (render_submit.h)
template<auto Function, class... Args>
static void KeepGL(Args... args)
{
	gpu::postKept([=]{ Function(args...); });
}

sVitaCounters gVita;
float32 pipelineTime;
const char *shaderDecl = "";
Shader *im2dOverrideShader, *currentShader;
UniformRegistry uniformRegistry;
int32 nativeRasterOffset;

enum { SCREEN_WIDTH = 960, SCREEN_HEIGHT = 544 };
static float Ms(SceUInt64 from) { return (sceKernelGetProcessTimeWide() - from) / 1000.0f; }

// ----- what lets the game thread go on without the GL owner

// Names of buffers and textures, made ahead by the GL owner at every swap. A
// new model or texture then needs no round trip. One producer, one consumer.
struct NamePool {
	enum { Size = 256 };
	void (*const make)(GLsizei, GLuint *);
	GLuint names[Size];
	std::atomic<unsigned> made, taken;

	void fill() // GL owner
	{
		unsigned at = made.load(std::memory_order_relaxed);
		while(at - taken.load(std::memory_order_acquire) < Size){
			GLuint name = 0;
			make(1, &name);
			if(!name) return;
			names[at % Size] = name;
			made.store(++at, std::memory_order_release);
		}
	}

	GLuint take() // game thread, and the one that draws
	{
		GLuint name = 0;
		if(!gpu::active()){
			make(1, &name);
			return name;
		}
		// Nobody writes to a place again before it is counted as taken.
		for(unsigned at = taken.load(std::memory_order_acquire);;){
			if(at == made.load(std::memory_order_acquire)){
				gpu::call([this]{ fill(); });
				at = taken.load(std::memory_order_acquire);
				if(at == made.load(std::memory_order_acquire)) return 0;
			}
			name = names[at % Size];
			if(taken.compare_exchange_weak(at, at + 1, std::memory_order_acq_rel, std::memory_order_acquire)) return name;
		}
	}
};
static NamePool gBufferNames{[](GLsizei n, GLuint *names){ glGenBuffers(n, names); }, {}, {}, {}};
static NamePool gTextureNames{[](GLsizei n, GLuint *names){ glGenTextures(n, names); }, {}, {}, {}};

// Input that belongs to a queued command: the GL owner frees it. The bound
// keeps a loading screen from holding many megabytes of copies; past it the
// caller waits for the queue instead, as it always did.
static std::atomic<unsigned> gStaged;
enum { MaxStaged = 8 * 1024 * 1024 };
static bool
Hand(unsigned bytes)
{
	if(!gpu::active() || !revcs::trace::enabled(revcs::trace::AsyncUploads) || bytes > MaxStaged ||
	   gStaged.load(std::memory_order_relaxed) > MaxStaged - bytes) return false;
	gStaged.fetch_add(bytes, std::memory_order_relaxed);
	revcs::trace::hit(revcs::trace::AsyncUploads);
	return true;
}
static uint8 *
Stage(unsigned bytes)
{
	if(!Hand(bytes)) return nil;
	uint8 *memory = (uint8*)malloc(bytes);
	if(!memory) gStaged.fetch_sub(bytes, std::memory_order_relaxed);
	return memory;
}
static void
Release(void *memory, unsigned bytes) // GL owner
{
	free(memory);
	gStaged.fetch_sub(bytes, std::memory_order_relaxed);
}

// Textures and buffers are made by the game thread while another one draws,
// and destroyed by that one.
static void Count(unsigned &counter, int by) { __atomic_fetch_add(&counter, unsigned(by), __ATOMIC_RELAXED); }

struct sMemoryPools { unsigned capacity[3], free[3]; };
static sMemoryPools memoryPools;
static bool memoryPoolsRequested;

static void ReadMemoryPools(sMemoryPools &out)
{
	const vglMemType pools[] = { VGL_MEM_RAM, VGL_MEM_VRAM, VGL_MEM_PHYCONT };
	for(unsigned i = 0; i < 3; ++i){
		out.capacity[i] = vglMemTotal(pools[i]);
		out.free[i] = out.capacity[i] ? vglMemFree(pools[i]) : 0;
	}
}

void VitaMemoryPools(unsigned (&capacity)[3], unsigned (&free)[3])
{
	// In threaded mode the next present brings new numbers with its results.
	// HUD polling adds no queue barrier.
	if(gpu::active()) memoryPoolsRequested = true;
	else ReadMemoryPools(memoryPools);
	memcpy(capacity, memoryPools.capacity, sizeof(capacity));
	memcpy(free, memoryPools.free, sizeof(free));
}

const char *vkCacheDir() { return REVCS_ROOT "/shaders"; }

// ----- uniforms: values by name, every shader takes over what has changed since it was used last
static uint32 gUniformChanges = 1;	// of all of them: a shader that has seen this one need not look through them

int32
findUniform(const char *name)
{
	for(int32 i = 0; i < uniformRegistry.numUniforms; i++)
		if(strcmp(uniformRegistry.uniforms[i].name, name) == 0) return i;
	return -1;
}

int32
registerUniform(const char *name, UniformType type, int32 num)
{
	int32 i = findUniform(name);
	if(i >= 0) return i;
	if(uniformRegistry.numUniforms >= MAX_UNIFORMS) return -1;
	Uniform &u = uniformRegistry.uniforms[i = uniformRegistry.numUniforms++];
	u.name = strdup(name);
	u.type = type; u.num = num; u.serialNum = 1;
	u.data = calloc(num, type == UNIFORM_MAT4 ? 64 : 16);
	return i;
}

// While Replay.cpp draws the pictures of a tick, what it has made for one of them (matrices, bones) stays where it is until the card's thread is done with that picture, and
// what belongs to the tick even longer. Nothing of it is copied into the packets then: they say where it lies, and what belongs to the picture by its place in the memory of the
// picture. So the same packets do for the next one, whose memory is another one: see VitaTapeOpen
static const char *gPictureFrom;	// nil: nothing stays, all of it is copied
static uint32 gPictureSize;

void
VitaPictureMemory(const void *from, unsigned size)
{
	if(!gpu::active()) from = nil;
	gPictureFrom = (const char*)from; gPictureSize = size;
	if(from) gpu::post([=]{ gpu::pictureMemory = (const char*)from; });
}
bool VitaRefers() { return gPictureFrom != nil; }

static inline uint32
Reference(const void *p)	// the lowest bit: from the start of that memory
{
	const uint32 at = (const char*)p - gPictureFrom;
	return at < gPictureSize ? at | 1 : (uint32)(uintptr)p;
}
static inline const float *Referred(uint32 r) { return (const float*)(r & 1 ? gpu::pictureMemory + (r - 1) : (const char*)(uintptr)r); }	// GL owner

#ifdef REVCS_TRACE
// Only the game thread writes the registry. Keep the unused tail from the
// previous pose, exactly as the padded array in DrawMeshNow does.
static int32 boneUniform = -1, boneRows;
static uint32 boneSerial;
// Those that are not copied. While they are the last ones the registry holds something older under their number
static struct { int32 id; const float *at; int32 rows; } gBones = { -1 };

void
VitaSetBones(int id, const float *bones, unsigned count, unsigned serial)
{
	static unsigned before; // the serial of the last ones, 0: not known
	if(id < 0 || !count || (serial && serial == before)) return;
	before = serial;
	Uniform &u = uniformRegistry.uniforms[id];
	const unsigned matrices = std::min(count, unsigned(u.num));
	if(gPictureFrom){
		gBones = { id, bones, int32(matrices * 4) };
		u.serialNum++;
		gUniformChanges++;
		return;
	}
	const size_t bytes = matrices * 16 * sizeof(float);
	if(gBones.id != id && memcmp(u.data, bones, bytes) == 0) return;
	const bool tail = gBones.id != id; // the shader that had the ones before has what the registry holds behind these
	gBones.id = -1;
	memcpy(u.data, bones, bytes);
	boneUniform = tail ? id : -1;
	boneRows = matrices * 4;
	boneSerial = ++u.serialNum;
	gUniformChanges++;
}
#endif

// The rows of a part of a model go from where Replay.cpp keeps them straight into the packet of its draw, or stay there. While they are the last ones the
// registry holds something older under their number
static struct { int32 id; const float *toScreen, *others; int32 numOthers; uint32 serial; bool decal; } gRows = { -1 };

void
VitaSetRows(int32 id, const float *toScreen, uint32 serial, const float *others, uint32 numOthers, bool decal)
{
	if(serial && gRows.id == id && gRows.serial == serial && gRows.others == others && gRows.decal == decal) return;
	gRows = { id, toScreen, others, (int32)numOthers, serial, decal };
	uniformRegistry.uniforms[id].serialNum++;
	gUniformChanges++;
}

static inline void CopyRow(float *to, const float *from) { vst1q_f32(to, vld1q_f32(from)); }

static inline void
JoinRows(float *to, int32 rows, const float *toScreen, const float *others, int32 numOthers, bool decal)
{
	int32 r = 0;
	for(; r < 4 && r < rows; r++) CopyRow(to + r * 4, toScreen + r * 4);
	const int32 end = std::min(rows, 4 + numOthers);
	for(others -= 16; r < end; r++) CopyRow(to + r * 4, others + r * 4);
	for(; r < rows; r++) vst1q_f32(to + r * 4, vdupq_n_f32(0.0f));
	if(rows > 9) to[39] = decal;	// the far plane in the constants
}
static void CopyRows(float *to, int32 rows) { JoinRows(to, rows, gRows.toScreen, gRows.others, gRows.numOthers, gRows.decal); }

void
setUniform(int32 id, void *data)
{
	if(id < 0) return;
	Uniform &u = uniformRegistry.uniforms[id];
	const size_t size = u.num * (u.type == UNIFORM_MAT4 ? 64 : 16);
	if(id == gRows.id) gRows.id = -1;
#ifdef REVCS_TRACE
	else if(id == gBones.id) gBones.id = -1;
#endif
	else if(memcmp(u.data, data, size) == 0) return;
	memcpy(u.data, data, size);
	u.serialNum++;
	gUniformChanges++;
}
void flushUniforms() {}
int32 registerBlock(const char *) { return -1; }
int32 findBlock(const char *) { return -1; }

struct VkShaderData {
	struct sPlace { GLint at, atVertex; int32 rows, rowsVertex, id; uint32 serial; } places[MAX_UNIFORMS];
	int32 active, numPlaces;	// registered when the places were looked up
	GLint flip;
	float flipNow;
	uint32 attributes;	// mask of the locations that the vertex program reads
	bool layoutTried, layoutRefused;
	VkGeoBuffers *layout;
	bool second, third, fourth;	// it has tex1, tex2, tex3
	uint16 vertexSteps, pixelSteps, pixelRegisters;	// instructions, and registers for values in between
	uint32 seen;		// of gUniformChanges
	uint32 epoch;		// of gEpoch: what is known of the program on the card is from then
	uint32 mostWrites, mostBytes;	// when all of them change
	Shader *lean;		// does the same with less work, see lean_world.h
	Shader *leaves[2];	// and for one side of the test each (LEAF)
};

static GLuint gProgram;	// that is bound when the commands so far are done, 0: not known
static uint32 gEpoch = 1;	// another one: nobody knows any more what uniforms the programs have, see ForgetCard

static const char *const gAttributes[] = { "in_pos", "in_uv", "in_colour", "in_normal", "in_weights", "in_bones" };
enum { NUM_ATTRIBUTES = 6 };

// The instructions of a program, without the part that runs once for each draw.
// Words of the header of SceGxmProgram: 13 registers, 15 instructions
static unsigned
GxpWord(GLuint shader, unsigned word)
{
	const uint32 *gxp = (const uint32*)vglGetShaderGxp(shader);
	return gxp && gxp[0] == 0x00505847 ? gxp[word] : 0;	// "GXP"
}

#ifdef REVCS_RELEASE
static void PrintSteps(GLuint) {}
#elif defined(REVCS_TRACE)
// What the compiler made of a short program, 8 bytes an instruction: to be read at home, there is no compiler for the card outside of the console
static void
PrintSteps(GLuint shader)
{
	enum { COUNT = 15, OFFSET = 16, MOST = 16 };	// words of the header
	const uint32 *gxp = (const uint32*)vglGetShaderGxp(shader);
	if(gxp == nil || gxp[0] != 0x00505847 || gxp[COUNT] > MOST) return;
	const uint32 from = OFFSET * 4 + gxp[OFFSET];
	if(from % 4 || from + gxp[COUNT] * 8 > gxp[2]) return;
	for(uint32 i = 0; i < gxp[COUNT]; i++) printf("%s%08x%08x", i ? " " : "\t", gxp[from / 4 + i * 2 + 1], gxp[from / 4 + i * 2]);
	printf("\n");
}
#endif

static GLuint
Compile(GLenum stage, const std::string &source)
{
	const GLuint s = glCreateShader(stage);
	const char *text = source.c_str();
	glShaderSource(s, 1, &text, nullptr);
	glCompileShader(s);
	GLint ok = 0;
	glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	if(ok) return s;
	static char log[2048];
	log[0] = 0;
	glGetShaderInfoLog(s, sizeof(log) - 1, nullptr, log);
	fprintf(stderr, "SHADER does not compile: %s\n----- source\n%s\n-----\n", log, text);
	fflush(stderr);
	glDeleteShader(s);
	return 0;
}

static std::string Join(const char **parts) { std::string all; for(; *parts; parts++) all += *parts; return all; }

static Shader *
CreateShader(const std::string &v, const std::string &f, bool cg = false, const char *name = "")	// cg: for the compiler as it is, otherwise GLSL that vitaGL translates
{
	const SceUInt64 from = sceKernelGetProcessTimeWide();
	REVCS_PHASE(Shader);
	GLuint newProgram = 0, steps = 0;
	VkShaderData data{};
	const bool created = gpu::call([&]{
		const GLuint vs = Compile(cg ? GL_CG_VERTEX_SHADER_EXT : GL_VERTEX_SHADER, v);
		const GLuint fs = vs ? Compile(cg ? GL_CG_FRAGMENT_SHADER_EXT : GL_FRAGMENT_SHADER, f) : 0;
		if(vs == 0 || fs == 0) return false;
		const GLuint program = glCreateProgram();
		glAttachShader(program, vs);
		glAttachShader(program, fs);
		for(int i = 0; i < NUM_ATTRIBUTES; i++) glBindAttribLocation(program, i, gAttributes[i]);
		glLinkProgram(program);
		GLint ok = 0;
		glGetProgramiv(program, GL_LINK_STATUS, &ok);
		if(!ok){ fprintf(stderr, "SHADER does not link\n%s\n-----\n%s\n", v.c_str(), f.c_str()); return false; }
		newProgram = program;
		data.vertexSteps = GxpWord(vs, 15);	// only now: vitaGL compiles GLSL when it links
		data.pixelSteps = GxpWord(fs, 15);
		if(cg) steps = fs;
		data.pixelRegisters = GxpWord(fs, 13);
		for(int i = 0; i < NUM_ATTRIBUTES; i++)
			if(glGetAttribLocation(program, gAttributes[i]) == i) data.attributes |= 1 << i;
		glUseProgram(program);
		GLint at = glGetUniformLocation(program, "tex0");
		if(at != -1) glUniform1i(at, 0);
		at = glGetUniformLocation(program, "tex1");
		if(at != -1){ glUniform1i(at, 1); data.second = true; }
		at = glGetUniformLocation(program, "tex2");
		if(at != -1){ glUniform1i(at, 2); data.third = true; }
		at = glGetUniformLocation(program, "tex3");
		if(at != -1){ glUniform1i(at, 3); data.fourth = true; }
		data.flip = glGetUniformLocation(program, "u_flip");
		data.flipNow = 0.0f;
		return true;
	});
	if(!created) return nil;
	currentShader = nil;
	gProgram = 0;
	Shader *s = new Shader;
	memset((void*)s, 0, sizeof(*s));
	s->program = newProgram;
	s->vk = new VkShaderData(data);
	gVita.shaders++;
	const float ms = Ms(from);
	gVita.shaderMs += ms;
	pipelineTime += ms;
#ifdef REVCS_TRACE
	// What a pixel costs the card, by the names that the program was made with
	std::string names = name[0] ? std::string(" ") + name : "";
	for(size_t at = 0; f.compare(at, 8, "#define ") == 0;){
		const size_t end = f.find('\n', at);
		if(end == std::string::npos) break;
		if(f.find('(', at) > end) names += " " + f.substr(at + 8, end - at - 8);
		at = end + 1;
	}
	printf("shader %u: %u instructions a vertex, %u a pixel, %u registers:%s\n", gVita.shaders, data.vertexSteps, data.pixelSteps, data.pixelRegisters, names.c_str());
	if(steps) gpu::call([&]{ PrintSteps(steps); });
#endif
	return s;
}

Shader *Shader::create(const char **vsrc, const char **fsrc) { return CreateShader(Join(vsrc), Join(fsrc)); }

void
Shader::destroy()
{
	if(currentShader == this) currentShader = nil;
	if(gProgram == program) gProgram = 0;
	gpu::call([&]{ glDeleteProgram(program); });
	if(vk->lean) vk->lean->destroy();
	for(Shader *leaf : vk->leaves) if(leaf) leaf->destroy();
	delete vk;
	delete this;
}

static int32
RowsOf(GLuint program, const char *name)	// as the compiler has kept them: glUniform4fv does not look whether there are so many
{
	GLint n = 0;
	glGetProgramiv(program, GL_ACTIVE_UNIFORMS, &n);
	for(GLint i = 0; i < n; i++){
		char found[64];
		GLint size = 0; GLenum type; GLsizei length;
		glGetActiveUniform(program, i, sizeof(found), &length, &size, &type, found);
		if(char *p = strchr(found, '[')) *p = 0;
		if(strcmp(found, name) == 0) return size > 0 ? size : 1;
	}
	return 0;
}

// This vitaGL build encodes locations as negated pointers, not array indices.
// A valid location can have either sign; only -1 means absent.
static bool HasPlace(GLint at) { return at != -1; }

// A draw usually updates several uniforms. Copy all of them into one packet
// entry so the threaded renderer reserves and dispatches that entry once.
struct UniformBatch {
	enum : uint8 { VALUES, ROWS, DECAL_ROWS, BONES };	// VALUES: they lie behind the header. Of the others there is only where they lie: ROWS as gRows has them
	struct Header { GLint location; uint16 rows; uint8 kind, others; };
	struct Places { uint32 first, others; };
	struct Write { Header uniform; const float *values; };	// nullptr: gRows
	enum { Capacity = 12, MaxBytes = 24 * 1024, RowBytes = 4 * sizeof(float) };
	Write writes[Capacity];
	unsigned count = 0, bytes = 0;

	static void run(const void *data, unsigned n)	// GL owner
	{
		const auto *next = static_cast<const char *>(data);
		for(unsigned i = 0; i < n; ++i){
			const auto &h = *reinterpret_cast<const Header *>(next);
			next += sizeof(Header);
			if(h.kind == VALUES){
				glUniform4fv(h.location, h.rows, reinterpret_cast<const float *>(next));
				next += h.rows * RowBytes;
				continue;
			}
			const auto &p = *reinterpret_cast<const Places *>(next);
			next += sizeof(Places);
			if(h.kind == BONES){
				glUniform4fv(h.location, h.rows, Referred(p.first));
				continue;
			}
			float rows[28 * 4];
			JoinRows(rows, h.rows, Referred(p.first), Referred(p.others), h.others, h.kind == DECAL_ROWS);
			glUniform4fv(h.location, h.rows, rows);
		}
	}

	void fill(char *next) const
	{
		for(unsigned i = 0; i < count; ++i){
			const Write &w = writes[i];
			new (next) Header(w.uniform);
			next += sizeof(Header);
			if(w.uniform.kind != VALUES){
				const bool bones = w.uniform.kind == BONES;
				new (next) Places{Reference(bones ? w.values : gRows.toScreen), bones ? 0 : Reference(gRows.others)};
				next += sizeof(Places);
				continue;
			}
			const unsigned size = w.uniform.rows * RowBytes;
			if(!w.values) CopyRows(reinterpret_cast<float *>(next), w.uniform.rows);
			else if(w.uniform.rows > 4) memcpy(next, w.values, size);
			else for(int32 r = 0; r < w.uniform.rows; r++) CopyRow(reinterpret_cast<float *>(next) + r * 4, w.values + r * 4);
			next += size;
		}
	}

	void submit()
	{
		if(!count) return;
		gpu::postWithData([n = count](const void *data){ run(data, n); }, bytes, [&](char *next){ fill(next); });
		count = bytes = 0;
	}

	void put(GLint location, GLsizei rows, const void *data, bool bones = false)	// the caller knows that there is room. bones: they stay
	{
		const bool stays = bones || (!data && gPictureFrom);
		const uint8 kind = !stays ? VALUES : bones ? BONES : gRows.decal ? DECAL_ROWS : ROWS;
		writes[count++] = {{location, uint16(rows), kind, uint8(gRows.numOthers)}, static_cast<const float *>(data)};
		bytes += sizeof(Header) + (stays ? sizeof(Places) : rows * RowBytes);
	}

	void add(GLint location, GLsizei rows, const void *data, bool bones = false) // nullptr: gRows
	{
		if(rows <= 0) return;
		const auto *values = static_cast<const float *>(data);
		if(!gpu::active()){
			float own[28 * 4];
			if(!values) CopyRows(own, rows);
			glUniform4fv(location, rows, values ? values : own);
			return;
		}
		if(unsigned(rows) > (MaxBytes - sizeof(Header)) / RowBytes){
			submit();
			gpu::call([=]{ glUniform4fv(location, rows, values); });
			return;
		}
		const unsigned size = sizeof(Header) + rows * RowBytes;
		if(count == Capacity || bytes + size > MaxBytes) submit();
		put(location, rows, data, bones);
	}
};

static void
FindUniformPlaces(Shader &shader)
{
	VkShaderData &d = *shader.vk;
	// Construct names on the game thread, which owns the C++ game heap.
	std::string vertexNames[MAX_UNIFORMS];
	for(int32 i = d.numPlaces; i < uniformRegistry.numUniforms; ++i)
		vertexNames[i] = std::string(uniformRegistry.uniforms[i].name) + "V";
	gpu::call([&]{
		for(; d.numPlaces < uniformRegistry.numUniforms; d.numPlaces++){
			const char *name = uniformRegistry.uniforms[d.numPlaces].name;
			const char *vertex = vertexNames[d.numPlaces].c_str();
			auto &p = d.places[d.active];
			p.at = glGetUniformLocation(shader.program, name);
			p.atVertex = glGetUniformLocation(shader.program, vertex);
			p.rows = HasPlace(p.at) ? RowsOf(shader.program, name) : 0;
			p.rowsVertex = HasPlace(p.atVertex) ? RowsOf(shader.program, vertex) : 0;
			p.serial = 0;
			p.id = d.numPlaces;
			if(p.rows || p.rowsVertex) d.active++;
		}
	});
	d.seen = d.mostWrites = d.mostBytes = 0;
	for(int32 i = 0; i < d.active; i++){
		const auto &p = d.places[i];
		d.mostWrites += (p.rows > 0) + (p.rowsVertex > 0);
		d.mostBytes += (p.rows + p.rowsVertex) * UniformBatch::RowBytes + 2 * sizeof(UniformBatch::Header);
	}
}

static inline void
CollectUniforms(VkShaderData *d, UniformBatch &batch, bool fits)	// what the shader has not got yet. fits: all of them do
{
	if(d->epoch != gEpoch){
		d->epoch = gEpoch;
		d->seen = 0; d->flipNow = 0.0f;
		for(int32 i = 0; i < d->active; i++) d->places[i].serial = 0;
	}
	if(d->seen == gUniformChanges) return;
	d->seen = gUniformChanges;
	for(int32 i = 0; i < d->active; i++){
		auto &p = d->places[i];
		const Uniform &u = uniformRegistry.uniforms[p.id];
		if(p.serial == u.serialNum) continue;
		int32 rows = u.num * (u.type == UNIFORM_MAT4 ? 4 : 1);
		const void *data = p.id == gRows.id ? nullptr : u.data;
		bool bones = false;
#ifdef REVCS_TRACE
		if(p.id == gBones.id){	// what lies behind them no vertex asks for
			data = gBones.at; rows = gBones.rows; bones = true;
			revcs::trace::hit(revcs::trace::BoneUploads);
		}
		// A new shader, or one that missed a pose, needs the complete array.
		// Only a shader holding the preceding version has the correct tail.
		else if(p.id == boneUniform && u.serialNum == boneSerial && p.serial &&
		   p.serial + 1 == u.serialNum && boneRows < rows){
			rows = boneRows;
			revcs::trace::hit(revcs::trace::BoneUploads);
		}
#endif
		p.serial = u.serialNum;
		if(fits){
			if(p.rows > 0) batch.put(p.at, std::min(p.rows, rows), data, bones);
			if(p.rowsVertex > 0) batch.put(p.atVertex, std::min(p.rowsVertex, rows), data, bones);
		}else{
			if(p.rows) batch.add(p.at, std::min(p.rows, rows), data, bones);
			if(p.rowsVertex) batch.add(p.atVertex, std::min(p.rowsVertex, rows), data, bones);
		}
	}
}

static void
FlushTo(Shader *s, float flip)
{
	VkShaderData *d = s->vk;
	if(d->numPlaces < uniformRegistry.numUniforms) FindUniformPlaces(*s);
	UniformBatch batch;
	CollectUniforms(d, batch, false);
	batch.submit();
	if(HasPlace(d->flip) && d->flipNow != flip){
		d->flipNow = flip;
		QueueGL<glUniform1f>(d->flip, flip);
	}
}

void
Shader::use()	// bound with the next draw
{
	const bool lean = vk->lean && revcs::trace::enabled(revcs::trace::LeanWorld);
	currentShader = lean ? vk->lean : this;
	if(lean) revcs::trace::hit(revcs::trace::LeanWorld);
}
static void BindProgram() { if(gProgram != currentShader->program) QueueGL<glUseProgram>(gProgram = currentShader->program); }

// ----- rasters. Gl3Raster::texid and fbo; a depth buffer belongs to the FBO in vitaGL, a raster for it holds nothing
static GLuint gDepth;	// says only that an FBO has a depth buffer with stencil
enum { NUM_UNITS = 4 };		// the last two: only for the glow and the rain in the filter
static Raster *gCurrent[NUM_UNITS];	// on the texture units
struct sTextureState { uint8 filter, u, v; };
static sTextureState gWanted[NUM_UNITS];
static GLuint gBound[NUM_UNITS];
static int gActiveTexture = -1;

static bool IsPicture(const Raster *r) { return r->type == Raster::CAMERATEXTURE; }
enum { DEPTH_UNUSED = 1, DEPTH_NOT_READ = 2, DEPTH_NOT_WRITTEN = 4 };	// in Gl3Raster::maxAnisotropy, which means nothing for a picture

static void
SetParameters(Gl3Raster *n)	// of a picture
{
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, n->texid);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	n->filterMode = Texture::LINEAR; n->addressU = n->addressV = Texture::CLAMP;
}

Raster *
rasterCreate(Raster *raster)
{
	Gl3Raster *n = GETGL3RASTEREXT(raster);
	raster->originalWidth = raster->width; raster->originalHeight = raster->height;
	raster->depth = raster->depth ? raster->depth : 32;
	raster->stride = raster->originalStride = raster->width * 4;
	n->numLevels = 1;
	if(raster->width == 0 || raster->height == 0 || raster->flags & Raster::DONTALLOCATE) return raster;
	switch(raster->type){
	case Raster::NORMAL:
	case Raster::TEXTURE:
		if(raster->format & Raster::MIPMAP) n->numLevels = Raster::calculateNumLevels(raster->width, raster->height);
		n->texid = gTextureNames.take();
		break;
	case Raster::CAMERATEXTURE: {
		gpu::call([&]{
			glGenTextures(1, (GLuint*)&n->texid);
			glActiveTexture(GL_TEXTURE0);
			glBindTexture(GL_TEXTURE_2D, n->texid);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, raster->width, raster->height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
			SetParameters(n);
			if(gDepth == 0){
				glGenRenderbuffers(1, &gDepth);
				glBindRenderbuffer(GL_RENDERBUFFER, gDepth);
				glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, raster->width, raster->height);
			}
			glGenFramebuffers(1, (GLuint*)&n->fbo);
			glBindFramebuffer(GL_FRAMEBUFFER, n->fbo);
			glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, n->texid, 0);
			glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, gDepth);
			// CopyOf/MarkAlpha and effects leave a target and then resume drawing it.
			// This vitaGL build discards tile depth/stencil at scene boundaries by
			// default. Retain both across GXM scenes, including lazy allocation.
			vglSetFramebufferStoreLoadMode(n->fbo, GL_TRUE, GL_TRUE);
		});
		gActiveTexture = 0;
		gBound[0] = n->texid;
		gVita.targetNow = ~0u;
		break;
	}
	}
	return raster;
}

void
VitaRunKept(gpu::Chunk *first)
{
	if(!first) return;
	gpu::run(first);
	gActiveTexture = -1;	// an upload binds its texture
	gBound[0] = ~0u;
}

uint8 *
rasterLock(Raster *raster, int32 level, int32 mode)
{
	Gl3Raster *n = GETGL3RASTEREXT(raster);
	const int32 w = std::max(raster->originalWidth >> level, 1), h = std::max(raster->originalHeight >> level, 1);
	if(raster->pixels) return nil;
	raster->pixels = (uint8*)malloc(w * h * 4);
	if(raster->pixels == nil) return nil;
	if(mode & Raster::LOCKREAD && !(mode & Raster::LOCKNOFETCH) && level == 0 && n->texid){
		gpu::call([&]{
			glFinish();
			glActiveTexture(GL_TEXTURE0);
			glBindTexture(GL_TEXTURE_2D, n->texid);
			const uint8 *from = (const uint8*)vglGetTexDataPointer(GL_TEXTURE_2D);
			const int32 stride = ((w + 7) & ~7) * 4;	// of a linear texture
			if(from) for(int32 y = 0; y < h; y++) memcpy(raster->pixels + y * w * 4, from + y * stride, w * 4);
		});
		gActiveTexture = 0;
		gBound[0] = n->texid;
	}
	raster->width = w; raster->height = h; raster->stride = w * 4;
	raster->privateFlags = mode;
	return raster->pixels;
}

static Raster *gFPSAtlas;

void
rasterUnlock(Raster *raster, int32 level)
{
	revcs::trace::Scope phase(raster == gFPSAtlas ? revcs::trace::TraceHUD : revcs::trace::Texture);
	Gl3Raster *n = GETGL3RASTEREXT(raster);
	if(raster->privateFlags & Raster::LOCKWRITE && level == 0 && n->texid && raster->pixels){	// the smaller levels: made by vitaGL out of this one
		const auto upload = [id = GLuint(n->texid), w = raster->width, h = raster->height, levels = n->numLevels, pixels = raster->pixels]{
			glActiveTexture(GL_TEXTURE0);
			glBindTexture(GL_TEXTURE_2D, id);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
			if(levels > 1) glGenerateMipmap(GL_TEXTURE_2D);
		};
		const unsigned bytes = raster->width * raster->height * 4;
		if(Hand(bytes)){	// rasterLock made this block for the one upload
			gpu::resource([=, pixels = raster->pixels]{ upload(); Release(pixels, bytes); });
			raster->pixels = nil;
		}else
			gpu::call(upload);
		if(!gpu::keeps()){	// otherwise VitaRunKept does it
			gActiveTexture = 0;
			gBound[0] = n->texid;
		}
		n->filterMode = 0xFF;	// the parameters are set when it is used
		if(!n->hasAlpha){ n->hasAlpha = true; Count(gVita.textures, 1); Count(gVita.textureBytes, raster->width * raster->height * 4 * (n->numLevels > 1 ? 4 : 3) / 3); }
	}
	free(raster->pixels);
	raster->pixels = nil;
	raster->width = raster->originalWidth; raster->height = raster->originalHeight; raster->stride = raster->originalStride;
	raster->privateFlags = 0;
}

// The large picture of a new texture, made elsewhere: memory of malloc, belongs to the upload from now on
void
VitaGivePixels(Raster *raster, uint8 *pixels)
{
	raster->pixels = pixels;
	raster->stride = raster->width * 4;
	raster->privateFlags = Raster::LOCKWRITE | Raster::LOCKNOFETCH;
	rasterUnlock(raster, 0);
}

int32 rasterNumLevels(Raster *raster) { return GETGL3RASTEREXT(raster)->numLevels; }
bool32 imageFindRasterFormat(Image *img, int32 type, int32 *w, int32 *h, int32 *d, int32 *f) { *w = img->width; *h = img->height; *d = 32; *f = type | Raster::C8888; return 1; }
bool32 rasterFromImage(Raster *, Image *) { return 0; }
Image *rasterToImage(Raster *) { return nil; }
Texture *readNativeTexture(Stream *) { return nil; }
void writeNativeTexture(Texture *, Stream *) {}
uint32 getSizeNativeTexture(Texture *) { return 0; }

static void *CreateNative(void *object, int32 offset, int32) { memset(PLUGINOFFSET(Gl3Raster, object, offset), 0, sizeof(Gl3Raster)); return object; }
static void *CopyNative(void *to, void *, int32 offset, int32) { memset(PLUGINOFFSET(Gl3Raster, to, offset), 0, sizeof(Gl3Raster)); return to; }
static void *
DestroyNative(void *object, int32 offset, int32)
{
	Raster *raster = (Raster*)object;
	Gl3Raster *n = PLUGINOFFSET(Gl3Raster, object, offset);
	revcs::draw::own();
	for(int i = 0; i < NUM_UNITS; i++){
		if(gCurrent[i] == raster) gCurrent[i] = nil;
		if(gBound[i] == n->texid) gBound[i] = 0;
	}
	if(n->fbo){
		if(gVita.targetNow == n->fbo){ QueueGL<glBindFramebuffer>(GL_FRAMEBUFFER, 0); gVita.targetNow = 0; }
		gpu::post([id = GLuint(n->fbo)]{ glDeleteFramebuffers(1, &id); });
	}
	if(n->texid) gpu::post([id = GLuint(n->texid)]{ glDeleteTextures(1, &id); });
	if(n->hasAlpha){ Count(gVita.textures, -1); Count(gVita.textureBytes, -(raster->originalWidth * raster->originalHeight * 4 * (n->numLevels > 1 ? 4 : 3) / 3)); }
	n->texid = n->fbo = 0;
	return object;
}
void registerNativeRaster() { nativeRasterOffset = Raster::registerPlugin(sizeof(Gl3Raster), ID_RASTERGL3, CreateNative, DestroyNative, CopyNative); }

// ----- states: kept here, given to vitaGL before a draw when they are others
static uint32 gState[64];	// RenderState
static bool gBlend, gAlphaReplace, gSubtract;
static int gSmallAlpha;	// VitaSmallAlpha
static sVitaScissor gScissor;
enum { BLENDING = 1, DEPTH = 2, STENCIL = 4, ALL_STATES = BLENDING | DEPTH | STENCIL };
static unsigned gDirty = ALL_STATES;

void setAlphaBlend(bool32 on) { if(gBlend != (on != 0)){ gBlend = on != 0; gDirty |= BLENDING; } }
bool32 getAlphaBlend() { return gBlend; }
void VitaSmallAlpha(int way) { if(gSmallAlpha != way){ gSmallAlpha = way; gDirty |= BLENDING; } }
void setAlphaReplace(bool32 on) { if(gAlphaReplace != (on != 0)){ gAlphaReplace = on != 0; gDirty |= BLENDING; } }
bool32 getAlphaTest() { return 0; }
void VitaSubtract(bool on) { if(gSubtract != on){ gSubtract = on; gDirty |= BLENDING; } }
static void
SendScissor()
{
	if(gScissor.on){ KeepGL<glEnable>(GL_SCISSOR_TEST); KeepGL<glScissor>(gScissor.x, gScissor.y, gScissor.w, gScissor.h); }	// the first line of a picture is the lowest one of GL, see u_flip
	else KeepGL<glDisable>(GL_SCISSOR_TEST);
}
void
VitaScissor(int32 x, int32 y, int32 w, int32 h)	// w 0: none
{
	const bool on = w > 0;
	if(on == gScissor.on && (!on || (x == gScissor.x && y == gScissor.y && w == gScissor.w && h == gScissor.h))) return;
	gScissor = { x, y, w, h, on };
	SendScissor();
}

void
setTexture(int32 unit, Texture *t)
{
	if(unit < 0 || unit > 1) return;
	gCurrent[unit] = t ? t->raster : nil;
	if(t){ gWanted[unit].filter = t->filterAddressing & 0xFF; gWanted[unit].u = t->filterAddressing >> 8 & 0xF; gWanted[unit].v = t->filterAddressing >> 12 & 0xF; }
}

static void
SetState(int32 state, void *value)
{
	const uint32 v = (uint32)(uintptr)value;
	switch(state){
	case TEXTURERASTER: gCurrent[0] = (Raster*)value; return;
	case TEXTUREFILTER: gWanted[0].filter = v; return;
	case TEXTUREADDRESS: gWanted[0].u = gWanted[0].v = v; return;
	case TEXTUREADDRESSU: gWanted[0].u = v; return;
	case TEXTUREADDRESSV: gWanted[0].v = v; return;
	}
	if(state < 0 || state >= 64 || gState[state] == v) return;
	gState[state] = v;
	switch(state){
	case SRCBLEND: case DESTBLEND: gDirty |= BLENDING; break;
	case ZTESTENABLE: case ZWRITEENABLE: gDirty |= DEPTH; break;
	case STENCILENABLE: case STENCILFUNCTION: case STENCILFUNCTIONREF:
	case STENCILFUNCTIONMASK: case STENCILFUNCTIONWRITEMASK:
	case STENCILFAIL: case STENCILZFAIL: case STENCILPASS: gDirty |= STENCIL; break;
	}
}

static void *
GetState(int32 state)
{
	switch(state){
	case TEXTURERASTER: return gCurrent[0];
	case TEXTUREFILTER: return (void*)(uintptr)gWanted[0].filter;
	case TEXTUREADDRESS: return (void*)(uintptr)(gWanted[0].u == gWanted[0].v ? gWanted[0].u : 0);
	case TEXTUREADDRESSU: return (void*)(uintptr)gWanted[0].u;
	case TEXTUREADDRESSV: return (void*)(uintptr)gWanted[0].v;
	}
	return state >= 0 && state < 64 ? (void*)(uintptr)gState[state] : nil;
}

static GLenum
Factor(uint32 f)
{
	switch(f){
	case BLENDZERO: return GL_ZERO;
	case BLENDSRCCOLOR: return GL_SRC_COLOR;
	case BLENDINVSRCCOLOR: return GL_ONE_MINUS_SRC_COLOR;
	case BLENDSRCALPHA: return GL_SRC_ALPHA;
	case BLENDINVSRCALPHA: return GL_ONE_MINUS_SRC_ALPHA;
	case BLENDDESTALPHA: return GL_DST_ALPHA;
	case BLENDINVDESTALPHA: return GL_ONE_MINUS_DST_ALPHA;
	case BLENDDESTCOLOR: return GL_DST_COLOR;
	case BLENDINVDESTCOLOR: return GL_ONE_MINUS_DST_COLOR;
	}
	return GL_ONE;
}
static GLenum StencilOperation(uint32 o) { return o == STENCILZERO ? GL_ZERO : o == STENCILREPLACE ? GL_REPLACE : o == STENCILINCSAT ? GL_INCR : o == STENCILDECSAT ? GL_DECR : GL_KEEP; }
static GLenum StencilTest(uint32 f) { return f == STENCILEQUAL ? GL_EQUAL : f == STENCILNOTEQUAL ? GL_NOTEQUAL : f == STENCILNEVER ? GL_NEVER : GL_ALWAYS; }

struct sCardStates {	// as the GL owner sets them
	bool blending, depth;	// whether there is something new about it. The others mean nothing without
	bool blend, test, nearer, write;	// nearer: not the same depth
	uint16 equation, source, dest, sourceAlpha, destAlpha;

	void operator()() const
	{
		if(blending){
			if(blend){
				glEnable(GL_BLEND);
				glBlendEquationSeparate(equation, GL_FUNC_ADD);
				glBlendFuncSeparate(source, dest, sourceAlpha, destAlpha);
			}else
				glDisable(GL_BLEND);
		}
		if(depth){
			if(test || write){	// GL writes no depth without a test
				glEnable(GL_DEPTH_TEST);
				glDepthFunc(nearer ? GL_LESS : test ? GL_LEQUAL : GL_ALWAYS);
			}else
				glDisable(GL_DEPTH_TEST);
			glDepthMask(write ? GL_TRUE : GL_FALSE);
		}
	}
};

static void
TakeStates(sCardStates *s)
{
	s->blending = (gDirty & BLENDING) != 0; s->depth = (gDirty & DEPTH) != 0;
	if(s->blending && (s->blend = gBlend || gSubtract)){
		s->equation = gSubtract ? GL_FUNC_REVERSE_SUBTRACT : GL_FUNC_ADD;
		s->source = Factor(gState[SRCBLEND]); s->dest = Factor(gState[DESTBLEND]);
		s->sourceAlpha = gAlphaReplace ? GL_ONE : s->source; s->destAlpha = gAlphaReplace ? GL_ZERO : s->dest;
		if(gSmallAlpha){ s->sourceAlpha = GL_ZERO; s->destAlpha = gSmallAlpha == ALPHA_SHOWS ? GL_ONE_MINUS_SRC_ALPHA : GL_ONE; }
	}
	if(s->depth){ s->test = gState[ZTESTENABLE] != 0; s->nearer = gState[ZTESTENABLE] == 2; s->write = gState[ZWRITEENABLE] != 0; }
	gDirty &= ~(BLENDING | DEPTH);
}

static void
ApplyStencil()
{
	if(gState[STENCILENABLE]){
		QueueGL<glEnable>(GL_STENCIL_TEST);
		QueueGL<glStencilFunc>(StencilTest(gState[STENCILFUNCTION]), gState[STENCILFUNCTIONREF], gState[STENCILFUNCTIONMASK]);
		QueueGL<glStencilMask>(gState[STENCILFUNCTIONWRITEMASK]);
		QueueGL<glStencilOp>(StencilOperation(gState[STENCILFAIL]), StencilOperation(gState[STENCILZFAIL]), StencilOperation(gState[STENCILPASS]));
	}else
		QueueGL<glDisable>(GL_STENCIL_TEST);
	gDirty &= ~STENCIL;
}

static void
ApplyStates()
{
	if(!gDirty) return;
	if(gDirty & (BLENDING | DEPTH)){
		sCardStates s;
		TakeStates(&s);
		gpu::post(s);
	}
	if(gDirty & STENCIL) ApplyStencil();
}

static GLenum Wrap(uint32 a) { return a == Texture::WRAP ? GL_REPEAT : a == Texture::MIRROR ? GL_MIRRORED_REPEAT : GL_CLAMP_TO_EDGE; }

// GL keeps the filter and the edges with the texture, not with the draw. A part of the tape that does not set them had them right when it was made: where a texture has got others since
// the first picture of the tick they have to be set back before that part is sent again
struct sTextureChange { Gl3Raster *of; sTextureState before, after; };
static std::vector<sTextureChange> gTextureChanges;	// in the pictures of this tick
enum { NO_CHANGES, ALL_CHANGES, NEW_CHANGES };	// what is noted. ALL: in the first picture. NEW: only of textures that are not in the list
static int gNotesChanges;

static sTextureState StateOf(const Gl3Raster *n) { return { (uint8)n->filterMode, (uint8)n->addressU, (uint8)n->addressV }; }
static bool operator!=(const sTextureState &a, const sTextureState &b) { return a.filter != b.filter || a.u != b.u || a.v != b.v; }

static void
UseTexture(int unit, Gl3Raster *n, const sTextureState &w)
{
	const sTextureState before = StateOf(n);
	const bool other = before != w;
	if(gBound[unit] == n->texid && !other) return;
	if(gActiveTexture != unit){
		KeepGL<glActiveTexture>(GL_TEXTURE0 + unit);
		gActiveTexture = unit;
	}
	if(gBound[unit] != n->texid) KeepGL<glBindTexture>(GL_TEXTURE_2D, gBound[unit] = n->texid);
	if(other){
		const bool nearest = w.filter <= Texture::NEAREST || w.filter == Texture::MIPNEAREST;
		const bool levels = n->numLevels > 1 && w.filter > Texture::LINEAR;
		if(n->filterMode != w.filter){
			KeepGL<glTexParameteri>(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, levels ? (nearest ? GL_NEAREST_MIPMAP_NEAREST : GL_LINEAR_MIPMAP_NEAREST) : nearest ? GL_NEAREST : GL_LINEAR);
			KeepGL<glTexParameteri>(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, nearest ? GL_NEAREST : GL_LINEAR);
		}
		if(n->addressU != w.u || n->filterMode == 0xFF) KeepGL<glTexParameteri>(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, Wrap(w.u));
		if(n->addressV != w.v || n->filterMode == 0xFF) KeepGL<glTexParameteri>(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, Wrap(w.v));
		n->filterMode = w.filter; n->addressU = w.u; n->addressV = w.v;
		if(gNotesChanges == ALL_CHANGES || (gNotesChanges == NEW_CHANGES && std::none_of(gTextureChanges.begin(), gTextureChanges.end(), [=](const sTextureChange &c){ return c.of == n; })))
			gTextureChanges.push_back({ n, before, w });
	}
}

static void
ApplyTexture(int unit)
{
	if(Raster *r = gCurrent[unit]) UseTexture(unit, GETGL3RASTEREXT(r), gWanted[unit]);
}

// ----- vertices
static uint32 gEnabled;		// mask of the attributes that vitaGL has on
static const void *gInput;	// the mesh whose pointers are set, for the shader below
static uint32 gInputMask;

static GLenum TypeOf(int32 t) { return t; }	// ATTRIBTYPE_... are the numbers of GL

static void
SetPointers(const AttribDesc *a, int32 num, const uint8 *base, uint32 wanted)
{
	uint32 mask = 0;
	for(int32 i = 0; i < num; i++){
		if(!(wanted >> a[i].index & 1)) continue;
		mask |= 1 << a[i].index;
		QueueGL<glVertexAttribPointer>(a[i].index, a[i].size, TypeOf(a[i].type), a[i].normalized ? GL_TRUE : GL_FALSE, a[i].stride, base + a[i].offset);
	}
	for(int i = 0; i < NUM_ATTRIBUTES; i++){
		const uint32 bit = 1 << i;
		if((mask ^ gEnabled) & bit){ if(mask & bit) QueueGL<glEnableVertexAttribArray>(i); else QueueGL<glDisableVertexAttribArray>(i); }
	}
	gEnabled = mask;
}

static bool
Ready(bool countDraw = true)	// everything but the vertices
{
	if(currentShader == nil) return false;
	BindProgram();
	ApplyStates();
	ApplyTexture(0);
	if(currentShader->vk->second) ApplyTexture(1);
	if(currentShader->vk->third) ApplyTexture(2);
	if(currentShader->vk->fourth) ApplyTexture(3);
	FlushTo(currentShader, gVita.targetNow == 0 ? 1.0f : -1.0f);	// the first line of a texture is at v = 0, that of the screen at the top
	if(countDraw){
		gVita.draws++;
		gVita.screenDraws += gVita.targetNow == 0;
	}
	return true;
}

void setAttribPointers(AttribDesc *, int32) {}
void disableAttribPointers(AttribDesc *, int32) {}
static InstanceDataHeader *gMesh;
void setupVertexInput(InstanceDataHeader *header) { gMesh = header; }
void teardownVertexInput(InstanceDataHeader *) {}

static void
BindMesh(InstanceDataHeader *vertices, uint32 indices)
{
	const uint32 mask = currentShader->vk->attributes;
	if(gInput != vertices || gInputMask != mask){
		QueueGL<glBindBuffer>(GL_ARRAY_BUFFER, vertices->vbo);
		SetPointers(vertices->attribDesc, vertices->numAttribs, nullptr, mask);
		gInput = vertices; gInputMask = mask;
	}
	QueueGL<glBindBuffer>(GL_ELEMENT_ARRAY_BUFFER, indices);
}

// Only a handful of interleaved formats occur. Intern them when building
// meshes so the draw loop needs just one pointer comparison per packet.
struct VkGeoBuffers {
	int32 count;
	AttribDesc desc[NUM_ATTRIBUTES];
	vglDirectAttribute direct[NUM_ATTRIBUTES];
};
static bool gDirect = true;

static VkGeoBuffers *
MeshLayout(const AttribDesc *a, int32 n)
{
	static VkGeoBuffers layouts[12];
	static int used;
	if(!gDirect || n <= 0 || n > NUM_ATTRIBUTES) return nil;
	for(int i = 0; i < used; i++)
		if(layouts[i].count == n && memcmp(layouts[i].desc, a, n * sizeof(*a)) == 0) return &layouts[i];
	if(used == std::size(layouts)) return nil;
	VkGeoBuffers &layout = layouts[used];
	for(int i = 0; i < n; i++){
		if(!a[i].stride || a[i].stride != a[0].stride || a[i].offset >= a[i].stride) return nil;
		layout.direct[i] = { a[i].index, a[i].size, TypeOf(a[i].type), (GLboolean)!!a[i].normalized, a[i].offset };
	}
	layout.count = n;
	memcpy(layout.desc, a, n * sizeof(*a));
	used++;
	return &layout;
}

// A program keeps the first layout that it is drawn from at once, so that has to be one of the game. The tests at the start draw the long way: from 0.31 to 0.32 each
// program for the models had been tested before, with corners of a layout of their own, and nine of ten draws went the long way on the console
static bool gTesting;
struct sTesting { sTesting() { gTesting = true; } ~sTesting() { gTesting = false; } };

static bool
DirectLayout(VkGeoBuffers *layout)
{
	VkShaderData *d = currentShader->vk;
	if(!layout || d->second) return false;
	if(!d->layoutTried){
		d->layoutTried = true;
		if(gpu::call([&]{ return vglDirectLayout(currentShader->program, layout->direct, layout->count, layout->desc[0].stride); }))
			d->layout = layout;
	}
	if(d->layout == layout) return true;
	if(!d->layoutRefused){
		d->layoutRefused = true;
		fprintf(stderr, "vita: program %u is drawn from vertices of %u bytes, %s: the long way\n", currentShader->program, layout->desc[0].stride, d->layout ? "but was from others before" : "which it does not take");
	}
	return false;
}

// The draw of a mesh with all that it changes, in one command: handing one over costs as much as filling it, and a draw had four or five of them.
// The calls are those of Ready and vglDirectDrawU16, in their order
struct alignas(8) sMeshCommand {
	GLuint program;		// 0: as before
	GLuint texture, vertices, indices, first, count;
	GLint flipAt;
	float flip;
	sCardStates states;
	uint8 numUniforms;
	bool bind, turn;	// there is a new texture, a new flip
	// behind it: the uniforms, see UniformBatch
};

static void
RunMesh(const void *memory)	// GL owner
{
	const sMeshCommand &c = *static_cast<const sMeshCommand *>(memory);
	if(c.program) glUseProgram(c.program);
	c.states();
	if(c.bind) glBindTexture(GL_TEXTURE_2D, c.texture);
	UniformBatch::run(&c + 1, c.numUniforms);
	if(c.turn) glUniform1f(c.flipAt, c.flip);
	vglDirectDrawU16(c.vertices, c.indices, c.first, c.count);
}

static bool
DrawAtOnce(GLuint vertices, GLuint indices, uint32 first, uint32 count, bool keeps)	// false: nothing is done. keeps: the buffers are the same in all pictures of the tick
{
	Shader *s = currentShader;
	VkShaderData *d = s->vk;
	if(d->numPlaces < uniformRegistry.numUniforms) FindUniformPlaces(*s);
	if(d->mostWrites > UniformBatch::Capacity || d->mostBytes > UniformBatch::MaxBytes) return false;
	if(gDirty & STENCIL) ApplyStates();
	bool bind = false;
	GLuint texture = 0;
	if(const Raster *r = gCurrent[0]){
		const Gl3Raster *n = GETGL3RASTEREXT(r);
		const sTextureState &w = gWanted[0];
		if(gActiveTexture != 0 || n->filterMode != w.filter || n->addressU != w.u || n->addressV != w.v) ApplyTexture(0);
		else if(gBound[0] != n->texid){ bind = true; gBound[0] = texture = n->texid; }
	}
	UniformBatch batch;
	CollectUniforms(d, batch, true);
	sMeshCommand &c = *static_cast<sMeshCommand *>((keeps ? gpu::reserveKept : gpu::reserve)(RunMesh, sizeof(sMeshCommand) + batch.bytes));	// from here to the end nobody else hands anything over
	c.program = gProgram != s->program ? s->program : 0;
	gProgram = s->program;
	c.texture = texture; c.bind = bind;
	c.vertices = vertices; c.indices = indices; c.first = first; c.count = count;
	TakeStates(&c.states);
	c.numUniforms = batch.count;
	const float flip = gVita.targetNow == 0 ? 1.0f : -1.0f;	// see Ready
	c.turn = HasPlace(d->flip) && d->flipNow != flip;
	if(c.turn){ c.flipAt = d->flip; c.flip = d->flipNow = flip; }
	batch.fill(reinterpret_cast<char *>(&c + 1));
	gVita.draws++;
	gVita.screenDraws += gVita.targetNow == 0;
	return true;
}

// ----- the tape: draws that the next pictures of the tick have as well, see render_submit.h. Each part of it begins as if nothing were known of the card, so all that its draws need is
// in it (but for the stencil, which none of them has, and the parameters of the textures); and after it has been sent once more nothing is known, either
static void
ForgetCard()
{
	gProgram = 0;
	gBound[0] = ~0u;	// no draw of the tape has a second one
	gActiveTexture = -1;
	gDirty |= BLENDING | DEPTH;
	if(++gEpoch == 0) gEpoch = 1;
}

void
VitaTapePicture(bool first, bool keeps)	// of a tick; keeps: the next pictures want its draws
{
	if(!first){
		if(gNotesChanges) gNotesChanges = NEW_CHANGES;
		return;
	}
	gNotesChanges = keeps ? ALL_CHANGES : NO_CHANGES;
	gTextureChanges.clear();
	if(keeps) gpu::tapeStart();
}
void VitaTapeNeeds(unsigned num) { gpu::tapeNeedsNow = num; }
void VitaAwaitPictures() { gpu::settle(); }

static void
NoteTape(sVitaTape *t)	// what comes from here on may be cut off again
{
	const gpu::TapeMark end = gpu::tapeUnit();
	t->wholeStrips = end.strips; t->moreBytes = end.bytes;
	t->endChange = gTextureChanges.size();
	t->endScissor = gScissor;
	t->draws = gVita.draws - t->fromDraws; t->direct = gVita.direct - t->fromDirect; t->indices = gVita.indices - t->fromIndices;
}

bool
VitaTapeOpen(sVitaTape *t)
{
	if(gNotesChanges != ALL_CHANGES || !gPictureFrom || !gpu::active() || gState[STENCILENABLE]) return false;
	if(gDirty & STENCIL) ApplyStencil();
	if(!gpu::tapeOpen()) return false;
	t->strip = gpu::tapeStrips();
	t->change = gTextureChanges.size();
	t->toScreen = gVita.targetNow == 0;
	t->fromDraws = gVita.draws; t->fromDirect = gVita.direct; t->fromIndices = gVita.indices;
	t->scissor = gScissor;	// not sent again: vitaGL draws a mask for each one it is told
	ForgetCard();
	NoteTape(t);
	return true;
}

bool
VitaTapeUnit(sVitaTape *t)	// draws that belong together are complete. false: something among them could not go to the tape, and closed it
{
	if(!gpu::tapeIsOpen()) return false;
	NoteTape(t);
	return true;
}

bool
VitaTapeClose(sVitaTape *t, unsigned least)	// it goes up to the last complete ones
{
	gpu::tapeClose();
	const bool enough = t->draws >= least;
	gpu::tapeCut(enough ? gpu::TapeMark{t->wholeStrips, t->moreBytes} : gpu::TapeMark{t->strip, 0});
	t->endStrip = gpu::tapeStrips();
	return enough;
}

bool
VitaTapeSend(const sVitaTape &t, void (*ready)(unsigned))	// in another picture. false: it does not fit here
{
	if(gNotesChanges != NEW_CHANGES || !gPictureFrom || !gpu::active() || t.toScreen != (gVita.targetNow == 0)) return false;
	SetState(STENCILENABLE, nil);
	if(gDirty & STENCIL) ApplyStencil();
	VitaScissor(t.scissor.x, t.scissor.y, t.scissor.on ? t.scissor.w : 0, t.scissor.h);
	const uint32 num = gTextureChanges.size();
	for(uint32 i = 0; i < num; i++){	// each texture in the list once, by its first entry
		Gl3Raster *n = gTextureChanges[i].of;
		uint32 at = 0;
		while(gTextureChanges[at].of != n) at++;
		if(at != i) continue;
		sTextureState then{};
		for(at = i; at < num; at++){
			if(gTextureChanges[at].of != n) continue;
			then = at < t.change ? gTextureChanges[at].after : gTextureChanges[at].before;
			if(at >= t.change) break;
		}
		if(then.filter != 0xFF && StateOf(n) != then) UseTexture(0, n, then);
	}
	for(unsigned i = t.strip; i < t.endStrip; i++){
		ready(gpu::tapeNeeds(i));
		gpu::tapeSend(i);
	}
	ForgetCard();
	gScissor = t.endScissor;
	for(uint32 i = t.change; i < t.endChange; i++){
		const sTextureChange &c = gTextureChanges[i];
		c.of->filterMode = c.after.filter; c.of->addressU = c.after.u; c.of->addressV = c.after.v;
	}
	gVita.draws += t.draws; gVita.direct += t.direct; gVita.indices += t.indices;
	if(t.toScreen) gVita.screenDraws += t.draws;
	return true;
}

static void
DrawMesh(InstanceDataHeader *header, GLuint ibo, GLenum mode, uint32 offset, uint32 count)
{
	REVCS_PHASE(Submit);
	const bool measure = revcs::trace::enabled(revcs::trace::DrawTimers);
	const auto from = measure ? sceKernelGetProcessTimeWide() : 0;
	if(!count || currentShader == nil) return;
	const bool direct = mode == GL_TRIANGLES && header->vbo && ibo && !(offset & 1) && DirectLayout(header->vk);
	if(direct && gpu::active() && DrawAtOnce(header->vbo, ibo, offset / 2, count, true)){
		if(measure) revcs::trace::drawCost(0, sceKernelGetProcessTimeWide() - from, true);
		gVita.direct++;
		gVita.indices += count;
		return;
	}
	Ready();
	if(!direct) BindMesh(header, ibo);
	const auto submit = measure ? sceKernelGetProcessTimeWide() : 0;
	if(direct){
		QueueGL<vglDirectDrawU16>(header->vbo, ibo, offset / 2, count);
		gVita.direct++;
	}else
		QueueGL<glDrawElements>(mode, count, GL_UNSIGNED_SHORT, (const void*)(uintptr)offset);
	if(measure) revcs::trace::drawCost(submit - from, sceKernelGetProcessTimeWide() - submit, direct);
	gVita.indices += count;
}

void
drawInst_simple(InstanceDataHeader *header, InstanceData *inst)
{
	DrawMesh(header, header->ibo, header->primType, inst->offset, inst->numIndex);
}
void drawInst_GSemu(InstanceDataHeader *header, InstanceData *inst) { drawInst_simple(header, inst); }
void drawInst(InstanceDataHeader *header, InstanceData *inst) { drawInst_simple(header, inst); }

void
drawInstIndexedBy(InstanceDataHeader *header, InstanceDataHeader *indices, uint32 first, uint32 num)
{
	DrawMesh(header, indices->ibo, GL_TRIANGLES, first * 2, num);
}

static bool
QueueImmediate(GLenum mode, const AttribDesc *attribs, int32 numAttribs, const void *vertices, int32 numVertices,
               const uint16 *indices, int32 numIndices)
{
	// Reserve space for the command and alignment inside a 32 KiB packet.
	// Longer input travels in a block of its own.
	constexpr unsigned packetBytes = 24 * 1024, maxBytes = 1024 * 1024;
	const unsigned wanted = currentShader->vk->attributes;
	if(numAttribs <= 0 || numAttribs > NUM_ATTRIBUTES || numVertices <= 0 || numIndices <= 0 ||
	   !attribs || !vertices || !indices || !(wanted & 1) || attribs[0].index != 0 || attribs[0].offset != 0)
		return false;
	const unsigned stride = attribs[0].stride;
	if(!stride || stride > maxBytes || unsigned(numVertices) > maxBytes) return false;
	const unsigned vertexBytes = stride * unsigned(numVertices);
	if(vertexBytes > maxBytes) return false;
	const unsigned indexOffset = (vertexBytes + 1u) & ~1u;
	if(unsigned(numIndices) > (maxBytes - indexOffset) / sizeof(*indices)) return false;

	struct Command {
		GLenum mode;
		unsigned numIndices, indexOffset, numAttribs, enabled, changed;
		AttribDesc attribs[NUM_ATTRIBUTES];
		void operator()(const void *payload) const
		{
			const auto *vertices = static_cast<const uint8 *>(payload);
			glBindBuffer(GL_ARRAY_BUFFER, 0);
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
			for(unsigned i = 0; i < numAttribs; ++i){
				const auto &a = attribs[i];
				glVertexAttribPointer(a.index, a.size, TypeOf(a.type), a.normalized ? GL_TRUE : GL_FALSE, a.stride, vertices + a.offset);
			}
			for(int i = 0; i < NUM_ATTRIBUTES; ++i){
				const unsigned bit = 1u << i;
				if(changed & bit){
					if(enabled & bit) glEnableVertexAttribArray(i);
					else glDisableVertexAttribArray(i);
				}
			}
			glDrawElements(mode, numIndices, GL_UNSIGNED_SHORT, vertices + indexOffset);
		}
	} draw{mode, unsigned(numIndices), indexOffset, 0, 0, 0, {}};
	for(int32 i = 0; i < numAttribs; ++i){
		const auto &a = attribs[i];
		if(a.index >= NUM_ATTRIBUTES) return false;
		const unsigned bit = 1u << a.index;
		if(!(wanted & bit)) continue;
		// The game's screen draws are interleaved F32 or U8 attributes.
		if(a.stride != stride || a.offset >= stride || a.size < 1 || a.size > 4 ||
		   (a.type != ATTRIBTYPE_FLOAT && a.type != ATTRIBTYPE_UBYTE) ||
		   unsigned(a.size) * (a.type == ATTRIBTYPE_FLOAT ? 4 : 1) > stride - a.offset)
			return false;
		draw.attribs[draw.numAttribs++] = a;
		draw.enabled |= bit;
	}
	if(draw.enabled != wanted) return false;
	if(std::any_of(indices, indices + numIndices, [=](uint16 index){ return index >= unsigned(numVertices); }))
		return false;
	draw.changed = draw.enabled ^ gEnabled;
	// This vitaGL build copies client arrays and U16 indices into its own
	// mapped storage during glDrawElements. The packet can retire afterwards.
	const unsigned indexBytes = unsigned(numIndices) * sizeof(*indices), bytes = indexOffset + indexBytes;
	const auto fill = [&](char *payload){
		memcpy(payload, vertices, vertexBytes);
		memcpy(payload + indexOffset, indices, indexBytes);
	};
	if(bytes <= packetBytes)
		gpu::postWithData(draw, bytes, fill);
	else{
		uint8 *block = Stage(bytes);
		if(!block) return false;
		fill((char*)block);
		gpu::post([=]{ draw(block); Release(block, bytes); });
	}
	gEnabled = draw.enabled;
	return true;
}

#ifdef REVCS_TRACE
static bool DrawStreamed(const AttribDesc *attribs, int32 numAttribs, const void *vertices, int32 numVertices, const uint16 *indices, int32 numIndices);
#endif

static void
DrawImmediate(Shader *shader, PrimitiveType type, AttribDesc *attribs, int32 numAttribs,
              const void *vertices, int32 numVertices, const void *indices, int32 numIndices, bool gameDraw)
{
	static const GLenum modes[] = { GL_TRIANGLES, GL_LINES, GL_LINE_STRIP, GL_TRIANGLES, GL_TRIANGLE_STRIP, GL_TRIANGLE_FAN };	// PRIMTYPE...
	shader->use();
#ifdef REVCS_TRACE
	if(gameDraw && type == PRIMTYPETRILIST && DrawStreamed(attribs, numAttribs, vertices, numVertices, static_cast<const uint16 *>(indices), numIndices)) return;
#endif
	if(!Ready(gameDraw)) return;
	const GLenum mode = type <= PRIMTYPETRIFAN ? modes[type] : GL_TRIANGLES;
	const bool threaded = gpu::active();
	const bool queued = threaded && QueueImmediate(mode, attribs, numAttribs, vertices, numVertices,
	                                              static_cast<const uint16 *>(indices), numIndices);
	if(!queued){
		QueueGL<glBindBuffer>(GL_ARRAY_BUFFER, 0);
		QueueGL<glBindBuffer>(GL_ELEMENT_ARRAY_BUFFER, 0);
		SetPointers(attribs, numAttribs, (const uint8*)vertices, currentShader->vk->attributes);
		gpu::call([&]{ glDrawElements(mode, numIndices, GL_UNSIGNED_SHORT, indices); });
	}
	gInput = nil;
	if(gameDraw){
		gVita.indices += numIndices;
		if(threaded) gpu::countImmediate(queued);
	}
}

void
im2DRenderIndexedPrimitiveCustom(PrimitiveType type, AttribDesc *attribs, int32 numAttribs, void *vertices, int32 numVertices, void *indices, int32 numIndices)
{
	if(im2dOverrideShader == nil || numIndices <= 0) return;
	REVCS_PHASE(Submit);
	DrawImmediate(im2dOverrideShader, type, attribs, numAttribs, vertices, numVertices, indices, numIndices, true);
}

// Called immediately after DrawCopy on the screen. Reuse its shader, u_copy
// and depth/blend state, and go through the same raster and attribute caches.
void
VitaDrawFPS(Shader *copyShader)
{
	namespace fps = revcs::fps;
	if(!revcs::trace::hudVisible()) return;
	REVCS_PHASE(TraceHUD);
	const auto now = sceKernelGetProcessTimeWide();
	if(!gFPSAtlas){
		gFPSAtlas = Raster::create(fps::width, fps::height, 32, Raster::TEXTURE | Raster::C8888);
		if(!gFPSAtlas) return;
		uint8 *pixels = gFPSAtlas->lock(0, Raster::LOCKWRITE | Raster::LOCKNOFETCH);
		if(!pixels){
			gFPSAtlas->destroy();
			gFPSAtlas = nil;
			return;
		}
		fps::makeAtlas((uint32*)pixels);
		gFPSAtlas->unlock(0);
	}

	auto &batch = revcs::trace::overlay(now);
	// The diagnostic pass must not change the game's submit samples or
	// draw/element statistics. Use the final blit's already active shader.
	void *source = GetRenderStatePtr(TEXTURERASTER);
	const uint32 filter = GetRenderState(TEXTUREFILTER);
	SetRenderStatePtr(TEXTURERASTER, gFPSAtlas);
	SetRenderState(TEXTUREFILTER, Texture::NEAREST);
	AttribDesc a = {0, ATTRIBTYPE_FLOAT, 0, 4, sizeof(fps::Vertex), 0};
	DrawImmediate(copyShader, PRIMTYPETRILIST, &a, 1, batch.vertices, 4*batch.count, batch.indices, 6*batch.count, false);
	SetRenderStatePtr(TEXTURERASTER, source);
	SetRenderState(TEXTUREFILTER, filter);
	revcs::trace::hudCost(sceKernelGetProcessTimeWide() - now);
}

InstanceDataHeader *
createInstanceData(PrimitiveType type, AttribDesc *attribs, int32 numAttribs, const void *vertices, int32 numVertices, const uint16 *indices, int32 numIndices)
{
	InstanceDataHeader *h = rwNewT(InstanceDataHeader, 1, MEMDUR_EVENT | ID_GEOMETRY);
	memset((void*)h, 0, sizeof(*h));
	h->platform = PLATFORM_GL3;
	h->numMeshes = 1;
	h->primType = type == PRIMTYPETRISTRIP ? GL_TRIANGLE_STRIP : GL_TRIANGLES;
	h->totalNumVertex = numVertices; h->totalNumIndex = numIndices;
	h->numAttribs = numAttribs;
	h->vk = MeshLayout(attribs, numAttribs);
	h->attribDesc = rwNewT(AttribDesc, numAttribs, MEMDUR_EVENT | ID_GEOMETRY);
	memcpy(h->attribDesc, attribs, numAttribs * sizeof(AttribDesc));
	h->inst = rwNewT(InstanceData, 1, MEMDUR_EVENT | ID_GEOMETRY);
	memset(h->inst, 0, sizeof(InstanceData));
	h->inst->numIndex = numIndices; h->inst->numVertices = numVertices;
	const unsigned vertexBytes = numVertices * attribs[0].stride, indexBytes = numIndices * 2;
	if(vertexBytes) h->vbo = gBufferNames.take();
	if(indexBytes) h->ibo = gBufferNames.take();
	const auto upload = [=, vbo = GLuint(h->vbo), ibo = GLuint(h->ibo)](const void *v, const void *i){
		if(vbo) glNamedBufferData(vbo, vertexBytes, v, GL_STATIC_DRAW);
		if(ibo) glNamedBufferData(ibo, indexBytes, i, GL_STATIC_DRAW);
	};
	const unsigned first = vertices ? vertexBytes : 0, copied = first + (indices ? indexBytes : 0);
	if(!copied)
		gpu::resource([=]{ upload(nil, nil); });
	else if(uint8 *block = Stage(copied)){
		if(vertices) memcpy(block, vertices, vertexBytes);
		if(indices) memcpy(block + first, indices, indexBytes);
		gpu::resource([=, v = vertices ? block : nil, i = indices ? block + first : nil]{ upload(v, i); Release(block, copied); });
	}else	// borrow both input arrays for one trip to the GL owner
		gpu::call([&]{ upload(vertices, indices); });
	Count(gVita.meshes, 1);
	Count(gVita.meshBytes, vertexBytes + indexBytes);
	return h;
}

void
destroyInstanceData(InstanceDataHeader *h)
{
	revcs::draw::own();
	if(gInput == h) gInput = nil;
	if(gMesh == h) gMesh = nil;
	Count(gVita.meshes, -1);
	Count(gVita.meshBytes, -int(h->totalNumVertex * h->attribDesc[0].stride + h->totalNumIndex * 2));
	if(h->vbo) gpu::post([id = GLuint(h->vbo)]{ glDeleteBuffers(1, &id); });
	if(h->ibo) gpu::post([id = GLuint(h->ibo)]{ glDeleteBuffers(1, &id); });
	rwFree(h->attribDesc);
	rwFree(h->inst);
	rwFree(h);
}

// A city page contains many models. Mapping GL_WRITE_ONLY in this vitaGL
// build can replace recently used storage without copying the other models.
// SubData preserves the prefix/suffix and retains old storage for queued draws.
// That is new storage for the whole page and a copy of its 1.5 MB for each house
// that comes. idle: the card is done with this part, so it goes where it belongs.
static void
Update(GLuint buffer, uint32 offset, uint32 size, const void *data, bool idle = false)
{
	if(buffer == 0 || size == 0) return;
	// Water and streamed models reuse their source arrays immediately.
	// The worker owns an exact copy until vitaGL has consumed this update.
	const auto upload = [=](const void *bytes){
		if(void *to = idle ? glMapNamedBufferRange(buffer, offset, size, GL_MAP_WRITE_BIT) : nil){
			sceClibMemcpy(to, bytes, size);
			glUnmapNamedBuffer(buffer);
		}else
			glNamedBufferSubData(buffer, offset, size, bytes);
	};
	if(size <= 24 * 1024)
		gpu::resourceCopy(upload, data, size);
	else if(uint8 *block = Stage(size)){
		memcpy(block, data, size);
		gpu::resource([=]{ upload(block); Release(block, size); });
	}else
		gpu::call([&]{ upload(data); });
}
void updateInstanceVertices(InstanceDataHeader *h, uint32 offset, uint32 size, const void *data) { Update(h->vbo, offset, size, data); }
void VitaFillVertices(InstanceDataHeader *h, uint32 offset, uint32 size, const void *data) { Update(h->vbo, offset, size, data, revcs::trace::enabled(revcs::trace::AsyncUploads)); }
void updateInstanceIndices(InstanceDataHeader *h, uint32 offset, uint32 size, const uint16 *data) { Update(h->ibo, offset, size, data); }
uint16 *VitaStageIndices(unsigned size) { return size > 24 * 1024 ? (uint16*)Stage(size) : nil; }
void
VitaGiveIndices(InstanceDataHeader *h, uint16 *staged, unsigned size)
{
	const GLuint buffer = h->ibo;
	gpu::resource([=]{ glNamedBufferSubData(buffer, 0, size, staged); Release(staged, size); });
}

#ifdef REVCS_TRACE
// Keep the dynamic direct-city draws separate from the renderer's persistent
// Replay buckets. vitaGL retains stores for four presents. A slot is appended
// to within one present and cannot be reused until the fifth completed swap.
// The game may be one swap ahead of the GL owner, hence one more slot.
enum { CitySlots = 6, CityIndicesPerSlot = 192 * 1024 };
struct CitySlot {
	InstanceDataHeader mesh;
	uint16 *indices;
};
static CitySlot gCityIndices[CitySlots];
static unsigned gCitySlot, gCityUsed;
static bool gCityAllocationFailed;

// The pinned vitaGL maps the actual GPU allocation. Both draw paths read it
// directly and unmapping only resets the usage stamp. This slot owns its
// storage until device close, with no SubData or invalidating maps.
static void *
OpenSlot(GLuint &buffer, unsigned bytes, GLenum usage)
{
	return gpu::call([&]() -> void *{
		glGenBuffers(1, &buffer);
		if(!buffer) return nil;
		glNamedBufferData(buffer, bytes, nil, usage);
		void *dst = glMapNamedBufferRange(buffer, 0, bytes, GL_MAP_WRITE_BIT);
		if(!dst){
			glDeleteBuffers(1, &buffer);
			buffer = 0;
		}
		return dst;
	});
}

uint16 *
VitaReserveCityIndices(unsigned count, InstanceDataHeader *&buffer, unsigned &first)
{
	if(!count || count > CityIndicesPerSlot - gCityUsed) return nil;
	CitySlot &slot = gCityIndices[gCitySlot];
	if(!slot.indices){
		if(gCityAllocationFailed) return nil;
		slot.indices = static_cast<uint16 *>(OpenSlot(slot.mesh.ibo, CityIndicesPerSlot * sizeof(uint16), GL_STATIC_DRAW));
		if(!slot.indices){
			gCityAllocationFailed = true;
			return nil;
		}
		slot.mesh.totalNumIndex = CityIndicesPerSlot;
		Count(gVita.meshBytes, CityIndicesPerSlot * sizeof(uint16));
		Count(gVita.meshes, 1);
	}
	// The producer fills a fresh range before publishing its draw packet.
	// Only the initial allocation needs a round trip to the GL owner.
	buffer = &slot.mesh;
	first = gCityUsed;
	gCityUsed += count;
	return slot.indices + first;
}

// The vertices of one picture that the game makes for one draw each: letters, lights, particles, shadows. They were copied into the packet and by vitaGL into its
// pool, which looked up a vertex program for every draw, too. Here they are written once, to memory that the card reads, and the draw is that of a mesh.
// The slots change with those above: nothing is written to again before the card is done with it
enum { StreamBytes = 512 * 1024 };
struct StreamSlot { GLuint vbo; uint8 *memory; };
static StreamSlot gStreams[CitySlots];
static unsigned gStreamUsed;
static bool gStreamFailed;

static bool
AddBase(uint16 *to, const uint16 *from, unsigned num, unsigned base, unsigned numVertices)	// false: one of them lies outside
{
	unsigned i = 0, most = 0;
	const uint16x8_t offset = vdupq_n_u16(base);
	uint16x8_t high = vdupq_n_u16(0);
	for(; i + 8 <= num; i += 8){
		const uint16x8_t v = vld1q_u16(from + i);
		high = vmaxq_u16(high, v);
		vst1q_u16(to + i, vaddq_u16(v, offset));
	}
	uint16x4_t half = vmax_u16(vget_low_u16(high), vget_high_u16(high));
	half = vpmax_u16(half, half); half = vpmax_u16(half, half);
	most = vget_lane_u16(half, 0);
	for(; i < num; i++){
		most = std::max<unsigned>(most, from[i]);
		to[i] = from[i] + base;
	}
	return most < numVertices;
}

static bool
DrawStreamed(const AttribDesc *attribs, int32 numAttribs, const void *vertices, int32 numVertices, const uint16 *indices, int32 numIndices)	// false: nothing is done
{
	if(gTesting || !gpu::active() || !revcs::trace::enabled(revcs::trace::CardVertices) || gStreamFailed || numVertices <= 0 || numIndices <= 0) return false;
	VkGeoBuffers *layout = MeshLayout(attribs, numAttribs);
	if(!DirectLayout(layout)) return false;
	const unsigned stride = layout->desc[0].stride, first = (gStreamUsed + stride - 1) / stride, bytes = stride * unsigned(numVertices);
	if(first + unsigned(numVertices) > 0xFFFF || first * stride + bytes > StreamBytes) return false;
	StreamSlot &slot = gStreams[gCitySlot];
	if(!slot.memory){
		slot.memory = static_cast<uint8 *>(OpenSlot(slot.vbo, StreamBytes, GL_DYNAMIC_DRAW));
		if(!slot.memory){ gStreamFailed = true; return false; }
		Count(gVita.meshBytes, StreamBytes);
		Count(gVita.meshes, 1);
	}
	InstanceDataHeader *buffer;
	unsigned firstIndex;
	uint16 *to = VitaReserveCityIndices((numIndices + 7) & ~7, buffer, firstIndex);
	if(!to || !AddBase(to, indices, numIndices, first, numVertices)) return false;
	memcpy(slot.memory + first * stride, vertices, bytes);
	if(!DrawAtOnce(slot.vbo, buffer->ibo, firstIndex, numIndices, false)) return false;
	gStreamUsed = first * stride + bytes;
	gVita.indices += numIndices;
	gpu::countImmediate(true);
	return true;
}

static void
CloseCityIndices()
{
	gpu::call([]{
		bool finished = false;
		for(auto &slot : gStreams){
			if(!slot.memory) continue;
			if(!finished){ glFinish(); finished = true; }
			glUnmapNamedBuffer(slot.vbo);
			glDeleteBuffers(1, &slot.vbo);
			Count(gVita.meshBytes, -int(StreamBytes));
			Count(gVita.meshes, -1);
			slot = {};
		}
		gStreamUsed = 0; gStreamFailed = false;
		for(auto &slot : gCityIndices){
			if(!slot.indices) continue;
			if(!finished){ glFinish(); finished = true; }
			glUnmapNamedBuffer(slot.mesh.ibo);
			glDeleteBuffers(1, &slot.mesh.ibo);
			Count(gVita.meshBytes, -int(slot.mesh.totalNumIndex * sizeof(uint16)));
			Count(gVita.meshes, -1);
			slot = {};
		}
		gCitySlot = gCityUsed = 0;
		gCityAllocationFailed = false;
	});
}
#endif

// ----- device
// The depth of small pictures and of copies is only that of one scene. Changed between two scenes, never in one
static bool gReadDepth = true, gWriteDepth = true;
static void
KeepDepth(Gl3Raster *n)
{
	const bool all = !revcs::trace::enabled(revcs::trace::LeanDepth), used = !(n->maxAnisotropy & DEPTH_UNUSED), read = all || (used && gReadDepth), write = all || (used && gWriteDepth);
	const int mode = (n->maxAnisotropy & DEPTH_UNUSED) | (read ? 0 : DEPTH_NOT_READ) | (write ? 0 : DEPTH_NOT_WRITTEN);
	if(mode == n->maxAnisotropy) return;
	n->maxAnisotropy = mode;
	QueueGL<vglSetFramebufferStoreLoadMode>(GLuint(n->fbo), GLboolean(write), GLboolean(read));
}
void VitaKeepDepth(bool needed, bool again) { gReadDepth = needed; gWriteDepth = again; }
void
VitaNoDepth(Raster *r, bool unused)
{
	Gl3Raster *n = GETGL3RASTEREXT(r);
	n->maxAnisotropy = unused ? n->maxAnisotropy | DEPTH_UNUSED : n->maxAnisotropy & ~DEPTH_UNUSED;
}

// ----- the buffers of the display as pictures. They are used in turn, so the number of swaps tells which one comes next, though the owner of vitaGL may be behind
enum { SCREENS = 3 };
static struct { Raster *rasters[SCREENS]; unsigned first; bool made; std::atomic<bool> failed; } gScreens;

bool VitaIsOfScreen(Raster *r) { return r && (r == gScreens.rasters[0] || r == gScreens.rasters[1] || r == gScreens.rasters[2]); }

Raster *
VitaNextOfScreen(unsigned width, unsigned height)
{
	if(width != SCREEN_WIDTH || height != SCREEN_HEIGHT || gScreens.failed.load(std::memory_order_relaxed)) return nil;
#ifdef REVCS_TRACE
	if(!revcs::trace::enabled(revcs::trace::ScreenPass)) return nil;
#endif
	if(!gScreens.made){
		gScreens.made = true;
		for(Raster *&r : gScreens.rasters) r = Raster::create(width, height, 32, Raster::CAMERATEXTURE | Raster::C8888 | Raster::DONTALLOCATE);
		bool good = true;
		gpu::call([&]{	// everything before it is done then, the swaps too
			for(unsigned i = 0; i < SCREENS; i++){
				Gl3Raster *n = GETGL3RASTEREXT(gScreens.rasters[i]);
				glGenTextures(1, (GLuint*)&n->texid);
				glGenFramebuffers(1, (GLuint*)&n->fbo);
				good = good && vglFramebufferDisplay(n->fbo, n->texid, i);
				SetParameters(n);
				vglSetFramebufferStoreLoadMode(n->fbo, GL_TRUE, GL_TRUE);
			}
			glActiveTexture(GL_TEXTURE0);
			gScreens.first = (vglGetBackBufferIndex() + SCREENS - gVita.pictures % SCREENS) % SCREENS;
		});
		gActiveTexture = 0;
		gBound[0] = ~0u;
		printf("vita: the last pass goes %s\n", good ? "straight to the screen" : "to a picture of its own: no way to the buffers of the display");
		if(!good){ gScreens.failed = true; return nil; }
	}
	return gScreens.rasters[(gVita.pictures + gScreens.first) % SCREENS];
}

static unsigned gPass = revcs::passes::PassCount;
void VitaPass(unsigned pass) { gPass = pass; }

static void
DescribePass(Raster *r)	// nil: the screen
{
	namespace passes = revcs::passes;	// librw has a World, too
	const unsigned width = r ? r->originalWidth : SCREEN_WIDTH, height = r ? r->originalHeight : SCREEN_HEIGHT;
	const unsigned bySize = r == nil ? passes::Screen : width <= 160 ? passes::Mirror : width <= 320 ? passes::Shrink : passes::World;
	const passes::About about = { gPass != passes::PassCount ? gPass : bySize, gVita.pictures + 1, width << 16 | height, gVita.draws };
	gpu::post([=]{ passes::timers.describe(about); });
}

static void
SetTarget(Raster *r)
{
	const GLuint fbo = r && IsPicture(r) ? GETGL3RASTEREXT(r)->fbo : 0;
	if(gVita.targetNow != fbo && revcs::trace::enabled(revcs::trace::GpuTimers)) DescribePass(fbo ? r : nil);
	gPass = revcs::passes::PassCount;
	if(gVita.targetNow == fbo) return;
	if(fbo) KeepDepth(GETGL3RASTEREXT(r));
	gVita.targetNow = fbo;
	gVita.targets++;
	QueueGL<glBindFramebuffer>(GL_FRAMEBUFFER, fbo);
	QueueGL<glViewport>(0, 0, fbo ? r->originalWidth : SCREEN_WIDTH, fbo ? r->originalHeight : SCREEN_HEIGHT);
	gCurrent[1] = nil;
}

static void BeginUpdate(Camera *c) { SetTarget(c->frameBuffer); VitaScissor(0, 0, 0, 0); }
static void EndUpdate(Camera *) {}

static void
ClearCamera(Camera *c, RGBA *colour, uint32 mode)
{
	SetTarget(c->frameBuffer);
	VitaScissor(0, 0, 0, 0);
	GLbitfield mask = 0;
	if(mode & Camera::CLEARIMAGE){ QueueGL<glClearColor>(colour->red / 255.0f, colour->green / 255.0f, colour->blue / 255.0f, colour->alpha / 255.0f); mask |= GL_COLOR_BUFFER_BIT; }
	if(mode & Camera::CLEARZ){ QueueGL<glEnable>(GL_DEPTH_TEST); QueueGL<glDepthMask>(GL_TRUE); QueueGL<glClearDepthf>(1.0f); mask |= GL_DEPTH_BUFFER_BIT; }
	if(mode & Camera::CLEARSTENCIL){ QueueGL<glStencilMask>(0xFF); QueueGL<glClearStencil>(0); mask |= GL_STENCIL_BUFFER_BIT; }
	if(mode & Camera::CLEARZ && gVita.targetNow && revcs::trace::enabled(revcs::trace::LeanDepth)){
		// The first draw of a scene: the card need not read the old depth to have it covered
		QueueGL<vglInvalidateFramebufferDepth>(GLuint(gVita.targetNow));
		revcs::trace::hit(revcs::trace::LeanDepth);
	}
	gDirty = ALL_STATES;
	if(mask) QueueGL<glClear>(mask);
}

// Results of a swap, written by the GL owner before it reports the swap.
struct sSwapped {
	SceUInt64 from, end;
	GLuint variantHits, rebuilds;
	sMemoryPools pools;
	bool hasPools;
};
static sSwapped gSwapped[2];

// An error of the card: the pass stays empty, the game goes on. On the thread that owns vitaGL
static void
CardRefuses(const char *what, int error)
{
	static unsigned told;
	if(told == 16) return;
	fprintf(stderr, "vita: the card: %s (0x%08X)%s\n", what, (unsigned)error, ++told == 16 ? ", and no more of these" : "");
	fflush(stderr);
	revcs::log::write();	// at once: if the program ends over it, this is what one needs to read
}
static void PictureGoes(GLuint picture, GLboolean shown) { shown ? gpu::shows(picture) : gpu::goes(picture); }	// the display's thread

static void
ShowRaster(Raster *, uint32 flags)
{
	static bool told;
	const bool tell = !told;
	told = true;
	static int last = -1;
	static unsigned shown;	// swaps whose results were taken
	const int vsync = (flags & Raster::FLIPWAITVSYNCH) != 0;
	const int change = last != vsync ? vsync : -1;
	last = vsync;
	const bool refreshPools = memoryPoolsRequested;
	memoryPoolsRequested = false;
	REVCS_PHASE(Swap);
	const bool threaded = gpu::active();
	sSwapped *out = &gSwapped[gVita.pictures & 1];
	const GLuint number = gVita.pictures + 1;
	const bool screens = gScreens.made;
	const unsigned first = gScreens.first;
	gpu::post([=]{
		if(tell){
			sceGxmDisplayQueueFinish();	// what was there before
			vglSetSwapCallback(PictureGoes);
		}
		if(change >= 0) vglWaitVblankStart(change ? GL_TRUE : GL_FALSE);
		vglSetSwapTag(number);
		if(screens && vglGetBackBufferIndex() != (number - 1 + first) % SCREENS && !gScreens.failed.exchange(true))
			fprintf(stderr, "vita: the display is at another buffer than thought, the last pass goes back to a picture of its own\n");
		out->from = sceKernelGetProcessTimeWide();
		vglSwapBuffers(GL_FALSE);
		out->end = sceKernelGetProcessTimeWide();
#ifdef REVCS_TRACE
		vglTakeFragmentStats(&out->variantHits, &out->rebuilds);
#endif
		out->hasPools = refreshPools;
		if(refreshPools) ReadMemoryPools(out->pools);
#ifdef REVCS_TRACE
		if(number % 1024 == 0){	// what does not fit into the card's own memory goes to the main memory, which it reads more slowly
			sMemoryPools p;
			ReadMemoryPools(p);
			printf("vita: picture %u uses %u of %u KB of the card's memory, %u of %u and %u of %u of the main memory\n", number, (p.capacity[1] - p.free[1]) / 1024, p.capacity[1] / 1024,
			       (p.capacity[0] - p.free[0]) / 1024, p.capacity[0] / 1024, (p.capacity[2] - p.free[2]) / 1024, p.capacity[2] / 1024);
		}
#endif
		if(threaded){
			gBufferNames.fill();
			gTextureNames.fill();
			gpu::swapped();
		}
	});
	gVita.pictures = number;
	revcs::draw::aim(0);	// that of the next picture is not known yet
	// One picture ahead: the results of this swap are read at the next one.
	const bool ahead = threaded && revcs::trace::enabled(revcs::trace::AsyncSwap);
	SceUInt64 from = sceKernelGetProcessTimeWide();
	gpu::awaitSwaps(ahead);
	revcs::draw::waited = sceKernelGetProcessTimeWide() - from;
	if(ahead) revcs::trace::hit(revcs::trace::AsyncSwap);
	unsigned swapUs = 0;
	while(shown < gVita.pictures - ahead){
		const sSwapped &done = gSwapped[shown & 1];
		swapUs += unsigned(done.end - done.from);
#ifdef REVCS_TRACE
		revcs::trace::hit(revcs::trace::GxmVariantHits, done.variantHits);
		revcs::trace::hit(revcs::trace::GxmRebuilds, done.rebuilds);
#endif
		if(done.hasPools) memoryPools = done.pools;
		if(++shown == 1) fprintf(stderr, "vita: first buffer swap complete\n");
	}
	if(threaded){
		revcs::trace::hit(revcs::trace::RenderWorker);
		if(revcs::trace::enabled(revcs::trace::DeepQueue)) revcs::trace::hit(revcs::trace::DeepQueue);
	}
#ifdef REVCS_TRACE
	if(revcs::trace::enabled(revcs::trace::GxmVariants)) revcs::trace::hit(revcs::trace::GxmVariants);
	if(revcs::trace::enabled(revcs::trace::GpuTimers)) revcs::trace::hit(revcs::trace::GpuTimers);
	gCitySlot = (gCitySlot + 1) % CitySlots;
	gCityUsed = gStreamUsed = 0;
#endif
	gVita.swapMs += swapUs / 1000.0f;
	// The game does not wait for this thread. How far may it be ahead of the
	// card? The memory of the pictures does not need this wait, see awaitSwaps()
	// and CitySlots. Without it what is seen would be older than necessary.
	from = sceKernelGetProcessTimeWide();
	if(revcs::draw::here()) gpu::awaitGoing(gVita.pictures - revcs::draw::ahead);
	const SceUInt64 now = sceKernelGetProcessTimeWide();
	revcs::draw::waited += now - from;
	unsigned meant;
	const unsigned refresh = gpu::goneIn(gVita.pictures - 3, &meant);
	revcs::trace::presented(now, swapUs, sceDisplayGetVcount(), refresh, meant);
}

#ifdef REVCS_TRACE
void VitaFragmentVariants(bool on) { gpu::post([=]{ vglSetFragmentVariants(on); }); }
#endif

static int DeviceCall(DeviceReq request, void *, int32);
Device renderdevice = {
	0.0f, 1.0f, BeginUpdate, EndUpdate, ClearCamera, ShowRaster, null::rasterRenderFast, SetState, GetState,
	null::im2DRenderLine, null::im2DRenderTriangle, null::im2DRenderPrimitive, null::im2DRenderIndexedPrimitive,
	null::im3DTransform, null::im3DRenderPrimitive, null::im3DRenderIndexedPrimitive, null::im3DEnd, DeviceCall
};

static bool
OpenVitaGL()
{
	sceIoMkdir(REVCS_ROOT "/shaders", 0777);
	SceKernelFreeMemorySizeInfo free;
	memset(&free, 0, sizeof(free));
	free.size = sizeof(free);
	sceKernelGetFreeMemorySize(&free);
	const int MB = 1024 * 1024;	// as the port of the PSP version (0.79): 16 MB of the graphics memory go to sceGxmInitialize before the pools are made
	const int ram = std::clamp(free.size_user - 24 * MB, 4 * MB, 64 * MB);
	const int cdram = std::max((free.size_cdram - 20 * MB) & ~(256 * 1024 - 1), 16 * MB);
	const int phycont = std::clamp(free.size_phycont - 2 * MB, 0, 16 * MB);
	printf("vita: free user %d KB, cdram %d KB, phycont %d KB; vitaGL gets %d, %d, %d KB\n", free.size_user / 1024, free.size_cdram / 1024, free.size_phycont / 1024, ram / 1024, cdram / 1024, phycont / 1024);
	if(revcs::trace::enabled(revcs::trace::RenderWorker)) gpu::start();
	gActiveTexture = -1;
	const bool threaded = gpu::active();
	const GLboolean simple = gpu::call([&]{
		vglSetCircularPoolSize(12 * MB);	// the draws on the screen (im2D): letters, particles, shadows
		vglSetVertexBufferSize(8 * MB);
		vglSetFragmentBufferSize(2 * MB);
		vglSetVDMBufferSize(1 * MB);	// a picture of 1400 draws may take 200 KB, and three of them are under way to the screen
		vglSetShaderCachePath(REVCS_ROOT "/shaders");
		vglSetRefusedCallback(CardRefuses);
		const GLboolean simple = vglInitWithCustomSizes(0, SCREEN_WIDTH, SCREEN_HEIGHT, ram, cdram, phycont, 0, SCE_GXM_MULTISAMPLE_NONE);
#ifdef REVCS_TRACE
		vglSetFragmentVariants(revcs::trace::enabled(revcs::trace::GxmVariants));
		if(revcs::trace::enabled(revcs::trace::GpuTimers)) revcs::passes::start();
#endif
		if(threaded) ReadMemoryPools(memoryPools);
		return simple;
	});
	if(const char *value = getenv("VCS_GL_DIRECT")) gDirect = atoi(value) != 0;
	printf("vita: vitaGL started (%d), direct meshes %d\n", simple, gDirect);
	fflush(stdout);
	QueueGL<glDisable>(GL_CULL_FACE);
	gState[SRCBLEND] = BLENDONE; gState[DESTBLEND] = BLENDZERO;
	gState[STENCILFUNCTION] = STENCILALWAYS; gState[STENCILFUNCTIONMASK] = gState[STENCILFUNCTIONWRITEMASK] = 0xFF;
	gState[CULLMODE] = CULLNONE;
	gWanted[0].filter = gWanted[1].filter = Texture::LINEAR;
	gWanted[0].u = gWanted[0].v = gWanted[1].u = gWanted[1].v = Texture::CLAMP;
	revcs::draw::start();
	return true;
}

static int
DeviceCall(DeviceReq request, void *arg, int32 n)
{
	switch(request){
	case DEVICEOPEN: return OpenVitaGL();
#ifdef REVCS_TRACE
	case DEVICECLOSE:
		CloseCityIndices();
		if(gpu::active()) gpu::call([]{ glFinish(); });
		revcs::draw::stop();
		gpu::stop();
		return 1;
#endif
	case DEVICEGETNUMSUBSYSTEMS: return 1;
	case DEVICEGETSUBSSYSTEMINFO: strcpy(((SubSystemInfo*)arg)->name, "vitaGL"); return 1;
	case DEVICEGETMAXMULTISAMPLINGLEVELS:
	case DEVICEGETMULTISAMPLINGLEVELS:
	case DEVICEGETNUMVIDEOMODES: return 1;
	case DEVICEGETVIDEOMODEINFO: { VideoMode *m = (VideoMode*)arg; m->width = SCREEN_WIDTH; m->height = SCREEN_HEIGHT; m->depth = 32; m->flags = VIDEOMODEEXCLUSIVE; return 1; }
	case DEVICEGETCURRENTSUBSYSTEM:
	case DEVICEGETCURRENTVIDEOMODE: return 0;
	default: return 1;
	}
}

// ----- pipelines of librw for whole atomics: fakersl has its own (ModelPipeline.cpp), these only have to exist
void ObjPipeline::init() { this->rw::ObjPipeline::init(PLATFORM_GL3); instanceCB = nil; uninstanceCB = nil; renderCB = nil; }
ObjPipeline *ObjPipeline::create() { ObjPipeline *p = rwNewT(ObjPipeline, 1, MEMDUR_GLOBAL); p->init(); return p; }
ObjPipeline *makeDefaultPipeline() { return ObjPipeline::create(); }
ObjPipeline *makeSkinPipeline() { return ObjPipeline::create(); }
ObjPipeline *makeMatFXPipeline() { return ObjPipeline::create(); }
static void *SkinOpen(void *o, int32, int32) { skinGlobals.pipelines[PLATFORM_GL3] = makeSkinPipeline(); return o; }
static void *MatFXOpen(void *o, int32, int32) { matFXGlobals.pipelines[PLATFORM_GL3] = makeMatFXPipeline(); return o; }
static void *Nothing(void *o, int32, int32) { return o; }
void initSkin() { Driver::registerPlugin(PLATFORM_GL3, 0, ID_SKIN, SkinOpen, Nothing); }
void initMatFX() { Driver::registerPlugin(PLATFORM_GL3, 0, ID_MATFX, MatFXOpen, Nothing); }
void *destroyNativeData(void *object, int32, int32) { return object; }	// the mesh of a geometry goes with gfx::DestroyMesh
bool vkAstcDirect() { return false; }
bool vkAstcTakesDxt() { return false; }
int32 vkLosslessTextures;
Gl3Caps gl3Caps;	// all 0: no DXT, so librw unpacks
void allocateDXT(Raster *, int32, int32, bool32) { fprintf(stderr, "vita: a DXT raster was asked for\n"); }
uint64 vkAstcHash(uint64 h, const void *, size_t) { return h; }
Raster *vkAstcFromSource(uint64) { return nil; }
void vkAstcNoteSource(uint64, Raster *, int32, int32) {}

// ----- the way from the finished picture to the screen: gfx.cpp does it itself (EndFrame); flicker filter and 16 bit colours are not there
static PS2Options gOptions;
void setPS2Options(const PS2Options *o) { gOptions = *o; }
void getPS2Options(PS2Options *o) { *o = gOptions; }
void setPS2OutputOnly(bool32) {}
void setPipelineList(const char *const *, int32) {}

// ----- the effects of the PS2 over the finished picture: vkps2fx.cpp of librw has the same sums for the other cards
static const char *gWholeVertex =
"attribute vec4 in_pos;\n"
"varying vec2 v_uv;\n"
"uniform float u_flip;\n"
"void main() {\n"
"	gl_Position = vec4(in_pos.x, in_pos.y * u_flip, 0.0, 1.0);\n"
"	v_uv = in_pos.zw;\n"
"}\n";
static const char *gBloomFragment =	// seven reads, as on the other cards
"varying vec2 v_uv;\n"
"uniform vec4 u_ps2Bloom[3];\n"
"uniform sampler2D tex0;\n"
"void main() {\n"
"	float along = v_uv.x - u_ps2Bloom[2].z;\n"
"	vec3 limit = vec3(u_ps2Bloom[2].y, u_ps2Bloom[2].y, u_ps2Bloom[2].y) / 255.0;\n"
"	vec3 zero = vec3(0.0, 0.0, 0.0);\n"
"	vec3 sum = max(texture2D(tex0, v_uv + u_ps2Bloom[0].xy).rgb - limit, zero);\n"
"	sum += max(texture2D(tex0, v_uv + mix(u_ps2Bloom[0].zw, u_ps2Bloom[0].xy, along)).rgb - limit, zero);\n"
"	sum += max(texture2D(tex0, v_uv + u_ps2Bloom[0].zw).rgb - limit, zero);\n"
"	sum += max(texture2D(tex0, v_uv + mix(u_ps2Bloom[1].xy, u_ps2Bloom[0].zw, along)).rgb - limit, zero);\n"
"	sum += max(texture2D(tex0, v_uv + u_ps2Bloom[1].xy).rgb - limit, zero);\n"
"	sum += max(texture2D(tex0, v_uv + mix(u_ps2Bloom[1].zw, u_ps2Bloom[1].xy, along)).rgb - limit, zero);\n"
"	sum += max(texture2D(tex0, v_uv + u_ps2Bloom[1].zw).rgb - limit, zero);\n"
"	gl_FragColor = vec4(sum * u_ps2Bloom[2].x, 1.0);\n"
"}\n";
static const char *gFinalFragment =
"varying vec2 v_uv;\n"
"uniform vec4 u_ps2Final[5];\n"
"#ifdef ADDED\n"
"uniform vec4 u_ps2Added[1];\n"
"#endif\n"
"uniform sampler2D tex0;\n"
"uniform sampler2D tex1;\n"
"void main() {\n"
"	vec3 plain = floor(texture2D(tex0, v_uv).rgb * 255.0 + 0.5);\n"
"	vec3 c = plain;\n"
"	vec3 layer = floor(texture2D(tex0, v_uv - u_ps2Final[0].xy).rgb * 255.0 * u_ps2Final[3].rgb + 0.002);\n"
"	c += floor((layer - c) * u_ps2Final[0].z + 0.002);\n"
"	layer = floor(texture2D(tex0, v_uv - u_ps2Final[1].xy).rgb * 255.0 * u_ps2Final[3].rgb + 0.002);\n"
"	c += floor((layer - c) * u_ps2Final[1].z + 0.002);\n"
"	layer = floor(texture2D(tex0, v_uv - u_ps2Final[2].xy).rgb * 255.0 * u_ps2Final[3].rgb + 0.002);\n"
"	c += floor((layer - c) * u_ps2Final[2].z + 0.002);\n"
"#ifdef ADDED\n"
"	c = min(c + floor(plain * u_ps2Added[0].rgb + 0.002), vec3(255.0, 255.0, 255.0));\n"
"#endif\n"
"	c += floor((floor(texture2D(tex1, v_uv).rgb * 255.0 * u_ps2Final[4].rgb + 0.002) - c) * u_ps2Final[4].a + 0.002);\n"
"	gl_FragColor = vec4(c / 255.0, 0.0);\n"
"}\n";

static uint32 gEffects = PS2FX_ALL;
static Shader *gBloomShader, *gFinalShader, *gAddedShader;
static int32 u_ps2Bloom, u_ps2Final, u_ps2Added;
void setPS2Effects(uint32 wanted)
{
	gEffects = wanted & PS2FX_ALL;
#ifdef REVCS_TRACE
	printf("trace: ps2 effects mask=%u bloom=%d colourFilter=%d trailsPath=%d\n", gEffects,
	       (gEffects & PS2FX_BLOOM) != 0, (gEffects & PS2FX_LAYERS) != 0, (gEffects & PS2FX_TRAILS) != 0);
#endif
}
uint32 getPS2Effects() { return gEffects; }

static Shader *
WholeShader(const char *fragment, const char *defines, const char *name)
{
	return CreateShader(gWholeVertex, std::string(defines) + fragment, false, name);
}

// The short programs for the same, see lean_shaders.h
namespace lean = revcs::lean;
static Shader *gLean[lean::NumPrograms], *gPictures[lean::NumPictures], *gShort[lean::NumShort];	// nil: the long ones do it
static int32 u_leanFinal, u_leanMoves, u_leanBlur, u_softMoves, u_softParts, u_leanLess;
static Shader *gSoft;		// the glow in two passes. nil: four
static float32 gLeanLift;	// for a card that cuts off what it writes to 8 bits
static struct { Raster *raster; float32 factor, x, y; } gGlow;	// for the next drawPS2Final
static Raster *gRain;		// the same
static bool gRainMixed;		// the same: with the alpha of what is in it
static Shader *gSheets;		// the sheets of the rain in a small picture. nil: in the large one
static Shader *gSheetDepth;	// takes the depth of the scene there. nil: the program of the sheets looks at it

static Shader *
Lean(lean::Program which)
{
	if(!gLean[which] || !revcs::trace::enabled(revcs::trace::LeanEffects)) return nil;
	revcs::trace::hit(revcs::trace::LeanEffects);
	return gLean[which];
}
Shader *VitaCopyShader(bool solid) { return Lean(solid ? lean::CopySolid : lean::Copy); }
Shader *VitaShortPicture(int kind) { return revcs::trace::enabled(revcs::trace::LeanSprites) ? gShort[kind] : nil; }
Shader *VitaPictureShader(bool inSpace) { return revcs::trace::enabled(revcs::trace::LeanEffects) ? gPictures[inSpace] : nil; }
bool VitaTakesGlow() { return gLean[lean::FinalGlow] && revcs::trace::enabled(revcs::trace::LeanEffects) && revcs::trace::enabled(revcs::trace::GlowInFilter); }
void VitaAddGlow(Raster *glow, float factor, float x, float y) { gGlow = { glow, factor, x, y }; }
bool
VitaTakesRain()
{
	return gSheets && gLean[lean::FinalRain] && gPictures[lean::PictureRainLess] && gLean[lean::Copy] && revcs::trace::enabled(revcs::trace::SmallRain) && VitaTakesGlow() && VitaTakesSoftGlow();
}
void VitaAddRain(Raster *rain, bool mixed) { gRain = rain; gRainMixed = mixed; }
bool
VitaTakesSoft(bool mixed)
{
	return gSheetDepth && revcs::trace::enabled(revcs::trace::SoftSprites) && revcs::trace::enabled(revcs::trace::SheetDepth) &&
		(!mixed || (gLean[lean::FinalSmoke] && gPictures[lean::PictureSmokeLess]));
}
static void OpenLean();

bool32
openPS2Effects()
{
	u_ps2Bloom = registerUniform("u_ps2Bloom", UNIFORM_VEC4, 3);
	u_ps2Final = registerUniform("u_ps2Final", UNIFORM_VEC4, 5);
	u_ps2Added = registerUniform("u_ps2Added", UNIFORM_VEC4, 1);
	gBloomShader = WholeShader(gBloomFragment, "", "blur, long");
	gFinalShader = WholeShader(gFinalFragment, "", "final, long");
	gAddedShader = WholeShader(gFinalFragment, "#define ADDED\n", "final, long");
	const bool made = gBloomShader && gFinalShader && gAddedShader;
	if(made && revcs::trace::enabled(revcs::trace::LeanEffects)) OpenLean();
	return made;
}
void closePS2Effects()
{
	if(gFPSAtlas){ gFPSAtlas->destroy(); gFPSAtlas = nil; }
	gBloomShader = gFinalShader = gAddedShader = nil;
	for(Shader *&s : gLean) s = nil;
	for(Shader *&s : gPictures) s = nil;
	gSoft = gSheets = gSheetDepth = nil;
}

template<class F> static void
DrawParts(Raster *source, uint8 filter, Shader *shader, int32 num, F next, bool add = false, bool depth = false)	// next(i, vertices): sets the constants of a part and gives where its left and right edge are. depth: the program makes that, too
{
	static float32 vertices[4][4] = { { -1, 1, 0, 0 }, { 1, 1, 1, 0 }, { -1, -1, 0, 1 }, { 1, -1, 1, 1 } };
	static uint16 indices[6] = { 0, 1, 2, 2, 1, 3 };
	static const int32 states[] = { STENCILENABLE, ZTESTENABLE, ZWRITEENABLE };
	AttribDesc a = { 0, ATTRIBTYPE_FLOAT, 0, 4, sizeof(vertices[0]), 0 };
	void *before[3];
	Raster *raster = gCurrent[0];
	const sTextureState wanted = gWanted[0];
	Shader *shaderBefore = im2dOverrideShader;
	for(int i = 0; i < 3; i++){ before[i] = GetState(states[i]); SetState(states[i], nil); }
	if(depth) SetState(ZWRITEENABLE, (void*)1);
	gCurrent[0] = source;
	gWanted[0].filter = filter; gWanted[0].u = gWanted[0].v = Texture::CLAMP;
	setAlphaBlend(add);
	im2dOverrideShader = shader;
	for(int32 i = 0; i < num; i++){
		float32 edges[2] = { 0.0f, 1.0f };
		next(i, edges);
		for(int k = 0; k < 4; k++){ vertices[k][2] = edges[k & 1]; vertices[k][0] = 2.0f * edges[k & 1] - 1.0f; }
		im2DRenderIndexedPrimitiveCustom(PRIMTYPETRILIST, &a, 1, vertices, 4, indices, 6);
	}
	im2dOverrideShader = shaderBefore;
	gCurrent[0] = raster; gWanted[0] = wanted;
	for(int i = 0; i < 3; i++) SetState(states[i], before[i]);
}
static void DrawWhole(Raster *source, uint8 filter, Shader *shader, bool add = false) { DrawParts(source, filter, shader, 1, [](int32, float32*){}, add); }

void
VitaAddPicture(Raster *picture)
{
	DrawWhole(picture, Texture::LINEAR, gLean[lean::Copy], true);
}

void
drawPS2Bloom(Raster *source, const PS2Bloom *b)
{
	if(gBloomShader == nil) return;
	const float32 HALF = 1.0f / 64.0f;
	if(Shader *shader = Lean(b->limit > 0.0f ? lean::BlurLimit : lean::Blur)){
		float32 taps[4][2], rows[lean::BlurRows][4], moves[lean::BlurMoves][4];
		for(int32 i = 0; i < 4; i++){
			taps[i][0] = (b->moves[i][0] + HALF) / source->width;
			taps[i][1] = (b->moves[i][1] + HALF) / source->height;
		}
		lean::blurValues(taps, b->brightness, b->limit, 0.5f / b->width, rows, moves);
		for(int k = 0; k < 3; k++) rows[1][k] += gLeanLift;
		setUniform(u_leanBlur, rows);
		setUniform(u_leanMoves, moves);
		DrawWhole(source, Texture::NEAREST, shader);
		return;
	}
	float32 u[3][4];
	memset(u, 0, sizeof(u));
	for(int32 i = 0; i < 4; i++){
		u[i >> 1][(i & 1) * 2] = (b->moves[i][0] + HALF) / source->width;
		u[i >> 1][(i & 1) * 2 + 1] = (b->moves[i][1] + HALF) / source->height;
	}
	u[2][0] = b->brightness; u[2][1] = b->limit; u[2][2] = 0.5f / b->width;
	setUniform(u_ps2Bloom, u);
	DrawWhole(source, Texture::NEAREST, gBloomShader);
}

bool
VitaTakesSoftGlow()
{
	return gSoft && gPictures[lean::PictureLess] && revcs::trace::enabled(revcs::trace::LeanEffects) && revcs::trace::enabled(revcs::trace::SoftGlow);
}

Shader *
VitaPictureLess(float32 limit, Raster *rain, bool mixed)
{
	const float32 less[4] = { limit, limit, limit, 0.0f };
	setUniform(u_leanLess, less);
	if(rain == nil) return gPictures[lean::PictureLess];
	gCurrent[1] = rain;
	gWanted[1].filter = Texture::LINEAR; gWanted[1].u = gWanted[1].v = Texture::CLAMP;
	return gPictures[mixed ? lean::PictureSmokeLess : lean::PictureRainLess];
}

// The depth buffer of the scene as the second texture. It belongs to the FBO, so the texture is only a name for it: vitaGL lets it point there each time anew,
// for the buffer may have been made again
Shader *
VitaSheets(Raster *scene)
{
	static Raster *depth;
	if(depth == nil) depth = Raster::create(8, 8, 32, Raster::TEXTURE | Raster::C8888);
	Gl3Raster *n = GETGL3RASTEREXT(depth);
	gpu::post([id = GLuint(n->texid), from = GLuint(GETGL3RASTEREXT(scene)->fbo), now = GLuint(gVita.targetNow)]{
		glActiveTexture(GL_TEXTURE1);
		glBindTexture(GL_TEXTURE_2D, id);
		glBindFramebuffer(GL_READ_FRAMEBUFFER, from);
		vglTexImageDepthBuffer(GL_TEXTURE_2D);
		glBindFramebuffer(GL_READ_FRAMEBUFFER, now);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	});
	gActiveTexture = 1;
	gBound[1] = n->texid;
	n->filterMode = Texture::NEAREST; n->addressU = n->addressV = Texture::CLAMP;
	gCurrent[1] = depth;
	gWanted[1].filter = Texture::NEAREST; gWanted[1].u = gWanted[1].v = Texture::CLAMP;
	return gSheets;
}

static void
TakeDepth(Raster *scene, bool keep = false)
{
	VitaSheets(scene);
	DrawParts(scene, Texture::NEAREST, gSheetDepth, 1, [](int32, float32*){}, keep, true);	// its colour is black and has no alpha
	gCurrent[1] = nil;
}

bool
VitaTakeDepth(Raster *scene, bool mixed)
{
	if(gSheetDepth == nil || !revcs::trace::enabled(revcs::trace::SheetDepth)) return false;
	if(mixed) VitaSmallAlpha(ALPHA_STAYS);	// blended, onto black: only the depth changes
	TakeDepth(scene, mixed);
	revcs::trace::hit(revcs::trace::SheetDepth);
	return true;
}

void
VitaSoftGlow(Raster *source, bool corners, float32 brightness)
{
	const lean::SoftPart *const parts = corners ? lean::softCorners : lean::softSides;
	revcs::trace::hit(revcs::trace::SoftGlow);
	DrawParts(source, Texture::LINEAR, gSoft, corners ? std::size(lean::softCorners) : std::size(lean::softSides), [=](int32 i, float32 *edges){
		float32 moves[lean::SoftMoves][4], weights[lean::SoftParts][4];
		lean::softValues(parts[i], source->width, brightness, moves, weights);
		weights[2][1] += gLeanLift;
		setUniform(u_softMoves, moves);
		setUniform(u_softParts, weights);
		edges[0] = i ? parts[i - 1].end / 256.0f : 0.0f;
		edges[1] = parts[i].end / 256.0f;
	});
}

static void
DrawLeanFinal(Raster *picture, Raster *before, const PS2Final *f, Shader *shader)
{
	lean::FinalInput in;
	memset(&in, 0, sizeof(in));
	for(int32 i = 0; i < f->numLayers && i < PS2Final::MAXLAYERS; i++) in.layers[i] = { f->layers[i].x, f->layers[i].y, f->layers[i].factor };
	memcpy(in.colour, f->colour, sizeof(in.colour));
	memcpy(in.added, f->addedColour, sizeof(in.added));
	if(before){ memcpy(in.trail, f->trailColour, sizeof(in.trail)); in.trailFactor = f->trailFactor; }
	if(gGlow.raster){
		in.glow[0] = in.glow[1] = in.glow[2] = gGlow.factor;
		in.glowX = gGlow.x; in.glowY = gGlow.y;
		revcs::trace::hit(revcs::trace::GlowInFilter);
	}
	float32 rows[lean::FinalRows][4], moves[lean::BlurMoves][4];
	memset(moves, 0, sizeof(moves));
	lean::finalValues(in, rows, moves);
	for(int k = 0; k < 3; k++) rows[7][k] += gLeanLift;
	setUniform(u_leanFinal, rows);
	setUniform(u_leanMoves, moves);
	gCurrent[1] = before ? before : picture;
	gCurrent[2] = gGlow.raster;
	gCurrent[3] = gRain;
	gWanted[1].filter = Texture::LINEAR; gWanted[1].u = gWanted[1].v = Texture::CLAMP;
	gWanted[2] = gWanted[3] = gWanted[1];
	DrawWhole(picture, Texture::LINEAR, shader);
	gCurrent[1] = gCurrent[2] = gCurrent[3] = nil;
	gGlow.raster = gRain = nil;
}

void
drawPS2Final(Raster *picture, Raster *before, const PS2Final *f)
{
	if(gFinalShader == nil) return;
	if(Shader *shader = Lean(!gGlow.raster ? lean::Final : !gRain ? lean::FinalGlow : gRainMixed ? lean::FinalSmoke : lean::FinalRain)){
		DrawLeanFinal(picture, before, f, shader);
		return;
	}
	float32 u[5][4];
	memset(u, 0, sizeof(u));
	for(int32 i = 0; i < f->numLayers && i < PS2Final::MAXLAYERS; i++){ u[i][0] = f->layers[i].x; u[i][1] = f->layers[i].y; u[i][2] = f->layers[i].factor; }
	memcpy(u[3], f->colour, sizeof(f->colour));
	if(before){ memcpy(u[4], f->trailColour, sizeof(f->trailColour)); u[4][3] = f->trailFactor; }
	setUniform(u_ps2Final, u);
	const bool added = f->addedColour[0] != 0.0f || f->addedColour[1] != 0.0f || f->addedColour[2] != 0.0f;
	if(added){ float32 c[4] = { f->addedColour[0], f->addedColour[1], f->addedColour[2], 0.0f }; setUniform(u_ps2Added, c); }
	gCurrent[1] = before ? before : picture;
	gWanted[1].filter = Texture::LINEAR; gWanted[1].u = gWanted[1].v = Texture::CLAMP;
	DrawWhole(picture, Texture::LINEAR, added ? gAddedShader : gFinalShader);
	gCurrent[1] = nil;
	gGlow.raster = gRain = nil;
}

// What became of a program: into log.txt, and into errors.txt too if it is not used
__attribute__((format(printf, 2, 3))) static void
Verdict(bool bad, const char *format, ...)
{
	char text[256];
	va_list args;
	va_start(args, format);
	vsnprintf(text, sizeof(text), format, args);
	va_end(args);
	fputs(text, stdout);
	if(bad) fputs(text, stderr);
}

// The pictures that the tests at the start draw into: these, for all of them. Each test had its own until 0.37. vitaGL keeps the render target of a deleted one
// for some swaps, there is no swap before the tests are over, and the card has 48 for a program. The tests of 0.37 alone wanted more, and the game's first picture
// had nowhere to go: a black screen and the end
enum { TestPixels, TestNoDepth, TestLarge, NumTestTargets };	// 64 x 64, the same without a depth, 256 x 256
static Raster *gTestTargets[NumTestTargets];

static Raster*
TestTarget(int which, int size)
{
	Raster *&r = gTestTargets[which];
	if(r == nil){
		r = Raster::create(size, size, 32, Raster::CAMERATEXTURE | Raster::C8888);
		if(which == TestNoDepth) VitaNoDepth(r);
	}
	// What the test before has left must not pass for what this one draws
	SetTarget(r);
	VitaScissor(0, 0, 0, 0);
	gpu::call([]{ glDepthMask(GL_TRUE); glClearDepthf(1.0f); glClearColor(1.0f, 0.0f, 1.0f, 1.0f); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); });
	gDirty |= DEPTH;
	return r;
}

struct sEndOfTests {
	~sEndOfTests()
	{
		SetTarget(nil);
		for(Raster *&r : gTestTargets) if(r){ r->destroy(); r = nil; }
	}
};

// Draws with each of the short programs over small patterns and does the same sums here. What the compiler of the
// console makes of a text cannot be seen anywhere else. -1: the card's pictures cannot be read back, 0: wrong, 1: right
static bool gCanRead = true;	// the card's pictures, as TestLean has found out
static int
TestLean()
{
	enum { N = 64 };
	static uint8 pattern[3][N][N][4];
	Raster *const target = TestTarget(TestPixels, N), *pictures[3];
	uint32 seed = 1;
	for(int i = 0; i < 3; i++){
		for(int j = 0; j < N * N * 4; j++){
			seed = seed * 1664525 + 1013904223;
			pattern[i][0][0][j] = seed >> 24;
		}
		pictures[i] = Raster::create(N, N, 32, Raster::TEXTURE | Raster::C8888);
		if(uint8 *pixels = pictures[i]->lock(0, Raster::LOCKWRITE | Raster::LOCKNOFETCH)){
			memcpy(pixels, pattern[i], sizeof(pattern[i]));
			pictures[i]->unlock(0);
		}
	}
	const auto read = [](int i, int x, int y, int k){ return pattern[i][std::clamp(y, 0, N - 1)][std::clamp(x, 0, N - 1)][k] / 255.0f; };
	float32 lifted = 0.0f;	// the result less what it should be, where it is not cut off at either end
	int compared = 0;
	const auto right = [&](const char *what, auto wanted){
		const uint8 *got = target->lock(0, Raster::LOCKREAD);
		if(!got) return false;
		float32 most = 0.0f, sum = 0.0f;
		int far = 0, inside = 0;
		for(int y = 0; y < N; y++) for(int x = 0; x < N; x++) for(int k = 0; k < 4; k++){
			const float32 value = 255.0f * wanted(x, y, k), off = got[(y * N + x) * 4 + k] - std::clamp(value, 0.0f, 255.0f);
			most = std::max(most, fabsf(off));
			far += fabsf(off) > 3.0f;
			if(k < 3 && value > 4.0f && value < 251.0f){ sum += off; inside++; }
		}
		target->unlock(0);
		printf("shader test: %s: off by %.2f on average, by %.1f at most, by more than 3 at %d of %d\n", what, inside ? sum / inside : 0.0f, most, far, N * N * 4);
		lifted += sum; compared += inside;
		return far <= N * N * 4 / 32;	// single columns may read the pixel beside: their place is on the edge of two
	};

	int result = 1;
	SetTarget(target);
	VitaScissor(0, 0, 0, 0);
	float32 nothing[5][4];		// for the long program, which then only copies: if that comes out wrong, the reading back is at fault
	memset(nothing, 0, sizeof(nothing));
	setUniform(u_ps2Final, nothing);
	gCurrent[1] = pictures[0];
	DrawWhole(pictures[0], Texture::LINEAR, gFinalShader);
	gCurrent[1] = nil;
	if(!right("reading back", [&](int x, int y, int k){ return k == 3 ? 0.0f : read(0, x, y, k); })){ result = -1; gCanRead = false; }
	lifted = 0.0f; compared = 0;

	static const float32 sides[4][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } };
	for(int limited = 0; limited < 2 && result > 0; limited++){
		PS2Bloom b;
		memcpy(b.moves, sides, sizeof(b.moves));
		b.brightness = 0x13 / 128.0f; b.limit = limited * 40; b.width = N;
		drawPS2Bloom(pictures[0], &b);
		if(!right(lean::programs[limited ? lean::BlurLimit : lean::Blur].name, [&](int x, int y, int k){
			if(k == 3) return 1.0f;
			float32 sum = -2.9f / 255.0f;
			for(int i = 0; i < 7; i++){	// the three between two moves go from one to the other along the picture
				const float32 *to = sides[(i + 1) >> 1], *from = sides[i >> 1], along = x / (float32)N;
				const int u = (int)floorf(x + 0.5f + 1 / 64.0f + to[0] + (from[0] - to[0]) * along);
				const int v = (int)floorf(y + 0.5f + 1 / 64.0f + to[1] + (from[1] - to[1]) * along);
				sum += (std::max(read(0, u, v, k), b.limit / 255.0f) - b.limit / 255.0f) * b.brightness;
			}
			return sum;
		})) result = 0;
	}
	static const lean::Program finals[4] = { lean::Final, lean::FinalGlow, lean::FinalRain, lean::FinalSmoke };
	for(int glow = 0; glow < 4 && result > 0; glow++){	// 2: and the rain, 3: with smoke
		if(!gLean[finals[glow]]) continue;
		PS2Final f;
		memset(&f, 0, sizeof(f));
		static const int moves[3][2] = { { 1, 0 }, { 0, -1 }, { -2, 1 } };
		f.numLayers = 3;
		for(int i = 0; i < 3; i++){ f.layers[i].x = moves[i][0] / (float32)N; f.layers[i].y = moves[i][1] / (float32)N; f.layers[i].factor = 0.25f; }
		f.colour[0] = 0.9f; f.colour[1] = 1.0f; f.colour[2] = 0.8f;
		f.trailColour[0] = f.trailColour[1] = f.trailColour[2] = 1.0f; f.trailFactor = 0.125f;
		if(glow) VitaAddGlow(pictures[1], 0.75f, 1.0f / N, -1.0f / N);
		if(glow >= 2) VitaAddRain(pictures[2], glow == 3);
		const float32 summedBefore = lifted;
		const int comparedBefore = compared;
		drawPS2Final(pictures[0], pictures[1], &f);
		if(!right(lean::programs[finals[glow]].name, [&](int x, int y, int k){
			if(k == 3) return 0.0f;
			const float32 light = (glow ? read(1, x + 1, y - 1, k) * 0.75f : 0.0f) + (glow >= 2 ? read(2, x, y, k) : 0.0f), shows = glow == 3 ? read(2, x, y, 3) : 1.0f;
			const auto lit = [&](int x, int y){ return std::min(read(0, x, y, k) * shows + light, 1.0f); };
			float32 c = lit(x, y);
			for(int i = 0; i < 3; i++) c += (lit(x - moves[i][0], y - moves[i][1]) * f.colour[k] - c) * 0.25f;
			return c + (read(1, x, y, k) - c) * f.trailFactor - 2.0f / 255.0f;
		})){
			if(glow < 2) result = 0;
			else{ gLean[finals[glow]]->destroy(); gLean[finals[glow]] = nil; lifted = summedBefore; compared = comparedBefore; }	// the others are right without it
		}
	}
	const int summed = compared;
	const float32 average = summed ? lifted / summed : 0.0f;
	for(int solid = 0; solid < 2 && result > 0; solid++){
		DrawWhole(pictures[0], Texture::LINEAR, VitaCopyShader(solid));
		if(!right(lean::programs[solid ? lean::CopySolid : lean::Copy].name, [&](int x, int y, int k){ return solid && k == 3 ? 1.0f : read(0, x, y, k); })) result = 0;
	}
	gGlow.raster = nil;
	SetTarget(nil);
	for(Raster *r : pictures) r->destroy();
	if(result > 0){
		if(average < -0.25f) gLeanLift = 0.5f / 255.0f;
		printf("shader test: this card %s\n", gLeanLift > 0.0f ? "cuts off what it writes" : "rounds what it writes");
	}
	return result;
}

static void
OpenLean()
{
	u_leanFinal = registerUniform("u_leanFinal", UNIFORM_VEC4, lean::FinalRows);
	u_leanMoves = registerUniform("u_leanMoves", UNIFORM_VEC4, lean::BlurMoves);
	u_leanBlur = registerUniform("u_leanBlur", UNIFORM_VEC4, lean::BlurRows);
	for(const lean::Way &way : lean::ways){
		bool made = true;
		for(int i = 0; made && i < lean::NumPrograms; i++){
			const lean::Source &p = lean::programs[i];
			const std::string head = std::string(way.defines) + p.defines;
			gLean[i] = CreateShader(head + (way.cg ? lean::cgVertex : lean::glslVertex)[p.kind], head + (way.cg ? lean::cgFragment : lean::glslFragment)[p.kind], way.cg, p.name);
			made = gLean[i] != nil || i == lean::FinalSmoke;	// the rain does without it
		}
		const int result = made ? TestLean() : 0;
		Verdict(result == 0, "short shaders (%s): %s\n", way.name, !made ? "do not compile" : result > 0 ? "right" : result < 0 ? "not tested, the card's pictures cannot be read back" : "WRONG");
		if(made && result) return;
		for(Shader *&s : gLean) if(s){ s->destroy(); s = nil; }
	}
	fprintf(stderr, "vita: no short shaders for the effects, the long ones stay\n");
}

// The same picture, a smooth one with four different corners, with the program that is known to be right and with the short one. -1: the card's pictures cannot be
// read back, 0: they differ, 1: right
static int
TestPicture(Shader *const (&shaders)[2], bool inSpace, uint8 less, const char *name, float32 alpha = 0.25f, bool rain = false, bool smoke = false)	// less: what the short one takes off; alpha: what is added to three quarters of the texture's; rain: the short one adds a second picture first
{
	enum { N = 64 };
	const sTesting testing;
	struct sVertex { float32 pos[4], stq[3]; uint8 colour[4]; };
	static uint8 seen[5][N * N * 4];	// by the known one, by the short one, by the known one of the second picture, of a white one, and of the alpha of the second one
	Raster *const target = TestTarget(TestPixels, N), *pictures[lean::NumTestPictures];
	for(int i = 0; i < lean::NumTestPictures; i++){
		pictures[i] = Raster::create(N, N, 32, Raster::TEXTURE | Raster::C8888);
		if(uint8 *pixels = pictures[i]->lock(0, Raster::LOCKWRITE | Raster::LOCKNOFETCH)){
			for(int y = 0; y < N; y++) for(int x = 0; x < N; x++) for(int k = 0; k < 4; k++)
				pixels[(y * N + x) * 4 + k] = lean::TestPixel(i, x, y, k);
			pictures[i]->unlock(0);
		}
	}
	static const float32 corners[4][5] = { { 0, 0, 0.1f, 0.2f, 1.0f }, { N, 0, 1.4f, 0.1f, 0.5f }, { 0, N, 0.2f, 1.3f, 0.3f }, { N, N, 1.2f, 1.1f, 0.7f } };	// x, y, u, v, q
	static uint16 indices[6] = { 0, 1, 2, 2, 1, 3 };
	static const int32 states[] = { STENCILENABLE, ZTESTENABLE, ZWRITEENABLE };
	sVertex vertices[4];
	for(int i = 0; i < 4; i++){
		const uint8 *colour = lean::testCorners[i];
		const float32 *c = corners[i], q = inSpace ? c[4] : 1.0f;
		vertices[i] = { { c[0], c[1], 4194304.0f, 255.0f }, { c[2] * q, c[3] * q, q }, { colour[0], colour[1], colour[2], colour[3] } };
		// Not brighter than the picture, as in the game: the known one is cut off at 1 before the limit comes off here, the short one after that
		if(less) for(int k = 0; k < 3; k++) vertices[i].colour[k] /= 2;
		if(rain) vertices[i].stq[0] = c[0] / N, vertices[i].stq[1] = c[1] / N;	// it is not repeated
	}
	AttribDesc a[3] = {
		{ 0, ATTRIBTYPE_FLOAT, 0, 4, sizeof(sVertex), offsetof(sVertex, pos) },
		{ 1, ATTRIBTYPE_FLOAT, 0, 3, sizeof(sVertex), offsetof(sVertex, stq) },
		{ 2, ATTRIBTYPE_UBYTE, 0, 4, sizeof(sVertex), offsetof(sVertex, colour) } };
	float32 place[4] = { 1, 1, 0, 0 }, onto[4] = { 2.0f / N, 2.0f / N, 0, 0 }, simple[4][4] = { { 1, 0, 0, 1 }, { alpha, 0.75f, 1, 0 } };	// no fog
	void *before[3];
	for(int i = 0; i < 3; i++){ before[i] = GetState(states[i]); SetState(states[i], nil); }
	setAlphaBlend(0);
	int result = 1, far = 0, most = 0;
	for(int i = 0; i < (smoke ? 5 : rain ? 3 : 2) && result > 0; i++){
		if(i == 4) for(sVertex &v : vertices) memset(v.colour, 128, 4);	// as it is
		SetTarget(target);
		VitaScissor(0, 0, 0, 0);
		setUniform(findUniform("u_place"), place);
		setUniform(findUniform("u_target"), onto);
		setUniform(findUniform("u_simple"), simple);
		if(less) VitaPictureLess(less / 255.0f, rain ? pictures[1] : nil, smoke);
		gCurrent[0] = pictures[i < 2 ? 0 : i - 1];
		gWanted[0].filter = Texture::LINEAR; gWanted[0].u = gWanted[0].v = rain ? Texture::CLAMP : Texture::WRAP;
		im2dOverrideShader = shaders[i == 1];
		im2DRenderIndexedPrimitiveCustom(PRIMTYPETRILIST, a, 3, vertices, 4, indices, 6);
		im2dOverrideShader = nil;
		const uint8 *got = target->lock(0, Raster::LOCKREAD);
		if(got) memcpy(seen[i], got, sizeof(seen[i]));
		if(got) target->unlock(0);
		if(!got || !gCanRead || (i == 0 && std::all_of(seen[0], seen[0] + sizeof(seen[0]), [](uint8 v){ return v == seen[0][0]; }))) result = -1;
	}
	for(int i = 0; i < N * N * 4 && result > 0; i++){
		if(less && i % 4 == 3) continue;
		const int off = abs(lean::ExpectedPicture(smoke ? lean::PictureSmokeLess : rain ? lean::PictureRainLess : lean::PictureLess, seen[0][i], seen[2][i], seen[3][i], seen[4][i], less) - seen[1][i]);
		far += off > 2;
		most = std::max(most, off);
	}
	if(result > 0){
		printf("shader test: %s: off by %d at most, by more than 2 at %d of %d\n", name, most, far, N * N * 4);
		if(far > N * N * 4 / 64) result = 0;
	}
	gCurrent[0] = gCurrent[1] = nil;
	SetTarget(nil);
	for(int i = 0; i < 3; i++) SetState(states[i], before[i]);
	for(Raster *r : pictures) r->destroy();
	return result;
}

// The programs cut at the near plane of the game (0.29), which has the depth -1. A test with corners nearer than that draws nothing: so it was in 0.29 and 0.30, and
// the rain went back to the long way. The numbers are those of the programs, see tests/start_tests.py
static constexpr bool
InView(float32 z)
{
	const float32 depth = 1.0204082f - z * 1.9462742e-6f;
	return depth > -0.95f && depth < 1.0f;
}

// The sheets of the rain: a sheet in space that goes through a surface. With the program that is known to be right it is drawn in front of the surface and is covered
// by it, with the one for the small picture it goes to a picture of its own, and the depth comes out of the buffer of the first one
static int
TestSheets(Shader *known, bool depth)	// depth: the known program draws the small picture, too, and its depth buffer has been filled with TakeDepth
{
	enum { N = 64 };
	const sTesting testing;
	struct sVertex { float32 pos[4], stq[3]; uint8 colour[4]; };
	static uint8 seen[2][N * N * 4];
	Raster *targets[2], *picture = Raster::create(N, N, 32, Raster::TEXTURE | Raster::C8888);
	for(int i = 0; i < 2; i++) targets[i] = TestTarget(i ? TestNoDepth : TestPixels, N);
	if(uint8 *pixels = picture->lock(0, Raster::LOCKWRITE | Raster::LOCKNOFETCH)){
		for(int y = 0; y < N; y++) for(int x = 0; x < N; x++) for(int k = 0; k < 4; k++){
			const int v = (x * (k + 3) + y * (6 - k)) & 511;
			pixels[(y * N + x) * 4 + k] = 40 + (v < 256 ? v : 511 - v) / 2;	// nowhere black: that is what the surface makes
		}
		picture->unlock(0);
	}
	// x, y, z of the surface, z of the sheet, u, v, q. Behind the first two corners there is nothing at all
	static constexpr float32 corners[4][7] = { { 0, 0, 0, 375000, 0.1f, 0.2f, 1.0f }, { N, 0, 0, 312500, 1.4f, 0.1f, 0.5f }, { 0, N, 812500, 437500, 0.2f, 1.3f, 0.3f }, { N, N, 625000, 512500, 1.2f, 1.1f, 0.7f } };
	static_assert(InView(corners[0][3]) && InView(corners[1][3]) && InView(corners[2][2]) && InView(corners[2][3]) && InView(corners[3][2]) && InView(corners[3][3]));
	static uint16 indices[6] = { 0, 1, 2, 2, 1, 3 };
	static const int32 states[] = { STENCILENABLE, ZTESTENABLE, ZWRITEENABLE };
	sVertex vertices[2][4];
	for(int i = 0; i < 4; i++){
		const float32 *c = corners[i];
		const uint8 grey = 128 - 20 * i;
		vertices[0][i] = { { c[0], c[1], c[2], 255.0f }, { c[4], c[5], 1.0f }, { 0, 0, 0, 0 } };
		vertices[1][i] = { { c[0], c[1], c[3], 255.0f }, { c[4] * c[6], c[5] * c[6], c[6] }, { grey, 128, grey, 128 } };
	}
	AttribDesc a[3] = {
		{ 0, ATTRIBTYPE_FLOAT, 0, 4, sizeof(sVertex), offsetof(sVertex, pos) },
		{ 1, ATTRIBTYPE_FLOAT, 0, 3, sizeof(sVertex), offsetof(sVertex, stq) },
		{ 2, ATTRIBTYPE_UBYTE, 0, 4, sizeof(sVertex), offsetof(sVertex, colour) } };
	float32 place[4] = { 1, 1, 0, 0 }, onto[4] = { 2.0f / N, 2.0f / N, 0, 0 }, simple[4][4] = { { 1, 0, 0, 1 }, { 0, 1, 1, 0 } };	// no fog
	void *before[3];
	for(int i = 0; i < 3; i++) before[i] = GetState(states[i]);
	SetState(STENCILENABLE, nil);
	setAlphaBlend(0);
	int result = 1, far = 0, most = 0, covered = 0;
	for(int i = 0; i < 2 && result > 0; i++){
		VitaKeepDepth(true, true);
		SetTarget(targets[i]);
		VitaScissor(0, 0, 0, 0);
		gpu::call([]{ glDepthMask(GL_TRUE); glClearDepthf(1.0f); glClearColor(0.0f, 0.0f, 0.0f, 0.0f); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); });
		gDirty |= DEPTH;
		setUniform(findUniform("u_place"), place);
		setUniform(findUniform("u_target"), onto);
		setUniform(findUniform("u_simple"), simple);
		if(i && depth) TakeDepth(targets[0]);
		for(int sheet = i; sheet < 2; sheet++){
			SetState(ZTESTENABLE, (void*)(uintptr)(i == 0 || depth)); SetState(ZWRITEENABLE, (void*)(uintptr)(sheet == 0));
			gCurrent[0] = picture;
			gWanted[0].filter = Texture::LINEAR; gWanted[0].u = gWanted[0].v = Texture::WRAP;
			im2dOverrideShader = i && !depth ? VitaSheets(targets[0]) : known;
			im2DRenderIndexedPrimitiveCustom(PRIMTYPETRILIST, a, 3, vertices[sheet], 4, indices, 6);
			im2dOverrideShader = nil;
		}
		const uint8 *got = targets[i]->lock(0, Raster::LOCKREAD);
		if(got) memcpy(seen[i], got, sizeof(seen[i]));
		if(got) targets[i]->unlock(0);
		if(!got || !gCanRead || (i == 0 && std::all_of(seen[0], seen[0] + sizeof(seen[0]), [](uint8 v){ return v == seen[0][0]; }))) result = -1;
	}
	for(int i = 0; i < N * N * 4 && result > 0; i++){
		if(i % 4 == 3) continue;	// nobody asks for the alpha
		const int off = abs(seen[0][i] - seen[1][i]);
		far += off > 2; covered += seen[0][i] == 0;
		most = std::max(most, off);
	}
	if(result > 0){
		printf("shader test: rain%s: off by %d at most, by more than 2 at %d of %d, %d covered\n", depth ? " with a depth test" : "", most, far, N * N * 3, covered);
		if(far > N * N * 3 / 64 || covered < N * N / 4 || covered > N * N * 11 / 4) result = 0;	// single ones: the edge may go through the middle of a pixel
	}
	gCurrent[0] = gCurrent[1] = nil;
	SetTarget(nil);
	for(int i = 0; i < 3; i++) SetState(states[i], before[i]);
	picture->destroy();
	return result;
}

// A surface in space with both programs for the models. Each draws it over a black one of the other, which it covers only where both work out the same depth.
// -1: the card's pictures cannot be read back, 0: they differ, 1: right
static int
TestWorld(Shader *known, Shader *lean, bool direct, int numbers, const char *name, int leaf = 0)	// numbers: of a position. leaf: as LEAF
{
	enum { N = 64 };
	const sTesting testing;
	struct sVertex { float32 pos[4], uv[2], normal[4]; uint8 colour[4]; };
	static uint8 seen[2][N * N * 4];
	Raster *const target = TestTarget(N == 64 ? TestPixels : TestLarge, N), *picture = Raster::create(N, N, 32, Raster::TEXTURE | Raster::C8888);
	if(uint8 *pixels = picture->lock(0, Raster::LOCKWRITE | Raster::LOCKNOFETCH)){
		for(int y = 0; y < N; y++) for(int x = 0; x < N; x++) for(int k = 0; k < 4; k++){
			const int v = (x * (k + 3) + y * (6 - k)) & 511;
			pixels[(y * N + x) * 4 + k] = v < 256 ? v : 511 - v;
		}
		picture->unlock(0);
	}
	static constexpr float32 corners[4][5] = { { 0, 0, 1.0f, 0.1f, 0.2f }, { 1, 0, 1.7f, 1.4f, 0.1f }, { 0, 1, 3.1f, 0.2f, 1.3f }, { 1, 1, 2.3f, 1.2f, 1.1f } };	// x, y, how far, u, v
	constexpr float32 Z = 375000, Z1 = 512500;	// the depth: Z + Z1 / how far
	static_assert(InView(Z + Z1 / corners[0][2]) && InView(Z + Z1 / corners[1][2]) && InView(Z + Z1 / corners[2][2]) && InView(Z + Z1 / corners[3][2]));
	static const uint8 colours[4][4] = { { 255, 128, 20, 128 }, { 40, 200, 90, 64 }, { 128, 128, 128, 0 }, { 70, 10, 250, 255 } };
	static uint16 indices[6] = { 0, 1, 2, 2, 1, 3 };
	static const int32 states[] = { STENCILENABLE, ZTESTENABLE, ZWRITEENABLE };
	sVertex vertices[4];
	for(int i = 0; i < 4; i++){
		const float32 *c = corners[i];
		vertices[i] = { { c[0] * c[2], c[1] * c[2], c[2], 1.0f }, { c[3], c[4] }, { 0.6f - i * 0.3f, 0.2f + i * 0.2f, 0.7f, 0.0f }, { colours[i][0], colours[i][1], colours[i][2], colours[i][3] } };
	}
	AttribDesc a[4] = {
		{ 0, ATTRIBTYPE_FLOAT, 0, numbers, sizeof(sVertex), offsetof(sVertex, pos) },
		{ 1, ATTRIBTYPE_FLOAT, 0, 2, sizeof(sVertex), offsetof(sVertex, uv) },
		{ 2, ATTRIBTYPE_UBYTE, 0, 4, sizeof(sVertex), offsetof(sVertex, colour) },
		{ 3, ATTRIBTYPE_FLOAT, 0, 4, sizeof(sVertex), offsetof(sVertex, normal) } };
	float32 rows[28][4] = {
		{ N, 0, 0, 0 }, { 0, N, 0, 0 }, { 0, 0, Z, 1 }, { 0, 0, Z1, 0 }, { 1, 1, 1, 0 }, { 0, 0, 0, 0 }, { 255, 0, 0, 0 }, { 0, 255, 0, 0 }, { 0, 0, 0, 0 },
		{ -61, 233, 0, 0 },	// fog
		{ 100, 140, 60, 90 }, { 0.98f, 0.94f, 0.9f, 1 }, { 3, 5, 7, 0 }, { 255, 255, 255, 255 },	// colours
		{ 0.5f, -0.4f, 0.1f, 0.3f }, { 0.2f, 0.6f, -0.3f, 0.5f }, { 0.7f, 0.3f, 0.8f, -0.2f }, { 90, 80, 70, 0 }, { 40, 60, 90, 0 }, { 80, 20, 30, 0 }, { 10, 50, 20, 0 }, { 40, 40, 50, 0 }, { 255, 255, 255, 0 },
		{ 0.4f, 0.1f, 0, 0 }, { -0.1f, 0.4f, 0, 0 }, { 0.2f, 0.1f, 0, 0 }, { 120, 90, 60, 0 }, { -40, 200, 20, 128 } };
	float32 place[4] = { 1, 1, 0, 0 }, onto[4] = { 2.0f / N, 2.0f / N, 0, 0 };
	float32 simple[4][4] = { { 1, 0, 0, 1 }, { 0.25f, 0.75f, 0, 0.4f }, { 0, 0, 0, 1 }, { 0.3f, 0.5f, 0.7f, 0 } };	// alpha: a quarter and three times that of the texture; the test; the colour of the fog
	float32 shine[3][4] = { { 1, 1, 0, 0 }, { 0.6f, 0, 0, 0 }, { 0.25f, 0.75f, 0, 0 } };
	if(leaf){ simple[1][0] = 0.0f; simple[1][1] = 0.9f; simple[2][3] = leaf == 1 ? 1.0f : -1.0f; }
	if(!direct){ simple[0][0] = 0.6f; simple[0][1] = 0.3f; simple[0][2] = 0.1f; simple[0][3] = 0.8f; }
	void *before[3];
	for(int i = 0; i < 3; i++){ before[i] = GetState(states[i]); SetState(states[i], (void*)(uintptr)(i > 0)); }
	setAlphaBlend(0);
	const int32 shines = findUniform("u_shine");
	Shader *const both[2] = { known, lean };
	int result = 1, far = 0, most = 0;
	for(int i = 0; i < 2 && result > 0; i++){
		SetTarget(target);
		VitaScissor(0, 0, 0, 0);
		gpu::call([]{ glDepthMask(GL_TRUE); glClearDepthf(1.0f); glClearColor(0.0f, 0.0f, 0.0f, 0.0f); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); });
		gDirty |= DEPTH;
		setUniform(findUniform("u_place"), place);
		setUniform(findUniform("u_target"), onto);
		if(shines >= 0) setUniform(shines, shine);
		for(int black = 1; black >= 0; black--){	// nothing but fog, which is black
			float32 own[28][4], ownSimple[4][4];
			memcpy(own, rows, sizeof(own)); memcpy(ownSimple, simple, sizeof(ownSimple));
			if(black){ own[9][0] = own[9][1] = 0.0f; ownSimple[3][0] = ownSimple[3][1] = ownSimple[3][2] = 0.0f; }
			setUniform(findUniform("u_vertex"), own);
			setUniform(findUniform("u_simple"), ownSimple);
			for(int unit = 0; unit < 2; unit++){
				gCurrent[unit] = picture;
				gWanted[unit].filter = Texture::LINEAR; gWanted[unit].u = gWanted[unit].v = Texture::WRAP;
			}
			im2dOverrideShader = both[black ? !i : i];
			im2DRenderIndexedPrimitiveCustom(PRIMTYPETRILIST, a, 4, vertices, 4, indices, 6);
			im2dOverrideShader = nil;
		}
		const uint8 *got = target->lock(0, Raster::LOCKREAD);
		if(got) memcpy(seen[i], got, sizeof(seen[i]));
		if(got) target->unlock(0);
		if(!got || !gCanRead || (i == 0 && std::all_of(seen[0], seen[0] + sizeof(seen[0]), [](uint8 v){ return v == seen[0][0]; }))) result = -1;
	}
	for(int i = 0; i < N * N * 4 && result > 0; i++){
		const int off = abs(seen[0][i] - seen[1][i]);
		far += off > 2;
		most = std::max(most, off);
	}
	if(result > 0){
		printf("shader test: %s: off by %d at most, by more than 2 at %d of %d\n", name, most, far, N * N * 4);
		if(far > N * N * 4 / 64) result = 0;
	}
	gCurrent[0] = gCurrent[1] = nil;
	SetTarget(nil);
	for(int i = 0; i < 3; i++) SetState(states[i], before[i]);
	picture->destroy();
	return result;
}

#ifdef REVCS_TRACE
static void
MakeLeaves(Shader *known, const std::string &head, const std::string &vertex, bool tested, bool direct, int numbers, const std::string &name)	// head: of the lean one
{
	static int shortest = -1;	// of the ways. The first time all are tried
	static bool none;	// and no one was right
	if(none || !revcs::trace::enabled(revcs::trace::LeafTest)) return;
	const unsigned steps = known->vk->lean->vk->pixelSteps;
	for(int kind = 1; kind <= 2; kind++){
		Shader *best = nil;
		int bestWay = -1;
		for(int way = 0; way < lean::numLeafWays; way++){
			if(shortest >= 0 && way != shortest) continue;
			const std::string all = head + lean::leafKinds[kind - 1] + lean::leafWays[way].defines;
			Shader *s = CreateShader("#define FARCUT\n" + all + vertex, all + lean::worldFragment, true);
			const int result = !s ? 0 : tested ? TestWorld(known, s, direct, numbers, name.c_str(), kind) : -1;
			Verdict(result == 0, "short shader (leaves %d, %s): %s: %s, %u a pixel instead of %u\n", kind, lean::leafWays[way].name, name.c_str(),
				!s ? "does not compile" : result > 0 ? "right" : result < 0 ? "not tested" : "WRONG", s ? s->vk->pixelSteps : 0, steps);
			if(result && (best ? s->vk->pixelSteps < best->vk->pixelSteps : steps == 0 || s->vk->pixelSteps < steps)){
				std::swap(s, best);
				bestWay = way;
			}
			if(s) s->destroy();
		}
		known->vk->leaves[kind - 1] = best;
		if(shortest < 0) shortest = bestWay;
		if(shortest < 0){ none = true; return; }
	}
}
#endif

// known: the long program with these defines, its texts begin with the same ones. starting: nothing is being drawn yet, there is time for a test
void
VitaShortWorld(Shader *known, const char *defines, const char *vertex, bool starting)
{
	static unsigned first;		// of the ways
	if(!known || known->vk->lean || !revcs::trace::enabled(revcs::trace::LeanWorld)) return;
	const std::string own = lean::worldVertex(vertex);
	if(own.empty()) return;
	const auto has = [&](const char *what){ return strstr(defines, what) != nil; };
	std::string name = "world";
	for(const char *at = defines; (at = strstr(at, "#define ")) != nil;){
		at += 8;
		const char *end = strchr(at, '\n');
		name += " " + std::string(at, end ? end - at : strlen(at));
	}
	for(unsigned way = first; way < std::size(lean::pictureWays); way++){
		const std::string head = std::string(lean::ways[way].defines) + defines;
		Shader *s = CreateShader("#define FARCUT\n" + head + own, head + lean::worldFragment, true);
		const bool tested = s && starting && !has("SKIN") && !has("WATER");
		const int result = !s ? 0 : tested ? TestWorld(known, s, has("DIRECT"), has("WORLD") ? 3 : 4, name.c_str()) : -1;
		if(!s || tested) Verdict(result == 0, "short shader (%s): %s: %s\n", lean::ways[way].name, name.c_str(), !s ? "does not compile" : result > 0 ? "right" : result < 0 ? "not tested" : "WRONG");
		if(!result){
			if(s) s->destroy();
			continue;
		}
		known->vk->lean = s; first = way;
#ifdef REVCS_TRACE
		if(has("TEXTURED") && has("TEST") && has("PLAIN") && !has("SHINE"))
			MakeLeaves(known, head, own, tested, has("DIRECT"), has("WORLD") ? 3 : 4, name);
#endif
		return;
	}
}

#ifdef REVCS_TRACE
Shader*
VitaLeaves(Shader *known, int kind)	// the one for this side of the test
{
	Shader *const leaf = known->vk->leaves[kind - 1];
	if(!leaf || !revcs::trace::enabled(revcs::trace::LeanWorld) || !revcs::trace::enabled(revcs::trace::LeafTest)) return known;
	revcs::trace::hit(revcs::trace::LeafTest);
	return leaf;
}
#endif

// The two passes of the glow over noise, against the same sums here
static int
TestSoft()
{
	enum { N = 256 };
	if(!gCanRead) return -1;
	Raster *const target = TestTarget(N == 64 ? TestPixels : TestLarge, N), *picture = Raster::create(N, N, 32, Raster::TEXTURE | Raster::C8888);
	std::vector<uint8> pattern(N * N * 4);
	uint32 seed = 1;
	for(uint8 &v : pattern){ seed = seed * 1664525 + 1013904223; v = seed >> 24; }
	if(uint8 *pixels = picture->lock(0, Raster::LOCKWRITE | Raster::LOCKNOFETCH)){
		memcpy(pixels, pattern.data(), pattern.size());
		picture->unlock(0);
	}
	int result = 1;
	for(int corners = 0; corners < 2 && result > 0; corners++){
		const float32 brightness = 0x13 / 128.0f;
		SetTarget(target);
		VitaScissor(0, 0, 0, 0);
		VitaSoftGlow(picture, corners, brightness);
		const uint8 *got = target->lock(0, Raster::LOCKREAD);
		if(!got){ result = -1; break; }
		const lean::SoftPart *part = corners ? lean::softCorners : lean::softSides;
		float32 most = 0.0f, sum = 0.0f;
		int far = 0, compared = 0;
		for(int x = 0; x < N; x++){
			while(x >= part->end) part++;
			for(int y = x % 9; y < N; y += 9) for(int k = 0; k < 3; k++){
				float32 value = -lean::softCut + 255.0f * gLeanLift;
				for(const lean::SoftRead &r : part->reads){
					const float32 u = x + r.x, v = y + r.y;
					const int left = (int)floorf(u), up = (int)floorf(v);
					for(int i = 0; i < 4; i++)
						value += pattern[(std::clamp(up + (i >> 1), 0, N - 1) * N + std::clamp(left + (i & 1), 0, N - 1)) * 4 + k] * r.weight * brightness * brightness *
						         (i & 1 ? u - left : 1.0f - (u - left)) * (i >> 1 ? v - up : 1.0f - (v - up));
				}
				const float32 off = got[(y * N + x) * 4 + k] - std::clamp(value, 0.0f, 255.0f);
				most = std::max(most, fabsf(off)); sum += off; compared++;
				far += fabsf(off) > 3.0f;
			}
		}
		target->unlock(0);
		printf("shader test: glow in two, %s: off by %.2f on average, by %.1f at most, by more than 3 at %d of %d\n", corners ? "corners" : "sides", sum / compared, most, far, compared);
		if(far > compared / 32) result = 0;
	}
	SetTarget(nil);
	picture->destroy();
	return result;
}

void
VitaOpenPictures(Shader *flat, Shader *inSpace, Shader *plain)	// the long ones, which know their uniforms already
{
	Shader *const known[lean::NumPictures] = { flat, inSpace, flat, flat, flat };
	const sEndOfTests afterAll;	// the last ones of the start are here
	if(!revcs::trace::enabled(revcs::trace::LeanEffects)) return;
	u_leanLess = registerUniform("u_leanLess", UNIFORM_VEC4, 1);
	u_softMoves = registerUniform("u_softMoves", UNIFORM_VEC4, lean::SoftMoves);
	u_softParts = registerUniform("u_softParts", UNIFORM_VEC4, lean::SoftParts);
	for(int i = 0; i < lean::NumPictures; i++)
		for(unsigned way = 0; way < std::size(lean::pictureWays) && !gPictures[i] && known[i]; way++){
			const std::string head = std::string(lean::ways[way].defines) + lean::pictureWays[way] + lean::pictureDefines[i];
			Shader *const both[2] = { known[i], CreateShader(head + lean::pictureVertex, head + (i >= lean::PictureLess ? lean::lessFragment : lean::pictureFragment), true, lean::pictureNames[i]) };
			const int result = both[1] ? TestPicture(both, i == lean::PictureInSpace, i >= lean::PictureLess ? 60 : 0, lean::pictureNames[i], 0.25f, i >= lean::PictureRainLess, i == lean::PictureSmokeLess) : 0;
			Verdict(result == 0, "short shader (%s): %s: %s\n", lean::ways[way].name, lean::pictureNames[i], !both[1] ? "does not compile" : result > 0 ? "right" : result < 0 ? "not tested" : "WRONG");
			gPictures[i] = result ? both[1] : nil;
			if(!result && both[1]) both[1]->destroy();
		}
	Shader *const knownShort[lean::NumShort] = { flat, inSpace, plain };
	for(int i = 0; i < lean::NumShort; i++)
		for(const lean::ShortWay &way : lean::shortWays){
			if(!knownShort[i] || (i != lean::ShortInSpace && !way.flat)) continue;
			const std::string name = std::string(lean::shortNames[i]) + ", " + way.name, head = std::string(way.defines) + lean::shortDefines[i];
			Shader *made = CreateShader(head + lean::shortVertex, head + lean::shortFragment, true, name.c_str());
			Shader *const both[2] = { knownShort[i], made };
			const int result = made ? TestPicture(both, i == lean::ShortInSpace, 0, name.c_str(), 0.0f) : 0;
			Verdict(result == 0, "short shader: %s: %s\n", name.c_str(), !made ? "does not compile" : result > 0 ? "right" : result < 0 ? "not tested" : "WRONG");
			if(result && (gShort[i] == nil || made->vk->pixelSteps < gShort[i]->vk->pixelSteps)) std::swap(gShort[i], made);
			if(made) made->destroy();
		}
	for(unsigned way = 0; way < std::size(lean::pictureWays) && !gSoft && gPictures[lean::PictureLess]; way++){
		const std::string head = lean::ways[way].defines;
		gSoft = CreateShader(head + lean::softVertex, head + lean::softFragment, true, "glow in two");
		const int result = gSoft ? TestSoft() : 0;
		Verdict(result == 0, "short shader (%s): glow in two: %s\n", lean::ways[way].name, !gSoft ? "does not compile" : result > 0 ? "right" : result < 0 ? "not tested" : "WRONG");
		if(result == 0 && gSoft){ gSoft->destroy(); gSoft = nil; }
	}
	for(unsigned way = 0; way < std::size(lean::sheetsWays) && !gSheets && inSpace; way++){
		const std::string head = lean::sheetsWays[way];
		gSheets = CreateShader(lean::sheetsVertex, head + lean::sheetsFragment, true, "rain");
		const int result = gSheets ? TestSheets(inSpace, false) : 0;
		Verdict(result == 0, "short shader (%s): rain: %s\n", lean::ways[way].name, !gSheets ? "does not compile" : result > 0 ? "right" : result < 0 ? "not tested" : "WRONG");
		if(result == 0 && gSheets){ gSheets->destroy(); gSheets = nil; }
	}
	for(unsigned way = 0; way < std::size(lean::sheetsWays) && !gSheetDepth && gSheets; way++){
		const std::string head = lean::sheetsWays[way];
		gSheetDepth = CreateShader(lean::cgVertex[2], head + lean::depthFragment, true, "depth for the rain");
		const int result = gSheetDepth ? TestSheets(inSpace, true) : 0;
		Verdict(result == 0, "short shader (%s): depth for the rain: %s\n", lean::ways[way].name, !gSheetDepth ? "does not compile" : result > 0 ? "right" : result < 0 ? "not tested" : "WRONG");
		if(result == 0 && gSheetDepth){ gSheetDepth->destroy(); gSheetDepth = nil; }
	}
}

}
}
