// The passes of a card that is simulated, timed by looks a millisecond apart.
#include <cassert>
#include <cmath>
#include <cstdio>
#include <deque>
#include <random>
#include <vector>
#include "../platform/pass_timers.h"

using namespace revcs::passes;

// What the card does: vertices in order, pixels in order, those of a pass not
// before its vertices are done.
struct Card {
	struct Word { volatile unsigned *where; unsigned value; double at; };
	std::deque<Word> words;
	double vertices = 0, pixels = 0;
	void submit(double now, double vertexTime, double pixelTime, volatile unsigned *where, unsigned value)
	{
		vertices = std::fmax(vertices, now) + vertexTime;
		pixels = std::fmax(pixels, vertices) + pixelTime;
		if(!where) return;
		words.push_back({where, value, vertices});
		words.push_back({where + 1, value, pixels});
	}
	void write(double now)
	{
		for(auto &w : words) if(w.where && w.at <= now){ *w.where = w.value; w.where = nullptr; }
		while(words.size() && !words.front().where) words.pop_front();
	}
};

// Small passes much shorter than the time between two looks, a large one and a
// thread that sometimes needs longer than the card. The means have to be right.
static void means()
{
	static Timers<16> timers;
	unsigned memory[2 * 16 + 2];
	memory[0] = memory[33] = 0x1234;
	for(unsigned i = 1; i <= 32; ++i) memory[i] = i; // whatever was there
	timers.start(memory + 1);
	std::mt19937 random(5);
	auto between = [&](double a, double b){ return std::uniform_real_distribution<double>(a, b)(random); };
	Card card;
	const double pixels[] = {7000, 300, 300, 300, 1500};
	double now = 100, look = 0, before = 0, sum[5] = {}, whole = 0;
	unsigned count = 0, number = 0;
	auto looks = [&](double until){
		for(; look <= until; look += between(900, 1180)){
			card.write(look);
			timers.look([&]{ return Time(look); }, [&](const Done &d){
				assert(d.number == ++number && d.about.pass == (number - 1) % 5 && d.about.picture == (number - 1) / 5);
				assert(d.about.draws == 10 * number && d.submitted == d.began + 50);
				assert(d.vertices > d.submitted && d.vertices <= d.pixels && d.pixelsGap >= 899 && d.pixelsGap <= 1181);
				if(before) sum[d.about.pass] += d.pixels - std::fmax(before, d.vertices), ++count;
				before = d.pixels;
			});
		}
	};
	for(unsigned picture = 0; picture < 20000; ++picture){
		const double from = now;
		for(unsigned pass = 0; pass < 5; ++pass){
			timers.describe({pass, picture, 0, 10 * (picture * 5 + pass + 1)});
			timers.begins(Time(now));
			volatile unsigned *where = nullptr;
			unsigned value = 0;
			assert(timers.ends(Time(now) + 50, where, value));
			card.submit(now + 50, pass ? 20 : 900, pixels[pass], where, value);
			now += 60;
		}
		whole += now - from;
		now = std::fmax(now, card.pixels - 3000) + (picture % 3 ? 0 : between(0, 9000));
		looks(now);
	}
	looks(now + 20000);
	assert(number == 100000 && count == number - 1);
	assert(memory[0] == 0x1234 && memory[33] == 0x1234);
	for(unsigned pass = 0; pass < 5; ++pass){
		const double mean = sum[pass] / 20000;
		assert(std::fabs(mean - pixels[pass]) < 25);
	}
}

// Nobody looks for a while: passes that find no room are counted, the words of
// the others are not used again before they were read.
static void full()
{
	static Timers<4> timers;
	volatile unsigned *where = nullptr;
	unsigned value = 0, memory[8];
	assert(!timers.ends(1, where, value) && !where); // before the start
	timers.start(memory);
	for(unsigned i = 0; i < 4; ++i){
		timers.describe({i, 0, 0, 0});
		timers.begins(10 + i);
		assert(timers.ends(20 + i, where, value) && where == memory + 2*i && value == i + 1);
	}
	assert(!timers.ends(30, where, value) && !timers.ends(31, where, value));
	std::vector<Done> done;
	auto keep = [&](const Done &d){ done.push_back(d); };
	auto at = [](Time time){ return [=]{ return time; }; };
	memory[0] = memory[2] = 1; // the vertices of the first pass; the second one still has another value to come
	timers.look(at(100), keep);
	assert(done.empty());
	memory[2] = 2;
	timers.look(at(1100), keep);
	memory[1] = 1; memory[3] = 2;
	timers.look(at(2100), keep);
	assert(done.size() == 2 && done[0].number == 2 && done[1].number == 3);
	assert(done[0].vertices == 100 && done[0].verticesGap == 0 && done[1].vertices == 1100 && done[1].verticesGap == 1000);
	assert(done[0].pixels == 2100 && done[0].began == 10 && done[0].submitted == 20 && done[1].about.pass == 1);
	assert(timers.ends(40, where, value) && where == memory && value == 5);
	memory[4] = memory[5] = 3; memory[6] = memory[7] = 4;
	timers.look(at(3100), keep);
	assert(done.size() == 4 && done[3].number == 5 && done[3].vertices == 3100);
	memory[0] = memory[1] = 5;
	timers.look(at(4100), keep);
	assert(done.size() == 5 && done[4].number == 8 && done[4].about.pass == 3);
	timers.look(at(5100), keep);
	assert(done.size() == 5);
	// The writer takes the time, stands still, and finds a pass that began since: not done before it began, and marked by the pause
	assert(timers.ends(9000, where, value) && where == memory + 2 && value == 6);
	memory[2] = memory[3] = 6;
	Time clock = 6100;
	timers.look([&]{ const Time now = clock; clock += 9000; return now; }, keep);
	assert(done.size() == 6 && done[5].pixels == 15100 && done[5].pixelsGap == 10000 && done[5].vertices == 15100);
	assert(timers.ends(16000, where, value) && value == 7);
	memory[4] = memory[5] = 7;
	timers.look(at(16100), keep);
	assert(done.size() == 7 && done[6].pixelsGap == 10000);	// it may have happened right after that clock
}

int main()
{
	means();
	full();
	puts("Pass timers: means over a card in arrears, idle and stalled, order, numbers, full memory, a writer that stands still OK");
}
