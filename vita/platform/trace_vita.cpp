// Native equivalent of the Vita PSP trace. Whoever shows the pictures publishes
// the frames, the game thread the marks. Another thread samples the phases and
// writes all of it, so neither filesystem latency nor sampling locks block them.
#include "trace_vita.h"
#include "draw_thread.h"
#include "render_threads.h"
#include "trace_menu.h"
#include "trace_series.h"
#include "hud_draw.h"
#include "gl3_vita.h"
#include "pass_timers.h"
#include "paths.h"
#include "program_log.h"
#include "window.h"
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/power.h>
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
unsigned ticks, marks;
unsigned stageUs[Sides][StageCount], sleepUs[Sides]; // only growing, as the hits
unsigned shownUs, padUs, leadUs; // of the next picture, by whoever shows it
bool replayed;
bool sampling;
hud::State panel; // of the thread that shows the pictures
std::atomic<unsigned> page{hud::Hidden}; // which one it should show: the choice of the player
std::atomic<bool> outdated{};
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

// What both threads have added to their counters since the last call.
template<unsigned N>
void taken(unsigned (&added)[N], const unsigned (&counters)[Sides][N], unsigned (&before)[Sides][N])
{
	for(unsigned i = 0; i < N; ++i){
		added[i] = 0;
		for(unsigned side = 0; side < Sides; ++side){
			const unsigned now = __atomic_load_n(&counters[side][i], __ATOMIC_RELAXED);
			added[i] += now - before[side][i];
			before[side][i] = now;
		}
	}
}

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
enum Kind : unsigned { Frame = 1, Sample, System, Mark, Counters, DrawSample, Pass, View };
static_assert(sizeof(render::Stats) == 14 * sizeof(unsigned));
constexpr unsigned renderAt = ExperimentCount + 6, seriesAt = renderAt + sizeof(render::Stats) / sizeof(unsigned);
constexpr unsigned maxPayloadWords = seriesAt + 9;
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
template<unsigned Capacity>
struct Ring { // one thread puts records in, the writer takes them out
	Record slots[Capacity];
	std::atomic<unsigned> head{}, tail{};

	template<unsigned N>
	bool publish(Kind type, Time now, const unsigned (&values)[N])
	{
		static_assert(N <= maxPayloadWords);
		const unsigned put = head.load(std::memory_order_relaxed);
		if(put - tail.load(std::memory_order_acquire) >= Capacity){
			dropped.fetch_add(1, std::memory_order_relaxed);
			return false;
		}
		slots[put % Capacity].set(type, now, values, N);
		head.store(put + 1, std::memory_order_release);
		return true;
	}

	const Record *next() const
	{
		const unsigned take = tail.load(std::memory_order_relaxed);
		return take == head.load(std::memory_order_acquire) ? nullptr : &slots[take % Capacity];
	}
	void taken() { tail.store(tail.load(std::memory_order_relaxed) + 1, std::memory_order_release); }
};
Ring<256> frames;
Ring<16> points; // the marks, of the game thread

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
	while(const Record *r = frames.next()){
		append(*r);
		frames.taken();
	}
	while(const Record *r = points.next()){
		append(*r);
		points.taken();
		flush();
	}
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

void passRecord(const passes::Done &pass)
{
	const unsigned values[] = {
		pass.about.pass, pass.about.picture, pass.about.size, pass.about.draws, pass.number,
		// How long before the end of the pixels, which is the time of the record
		unsigned(pass.pixels - pass.began), unsigned(pass.pixels - pass.submitted), unsigned(pass.pixels - pass.vertices),
		pass.verticesGap, pass.pixelsGap
	};
	Record r;
	r.set(Pass, pass.pixels, values, sizeof(values) / sizeof(*values));
	append(r);
}

