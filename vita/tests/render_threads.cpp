// Use the production mailboxes and GPU packet queue with real host threads.
// Emulate only the Vita thread, semaphore and floating-point control APIs.
#include <array>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>
#include "window.h"

using SceUID = int;
using SceSize = unsigned;
constexpr unsigned SCE_KERNEL_CPU_MASK_USER_1 = 0x20000, SCE_KERNEL_CPU_MASK_USER_2 = 0x40000;
static thread_local unsigned core, floatControl;
static unsigned TestFloatMode() { return floatControl; }
static void TestSetFloatMode(unsigned mode) { floatControl = mode; }
#define FloatMode TestFloatMode
#define SetFloatMode TestSetFloatMode

struct Semaphore {
	std::mutex mutex;
	std::condition_variable changed;
	int count, limit;
	bool open;
};
static std::array<Semaphore, 7> semaphores;
static bool allowCore2 = true, allowRenderPriority = true;
static int failSema = -1;

static int sceKernelCreateSema(const char *, unsigned, int count, int limit, const void *)
{
	if(failSema == 0) return -1;
	if(failSema > 0) --failSema;
	for(unsigned i = 0; i < semaphores.size(); ++i){
		auto &sema = semaphores[i];
		if(sema.open) continue;
		sema.count = count;
		sema.limit = limit;
		sema.open = true;
		return i;
	}
	return -1;
}
static int sceKernelDeleteSema(int id)
{
	assert(semaphores.at(id).open);
	semaphores[id].open = false;
	return 0;
}
static int sceKernelWaitSema(int id, int count, void *)
{
	Semaphore &sema = semaphores.at(id);
	std::unique_lock<std::mutex> lock(sema.mutex);
	assert(sema.open);
	assert(sema.changed.wait_for(lock, std::chrono::seconds(15), [&]{return sema.count >= count;}));
	sema.count -= count;
	return 0;
}
static int sceKernelPollSema(int id, int count)
{
	Semaphore &sema = semaphores.at(id);
	std::lock_guard<std::mutex> lock(sema.mutex);
	assert(sema.open);
	if(sema.count < count) return -1;
	sema.count -= count;
	return 0;
}
static int sceKernelSignalSema(int id, int count)
{
	Semaphore &sema = semaphores.at(id);
	std::lock_guard<std::mutex> lock(sema.mutex);
	assert(sema.open && sema.count + count <= sema.limit);
	sema.count += count;
	sema.changed.notify_one();
	return 0;
}

// 20: visibility and water, on CPU1. 21: what may take its time, on what the others leave of CPU1 and CPU2
static std::array<std::thread, 2> threads;
static std::array<int (*)(SceSize, void *), 2> entries;
static bool allowThread = true;
static int sceKernelCreateThread(const char *, int (*fn)(SceSize, void *), int priority,
                                 unsigned, unsigned, unsigned mask, const void *)
{
	const bool background = priority == 180;
	assert(background ? mask == (SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2) :
	                    priority == 148 && mask == SCE_KERNEL_CPU_MASK_USER_1);
	if(!allowThread) return -1;
	entries[background] = fn;
	return 20 + background;
}
static int sceKernelStartThread(int id, SceSize size, void *)
{
	assert(size == 0);
	threads.at(id - 20) = std::thread([id]{ core = id == 20 ? 1 : 3; entries[id - 20](0, nullptr); });
	return 0;
}
static void sceKernelWaitThreadEnd(int id, void *, void *) { threads.at(id - 20).join(); }
static void sceKernelDeleteThread(int id) { assert(!threads.at(id - 20).joinable()); }
static int sceKernelChangeThreadCpuAffinityMask(int, unsigned mask)
{
	assert(mask == SCE_KERNEL_CPU_MASK_USER_2);
	core = 2;
	return allowCore2 ? 0 : -1;
}
static int sceKernelGetThreadId() { return 40 + core; }
static int sceKernelChangeThreadPriority(int, int priority)
{
	assert(core == 2 && priority == 142);
	return allowRenderPriority ? 0 : -1;
}
static unsigned long long sceKernelGetProcessTimeWide()
{
	return std::chrono::duration_cast<std::chrono::microseconds>(
	    std::chrono::steady_clock::now().time_since_epoch()).count();
}

