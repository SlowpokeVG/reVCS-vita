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
constexpr unsigned maxSlots = 4, bytesPerSlot = 32 * 1024, flushAt = 8 * 1024, maxSwapsAhead = 1;
unsigned slotMask; // capacity is a power of two, fixed before the worker starts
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

void execute(const char *bytes, unsigned size)
{
	for(unsigned offset = 0; offset < size; ){
		const auto *record = reinterpret_cast<const Record *>(bytes + offset);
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
		Slot &slot = slots[read & slotMask];
		const Clock from = sceKernelGetProcessTimeWide();
		SetFloatMode(slot.fp);
		execute(slot.bytes, slot.size);
		workUs.fetch_add(since(from), std::memory_order_relaxed);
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
	const unsigned slotCount = trace::enabled(trace::DeepQueue) ? maxSlots : 2;
	slotMask = slotCount - 1;
	work = sceKernelCreateSema("reVCS GPU work", 0, 0, slotCount + 1, nullptr);
	space = sceKernelCreateSema("reVCS GPU space", 0, slotCount, slotCount, nullptr);
	barrier = sceKernelCreateSema("reVCS GPU barrier", 0, 0, 1, nullptr);
	swaps = sceKernelCreateSema("reVCS GPU swaps", 0, 0, maxSwapsAhead + 1, nullptr);
	leaving = sceKernelCreateSema("reVCS screen", 0, 0, 1, nullptr);
	if(work >= 0 && space >= 0 && barrier >= 0 && swaps >= 0 && leaving >= 0){
		next = used = acknowledged = swapsAhead = 0;
		stats = {};
		editing = false;
		published = consumed = signalled = workUs = 0;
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
	Slot &slot = slots[next & slotMask];
	slot.size = used;
	slot.fp = fp;
	++stats.packets;
	published.store(++next, std::memory_order_release);
	give(work);
	used = 0;
	editing = false;
}

void *reserve(void (*execute)(const void *), unsigned bytes)
{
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
		editing = true;
		fp = mode;
	}
	char *record = slots[next & slotMask].bytes + used;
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

void awaitSwaps(unsigned ahead)
{
	if(!active()) return;
	flush();
	++swapsAhead;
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

namespace {
constexpr unsigned numBlanks = 8;
std::atomic<unsigned> gone{}, blanks[numBlanks]{};
unsigned lost; // swaps that vitaGL has not told us about; whoever has the queue
}

void goes(unsigned blank)
{
	const unsigned n = gone.load(std::memory_order_relaxed) + 1;
	blanks[n % numBlanks].store(blank, std::memory_order_relaxed);
	gone.store(n, std::memory_order_release);
	if(leaving >= 0) sceKernelSignalSema(leaving, 1); // one is enough: it is full if nobody has looked yet
}

void awaitGoing(unsigned pictures)
{
	if(!active()) return;
	const auto missing = [=]{ return int(pictures - gone.load(std::memory_order_acquire) - lost); };
	if(missing() < -1) lost += missing() + 1; // only one more was swapped
	if(missing() <= 0) return;
	trace::Scope phase(trace::phase() == trace::TraceHUD ? trace::TraceHUD : trace::RenderQueueWait);
	const Clock from = sceKernelGetProcessTimeWide();
	for(unsigned waits = 5; missing() > 0; ){
		SceUInt timeout = 100000;
		if(sceKernelWaitSema(leaving, 1, &timeout) < 0 && --waits == 0) lost += missing();
	}
	stats.barrierUs += since(from);
	++stats.barriers;
}

unsigned goneIn(unsigned picture)
{
	const unsigned n = gone.load(std::memory_order_acquire) + lost - picture;
	return n < numBlanks - 1 ? blanks[(picture - lost) % numBlanks].load(std::memory_order_relaxed) : 0;
}

void use(bool on)
{
	if(!started || on == running) return;
	if(!on){
		call([]{}); // the worker is idle after it, and every swap has been reported
		for(; swapsAhead; --swapsAhead) take(swaps);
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
std::atomic<unsigned> drawn{}, shown{};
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
		release();
		report(shown);
	}
}

bool wait(const std::atomic<unsigned> &count, unsigned us)
{
	if(count.load(std::memory_order_acquire) == handed) return true;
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
		handed = drawn = shown = 0;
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

bool released(unsigned us) { return wait(drawn, us); }
bool finished(unsigned us) { return wait(shown, us); }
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
