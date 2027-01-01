#include "draw_thread.h"
#include "render_jobs.h"
#include "render_submit.h"
#include "render_threads.h"
#include "trace_marks.h"
#include "window.h"
#include "gl3_vita.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <pthread.h>
#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/display.h>
#endif

namespace {
using Clock = unsigned long long;
constexpr unsigned fpControl = 0x07ff0000;
void closeSemaphore(SceUID &id)
{
	if(id >= 0) sceKernelDeleteSema(id);
	id = -1;
}

void take(SceUID sema)
{
	// Deleting an in-use semaphore or proceeding without a permit would
	// race the owner. Handles are deleted only after joining both workers.
	if(sceKernelWaitSema(sema, 1, nullptr) < 0) std::abort();
}
void give(SceUID sema)
{
	if(sceKernelSignalSema(sema, 1) < 0) std::abort();
}
unsigned since(Clock start) { return unsigned(sceKernelGetProcessTimeWide() - start); }
}

namespace revcs::render {
namespace {
enum State { Idle, Pending, Done };
struct Work {
	std::atomic<unsigned> state{Idle};
	std::atomic<unsigned> time{};
	void (*run)();
	unsigned fp;
	unsigned submitted, missed; // written by the game thread only, and never reset
};
Work jobs[JobCount];
SceUID thread = -1, wake = -1;
std::atomic<bool> exiting{};

int worker(SceSize, void *)
{
	for(;;){
		take(wake);
		if(exiting.load(std::memory_order_acquire)) return 0;
		for(auto &job : jobs){
			if(job.state.load(std::memory_order_acquire) != Pending) continue;
			const Clock from = sceKernelGetProcessTimeWide();
			SetFloatMode(job.fp);
			job.run();
			job.time.fetch_add(since(from), std::memory_order_relaxed);
			job.state.store(Done, std::memory_order_release);
			break;
		}
	}
}

void cleanup()
{
	closeSemaphore(wake);
	thread = -1;
}
}

void start()
{
	if(thread >= 0 || (!trace::enabled(trace::ParallelWater) && !trace::enabled(trace::ParallelCity))) return;
	wake = sceKernelCreateSema("reVCS visibility work", 0, 0, JobCount + 1, nullptr);
	if(wake >= 0){
		exiting.store(false, std::memory_order_relaxed);
		for(auto &job : jobs) job.state.store(Idle, std::memory_order_relaxed);
		thread = sceKernelCreateThread("reVCS visibility", worker, 148, 64 * 1024, 0, SCE_KERNEL_CPU_MASK_USER_1, nullptr);
		if(thread >= 0){
			if(sceKernelStartThread(thread, 0, nullptr) >= 0){
				fprintf(stderr, "render: visibility worker on CPU1\n");
				return;
			}
			sceKernelDeleteThread(thread);
		}
	}
	cleanup();
	fprintf(stderr, "render: visibility worker unavailable, using serial culling\n");
}

void stop()
{
	if(thread < 0) return;
	exiting.store(true, std::memory_order_release);
	give(wake);
	sceKernelWaitThreadEnd(thread, nullptr, nullptr);
	sceKernelDeleteThread(thread);
	cleanup();
}

bool reusable(Job job)
{
	return thread >= 0 && jobs[job].state.load(std::memory_order_acquire) != Pending;
}

void prepare(Job kind, void (*run)())
{
	Work &job = jobs[kind];
	job.fp = FloatMode() & fpControl;
	job.run = run;
	job.submitted++;
	job.state.store(Pending, std::memory_order_release);
	give(wake);
}

bool ready(Job job) { return jobs[job].state.load(std::memory_order_acquire) == Done; }
void late(Job job) { jobs[job].missed++; }
}

