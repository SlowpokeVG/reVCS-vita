#pragma once
#include "hud_functions.h"
#include "hud_resources.h"
#include <algorithm>

namespace revcs::trace::hud {
enum Page : unsigned { Hidden, Compact, Graph, Cpu, Gpu, Memory, Hot, World, PageCount };
inline Page next(Page p) { return Page((p+1) % PageCount); }
inline unsigned resources(Page p)
{
	if(p == Cpu || p == Gpu) return ResourceClocks;
	if(p == Memory) return ResourceMemory;
	if(p == World) return ResourceWorld;
	return 0;
}

// This is a copy of the writer's observations, never a second sampler.
struct SystemWindow {
	unsigned period, clocks[7], audio, late, samples[PhaseCount];

	unsigned load(unsigned i) const
	{
		if(!period || clocks[i] == ~0u) return ~0u;
		const unsigned pct = unsigned((100ull * std::min(period, clocks[i]) + period/2) / period);
		return i < 4 ? pct : 100 - pct;
	}
};

struct Ranking {
	static constexpr unsigned rows = 7;
	unsigned total = 0, count = 0, id[rows]{};

	explicit Ranking(const unsigned *bins)
	{
		for(unsigned i = 0; i < PhaseCount; ++i){
			if(i == TraceHUD || !bins[i]) continue;
			total += bins[i];
			unsigned j = count;
			while(j && bins[id[j-1]] < bins[i]){
				if(j < rows) id[j] = id[j-1];
				--j;
			}
			if(j < rows) id[j] = i;
			if(count < rows) ++count;
		}
	}
};

struct History {
	static constexpr unsigned length = 120;
	unsigned us[length]{}, head = 0, size = 0;

	void add(unsigned duration)
	{
		if(!duration) return;
		us[head] = duration;
		head = (head+1) % length;
		if(size < length) ++size;
	}

	unsigned at(unsigned i) const { return us[(head + length - size + i) % length]; }

	struct Summary { unsigned avg, p95, peak, slow; };
	Summary summary() const
	{
		if(!size) return {};
		unsigned copy[length], slow = 0;
		unsigned long long sum = 0;
		for(unsigned i = 0; i < size; ++i){
			copy[i] = us[i];
			sum += us[i];
			slow += us[i] > 33367; // two 59.94 Hz intervals
		}
		std::sort(copy, copy+size);
		return {unsigned(sum/size), copy[(95*size-1)/100], copy[size-1], slow};
	}
};

// Per-present means over a completed game-thread window, including interpolated
// pictures. Stage timers can nest. Do not add them to estimate total CPU time.
struct Frames {
	unsigned count, duration, ticks, stage[StageCount], swap, sleep, hudUs, hudMax;
	unsigned calls, direct, indices, targets, shaders, setup, issue;
	Stops io;
	unsigned avg(unsigned us) const { return count ? us / count : 0; }
	unsigned tps() const { return duration ? unsigned((1000000ull*ticks + duration/2)/duration) : 0; }
};

struct State {
	Page page = Hidden;
	bool failed = false, sampling = false, timers = false;
	unsigned dropped = 0, marks = 0, fps = 0, vb = 0, picture = 0, centis = 0;
	unsigned world = 0, display = 0, elements = 0;
	unsigned meshes = 0, meshBytes = 0, textures = 0, textureBytes = 0, shaders = 0;
	History history;
	SystemWindow system{};
	Resources mem;
	Frames window{}, pending{};

	// Only enabled on the detailed pages. Clear unfinished windows when
	// leaving them so a hidden interval cannot leak into the next sample.
	void pageTo(Page to)
	{
		page = to;
		if(to < Graph){
			pending = window = {};
			history.size = history.head = 0;
		}
	}

	void add(unsigned duration, unsigned tickDelta, const unsigned *times, unsigned swap,
	         unsigned sleep, unsigned cost, unsigned draws, unsigned fast, unsigned n,
	         unsigned targets, unsigned compiled, const unsigned *draw, const Stops &stops)
	{
		if(!duration) return;
		history.add(duration);
		auto &f = pending;
		++f.count;
		f.duration += duration;
		f.ticks += tickDelta;
		for(unsigned i = 0; i < StageCount; ++i) f.stage[i] += times[i];
		f.swap += swap;
		f.sleep += sleep;
		f.hudUs += cost;
		f.hudMax = std::max(cost, f.hudMax);
		f.calls += draws;
		f.direct += fast;
		f.indices += n;
		f.targets += targets;
		f.shaders += compiled;
		f.setup += draw[0] + draw[2];
		f.issue += draw[1] + draw[3];
		f.io.reads += stops.reads;
		f.io.disc += stops.disc;
		f.io.sound += stops.sound;
		f.io.models += stops.models;
		f.io.textures += stops.textures;
		if(f.duration >= 1000000){
			window = f;
			f = {};
		}
	}
};
}