#include "../platform/render_threads.cpp"

unsigned revcs::trace::current;
bool revcs::trace::experiments[revcs::trace::ExperimentCount];
unsigned revcs::trace::hits[revcs::trace::ExperimentCount];

static std::atomic<bool> releaseWater{};
static unsigned waterValue, cityValue;
static void water()
{
	assert(core == 1 && FloatMode() == 0x01c00000);
	while(!releaseWater.load(std::memory_order_acquire)) std::this_thread::yield();
	waterValue = 9001;
}
static void city()
{
	assert(core == 1 && FloatMode() == 0);
	cityValue = 123;
}

// The orders of a sector: carried out one after the other, taken back in the same
// order, with the rounding mode of the thread that gave them
struct Order : revcs::background::Task { unsigned number, result, mode, core; };
static std::atomic<unsigned> allowed{};
static void carryOut(revcs::background::Task &task)
{
	Order &order = static_cast<Order &>(task);
	while(allowed.load(std::memory_order_acquire) <= order.number) std::this_thread::yield();
	order.result = order.number * 7 + 1;
	order.mode = FloatMode();
	order.core = core;
}

static void testBackground()
{
	using namespace revcs;
	static std::array<Order, background::capacity> orders;
	for(unsigned i = 0; i < orders.size(); ++i) orders[i] = {{carryOut, 0}, i, 0, 0, 9};
	unsigned posted = 0, collected = 0;
	const auto post = [&](unsigned mode){
		Order &order = orders[posted % orders.size()];
		order.number = posted++;
		order.result = 0;
		floatControl = mode;
		background::post(order);
		assert(FloatMode() == mode);
	};
	const auto collect = [&](bool wait, unsigned on){
		const Order *order = static_cast<const Order *>(background::collect(wait));
		if(!order) return false;
		assert(order->number == collected && order->result == collected * 7 + 1 && order->core == on);
		assert(order->mode == (order->number % 3 ? 0x01c00000u : 0u));
		collected++;
		return true;
	};
	const auto modeOf = [&]{ return posted % 3 ? 0x01c00000u : 0u; };

	// The switch is off, or there is no memory for the thread: done at once
	trace::experiments[trace::BackgroundPrep] = false;
	background::start();
	assert(!background::active() && !background::collect(true));
	allowed = ~0u;
	for(unsigned i = 0; i < 100; ++i){
		post(modeOf());
		post(modeOf());
		assert(collect(false, 0) && collect(true, 0) && !collect(false, 0) && !collect(true, 0));
	}
	trace::experiments[trace::BackgroundPrep] = true;
	allowThread = false;
	background::start();
	assert(!background::active());
	allowThread = true;
	for(int i = 0; i < 2; ++i){
		failSema = i;
		background::start();
		failSema = -1;
		assert(!background::active());
		for(const auto &sema : semaphores) assert(!sema.open);
	}

	posted = collected = 0;
	allowed = 0;
	background::start();
	background::start(); // once is enough
	assert(background::active() && !background::collect(true) && !background::collect(false));
	while(posted < background::capacity) post(modeOf());
	std::this_thread::sleep_for(std::chrono::milliseconds(5));
	assert(!collect(false, 3)); // not done yet: does not wait
	allowed = 3;
	while(collected < 3) collect(false, 3);
	assert(!collect(false, 3));
	allowed = ~0u;
	for(unsigned i = 0; i < 3000; ++i){
		if(i % 5 || posted == collected) assert(posted == collected || collect(true, 3));
		else collect(false, 3);
		for(unsigned k = i % 4; k-- > 0 && posted - collected < background::capacity;) post(modeOf());
	}
	while(collect(true, 3));
	assert(collected == posted && background::takeTime() > 0);
	for(unsigned i = 0; i < 40; ++i) post(modeOf());
	background::stop(); // with work left: what was begun is ended, the rest is forgotten
	assert(!background::active() && !background::collect(true));
	background::stop();
	posted = collected = 0;
	background::start(); // and again
	assert(background::active());
	post(modeOf());
	assert(collect(true, 3) && !collect(true, 3));
	background::stop();
	for(const auto &sema : semaphores) assert(!sema.open);
	floatControl = 0;
}

