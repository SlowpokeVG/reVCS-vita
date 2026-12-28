// Native equivalent of the Vita PSP trace. Only the game thread publishes
// frames/marks. A low priority thread samples the last phase and writes both
// streams so neither filesystem latency nor sampling locks block the game.
#include "trace_vita.h"
#include "trace_menu.h"
#include "gl3_vita.h"
#include "paths.h"
#include "window.h"
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/rtc.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>

namespace revcs::trace {
using Time = unsigned long long;
namespace {
constexpr char root[] = REVCS_ROOT "/logs";
char folder[144];
SceUID file = -1, worker = -1, game = -1;
std::atomic<int> reader{-1}, audio{-1};
std::atomic<unsigned> blocks{}, late{}, dropped{};
std::atomic<bool> quit{}, failed{};
Time epoch, lastFrame;
unsigned ticks, stageUs[StageCount], sleepUs, marks;
bool sampling;
unsigned drawUs[4]; // direct setup, direct submit, standard setup, standard submit

bool newFolder()
{
	sceIoMkdir(root, 0777);
	unsigned high = 0;
	const SceUID dir = sceIoDopen(root);
	if(dir < 0) return false;
	SceIoDirent entry{};
	while(sceIoDread(dir, &entry) > 0){
		char *end;
		const unsigned n = strtoul(entry.d_name, &end, 10);
		if(*end == '_' && n < 100000000 && n > high) high = n;
	}
	sceIoDclose(dir);
	SceDateTime date{};
	sceRtcGetCurrentClockLocalTime(&date);
	snprintf(folder, sizeof(folder), "%s/%04u_%02u%02u-%02u%02u%02u_" REVCS_VITA_VERSION,
		root, high + 1, date.month, date.day, date.hour, date.minute, date.second);
	return sceIoMkdir(folder, 0777) >= 0;
}

// All fields on disk are LE words. Encode the 64-bit clock as two words to
// avoid padding between the record tag and the timestamp on ARM.
enum Kind : unsigned { Frame = 1, Sample, System, Mark, Counters };
struct Record {
	unsigned words[3 + 22];
	unsigned length;
	void set(Kind type, Time now, const unsigned *values, unsigned count)
	{
		const Time us = now - epoch;
		words[0] = type;
		words[1] = (unsigned)us;
		words[2] = (unsigned)(us >> 32);
		memcpy(words + 3, values, count * sizeof(unsigned));
		length = (3 + count) * sizeof(unsigned);
	}
};
static_assert(sizeof(unsigned) == 4 && std::atomic<unsigned>::is_always_lock_free);
constexpr unsigned capacity = 256;
Record slots[capacity];
std::atomic<unsigned> head{}, tail{};

template<unsigned N>
void publish(Kind type, Time now, const unsigned (&values)[N])
{
	static_assert(N <= 22);
	const unsigned put = head.load(std::memory_order_relaxed);
	if(put - tail.load(std::memory_order_acquire) >= capacity){
		dropped.fetch_add(1, std::memory_order_relaxed);
		return;
	}
	slots[put % capacity].set(type, now, values, N);
	head.store(put + 1, std::memory_order_release);
}

bool writeAll(const char *data, unsigned n)
{
	while(n){
		const int written = sceIoWrite(file, data, n);
		if(written <= 0){
			failed.store(true);
			fprintf(stderr, "trace: write failed (%d), recording stopped\n", written);
			return false;
		}
		n -= written;
		data += written;
	}
	return true;
}

char batch[16384];
unsigned used;
void flush()
{
	if(used && !failed.load(std::memory_order_relaxed)) writeAll(batch, used);
	used = 0;
}

void append(const Record &r)
{
	if(used + r.length > sizeof(batch)) flush();
	memcpy(batch + used, r.words, r.length);
	used += r.length;
}

void drain()
{
	unsigned take = tail.load(std::memory_order_relaxed);
	const unsigned end = head.load(std::memory_order_acquire);
	while(take != end){
		const Record &r = slots[take++ % capacity];
		append(r);
		if(r.words[0] == Mark) flush();
	}
	tail.store(take, std::memory_order_release);
}

// CPU usage is independent of wall-time phase samples. Never report a
// missing or newly-created thread as idle. No GetThreadRunStatus here.
struct Clocks {
	Time time, cpu[7];
	unsigned blocks, late;
};
constexpr Time unknown = ~Time(0);
Clocks snapshot()
{
	Clocks now{};
	now.time = sceKernelGetProcessTimeWide();
	const int ids[] = {game, reader.load(), audio.load(), worker};
	for(unsigned i = 0; i < 4; ++i){
		SceKernelThreadInfo info{};
		info.size = sizeof(info);
		now.cpu[i] = ids[i] > 0 && sceKernelGetThreadInfo(ids[i], &info) >= 0 ? info.runClocks : unknown;
	}
	SceKernelSystemInfo info{};
	info.size = sizeof(info);
	const bool valid = sceKernelGetSystemInfo(&info) >= 0;
	for(unsigned i = 0; i < 3; ++i)
		now.cpu[4+i] = valid && (info.activeCpuMask & ((SCE_KERNEL_CPU_MASK_USER_0 | 1u) << i)) ? info.cpuInfo[i].idleClock : unknown;
	now.blocks = blocks.load(std::memory_order_relaxed);
	now.late = late.load(std::memory_order_relaxed);
	return now;
}

void systemRecord(Clocks &last)
{
	const Clocks now = snapshot();
	unsigned values[12];
	values[0] = now.time - last.time;
	for(unsigned i = 0; i < 7; ++i)
		values[1+i] = now.cpu[i] == unknown || last.cpu[i] > now.cpu[i] ? ~0u : unsigned(now.cpu[i] - last.cpu[i]);
	values[8] = now.blocks - last.blocks;
	values[9] = now.late - last.late;
	values[10] = dropped.load(std::memory_order_relaxed);
	values[11] = (unsigned)mallinfo().uordblks / 1024;
	Record r;
	r.set(System, now.time, values, 12);
	append(r);
	last = now;
}

int writer(SceSize, void *)
{
	SetFloatMode(FLOATS_NORMAL);
	Clocks last = snapshot();
	Time lastWrite = last.time;
	unsigned seed = 31;
	while(!quit.load(std::memory_order_acquire) && !failed.load(std::memory_order_relaxed)){
		const Time now = sceKernelGetProcessTimeWide();
		if(sampling){
			const unsigned id = phase();
			Record r;
			r.set(Sample, now, &id, 1);
			append(r);
		}
		drain();
		if(now - last.time >= 1000000) systemRecord(last);
		if(now - lastWrite >= 500000){
			flush();
			lastWrite = now;
		}
		// Jitter avoids repeatedly hitting the same part of a periodic loop.
		// Keep the game's RNG untouched. No catch-up samples after a slow write.
		seed = seed * 1664525u + 1013904223u;
		sceKernelDelayThread(sampling ? 872 + (seed >> 24) : 10000);
	}
	drain();
	flush();
	return 0;
}

Stops previous, carried;
Stops delta()
{
	const Stops now = readStops();
	const Stops diff = {
		now.reads - previous.reads + carried.reads,
		now.disc - previous.disc + carried.disc,
		now.sound - previous.sound + carried.sound,
		now.models - previous.models + carried.models,
		now.textures - previous.textures + carried.textures
	};
	carried = {};
	previous = now;
	return diff;
}
}

unsigned current = Other;
bool experiments[ExperimentCount];
unsigned hits[ExperimentCount];

void drawCost(unsigned setup, unsigned issue, bool direct)
{
	const unsigned i = direct ? 0 : 2;
	drawUs[i] += setup;
	drawUs[i+1] += issue;
	hit(DrawTimers);
}

void openLogs()
{
	const bool ok = newFolder();
	char path[176];
	snprintf(path, sizeof(path), "%s/log.txt", folder);
	freopen(ok ? path : REVCS_ROOT "/trace-log.txt", "w", stdout);
	setvbuf(stdout, nullptr, _IOFBF, 16384);
	snprintf(path, sizeof(path), "%s/errors.txt", folder);
	freopen(ok ? path : REVCS_ROOT "/trace-errors.txt", "w", stderr);
	setvbuf(stderr, nullptr, _IOLBF, 1024);
	if(!ok){
		folder[0] = 0;
		fprintf(stderr, "trace: cannot create run folder, binary logging disabled\n");
	}
}

void start(const Options &options)
{
	game = sceKernelGetThreadId();
	epoch = sceKernelGetProcessTimeWide();
	sampling = options.sample;
	configureTest(options.test);
	#define REVCS_CONFIG(id, field) experiments[id] = options.field;
	REVCS_EXPERIMENTS(REVCS_CONFIG)
#undef REVCS_CONFIG
	char path[176], settings[512];
	snprintf(path, sizeof(path), "%s/trace.bin", folder);
	describeOptions(settings, sizeof(settings), options);
	fprintf(stderr, "trace " REVCS_REVISION " %s | %s\n", folder, settings);
	printf("reVCS TRACE " REVCS_VITA_VERSION " " REVCS_REVISION " | %s | %s\n", folder, settings);
	fflush(stdout);
	if(folder[0]) file = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
	if(file >= 0){
#define REVCS_LABEL(name) #name ","
		constexpr char phases[] = REVCS_PHASES(REVCS_LABEL);
#undef REVCS_LABEL
#define REVCS_COUNTER(id, field) #field ","
		constexpr char metrics[] = REVCS_EXPERIMENTS(REVCS_COUNTER) "directSetupUs,directIssueUs,glSetupUs,glIssueUs";
#undef REVCS_COUNTER
		char header[1536];
		const int n = snprintf(header, sizeof(header),
			"REVCS_TRACE 1\nversion=" REVCS_VITA_VERSION "\ncommit=" REVCS_REVISION "\noptions=%s\nphases=%.*s\nmetrics=%s\n\n",
			settings, int(sizeof(phases) - 2), phases, metrics);
		if(n > 0 && n < int(sizeof(header)) && writeAll(header, n)){
			const unsigned cores = SCE_KERNEL_CPU_MASK_USER_1 | (options.traceFlex ? SCE_KERNEL_CPU_MASK_USER_2 : 0);
			worker = sceKernelCreateThread("reVCS trace", writer, 174, 64 * 1024, 0, cores, nullptr);
			if(worker >= 0){
				if(sceKernelStartThread(worker, 0, nullptr) >= 0){
					if(options.traceFlex) hit(TraceFlex);
					return;
				}
				sceKernelDeleteThread(worker);
				worker = -1;
			}
		}
		sceIoClose(file);
		file = -1;
	}
	failed.store(true);
	fprintf(stderr, "trace: failed to start recorder, continuing without trace.bin\n");
}

void stop()
{
	if(worker < 0) return;
	quit.store(true, std::memory_order_release);
	sceKernelWaitThreadEnd(worker, nullptr, nullptr);
	sceKernelDeleteThread(worker);
	worker = -1;
	sceIoClose(file);
	file = -1;
	fprintf(stderr, "trace: %u pictures, %u ticks, %u marks, %u records dropped\n",
		rw::gl3::gVita.pictures, ticks, marks, dropped.load());
}

void readerThread(int id) { reader.store(id); }
void audioThread(int id) { audio.store(id); }
void audioBlock(bool overdue)
{
	blocks.fetch_add(1, std::memory_order_relaxed);
	if(overdue) late.fetch_add(1, std::memory_order_relaxed);
}

void tick() { ++ticks; }
void slept(unsigned us) { sleepUs += us; }
StageTimer::StageTimer(Stage which) : stage(which), start(sceKernelGetProcessTimeWide()) {}
StageTimer::~StageTimer() { stageUs[stage] += sceKernelGetProcessTimeWide() - start; }
void resetStops() { carried = delta(); previous = {}; }

void presented(Time end, unsigned swapUs, unsigned vblank)
{
	if(worker < 0 || failed.load(std::memory_order_relaxed)) return;
	using namespace rw::gl3;
	static sVitaCounters last;
	const Stops stops = delta();
	const unsigned frame[] = {
		gVita.pictures, ticks, lastFrame ? unsigned(end - lastFrame) : 0, stageUs[TimeReplay], swapUs, sleepUs,
		gVita.draws - last.draws, gVita.direct - last.direct, gVita.indices - last.indices,
		gVita.targets - last.targets, gVita.shaders - last.shaders, stops.reads,
		stops.disc, stops.sound, stops.models, stops.textures, marks, vblank,
		stageUs[TimeGame], stageUs[TimeScene], stageUs[TimeEffects], stageUs[TimeLink]
	};
	publish(Frame, end, frame);
	unsigned metrics[ExperimentCount + 4];
	bool any = false;
	for(unsigned i = 0; i < ExperimentCount; ++i){
		any |= hits[i] != 0;
		metrics[i] = hits[i];
		hits[i] = 0;
	}
	if(any){
		memcpy(metrics + ExperimentCount, drawUs, sizeof(drawUs));
		publish(Counters, end, metrics);
		memset(drawUs, 0, sizeof(drawUs));
	}
	lastFrame = end;
	last = gVita;
	memset(stageUs, 0, sizeof(stageUs));
	sleepUs = 0;
}

void touch(bool center)
{
	static bool held;
	if(center && !held) testTouch();
	if(center && !held && worker >= 0 && !failed.load(std::memory_order_relaxed)){
		const Time now = sceKernelGetProcessTimeWide();
		const unsigned mark[] = {++marks, rw::gl3::gVita.pictures};
		publish(Mark, now, mark);
		printf("trace: mark %u at %llu ms picture %u tick %u\n", marks, (now - epoch) / 1000, mark[1], ticks);
		fflush(stdout);
	}
	held = center;
}

void testEvent(TestEvent event, unsigned frame, unsigned gameMs)
{
	const Time now = sceKernelGetProcessTimeWide();
	const unsigned mark[] = {unsigned(event), rw::gl3::gVita.pictures};
	if(worker >= 0 && !failed.load(std::memory_order_relaxed)) publish(Mark, now, mark);
	constexpr const char *names[] = {"arrive", "begin", "blast1", "blast2", "blast3", "end", "cancel"};
	printf("test: %s at %llu ms picture %u game frame %u game time %u ms\n",
	       names[event - Arrived], (now - epoch) / 1000, mark[1], frame, gameMs);
	if(event == Arrived || event == EndTest || event == CancelTest) fflush(stdout);
}

int overlay(char *text, unsigned capacity, unsigned fps, Time now)
{
	const auto &v = rw::gl3::gVita;
	return snprintf(text, capacity, " FPS %u F %u T %u.%u M %u%s%s ", fps, v.pictures + 1,
		unsigned((now - epoch) / 1000000), unsigned((now - epoch) / 100000 % 10), marks, testStatus(),
		failed.load(std::memory_order_relaxed) ? " ERR" : (dropped.load(std::memory_order_relaxed) ? " DROP" : ""));
}
}