namespace revcs::background {
namespace {
Task *tasks[capacity];
SceUID thread = -1, wake = -1, finished = -1;
std::atomic<bool> exiting{};
std::atomic<unsigned> completed{}, workUs{};
unsigned posted, collected; // game thread only

void execute(Task &task)
{
	const Clock from = sceKernelGetProcessTimeWide();
	SetFloatMode(task.fp);
	task.run(task);
	workUs.fetch_add(since(from), std::memory_order_relaxed);
	completed.store(completed.load(std::memory_order_relaxed) + 1, std::memory_order_release);
}

int worker(SceSize, void *)
{
	for(unsigned read = 0;; read++){
		take(wake);
		if(exiting.load(std::memory_order_acquire)) return 0;
		execute(*tasks[read % capacity]);
		give(finished);
	}
}

void cleanup()
{
	closeSemaphore(wake);
	closeSemaphore(finished);
	thread = -1;
}
}

void start()
{
	if(thread >= 0 || !trace::enabled(trace::BackgroundPrep)) return;
	wake = sceKernelCreateSema("reVCS background work", 0, 0, capacity + 1, nullptr);
	finished = sceKernelCreateSema("reVCS background done", 0, 0, capacity, nullptr);
	if(wake >= 0 && finished >= 0){
		exiting.store(false, std::memory_order_relaxed);
		completed = posted = collected = 0;
		// Below the trace sampler (174), whose samples must keep their distance.
		thread = sceKernelCreateThread("reVCS background", worker, 180, 128 * 1024, 0,
		                               SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2, nullptr);
		if(thread >= 0){
			if(sceKernelStartThread(thread, 0, nullptr) >= 0){
				fprintf(stderr, "render: background worker on CPU1 and CPU2\n");
				return;
			}
			sceKernelDeleteThread(thread);
		}
	}
	cleanup();
	fprintf(stderr, "render: background worker unavailable, preparing sectors on the game thread\n");
}

void stop()
{
	if(thread < 0) return;
	exiting.store(true, std::memory_order_release);
	give(wake);
	sceKernelWaitThreadEnd(thread, nullptr, nullptr);
	sceKernelDeleteThread(thread);
	cleanup();
	completed = posted = collected = 0; // what was not done by now is not needed any more
}

bool active() { return thread >= 0; }

void post(Task &task)
{
	if(posted - collected >= capacity) std::abort();
	task.fp = FloatMode() & fpControl;
	tasks[posted++ % capacity] = &task;
	if(thread >= 0) give(wake);
	else{
		const unsigned mode = FloatMode();
		execute(task);
		SetFloatMode(mode);
	}
}

Task *collect(bool wait)
{
	if(collected == posted || (!wait && completed.load(std::memory_order_acquire) == collected)) return nullptr;
	if(thread >= 0) take(finished);
	return tasks[collected++ % capacity];
}

unsigned takeTime() { return workUs.exchange(0, std::memory_order_relaxed); }
}