int main()
{
	using namespace revcs;
	testBackground();
	assert(!gpu::active());
	assert(gpu::call([]{return core;}) == 0);

	trace::experiments[trace::ParallelWater] = true;
	trace::experiments[trace::ParallelCity] = true;
	render::start();
	assert(render::reusable(render::WaterJob) && !render::ready(render::WaterJob));
	floatControl = 0x01c00000;
	render::prepare(render::WaterJob, water);
	floatControl = 0;
	render::prepare(render::CityJob, city);
	assert(!render::reusable(render::WaterJob) && !render::ready(render::CityJob));
	render::late(render::WaterJob);
	assert(gpu::start());
	assert(gpu::call([]{ return core; }) == 2);
	releaseWater.store(true, std::memory_order_release);
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	while(!render::ready(render::WaterJob) || !render::ready(render::CityJob)){
		assert(std::chrono::steady_clock::now() < deadline);
		std::this_thread::yield();
	}
	assert(waterValue == 9001 && cityValue == 123);

	// Client geometry and indices come from separate transient buffers. The
	// producer may reuse both while the worker still has the draw queued.
	std::array<float, 4> vertices{1.0f, 2.0f, 3.0f, 4.0f};
	std::array<unsigned short, 3> indices{2, 3, 1};
	bool drew = false;
	gpu::postWithData([&drew](const void *payload){
		std::array<float, 4> verts;
		std::array<unsigned short, 3> elements;
		std::memcpy(verts.data(), payload, sizeof(verts));
		std::memcpy(elements.data(), static_cast<const char *>(payload) + sizeof(verts), sizeof(elements));
		assert((verts == std::array<float, 4>{1.0f, 2.0f, 3.0f, 4.0f}));
		assert((elements == std::array<unsigned short, 3>{2, 3, 1}));
		drew = true;
	}, sizeof(vertices) + sizeof(indices), [&](char *payload){
		std::memcpy(payload, vertices.data(), sizeof(vertices));
		std::memcpy(payload + sizeof(vertices), indices.data(), sizeof(indices));
	});
	gpu::countImmediate(true);
	vertices.fill(0.0f);
	indices.fill(0);
	gpu::call([&]{ assert(drew); });
	gpu::countImmediate(false);

	// Wrap the two slots repeatedly, preserving GL state and copied uniform
	// bytes even when the producer overwrites its source immediately.
	unsigned commands = 0, submitted = 0;
	for(unsigned i = 0; i < 2200; ++i){
		floatControl = i < 1100 ? 0x01c00000 : 0;
		const unsigned fp = floatControl, sequence = submitted++;
		gpu::post([&commands, sequence, fp]{ assert(core == 2 && FloatMode() == fp); assert(commands++ == sequence); });
		if(i % 17 == 0){
			std::array<unsigned char, 997> bytes{};
			bytes.fill(i & 255);
			const unsigned sequence = submitted++;
			gpu::postCopy([&commands, sequence, i](const void *ptr){
				const auto *data = static_cast<const unsigned char *>(ptr);
				for(unsigned j = 0; j < 997; ++j) assert(data[j] == (i & 255));
				assert(commands++ == sequence);
			}, bytes.data(), bytes.size());
			bytes.fill(0xaa);
		}
		if(i % 71 == 0) assert(gpu::call([&]{return commands;}) == submitted);
	}
	assert(gpu::call([&]{return commands;}) == submitted);
	const auto stats = render::takeStats();
	assert(stats.waterJobs == 1 && stats.cityJobs == 1 && stats.waterLate == 1 && stats.cityLate == 0);
	assert(stats.renderWorkUs > 0 && stats.renderWaitUs > 0);
	assert(stats.renderWaitUs >= stats.renderBarrierUs && stats.renderBarriers > 1);
	assert(stats.renderImmediateQueued == 1 && stats.renderImmediateSync == 1);
	assert(stats.renderPackets > stats.renderBarriers && stats.renderCapacityWaits <= stats.renderPackets);
	const auto cleared = render::takeStats();
	assert(cleared.cityJobs == 0 && cleared.renderBarriers == 0 && cleared.renderImmediateQueued == 0);

	// The swap is an ordinary command. One may be outstanding: the producer
	// goes on while the owner still presents, and stops at the second.
	std::atomic<unsigned> presents{};
	std::atomic<bool> releaseSwap{};
	const auto swap = [&presents, &releaseSwap]{
		while(!releaseSwap.load(std::memory_order_acquire)) std::this_thread::yield();
		presents.fetch_add(1, std::memory_order_release);
		gpu::swapped();
	};
	gpu::post(swap);
	gpu::awaitSwaps(1);
	assert(presents == 0);
	releaseSwap = true;
	gpu::post(swap);
	gpu::awaitSwaps(1);
	assert(presents >= 1);
	for(unsigned i = 0; i < 300; ++i){
		gpu::post(swap);
		gpu::awaitSwaps(1);
		assert(presents >= i + 2);
	}
	gpu::post(swap); // as when the option is turned off: nothing outstanding
	gpu::awaitSwaps(0);
	assert(presents == 303);
	gpu::post(swap);
	gpu::awaitSwaps(0);
	assert(presents == 304);

	// A series gives the GL calls to the game thread for a few pictures. The
	// worker has finished everything by then, also the swap that ran ahead.
	assert(render::glThread() == 42);
	gpu::post(swap);
	gpu::awaitSwaps(1);
	gpu::post([&]{ ++commands; });
	gpu::use(false);
	assert(!gpu::active() && presents == 305 && commands == submitted + 1);
	gpu::post([&]{ assert(core == 0); ++commands; });
	gpu::awaitSwaps(1);
	gpu::use(false);
	assert(commands == submitted + 2 && gpu::call([]{return core;}) == 0);
	gpu::use(true);
	assert(gpu::active() && gpu::call([]{return core;}) == 2);
	for(unsigned i = 0; i < 400; ++i){
		const unsigned before = commands;
		gpu::use(i & 1);
		gpu::post([&commands, before, i]{ assert(core == (i & 1 ? 2 : 0) && commands++ == before); });
		if(gpu::active()){
			gpu::post(swap);
			gpu::awaitSwaps(i & 2 ? 1 : 0);
		}
		gpu::use(false);
		assert(commands == before + 1);
	}
	assert(presents == 505);
	gpu::use(true);
	gpu::post([&]{ ++commands; });
	gpu::stop();
	assert(commands == submitted + 403 && !gpu::active() && render::glThread() == -1);
	gpu::use(true); // there is no worker any more
	assert(!gpu::active());
	gpu::awaitSwaps(1);
	assert(gpu::start());
	gpu::use(false);
	gpu::stop(); // also while the game thread draws
	assert(!gpu::active());
	render::stop();
	assert(!render::reusable(render::WaterJob));

	// A partial setup or a denied affinity leaves all entry points usable inline.
	failSema = 1;
	assert(!gpu::start());
	failSema = -1;
	allowCore2 = false;
	assert(!gpu::start() && gpu::call([]{return core;}) == 0);
	allowCore2 = true;
	allowRenderPriority = false;
	assert(!gpu::start() && gpu::call([]{return core;}) == 0);
	allowRenderPriority = true;
	trace::experiments[trace::DeepQueue] = true;
	assert(gpu::start());
	assert(semaphores[gpu::space].limit == 4);
	unsigned serial = 0;
	for(unsigned i = 0; i < 256; ++i){
		gpu::post([&serial, i]{ assert(core == 2 && serial++ == i); });
		gpu::flush();
	}
	assert(gpu::call([&]{return serial;}) == 256);
	assert(render::takeStats().renderPackets == 257);
	gpu::stop();
	for(const auto &sema : semaphores) assert(!sema.open);
	puts("Render threads: overlap, bounded packet wrap, captured data, barriers, swaps ahead, changes of the owner, drain, startup fallback and the orders in the background OK");
}