int writer(SceSize, void *)
{
	SetFloatMode(FLOATS_NORMAL);
	log::later();
	const bool often = sampling || enabled(GpuTimers);
	Clocks last = snapshot();
	Time lastWrite = last.time, lastText = last.time;
	unsigned seed = 31;
	while(!quit.load(std::memory_order_acquire) && !failed.load(std::memory_order_relaxed)){
		const Time now = sceKernelGetProcessTimeWide();
		if(sampling){
			for(unsigned side = 0; side < (draw::active() ? Sides : 1); ++side){
				const unsigned id = __atomic_load_n(&current[side], __ATOMIC_RELAXED);
				if(side == 0 && id < PhaseCount) ++bins[id];
				Record r;
				r.set(side ? DrawSample : Sample, now, &id, 1);
				append(r);
			}
		}
		passes::timers.look(sceKernelGetProcessTimeWide, passRecord);
		drain();
		if(now - last.time >= 1000000){
			systemRecord(last);
			flushPoint();
		}
		if(now - lastWrite >= 500000){
			flush();
			lastWrite = now;
		}
		if(now - lastText >= 100000){
			log::write();
			lastText = now;
		}
		// Jitter avoids repeatedly hitting the same part of a periodic loop.
		// Keep the game's RNG untouched. No catch-up samples after a slow write.
		seed = seed * 1664525u + 1013904223u;
		sceKernelDelayThread(often ? 872 + (seed >> 24) : 10000);
	}
	drain();
	flush();
	flushPoint();
	log::now();
	return 0;
}

Stops delta()
{
	static Stops previous;
	const Stops now = readStops();
	const Stops diff = {
		now.reads - previous.reads,
		now.disc - previous.disc,
		now.sound - previous.sound,
		now.models - previous.models,
		now.textures - previous.textures
	};
	previous = now;
	return diff;
}
}

unsigned current[Sides] = {Other, DrawIdle};
bool experiments[ExperimentCount];
unsigned hits[Sides][ExperimentCount];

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
	char errors[176];
	snprintf(path, sizeof(path), "%s/log.txt", folder);
	snprintf(errors, sizeof(errors), "%s/errors.txt", folder);
	log::open(ok ? path : REVCS_ROOT "/trace-log.txt", ok ? errors : REVCS_ROOT "/trace-errors.txt", REVCS_ROOT "/errors.txt", ok ? strrchr(folder, '/') + 1 : "a run without a folder");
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
	page.store(options.overlay ? hud::Compact : hud::Hidden, std::memory_order_relaxed);
	configureTest(options.test);
	prepareSeries(options);
#define REVCS_CONFIG(id, field) experiments[id] = options.field;
	REVCS_EXPERIMENTS(REVCS_CONFIG)
#undef REVCS_CONFIG
	char path[176], settings[1536];
	snprintf(path, sizeof(path), "%s/trace.bin", folder);
	describeOptions(settings, sizeof(settings), options);
	char clocks[64];
	snprintf(clocks, sizeof(clocks), "ARM %d, bus %d, GPU %d, GPU bus %d MHz", scePowerGetArmClockFrequency(),
	         scePowerGetBusClockFrequency(), scePowerGetGpuClockFrequency(), scePowerGetGpuXbarClockFrequency());
	fprintf(stderr, "trace " REVCS_REVISION " %s | %s\n", folder, settings);
	printf("reVCS TRACE " REVCS_VITA_VERSION " " REVCS_REVISION " | %s | %s\nvita: clocks %s\n", folder, settings, clocks);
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
			"series,gameCpuUs,renderCpuUs,drawCpuUs,shownUs,padUs,flip,meant,leadUs";
#undef REVCS_COUNTER
		char names[PhaseCount * 24 + 1];
		char *p = names;
		for(const char *name : phaseFunctions){
			if(p != names) *p++ = '|';
			while(*name) *p++ = *name++;
		}
		*p = 0;
#define REVCS_LABEL(name) #name ","
		constexpr char cardPasses[] = REVCS_PASSES(REVCS_LABEL);