namespace revcs::gpu {
bool running, keeping;
namespace {
// Most of a picture (about 45 packets in a full street). Now and then the
// worker is held up for some milliseconds in one command; whoever submits
// must not stand still for that, and the worker catches up.
constexpr unsigned maxSlots = 32, fewSlots = 4, slotMask = maxSlots - 1; // a power of two
constexpr unsigned bytesPerSlot = 32 * 1024, flushAt = 8 * 1024, maxSwapsAhead = 1;
struct Record {
	void (*execute)(const void *);
	unsigned size;
};
constexpr unsigned headerSize = (sizeof(Record) + 7u) & ~7u;
struct Slot {
	unsigned size, fp;
	alignas(8) char bytes[bytesPerSlot];
};
Slot slots[maxSlots];
// They were used in turn until 0.31: a picture went through all of them, 390 KB that no cache still had when the next one came to the same place. With warmQueue
// the first one that is free is taken, so only as many are in use as the worker is behind, and what is written to is what it has just read.
unsigned char order[maxSlots]; // which one a packet lies in, by its number. Written before it is published
std::atomic<unsigned> empty{}; // a bit for each. Whoever submits takes them away, the worker gives them back
unsigned filled; // the one that is written to, while editing

// What comes behind this command, or will: the next one is as long as this one, more or less
inline void ahead(const char *next)
{
	for(unsigned i = 0; i < 128; i += 32) __builtin_prefetch(next + i);
}

void execute(const char *bytes, unsigned size)
{
	for(unsigned offset = 0; offset < size; ){
		const auto *record = reinterpret_cast<const Record *>(bytes + offset);
		ahead(bytes + offset + record->size); // another core has written it, or it lies on a tape since the picture before
		record->execute(bytes + offset + headerSize);
		offset += record->size;
	}
}

pthread_t thread;
SceUID work = -1, space = -1, barrier = -1, swaps = -1, leaving = -1;
std::atomic<bool> exiting{}, configured{};
std::atomic<int> threadId{-1};
std::atomic<unsigned> published{}, consumed{}, signalled{};
std::atomic<unsigned> workUs{};
unsigned next, used, acknowledged, swapsAhead;
unsigned held; // slots that are not to be used
struct SubmissionStats {
	unsigned capacityUs, barrierUs, barriers, immediateQueued, immediateSync;
	unsigned packets, capacityWaits;
} stats;
bool editing, started;
bool signalOnComplete; // GPU worker only
unsigned fp;

void *worker(void *)
{
	// Leave the audio mixer above the render worker on CPU2.
	const bool ok = sceKernelChangeThreadCpuAffinityMask(0, SCE_KERNEL_CPU_MASK_USER_2) >= 0 &&
	                sceKernelChangeThreadPriority(0, 142) >= 0;
	threadId.store(ok ? sceKernelGetThreadId() : -1, std::memory_order_relaxed);
	configured.store(ok, std::memory_order_release);
	give(barrier);
	if(!ok) return nullptr;
	for(unsigned read = 0;; read++){
		take(work);
		if(read == published.load(std::memory_order_acquire)){
			if(exiting.load(std::memory_order_acquire)) return nullptr;
			std::abort();
		}
		const unsigned at = order[read & slotMask];
		const Slot &slot = slots[at];
		const Clock from = sceKernelGetProcessTimeWide();
		SetFloatMode(slot.fp);
		execute(slot.bytes, slot.size);
		workUs.fetch_add(since(from), std::memory_order_relaxed);
		empty.fetch_or(1u << at, std::memory_order_release);
		consumed.store(read + 1, std::memory_order_release);
		give(space);
		if(signalOnComplete){
			signalOnComplete = false;
			signalled.fetch_add(1, std::memory_order_release);
			give(barrier);
		}
	}
}

void cleanup()
{
	closeSemaphore(work);
	closeSemaphore(space);
	closeSemaphore(barrier);
	closeSemaphore(swaps);
	closeSemaphore(leaving);
}
}

bool start()
{
	if(started) return true;
	work = sceKernelCreateSema("reVCS GPU work", 0, 0, maxSlots + 1, nullptr);
	space = sceKernelCreateSema("reVCS GPU space", 0, maxSlots, maxSlots, nullptr);
	barrier = sceKernelCreateSema("reVCS GPU barrier", 0, 0, 1, nullptr);
	swaps = sceKernelCreateSema("reVCS GPU swaps", 0, 0, maxSwapsAhead + 1, nullptr);
	leaving = sceKernelCreateSema("reVCS screen", 0, 0, 1, nullptr);
	if(work >= 0 && space >= 0 && barrier >= 0 && swaps >= 0 && leaving >= 0){
		next = used = acknowledged = swapsAhead = held = 0;
		stats = {};
		editing = false;
		published = consumed = signalled = workUs = 0;
		empty = ~0u;
		exiting = false;
		pthread_attr_t attributes;
		if(pthread_attr_init(&attributes) == 0){
			const bool created = pthread_attr_setstacksize(&attributes, 256 * 1024) == 0 &&
			                     pthread_create(&thread, &attributes, worker, nullptr) == 0;
			pthread_attr_destroy(&attributes);
			if(created){
				take(barrier);
				if(configured.load(std::memory_order_acquire)){
					running = started = true;
					fprintf(stderr, "render: vitaGL worker on CPU2\n");
					return true;
				}
				pthread_join(thread, nullptr);
			}
		}
	}
	cleanup();
	fprintf(stderr, "render: vitaGL worker unavailable, using inline submission\n");
	return false;
}

void flush()
{
	if(!editing || !used) return;
	Slot &slot = slots[filled];
	slot.size = used;
	slot.fp = fp;
	order[next & slotMask] = filled;
	++stats.packets;
	published.store(++next, std::memory_order_release);
	give(work);
	used = 0;
	editing = false;
}

namespace {
void setDepth(unsigned slots) // whoever has the queue
{
	for(; held < maxSlots - slots; ++held) take(space);
	for(; held > maxSlots - slots; --held) give(space);
}
}

namespace {
constexpr unsigned bytesPerBlock = 64 * 1024, maxBlocks = 12, maxStrips = 256, stripCommands = 32;
struct Strip {
	const char *from;
	unsigned bytes, needs;
};
struct Tape {
	char *blocks[maxBlocks];
	Strip strips[maxStrips];
	unsigned block, used, numStrips;
} tapes[2], *tape = &tapes[0];
bool taping;
unsigned stripStart, stripLength; // of the one that is written to: where it starts in its block, commands

void sendStrip(const Strip &strip)
{
	post([from = strip.from, bytes = strip.bytes]{ execute(from, bytes); });
	flush();
}

void endStrip()
{
	if(tape->used == stripStart) return;
	Strip &strip = tape->strips[tape->numStrips++];
	strip = {tape->blocks[tape->block] + stripStart, tape->used - stripStart, tapeNeedsNow};
	stripStart = tape->used;
	stripLength = 0;
	taping = false; // this one goes the usual way
	sendStrip(strip);
	taping = true;
}
}
const char *pictureMemory;
unsigned tapeNeedsNow;

void tapeStart()
{
	tape = &tapes[tape == &tapes[0]];
	tape->block = tape->used = tape->numStrips = 0;
}

bool tapeOpen()
{
	if(tape->numStrips + 2 > maxStrips) return false;
	if(!tape->blocks[tape->block] && !(tape->blocks[tape->block] = static_cast<char *>(std::malloc(bytesPerBlock)))) return false;
	stripStart = tape->used;
	stripLength = 0;
	return taping = true;
}

bool tapeIsOpen() { return taping; }

void tapeClose()
{
	if(!taping) return;
	endStrip();
	taping = false;
}

TapeMark tapeUnit()
{
	if(stripLength >= stripCommands) endStrip();
	if(tape->numStrips + 1 >= maxStrips) tapeClose();
	return {tape->numStrips, tape->used - stripStart};
}

void tapeCut(TapeMark end)
{
	if(end.bytes) tape->strips[end.strips].bytes = end.bytes;
	tape->numStrips = end.strips + (end.bytes != 0);
}

unsigned tapeStrips() { return tape->numStrips; }
unsigned tapeNeeds(unsigned strip) { return tape->strips[strip].needs; }
void tapeSend(unsigned strip) { sendStrip(tape->strips[strip]); }

void *reserveKept(void (*execute)(const void *), unsigned bytes)
{
	if(!taping) return reserve(execute, bytes);
	const unsigned size = headerSize + ((bytes + 7u) & ~7u);
	if(tape->used + size > bytesPerBlock){
		endStrip();
		const bool more = size <= bytesPerBlock && tape->block + 1 < maxBlocks && tape->numStrips + 1 < maxStrips;
		if(more && !tape->blocks[tape->block + 1]) tape->blocks[tape->block + 1] = static_cast<char *>(std::malloc(bytesPerBlock));
		if(!more || !tape->blocks[tape->block + 1]){
			taping = false;
			return reserve(execute, bytes);
		}
		++tape->block;
		tape->used = stripStart = 0;
	}
	char *record = tape->blocks[tape->block] + tape->used;
	new (record) Record{execute, size};
	tape->used += size;
	++stripLength;
	ahead(record + size); // nobody has touched that since the tick before the last one
	return record + headerSize;
}

void *reserve(void (*execute)(const void *), unsigned bytes)
{
	if(taping) tapeClose();
	const unsigned size = headerSize + ((bytes + 7u) & ~7u);
	if(size > bytesPerSlot) std::abort();
	const unsigned mode = FloatMode() & fpControl;
	if(used >= flushAt || used + size > bytesPerSlot || (used && fp != mode)) flush();
	if(!editing){
		if(sceKernelPollSema(space, 1) < 0){
			trace::Scope phase(trace::phase() == trace::TraceHUD ? trace::TraceHUD : trace::RenderQueueWait);
			const Clock from = sceKernelGetProcessTimeWide();
			take(space);
			stats.capacityUs += since(from);
			++stats.capacityWaits;
		}
		// Pair with the consumer before reusing its packet, including at wraparound.
		if(next - consumed.load(std::memory_order_acquire) > slotMask) std::abort();
		const unsigned all = empty.load(std::memory_order_acquire), turn = next & slotMask;
		filled = trace::enabled(trace::WarmQueue) || !(all >> turn & 1) ? __builtin_ctz(all) : turn;
		empty.fetch_and(~(1u << filled), std::memory_order_relaxed);
		editing = true;
		fp = mode;
	}
	char *record = slots[filled].bytes + used;
	new (record) Record{execute, size};
	used += size;
	return record + headerSize;
}

// A chunk goes from the game thread to whoever submits it and to the worker,
// and is free again when that has executed it.
struct Chunk {
	Chunk *next, *all;
	unsigned size, fp;
	std::atomic<bool> busy;
	alignas(8) char bytes[64 * 1024];
};
namespace {
Chunk *chunks, *firstKept, *lastKept; // game thread only
Chunk *addChunk(unsigned mode)
{
	Chunk *c = chunks;
	while(c && c->busy.load(std::memory_order_acquire)) c = c->all;
	if(!c){
		c = static_cast<Chunk *>(std::malloc(sizeof(Chunk)));
		if(!c) std::abort();
		new (c) Chunk;
		c->all = chunks;
		chunks = c;
	}
	c->next = nullptr;
	c->size = 0;
	c->fp = mode;
	c->busy.store(true, std::memory_order_relaxed);
	(lastKept ? lastKept->next : firstKept) = c;
	return lastKept = c;
}
}

void *keep(void (*execute)(const void *), unsigned bytes)
{
	const unsigned size = headerSize + ((bytes + 7u) & ~7u), mode = FloatMode() & fpControl;
	if(size > sizeof(Chunk::bytes)) std::abort();
	Chunk *c = lastKept;
	if(!c || c->fp != mode || c->size + size > sizeof(c->bytes)) c = addChunk(mode);
	char *record = c->bytes + c->size;
	new (record) Record{execute, size};
	c->size += size;
	return record + headerSize;
}

Chunk *takeKept()
{
	Chunk *first = firstKept;
	firstKept = lastKept = nullptr;
	return first;
}

void run(Chunk *first)
{
	for(Chunk *next; first; first = next){
		next = first->next; // read before the worker can give it away
		post([c = first]{
			const unsigned mode = FloatMode();
			SetFloatMode(c->fp);
			execute(c->bytes, c->size);
			SetFloatMode(mode);
			c->busy.store(false, std::memory_order_release);
		});
	}
}

void signal()
{
	signalOnComplete = true;
}

void wait()
{
	flush();
	trace::Scope phase(trace::phase() == trace::TraceHUD ? trace::TraceHUD : trace::RenderQueueWait);
	const Clock from = sceKernelGetProcessTimeWide();
	take(barrier);
	if(signalled.load(std::memory_order_acquire) != ++acknowledged) std::abort();
	stats.barrierUs += since(from);
	++stats.barriers;
}

void swapped() // on the worker
{
	give(swaps);
}

static void takeSwaps(unsigned ahead)
{
	while(swapsAhead > ahead){
		if(sceKernelPollSema(swaps, 1) < 0){
			trace::Scope phase(trace::phase() == trace::TraceHUD ? trace::TraceHUD : trace::RenderQueueWait);
			const Clock from = sceKernelGetProcessTimeWide();
			take(swaps);
			stats.barrierUs += since(from);
			++stats.barriers;
		}
		--swapsAhead;
	}
}

void awaitSwaps(unsigned ahead)
{
	if(!active()) return;
	flush();
	setDepth(trace::enabled(trace::DeepQueue) ? maxSlots : fewSlots);
	++swapsAhead;
	takeSwaps(ahead);
}

void settle()
{
	if(!swapsAhead) return;
	flush();
	takeSwaps(0);
}

namespace {
// From the swap to the screen. Three buffers: never more than three pictures at a time
struct Way {
	std::atomic<unsigned> aim; // set before the swap
	std::atomic<unsigned> picture, ready, refresh;
	std::atomic<bool> waited;
} ways[8];
constexpr unsigned numWays = sizeof(ways) / sizeof(ways[0]);
constexpr int longestHold = 4; // refreshes
std::atomic<unsigned> gone{}; // the last one that has come to goes()
std::atomic<Clock> began{}; // a refresh: its number, the low half of the time
unsigned givenUp; // vitaGL has not told us about it; whoever has the queue
}

void goes(unsigned picture)
{
	if(!picture) return;
	Way &way = ways[picture % numWays];
	const unsigned now = sceKernelGetProcessTimeLow(), aim = way.aim.load(std::memory_order_relaxed);
	const auto early = [=]{ return aim ? int(aim - 1 - sceDisplayGetVcount()) : 0; };
	const int refreshes = early();
	way.picture.store(picture, std::memory_order_relaxed);
	way.ready.store(now, std::memory_order_relaxed);
	way.refresh.store(refreshes > 0 && refreshes <= longestHold ? aim : sceDisplayGetVcount() + 1, std::memory_order_relaxed);
	way.waited.store(now - unsigned(began.load(std::memory_order_relaxed)) < 300, std::memory_order_relaxed); // this thread has just shown the one before it
	gone.store(picture, std::memory_order_release);
	if(leaving >= 0) sceKernelSignalSema(leaving, 1); // one is enough: it is full if nobody has looked yet
	if(refreshes <= longestHold)
		while(early() > 0) sceDisplayWaitVblankStart();
}

void shows(unsigned picture)
{
	const unsigned now = sceKernelGetProcessTimeLow(), refresh = sceDisplayGetVcount();
	Way &way = ways[picture % numWays];
	if(!picture || int(refresh - way.refresh.load(std::memory_order_relaxed)) < 0) return; // no waiting for the screen
	way.refresh.store(refresh, std::memory_order_relaxed);
	began.store(Clock(refresh) << 32 | now, std::memory_order_relaxed);
}

void awaitGoing(unsigned picture)
{
	if(!active()) return;
	const auto missing = [=]{ return int(picture - gone.load(std::memory_order_acquire)) > 0 && int(picture - givenUp) > 0; };
	if(!missing()) return;
	trace::Scope phase(trace::phase() == trace::TraceHUD ? trace::TraceHUD : trace::RenderQueueWait);
	const Clock from = sceKernelGetProcessTimeWide();
	for(unsigned waits = 5; missing(); ){
		SceUInt timeout = 100000;
		if(sceKernelWaitSema(leaving, 1, &timeout) < 0 && --waits == 0) givenUp = picture;
	}
	stats.barrierUs += since(from);
	++stats.barriers;
}

unsigned goneIn(unsigned picture, unsigned *meant)
{
	const Way &way = ways[picture % numWays];
	const bool known = int(gone.load(std::memory_order_acquire) - picture) >= 0 && way.picture.load(std::memory_order_relaxed) == picture;
	if(meant) *meant = known ? way.aim.load(std::memory_order_relaxed) : 0;
	return known ? way.refresh.load(std::memory_order_relaxed) : 0;
}

void use(bool on)
{
	if(!started || on == running) return;
	if(!on){
		call([]{}); // the worker is idle after it, and every swap has been reported
		settle();
	}
	running = on;
}

void stop()
{
	if(!started) return;
	flush();
	exiting.store(true, std::memory_order_release);
	give(work);
	pthread_join(thread, nullptr);
	running = started = false;
	threadId.store(-1, std::memory_order_relaxed);
	cleanup();
}

void countImmediate(bool queued)
{
	++(queued ? stats.immediateQueued : stats.immediateSync);
}

void takeStats(render::Stats &result)
{
	result.renderWorkUs = workUs.exchange(0, std::memory_order_relaxed);
	result.renderWaitUs = stats.capacityUs + stats.barrierUs;
	result.renderBarrierUs = stats.barrierUs;
	result.renderBarriers = stats.barriers;
	result.renderImmediateQueued = stats.immediateQueued;
	result.renderImmediateSync = stats.immediateSync;
	result.renderPackets = stats.packets;
	result.renderCapacityWaits = stats.capacityWaits;
	stats = {};
}
}

