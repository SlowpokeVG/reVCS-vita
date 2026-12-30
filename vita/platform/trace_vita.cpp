// Native equivalent of the Vita PSP trace. Only the game thread publishes
// frames/marks. A low priority thread samples the last phase and writes both
// streams so neither filesystem latency nor sampling locks block the game.
#include "trace_vita.h"
#include "render_threads.h"
#include "trace_menu.h"
#include "trace_series.h"
#include "hud_draw.h"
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
hud::State panel;
unsigned overhead, hudPage, lastTicks;
Time repaint, refresh[3];
fps::Counter frameRate;
rw::gl3::sVitaCounters last;

// Single writer and single consumer. No waits on either thread. Drop a
// display update if the game stalls, never drop or delay a trace record.
struct Snapshot {
	hud::SystemWindow system;
	unsigned heapUsed, heapFree, heapTotal;
	Time time;
};
Snapshot snapshotSlot;
std::atomic<bool> available{};
unsigned bins[PhaseCount]; // writer only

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
static_assert(sizeof(render::Stats) == 14 * sizeof(unsigned));
constexpr unsigned renderAt = ExperimentCount + 6, seriesAt = renderAt + sizeof(render::Stats) / sizeof(unsigned);
constexpr unsigned maxPayloadWords = seriesAt + 3;
static_assert(maxPayloadWords >= 22); // frame payload
struct Record {
	unsigned words[3 + maxPayloadWords];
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
bool publish(Kind type, Time now, const unsigned (&values)[N])
{
	static_assert(N <= maxPayloadWords);
	const unsigned put = head.load(std::memory_order_relaxed);
	if(put - tail.load(std::memory_order_acquire) >= capacity){
		dropped.fetch_add(1, std::memory_order_relaxed);
		return false;
	}
	slots[put % capacity].set(type, now, values, N);
	head.store(put + 1, std::memory_order_release);
	return true;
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

// Processor time of a thread between two presents. Waits don't count, so it
// also tells two frames apart that both end at the 30 FPS limit.
unsigned spent(int thread, Time &last)
{
	SceKernelThreadInfo info{};
	info.size = sizeof(info);
	if(thread <= 0 || sceKernelGetThreadInfo(thread, &info) < 0) return 0;
	const unsigned us = last ? unsigned(info.runClocks - last) : 0;
	last = info.runClocks;
	return us;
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
	const auto heap = mallinfo();
	values[11] = (unsigned)heap.uordblks / 1024;
	Record r;
	r.set(System, now.time, values, 12);
	append(r);
	last = now;
	if(!available.load(std::memory_order_acquire)){
		auto &s = snapshotSlot.system;
		s.period = values[0];
		memcpy(s.clocks, values+1, sizeof(s.clocks));
		s.audio = values[8];
		s.late = values[9];
		memcpy(s.samples, bins, sizeof(bins));
		snapshotSlot.heapUsed = values[11];
		snapshotSlot.heapFree = unsigned(heap.fordblks)/1024;
		snapshotSlot.heapTotal = unsigned(heap.arena)/1024;
		snapshotSlot.time = now.time;
		available.store(true, std::memory_order_release);
	}
	memset(bins, 0, sizeof(bins));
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
			if(id < PhaseCount) ++bins[id];
			Record r;
			r.set(Sample, now, &id, 1);
			append(r);
		}
		drain();
		if(now - last.time >= 1000000){
			systemRecord(last);
			flushPoint();
		}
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
	flushPoint();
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
	sampling = panel.sampling = options.sample;
	panel.timers = options.drawTimers;
	panel.pageTo(options.overlay ? hud::Compact : hud::Hidden);
	configureTest(options.test);
	prepareSeries(options);
#define REVCS_CONFIG(id, field) experiments[id] = options.field;
	REVCS_EXPERIMENTS(REVCS_CONFIG)
#undef REVCS_CONFIG
	char path[176], settings[1024];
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
		constexpr char metrics[] = REVCS_EXPERIMENTS(REVCS_COUNTER) REVCS_STATISTICS(REVCS_COUNTER)
			"directSetupUs,directIssueUs,glSetupUs,glIssueUs,hudUs,hudPage,"
			"waterJobs,waterLate,cityJobs,cityLate,waterPrepUs,cityPrepUs,renderWorkUs,renderWaitUs,"
			"renderBarrierUs,renderBarriers,renderImmediateQueued,renderImmediateSync,renderPackets,renderCapacityWaits,"
			"series,gameCpuUs,renderCpuUs";
#undef REVCS_COUNTER
		char names[PhaseCount * 24 + 1];
		char *p = names;
		for(const char *name : phaseFunctions){
			if(p != names) *p++ = '|';
			while(*name) *p++ = *name++;
		}
		*p = 0;
		char header[6144];
		const int n = snprintf(header, sizeof(header),
			"REVCS_TRACE 1\nversion=" REVCS_VITA_VERSION "\ncommit=" REVCS_REVISION "\noptions=%s\nphases=%.*s\nmetrics=%s\nfunctions=%s\nseries=%s\n\n",
			settings, int(sizeof(phases) - 2), phases, metrics, names, seriesNames());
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
	const bool recording = worker >= 0 && !failed.load(std::memory_order_relaxed);
	using namespace rw::gl3;
	const Stops stops = delta();
	const unsigned frame[] = {
		gVita.pictures, ticks, lastFrame ? unsigned(end - lastFrame) : 0, stageUs[TimeReplay], swapUs, sleepUs,
		gVita.draws - last.draws, gVita.direct - last.direct, gVita.indices - last.indices,
		gVita.targets - last.targets, gVita.shaders - last.shaders, stops.reads,
		stops.disc, stops.sound, stops.models, stops.textures, marks, vblank,
		stageUs[TimeGame], stageUs[TimeScene], stageUs[TimeEffects], stageUs[TimeLink]
	};
	if(recording) publish(Frame, end, frame);
	if(panel.page != hud::Hidden){
		REVCS_PHASE(TraceHUD);
		panel.fps = frameRate.present(end);
		panel.vb = vblank;
		panel.picture = gVita.pictures;
		panel.centis = (end-epoch)/10000;
		panel.display = gVita.screenDraws - last.screenDraws;
		panel.world = frame[6] - panel.display;
		panel.elements = frame[8];
		if(panel.page >= hud::Graph)
			panel.add(frame[2], ticks-lastTicks, stageUs, swapUs, sleepUs, overhead,
			          frame[6], frame[7], frame[8], frame[9], frame[10], drawUs, stops);
	}
	lastTicks = ticks;
	unsigned metrics[maxPayloadWords]{};
	bool any = false;
	for(unsigned i = 0; i < ExperimentCount; ++i){
		any |= hits[i] != 0;
		metrics[i] = hits[i];
		hits[i] = 0;
	}
	const auto work = render::takeStats();
	memcpy(metrics + renderAt, &work, sizeof(work));
	for(unsigned i = renderAt; i < seriesAt; ++i) any |= metrics[i] != 0;
	static Time gameClock, renderClock;
	metrics[seriesAt] = seriesNow();
	metrics[seriesAt+1] = spent(game, gameClock);
	metrics[seriesAt+2] = spent(render::glThread(), renderClock);
	any |= metrics[seriesAt] || metrics[seriesAt+1];
	if(any || hudPage){
		memcpy(metrics + ExperimentCount, drawUs, sizeof(drawUs));
		metrics[ExperimentCount+4] = overhead;
		metrics[ExperimentCount+5] = hudPage;
		overhead = hudPage = 0;
		if(recording) publish(Counters, end, metrics);
		memset(drawUs, 0, sizeof(drawUs));
	}
	lastFrame = end;
	last = gVita;
	memset(stageUs, 0, sizeof(stageUs));
	sleepUs = 0;
}

void tap()
{
	if(!testTouch()) {
		if(panel.page == hud::World) toggleHud();
		else panel.pageTo(hud::next(panel.page));
	}
	repaint = 0;
}

void toggleHud()
{
	static hud::Page restore = hud::Compact;
	if(panel.page == hud::Hidden) panel.pageTo(restore);
	else{
		restore = panel.page;
		panel.pageTo(hud::Hidden);
	}
	repaint = 0;
}

void mark()
{
	if(worker < 0 || failed.load(std::memory_order_relaxed)) return;
	REVCS_PHASE(TraceHUD);
	const Time now = sceKernelGetProcessTimeWide();
	const unsigned point[] = {marks + 1, rw::gl3::gVita.pictures};
	repaint = 0;
	if(!publish(Mark, now, point)) return;
	++marks;
	savePoint();
	printf("trace: mark %u at %llu ms picture %u tick %u\n", marks, (now - epoch)/1000, point[1], ticks);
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
	if(event == BeginTest || event == EndTest || event == CancelTest) runSeries(event == BeginTest);
}

bool hudVisible() { return panel.page != hud::Hidden; }

void hudCost(unsigned us)
{
	overhead += us;
	hudPage = panel.page;
}

fps::Batch &overlay(Time now)
{
	static fps::Batch batch;
	if(now < repaint) return batch;
	// Cache the finished geometry. A page change or a mark invalidates it
	// immediately, normal updates do not reformat strings every frame.
	repaint = now + 200000;
	panel.failed = failed.load(std::memory_order_relaxed);
	panel.dropped = dropped.load(std::memory_order_relaxed);
	panel.marks = marks;
	if(panel.page >= hud::Graph){
		if(available.load(std::memory_order_acquire)){
			if(snapshotSlot.time + 2000000 >= now){
				panel.system = snapshotSlot.system;
				panel.mem.heapFree = snapshotSlot.heapFree;
				panel.mem.heapUsed = snapshotSlot.heapUsed;
				panel.mem.heapTotal = snapshotSlot.heapTotal;
			}else panel.system = {};
			available.store(false, std::memory_order_release);
		}
		const unsigned section = hud::resources(panel.page);
		if(section){
			auto &due = refresh[section == ResourceClocks ? 0 : section == ResourceMemory ? 1 : 2];
			if(now >= due){
				readResources(panel.mem, section);
				due = now + 1000000;
			}
		}
		panel.meshes = last.meshes;
		panel.meshBytes = last.meshBytes;
		panel.textures = last.textures;
		panel.textureBytes = last.textureBytes;
		panel.shaders = last.shaders;
	}
	hud::Panel(batch, panel).draw(testStatus());
	return batch;
}
}