#undef REVCS_LABEL
		char scenes[(cutsceneCount + stressCount) * 12];
		p = scenes;
		for(unsigned i = 0; i < cutsceneCount + stressCount; ++i) p += snprintf(p, 12, "%s,", sceneName(i));
		p[-1] = 0;
		static char header[12288];
		const int n = snprintf(header, sizeof(header),
			"REVCS_TRACE 1\nversion=" REVCS_VITA_VERSION "\ncommit=" REVCS_REVISION "\nclocks=%s\n"
			"options=%s\nphases=%.*s\npasses=%.*s\nmetrics=%s\nfunctions=%s\nseries=%s\nscenes=%s\n\n",
			clocks, settings, int(sizeof(phases) - 2), phases, int(sizeof(cardPasses) - 2), cardPasses, metrics, names, seriesNames(), scenes);
		if(n > 0 && n < int(sizeof(header)) && writeAll(header, n)){
			const unsigned cores = SCE_KERNEL_CPU_MASK_USER_1 | (options.traceFlex ? SCE_KERNEL_CPU_MASK_USER_2 : 0);
			// The drawing thread (150) can keep CPU1 for ten milliseconds and
			// more. Samples taken only between its pictures would be of no use.
			const int priority = options.drawThread && options.renderWorker ? 146 : 174;
			worker = sceKernelCreateThread("reVCS trace", writer, priority, 64 * 1024, 0, cores, nullptr);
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
void shows(unsigned game, unsigned pad, unsigned lead) { shownUs = game; padUs = pad; leadUs = lead; replayed = true; }
void looks(const Look &look)	// before presented(), by the same thread
{
	unsigned values[sizeof(Look) / sizeof(unsigned)];
	static_assert(sizeof(values) == sizeof(look) && sizeof(values) == 11 * sizeof(unsigned));
	memcpy(values, &look, sizeof(values));
	if(worker >= 0 && !failed.load(std::memory_order_relaxed)) frames.publish(View, sceKernelGetProcessTimeWide(), values);
}
void slept(unsigned us) { sleepUs[draw::here()] += us; }
StageTimer::StageTimer(Stage which) : stage(which), start(sceKernelGetProcessTimeWide()) {}
StageTimer::~StageTimer() { stageUs[draw::here()][stage] += sceKernelGetProcessTimeWide() - start; }

static void turnPage()
{
	const auto wanted = hud::Page(page.load(std::memory_order_relaxed));
	if(panel.page != wanted) panel.pageTo(wanted);
}

void presented(Time end, unsigned swapUs, unsigned vblank, unsigned flip, unsigned meant)
{
	const bool recording = worker >= 0 && !failed.load(std::memory_order_relaxed);
	using namespace rw::gl3;
	static unsigned stagesBefore[Sides][StageCount], sleepBefore[Sides][1], hitsBefore[Sides][ExperimentCount];
	unsigned stages[StageCount], slept[1];
	taken(stages, stageUs, stagesBefore);
	taken(slept, reinterpret_cast<const unsigned (&)[Sides][1]>(sleepUs), sleepBefore);
	const Stops stops = delta();
	const unsigned ticks = trace::ticks;
	const unsigned frame[] = {
		gVita.pictures, ticks, lastFrame ? unsigned(end - lastFrame) : 0, stages[TimeReplay], swapUs, slept[0],
		gVita.draws - last.draws, gVita.direct - last.direct, gVita.indices - last.indices,
		gVita.targets - last.targets, gVita.shaders - last.shaders, stops.reads,
		stops.disc, stops.sound, stops.models, stops.textures, marks, vblank,
		stages[TimeGame], stages[TimeScene], stages[TimeEffects], stages[TimeLink]
	};
	if(recording) frames.publish(Frame, end, frame);
	turnPage();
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
			panel.add(frame[2], ticks-lastTicks, stages, swapUs, slept[0], overhead,
			          frame[6], frame[7], frame[8], frame[9], frame[10], drawUs, stops);
	}
	lastTicks = ticks;
	unsigned metrics[maxPayloadWords]{};
	bool any = false;
	taken(reinterpret_cast<unsigned (&)[ExperimentCount]>(metrics), hits, hitsBefore);
	for(unsigned i = 0; i < ExperimentCount; ++i) any |= metrics[i] != 0;
	const auto work = render::takeStats();
	memcpy(metrics + renderAt, &work, sizeof(work));
	for(unsigned i = renderAt; i < seriesAt; ++i) any |= metrics[i] != 0;
	static Time gameClock, renderClock, drawClock;
	metrics[seriesAt] = seriesNow();
	metrics[seriesAt+1] = spent(game, gameClock);
	metrics[seriesAt+2] = spent(render::glThread(), renderClock);
	metrics[seriesAt+3] = spent(draw::id(), drawClock);
	if(replayed){
		metrics[seriesAt+4] = shownUs;
		metrics[seriesAt+5] = unsigned(end) - padUs;
		metrics[seriesAt+8] = leadUs;
		replayed = false;
	}
	metrics[seriesAt+6] = flip;
	metrics[seriesAt+7] = meant;
	any |= metrics[seriesAt] || metrics[seriesAt+1];
	if(any || hudPage){
		memcpy(metrics + ExperimentCount, drawUs, sizeof(drawUs));
		metrics[ExperimentCount+4] = overhead;
		metrics[ExperimentCount+5] = hudPage;
		overhead = hudPage = 0;
		if(recording) frames.publish(Counters, end, metrics);
		memset(drawUs, 0, sizeof(drawUs));
	}
	lastFrame = end;
	last = gVita;
}

