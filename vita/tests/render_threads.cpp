// Use the production mailboxes and GPU packet queue with real host threads.
// Emulate only the Vita thread, semaphore and floating-point control APIs.
#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <random>
#include <thread>
#include <utility>
#include <vector>
#include "window.h"

using SceUID = int;
using SceSize = unsigned;
using SceUInt = unsigned;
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
static std::array<Semaphore, 10> semaphores;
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
static int sceKernelWaitSema(int id, int count, unsigned *timeout)
{
	Semaphore &sema = semaphores.at(id);
	std::unique_lock<std::mutex> lock(sema.mutex);
	assert(sema.open);
	const bool taken = sema.changed.wait_for(lock, std::chrono::microseconds(timeout ? *timeout : 15000000), [&]{return sema.count >= count;});
	assert(taken || timeout);
	if(!taken) return -1;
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
	assert(sema.open);
	if(sema.count + count > sema.limit) return -1;
	sema.count += count;
	sema.changed.notify_one();
	return 0;
}

// 20: visibility and water, on CPU1. 21: what may take its time, on what the others leave of CPU1 and CPU2. 22: draws the ticks, on CPU1
static std::array<std::thread, 3> threads;
static std::array<int (*)(SceSize, void *), 3> entries;
static bool allowThread = true;
static int sceKernelCreateThread(const char *, int (*fn)(SceSize, void *), int priority,
                                 unsigned, unsigned, unsigned mask, const void *)
{
	const int which = priority == 148 ? 0 : priority == 180 ? 1 : 2;
	assert(which != 2 || priority == 150);
	assert(mask == (which == 1 ? SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2 : SCE_KERNEL_CPU_MASK_USER_1));
	if(!allowThread) return -1;
	entries[which] = fn;
	return 20 + which;
}
static int sceKernelStartThread(int id, SceSize size, void *)
{
	assert(size == 0);
	threads.at(id - 20) = std::thread([id]{ core = id == 20 ? 1 : id - 18; entries[id - 20](0, nullptr); });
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

static unsigned sceKernelGetProcessTimeLow() { return unsigned(sceKernelGetProcessTimeWide()); }
static std::atomic<unsigned> blanks{1000}; // only one thread waits for them
static int sceDisplayGetVcount() { return blanks; }
static int sceDisplayWaitVblankStart() { ++blanks; return 0; }

#include "../platform/render_threads.cpp"

unsigned revcs::trace::current[revcs::trace::Sides];
bool revcs::trace::experiments[revcs::trace::ExperimentCount];
unsigned revcs::trace::hits[revcs::trace::Sides][revcs::trace::ExperimentCount];
decltype(rw::gl3::gVita) rw::gl3::gVita;
void rw::gl3::VitaRunKept(revcs::gpu::Chunk *first) { if(first) revcs::gpu::run(first); }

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

// A game that makes textures while the tick before is drawn, and sometimes draws itself. Everything has a number, and the
// GL calls have to come in the order of one thread that does it all: what a tick needs, its pictures, what it leaves behind
static std::vector<unsigned> carried, expected; // the first one on the GL worker
static void command(unsigned n) { revcs::gpu::post([n]{ carried.push_back(n); }); }
static std::atomic<bool> holdSwap{};
struct Drawing {
	unsigned number, pictures, mode;
	bool early;
	unsigned begun = 0;
};
static void drawTick(void *data)
{
	using namespace revcs;
	Drawing &t = *static_cast<Drawing *>(data);
	assert(draw::here() && core == 4 && FloatMode() == t.mode && ++t.begun == 1);
	for(unsigned i = 1; i <= t.pictures; ++i){
		command(t.number * 1000 + 500 + i);
		if(t.early && i == t.pictures) draw::release();
		gpu::post([]{
			while(holdSwap.load(std::memory_order_acquire)) std::this_thread::yield();
			gpu::swapped();
		});
		gpu::awaitSwaps(i == t.pictures ? 0 : 1);
	}
	command(t.number * 1000 + 999);
}

static void testDrawing()
{
	using namespace revcs;
	static std::array<Drawing, 4> ticks;
	unsigned number = 0, made = 0;
	std::vector<unsigned> waiting; // made for the tick that is being worked out
	const auto make = [&]{
		const unsigned n = (number + 1) * 1000 + ++made;
		std::array<unsigned, 1500> pixels;
		pixels.fill(n);
		const unsigned size = 4 * (1 + n * 7 % pixels.size());
		if(n % 3) gpu::resource([n]{ carried.push_back(n); });
		else gpu::resourceCopy([n, size](const void *data){
			for(unsigned i = 0; i < size / 4; ++i) assert(static_cast<const unsigned *>(data)[i] == n);
			carried.push_back(n);
		}, pixels.data(), size);
		pixels.fill(0);
		waiting.push_back(n);
	};
	const auto settle = [&]{ expected.insert(expected.end(), waiting.begin(), waiting.end()); waiting.clear(); };
	const auto hand = [&](unsigned pictures, bool early){
		while(!draw::released(2000)) {}
		Drawing &t = ticks[++number % ticks.size()];
		made = 0;
		t = {number, pictures, FloatMode(), early};
		draw::hand(drawTick, &t);
		assert(draw::lent && gpu::keeping && gpu::keeps() && !draw::here());
		settle();
		for(unsigned i = 1; i <= pictures; ++i) expected.push_back(number * 1000 + 500 + i);
		expected.push_back(number * 1000 + 999);
	};
	const auto own = [&]{ // the game draws
		draw::own();
		assert(!draw::lent && !gpu::keeps());
		settle();
		command(number * 1000 + 700);
		expected.push_back(number * 1000 + 700);
	};
	const auto same = [&]{ return gpu::call([&]{ return carried == expected; }); };

	// Not wanted, no worker for the GL calls, or no memory: the game thread draws
	assert(!draw::start() && !draw::active());
	assert(gpu::start());
	trace::experiments[trace::DrawThread] = false;
	assert(!draw::start() && !draw::active());
	trace::experiments[trace::DrawThread] = true;
	for(int i = 0; i < 2; ++i){
		failSema = i;
		assert(!draw::start() && !draw::active());
		failSema = -1;
	}
	allowThread = false;
	assert(!draw::start() && !draw::active());
	allowThread = true;
	draw::own();
	assert(!draw::lent && draw::start() && draw::start() && draw::active() && draw::id() == 22);

	for(unsigned i = 0; i < 1500; ++i){
		floatControl = i % 3 ? 0x01c00000 : 0;
		for(unsigned k = i * 7 % 5; k > 0; --k) make();
		if(i % 100 == 50) for(unsigned k = 0; k < 60; ++k) make(); // more than one piece of memory
		if(i % 11 == 3){
			own();
			if(i % 2){ make(); settle(); }
			if(i % 4 == 1) assert(same());
		}
		hand(1 + i % 3, i % 5 != 0);
	}
	assert(same() && !draw::lent && draw::finished(0) && draw::released(0));
	for(const Drawing &t : ticks) assert(t.begun == 1);

	// Its last picture cannot go to the screen yet: the game may hand over the next tick, but not draw
	floatControl = 0;
	holdSwap = true;
	hand(1, true);
	while(!draw::released(2000)) {}
	assert(!draw::finished(2000));
	make();
	hand(2, false);
	assert(!draw::released(2000));
	make();
	std::thread([]{ std::this_thread::sleep_for(std::chrono::milliseconds(20)); holdSwap = false; }).detach();
	own();
	assert(!holdSwap && draw::finished(0) && same());

	// The series turns it off for a while, and gives the GL calls to the game thread
	hand(2, true);
	make();
	draw::own();
	settle();
	trace::experiments[trace::DrawThread] = false;
	assert(!draw::active() && same());
	make();
	settle();
	assert(same());
	trace::experiments[trace::DrawThread] = true;
	gpu::use(false);
	assert(!draw::active());
	gpu::use(true);
	assert(draw::active());
	hand(3, true);
	make();
	settle();
	draw::stop(); // with a tick on its way and something kept for the next one
	assert(!draw::active() && !draw::lent && same());
	draw::stop();
	assert(draw::start()); // and again
	number = 0;
	hand(1, true);
	draw::stop();
	assert(same() && carried.size() > 5000);
	gpu::stop();
	trace::experiments[trace::DrawThread] = false;
	for(const auto &sema : semaphores) assert(!sema.open);
}

// The way to the screen: whoever draws is at most one picture ahead of the card, whatever it is told, and no picture is seen
// before the refresh that it was drawn for
static void testScreen()
{
	using namespace revcs;
	assert(gpu::start());
	unsigned &pictures = rw::gl3::gVita.pictures; // whoever draws
	unsigned number;
	unsigned long long began;
	assert(!draw::refresh(&number, &began));

	// vitaGL and the screen: goes(), the new picture is set, the next blank begins, shows()
	std::mutex mutex;
	std::condition_variable changed;
	std::vector<unsigned> swapped;
	bool end = false;
	std::array<unsigned, 4000> on{}; // the refresh with which each one came on the screen
	std::atomic<unsigned> idle{}; // blanks that pass before the card is done with a picture
	std::thread screen([&]{
		for(;;){
			unsigned picture;
			{
				std::unique_lock<std::mutex> lock(mutex);
				changed.wait(lock, [&]{ return end || !swapped.empty(); });
				if(swapped.empty()) return;
				picture = swapped.front();
				swapped.erase(swapped.begin());
			}
			for(unsigned i = idle; i; --i) sceDisplayWaitVblankStart();
			if(picture % 7 == 0) std::this_thread::sleep_for(std::chrono::microseconds(500));
			gpu::goes(picture);
			sceDisplayWaitVblankStart();
			on[picture] = sceDisplayGetVcount();
			gpu::shows(picture);
		}
	});
	const auto swap = [&](bool told = true){
		const unsigned picture = ++pictures;
		draw::aim(0);
		gpu::post([&, picture, told]{
			if(told){
				std::lock_guard<std::mutex> lock(mutex);
				swapped.push_back(picture);
				changed.notify_one();
			}
			gpu::swapped();
		});
		gpu::awaitSwaps(1);
		return picture;
	};
	unsigned known = 0, waited = 0, last = 0, meant;
	draw::Seen seen;
	for(unsigned n = 1; n <= 1000; ++n){
		assert(draw::aim(0) == n && swap() == n);
		gpu::awaitGoing(n - 1);
		assert(gpu::gone >= n - 1 && !gpu::givenUp);
		while(draw::seen(&seen)){
			assert(seen.picture == last + 1 && seen.refresh >= 1000 + seen.picture);
			waited += seen.waited;
			last = seen.picture;
		}
		if(n >= 4) assert(gpu::goneIn(n - 3, &meant) == 1000 + n - 3 && !meant); // one for each
		known += gpu::goneIn(n) != 0;
	}
	assert(known < 1000 && waited && waited < 1000 && last >= 999);
	gpu::awaitGoing(1000);
	assert(draw::refresh(&number, &began) && number >= 1999 && began <= sceKernelGetProcessTimeWide() && began + 1000000 > sceKernelGetProcessTimeWide());

	// Each one two blanks after the one before, some of them further away. The third one of twenty is late
	const auto quiet = [&]{ // everything is on the screen
		while(!gpu::goneIn(pictures) || on[pictures] == 0) std::this_thread::yield();
	};
	quiet();
	unsigned aim = sceDisplayGetVcount() + 3, seenLate = 0;
	for(unsigned n = 0; n < 200; ++n){
		idle = n % 20 == 2 ? 4 : 0;
		const unsigned picture = draw::aim(aim);
		assert(swap() == picture);
		quiet();
		assert(gpu::goneIn(picture, &meant) == on[picture] && meant == aim);
		assert(idle ? on[picture] > aim : on[picture] == aim);
		seenLate += on[picture] != aim;
		aim = on[picture] + 2 + n % 3;
	}
	assert(seenLate == 10);
	while(draw::seen(&seen)) last = seen.picture;
	assert(last == pictures);
	// So far away that it must be a mistake: shown at once
	draw::aim(sceDisplayGetVcount() + 40);
	const unsigned at = sceDisplayGetVcount();
	swap();
	quiet();
	assert(on[pictures] == at + 1);

	// Swaps that vitaGL does not tell about: wait half a second for the first one, then go on without it
	auto from = std::chrono::steady_clock::now();
	const auto took = [&]{
		const auto time = std::chrono::steady_clock::now() - from;
		from = std::chrono::steady_clock::now();
		return time;
	};
	const unsigned missing = swap(false);
	gpu::awaitGoing(missing);
	const auto time = took();
	assert(time > std::chrono::milliseconds(400) && time < std::chrono::seconds(3) && gpu::givenUp == missing);
	gpu::awaitGoing(missing);
	assert(took() < std::chrono::milliseconds(100) && !gpu::goneIn(missing));
	for(unsigned i = 0; i < 20; ++i){
		swap();
		gpu::awaitGoing(pictures);
		assert(gpu::gone == pictures);
	}
	assert(took() < std::chrono::milliseconds(300) && !gpu::goneIn(missing));
	while(draw::seen(&seen)) assert(seen.picture != missing);
	gpu::goes(0); // of somebody else
	gpu::shows(0);
	assert(gpu::gone == pictures);
	quiet();
	{
		std::lock_guard<std::mutex> lock(mutex);
		end = true;
		changed.notify_one();
	}
	screen.join();
	gpu::stop();
	gpu::awaitGoing(pictures + 100); // nobody to wait for
	gpu::goes(pictures + 1);
	for(const auto &sema : semaphores) assert(!sema.open);
}

// What the pictures of a tick have in common is written down once and sent again (gl3_vita.cpp, VitaTapeOpen). The worker has to get what
// it would get without that: every command once in each picture, in its turn, with what the memory of its own picture says
static void testTape()
{
	using namespace revcs;
	struct Step { unsigned number, at; bool kept; };
	struct Part { unsigned first, end, strip, endStrip; };
	static unsigned memory[2][400];
	static std::vector<std::pair<unsigned, unsigned>> got; // the worker's
	std::vector<std::pair<unsigned, unsigned>> want;
	std::vector<std::vector<Step>> units; // steps that belong together
	std::vector<Part> parts;
	std::mt19937 random(1986);
	unsigned picture = 0, number = 0, filled = 0, sent = 0, broken = 0, full = 0;
	assert(gpu::start());

	const auto begin = [&]{ // The one before the last is on the screen: its memory is free
		unsigned *m = memory[++picture & 1];
		std::fill(m, m + 400, 0);
		filled = 0;
		gpu::post([m, slow = random() % 4 == 0]{
			gpu::pictureMemory = reinterpret_cast<const char *>(m);
			if(slow) std::this_thread::sleep_for(std::chrono::microseconds(300)); // meanwhile the next one is made
		});
	};
	const auto fill = [&](unsigned end){ for(; filled < end; ++filled) memory[picture & 1][filled] = picture * 1000 + filled; };
	const auto send = [&](const Step &s){
		const auto pack = [&](auto rest){
			rest.fill(s.number & 255);
			const auto task = [n = s.number, at = s.at, rest]{
				for(auto c : rest) assert(c == (n & 255));
				got.emplace_back(n, reinterpret_cast<const unsigned *>(gpu::pictureMemory)[at]);
			};
			if(s.kept) gpu::postKept(task);
			else gpu::post(task);
		};
		fill(s.at + 1);
		if(s.number % 5 == 0) pack(std::array<unsigned char, 180>{});
		else if(s.number % 5 < 3) pack(std::array<unsigned char, 61>{});
		else pack(std::array<unsigned char, 4>{});
	};
	const auto show = [&]{
		gpu::post([]{ gpu::swapped(); });
		gpu::awaitSwaps(1);
	};
	const auto expect = [&](unsigned first, unsigned end){
		for(unsigned u = first; u < end; ++u) for(auto &s : units[u]) want.emplace_back(s.number, picture * 1000 + s.at);
	};
	for(unsigned tick = 0; tick < 240; ++tick){
		trace::experiments[trace::WarmQueue] = tick % 3;
		trace::experiments[trace::DeepQueue] = tick % 5;
		floatControl = tick % 4 ? 0x01c00000 : 0;
		unsigned places = 0;
		units.assign(tick % 40 == 7 ? 4000 : random() % 200, {});
		for(auto &unit : units) for(unsigned k = 1 + random() % 6; k; --k){
			if(!places || (places < 400 && random() % 8 == 0)) ++places;
			unit.push_back({++number, random() % 4 ? places - 1 : unsigned(random() % places), random() % 256 != 0});
		}

		gpu::tapeStart();
		begin();
		parts.clear();
		bool open = false;
		Part part{};
		gpu::TapeMark end{};
		const auto close = [&]{
			gpu::tapeClose();
			gpu::tapeCut(end);
			part.endStrip = gpu::tapeStrips();
			if(part.end > part.first) parts.push_back(part);
			open = false;
		};
		for(unsigned u = 0; u < units.size(); ++u){
			if(!open && random() % 4){
				open = gpu::tapeOpen();
				full += !open;
				part = {u, u, gpu::tapeStrips(), 0};
				if(open) end = gpu::tapeUnit();
			}
			for(auto &s : units[u]){
				gpu::tapeNeedsNow = std::max(filled, s.at + 1);
				send(s);
			}
			if(!open) continue;
			if(gpu::tapeIsOpen()){
				end = gpu::tapeUnit();
				part.end = u + 1;
				if(random() % 64 == 0) close();
			}else{ // a step that is not for the tape, or no room: this unit is not on it
				++broken;
				close();
			}
		}
		if(open) close();
		expect(0, units.size());
		show();

		for(unsigned more = random() % 4; more; --more){ // the next pictures
			begin();
			for(unsigned u = 0, k = 0; u < units.size(); ){
				if(k < parts.size() && parts[k].first == u){
					const Part &p = parts[k++];
					if(random() % 16){
						for(unsigned i = p.strip; i < p.endStrip; ++i){
							fill(gpu::tapeNeeds(i));
							gpu::tapeSend(i);
						}
						expect(p.first, p.end);
						u = p.end;
						++sent;
						continue;
					}
				} // or it does not fit: as before
				for(auto &s : units[u]) send(s);
				expect(u, u + 1);
				++u;
			}
			show();
		}
		if(tick % 8 == 0) assert(gpu::call([&]{ return got == want; }));
	}
	assert(gpu::call([&]{ return got == want; }) && sent > 200 && broken > 100 && full > 0);

	// While the worker keeps up all packets lie in one place, and in turn in all of them without the switch
	for(const bool warm : {true, false}){
		trace::experiments[trace::WarmQueue] = warm;
		for(unsigned i = 0; i < 2 * gpu::maxSlots; ++i) gpu::call([]{});
		for(unsigned i = 0; i < gpu::maxSlots; ++i) assert(gpu::order[i] == (warm ? 0 : i));
	}
	trace::experiments[trace::DeepQueue] = false;
	floatControl = 0;
	gpu::stop();
	for(const auto &sema : semaphores) assert(!sema.open);
	printf("tape: %zu commands, %u parts sent again, %u of them ended by something else, %u times no room\n", got.size(), sent, broken, full);
}

int main()
{
	using namespace revcs;
	testBackground();
	testDrawing();
	testTape();
	testScreen();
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
	assert(gpu::start());
	// How many packets can wait for the worker. Turned between two pictures, also while the worker is still busy
	releaseSwap = true;
	for(const bool deep : {true, false, true, false, false, true, true}){
		trace::experiments[trace::DeepQueue] = deep;
		gpu::post(swap);
		gpu::awaitSwaps(deep);
		gpu::call([]{});
		const int slots = deep ? 32 : 4;
		assert(semaphores[gpu::space].count == slots);
		std::atomic<bool> go{};
		unsigned order = 0;
		render::takeStats();
		for(int i = 0; i < slots; ++i){
			gpu::post([&go, &order, i]{
				while(!go.load(std::memory_order_acquire)) std::this_thread::yield();
				assert(order++ == unsigned(i));
			});
			gpu::flush();
		}
		assert(semaphores[gpu::space].count == 0 && render::takeStats().renderCapacityWaits == 0);
		go = true;
		assert(gpu::call([&]{return order;}) == unsigned(slots));
	}
	render::takeStats();
	unsigned serial = 0;
	for(unsigned i = 0; i < 256; ++i){
		gpu::post([&serial, i]{ assert(core == 2 && serial++ == i); });
		gpu::flush();
	}
	assert(gpu::call([&]{return serial;}) == 256);
	assert(render::takeStats().renderPackets == 257);
	gpu::stop();
	for(const auto &sema : semaphores) assert(!sema.open);
	puts("Render threads: overlap, bounded packet wrap, captured data, barriers, swaps ahead, changes of the owner, drain, startup fallback, the orders in the background, the drawing thread and its way to the screen OK");
}
