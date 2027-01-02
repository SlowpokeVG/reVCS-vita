// How long the card works on each pass of a picture. vitaGL tells when a GXM
// scene begins and ends (vitagl-scenes.patch), on the thread that owns GL. The
// card itself writes two words for each: one after its vertices, one after its
// pixels. The trace writer looks at them about once a millisecond, so nobody
// waits for the card. One such time is that inexact, a mean over some hundred
// pictures is not.
#pragma once
#include <atomic>

namespace revcs::passes {
// Append only: the numbers are in trace.bin.
#define REVCS_PASSES(X) X(World) X(Copy) X(Mirror) X(Shrink) X(Blur) X(Effects) X(Screen) X(Rain) X(Final)
#define REVCS_PASS(name) name,
enum Pass : unsigned { REVCS_PASSES(REVCS_PASS) PassCount };
#undef REVCS_PASS

using Time = unsigned long long;

// What the thread that draws knows of a pass before its first draw.
struct About {
	unsigned pass, picture; // the number of the present that will show it
	unsigned size;          // width << 16 | height
	unsigned draws;         // of the whole run before this pass
};

struct Done {
	About about;
	unsigned number;        // of all passes of the run, also of those that found no room here
	Time began, submitted;  // on the thread that owns GL
	Time vertices, pixels;  // when the writer saw them done
	unsigned verticesGap, pixelsGap; // microseconds since it had looked before
};

template<unsigned Capacity>
class Timers {
	Done slots[Capacity];
	volatile unsigned *words = nullptr;	// two for each slot
	std::atomic<unsigned> head{}, tail{};
	// The thread that owns GL
	About next{}, now{};
	Time began = 0;
	unsigned number = 0;
	// The writer
	unsigned seen = 0;	// whose vertices are done
	Time last = 0;

	bool written(unsigned at, unsigned which) const { return words[at % Capacity * 2 + which] == at + 1; }
	void vertices(Time time, unsigned gap)
	{
		Done &pass = slots[seen++ % Capacity];
		pass.vertices = time;
		pass.verticesGap = gap;
	}
public:
	static constexpr unsigned wordCount = 2 * Capacity;

	void start(volatile unsigned *memory)
	{
		for(unsigned i = 0; i < wordCount; ++i) memory[i] = 0;
		words = memory;
	}
	void describe(const About &about) { next = about; }	// the pass that begins after this
	void begins(Time time) { now = next; began = time; }
	// The card has to write value to where[0] after the vertices and to where[1] after the pixels. False: no room, this pass is only counted.
	bool ends(Time time, volatile unsigned *&where, unsigned &value)
	{
		const unsigned put = head.load(std::memory_order_relaxed);
		++number;
		if(!words || put - tail.load(std::memory_order_acquire) >= Capacity) return false;
		Done &pass = slots[put % Capacity];
		pass.about = now;
		pass.number = number;
		pass.began = began;
		pass.submitted = time;
		where = words + put % Capacity * 2;
		value = put + 1;
		head.store(put + 1, std::memory_order_release);
		return true;
	}

	// By the writer. What it finds happened after the clock before its last look and before the clock after this one: it may be
	// stopped for long between the clock and the words
	template<class Clock, class Function>
	void look(Clock &&clock, Function &&done)
	{
		const Time from = clock(), before = last ? last : from;
		last = from;
		const unsigned end = head.load(std::memory_order_acquire);
		unsigned taken = tail.load(std::memory_order_relaxed), pixels = taken, all = seen;
		while(pixels != end && written(pixels, 1)) ++pixels;
		if(int(all - pixels) < 0) all = pixels;
		while(all != end && written(all, 0)) ++all;
		if(all == seen && pixels == taken) return;
		const Time time = clock();
		const unsigned gap = unsigned(time - before);
		while(seen != all) vertices(time, gap);
		for(; taken != pixels; ++taken){
			Done &pass = slots[taken % Capacity];
			pass.pixels = time;
			pass.pixelsGap = gap;
			done(static_cast<const Done &>(pass));
		}
		tail.store(taken, std::memory_order_release);
	}
};

// Ten pictures. Of the 512 words of GXM the first one belongs to vitaGL.
extern Timers<128> timers;
static_assert(Timers<128>::wordCount < 512);
void start(); // on the thread that owns GL, once vitaGL runs
}