namespace revcs::draw {
StackRange stack;
bool lent;
namespace {
constexpr unsigned stackBytes = 256 * 1024;
struct Order {
	void (*run)(void *);
	void *data;
	gpu::Chunk *resources;
	unsigned fp;
} orders[2]; // the last picture of one can still be on its way to the screen when the next one comes
SceUID thread = -1, wake = -1, changed = -1;
std::atomic<bool> exiting{};
std::atomic<unsigned> begun{}, drawn{}, shown{};
unsigned handed; // game thread only
unsigned now; // drawing thread only: the number of the one that it works on

void report(std::atomic<unsigned> &count)
{
	count.store(now, std::memory_order_release);
	sceKernelSignalSema(changed, 1); // one is enough: it is full if the game thread has not looked yet
}

int worker(SceSize, void *)
{
	char bottom;
	stack.low = reinterpret_cast<unsigned long>(&bottom) - stackBytes * 3 / 4;
	stack.size = stackBytes * 3 / 4 + 256;
	for(now = 1;; now++){
		take(wake);
		if(exiting.load(std::memory_order_acquire)) return 0;
		const Order &order = orders[now & 1];
		SetFloatMode(order.fp);
		rw::gl3::VitaRunKept(order.resources);
		order.run(order.data);
		prepare();
		release();
		report(shown);
	}
}

bool wait(const std::atomic<unsigned> &count, unsigned us)
{
	if(count.load(std::memory_order_acquire) == handed) return true;
	if(us == 0) return false;
	SceUInt timeout = us;
	sceKernelWaitSema(changed, 1, &timeout);
	return count.load(std::memory_order_acquire) == handed;
}

void cleanup()
{
	closeSemaphore(wake);
	closeSemaphore(changed);
	thread = -1;
	stack.size = 0;
}
}

bool start()
{
	if(thread >= 0) return true;
	if(!gpu::active() || !trace::enabled(trace::DrawThread)) return false;
	wake = sceKernelCreateSema("reVCS draw work", 0, 0, 2, nullptr);
	changed = sceKernelCreateSema("reVCS draw done", 0, 0, 1, nullptr);
	if(wake >= 0 && changed >= 0){
		exiting.store(false, std::memory_order_relaxed);
		handed = begun = drawn = shown = 0;
		// Below the visibility worker, whose jobs the game waits for.
		thread = sceKernelCreateThread("reVCS draw", worker, 150, stackBytes, 0, SCE_KERNEL_CPU_MASK_USER_1, nullptr);
		if(thread >= 0){
			if(sceKernelStartThread(thread, 0, nullptr) >= 0){
				fprintf(stderr, "render: drawing thread on CPU1\n");
				return true;
			}
			sceKernelDeleteThread(thread);
		}
	}
	cleanup();
	fprintf(stderr, "render: drawing thread unavailable, the game thread draws\n");
	return false;
}

void stop()
{
	if(thread < 0) return;
	own();
	exiting.store(true, std::memory_order_release);
	give(wake);
	sceKernelWaitThreadEnd(thread, nullptr, nullptr);
	sceKernelDeleteThread(thread);
	cleanup();
}

bool active() { return thread >= 0 && gpu::active() && trace::enabled(trace::DrawThread); }
int id() { return thread; }

void hand(void (*run)(void *), void *data)
{
	++handed;
	orders[handed & 1] = {run, data, gpu::takeKept(), FloatMode() & fpControl};
	if(!lent) lent = gpu::keeping = true; // the thread looks at the first one
	give(wake);
}

unsigned waited, ahead = 1;

unsigned aim(unsigned refresh)
{
	const unsigned picture = rw::gl3::gVita.pictures + 1;
	gpu::ways[picture % gpu::numWays].aim.store(refresh, std::memory_order_relaxed);
	return picture;
}

bool seen(Seen *picture)
{
	static unsigned last;
	const unsigned gone = gpu::gone.load(std::memory_order_acquire);
	if(gone - last > 4) last = gone - 4; // the older ones are of no use any more
	while(last != gone){
		const gpu::Way &way = gpu::ways[++last % gpu::numWays];
		if(way.picture.load(std::memory_order_relaxed) != last) continue; // vitaGL has not told us about it
		*picture = {last, way.refresh.load(std::memory_order_relaxed), way.ready.load(std::memory_order_relaxed),
		            way.waited.load(std::memory_order_relaxed)};
		return true;
	}
	return false;
}

bool refresh(unsigned *number, unsigned long long *when)
{
	const Clock last = gpu::began.load(std::memory_order_relaxed), now = sceKernelGetProcessTimeWide();
	*number = unsigned(last >> 32);
	*when = now - (unsigned(now) - unsigned(last));
	return last != 0;
}

bool released(unsigned us) { return wait(drawn, us); }
bool finished(unsigned us) { return wait(shown, us); }
void prepare() { if(begun.load(std::memory_order_relaxed) != now) report(begun); }
bool prepared(unsigned us) { return wait(begun, us); }
void release() { if(drawn.load(std::memory_order_relaxed) != now) report(drawn); }

void takeBack()
{
	trace::Scope phase(trace::RenderQueueWait);
	while(!finished(10000)) {}
	lent = gpu::keeping = false;
	rw::gl3::VitaRunKept(gpu::takeKept());
}
}

namespace revcs::render {
int glThread() { return gpu::threadId.load(std::memory_order_relaxed); }

Stats takeStats()
{
	static unsigned before[JobCount][2];
	unsigned since[JobCount][2];
	for(unsigned i = 0; i < JobCount; ++i){
		const unsigned now[] = {jobs[i].submitted, jobs[i].missed};
		for(unsigned k = 0; k < 2; ++k){
			since[i][k] = now[k] - before[i][k];
			before[i][k] = now[k];
		}
	}
	Stats stats{since[WaterJob][0], since[WaterJob][1], since[CityJob][0], since[CityJob][1],
	            jobs[WaterJob].time.exchange(0, std::memory_order_relaxed),
	            jobs[CityJob].time.exchange(0, std::memory_order_relaxed)};
	gpu::takeStats(stats);
	return stats;
}
}