void tap()
{
	if(!testTouch()) {
		const auto now = hud::Page(page.load(std::memory_order_relaxed));
		if(now == hud::World) toggleHud();
		else page.store(hud::next(now), std::memory_order_relaxed);
	}
	outdated.store(true, std::memory_order_relaxed);
}

void toggleHud()
{
	static unsigned restore = hud::Compact;
	const unsigned now = page.load(std::memory_order_relaxed);
	if(now != hud::Hidden) restore = now;
	page.store(now == hud::Hidden ? restore : unsigned(hud::Hidden), std::memory_order_relaxed);
	outdated.store(true, std::memory_order_relaxed);
}

void mark()
{
	if(worker < 0 || failed.load(std::memory_order_relaxed)) return;
	REVCS_PHASE(TraceHUD);
	const Time now = sceKernelGetProcessTimeWide();
	const unsigned point[] = {marks + 1, rw::gl3::gVita.pictures};
	outdated.store(true, std::memory_order_relaxed);
	if(!points.publish(Mark, now, point)) return;
	++marks;
	savePoint();
	printf("trace: mark %u at %llu ms picture %u tick %u\n", marks, (now - epoch)/1000, point[1], ticks);
}

void testEvent(TestEvent event, unsigned frame, unsigned gameMs)
{
	const Time now = sceKernelGetProcessTimeWide();
	const unsigned mark[] = {unsigned(event), rw::gl3::gVita.pictures};
	if(worker >= 0 && !failed.load(std::memory_order_relaxed)) points.publish(Mark, now, mark);
	constexpr const char *names[] = {"arrive", "begin", "blast1", "blast2", "blast3", "end", "cancel"};
	char name[24];
	if(event >= Blast) snprintf(name, sizeof(name), "blast %u", event - Blast + 1);
	else if(event >= SceneBegin) snprintf(name, sizeof(name), "%s %s", sceneName(event & 0xFF), event >= SceneEnd ? "ends" : "begins");
	else snprintf(name, sizeof(name), "%s", names[event - Arrived]);
	printf("test: %s at %llu ms picture %u game frame %u game time %u ms\n",
	       name, (now - epoch) / 1000, mark[1], frame, gameMs);
	if(event == Arrived || event == EndTest || event == CancelTest) fflush(stdout);
	if(event == BeginTest || event == EndTest || event == CancelTest) runSeries(event == BeginTest);
}

bool hudVisible() { return page.load(std::memory_order_relaxed) != hud::Hidden; }

void hudCost(unsigned us)
{
	overhead += us;
	hudPage = panel.page;
}

fps::Batch &overlay(Time now)
{
	static fps::Batch batch;
	turnPage();
	if(!outdated.exchange(false, std::memory_order_relaxed) && now < repaint) return batch;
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
