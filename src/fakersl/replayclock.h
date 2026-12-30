// A tick is two vertical blanks of the PS2. The screen can show several
// pictures during one tick. Keep one duration for CTimer to consume.
#pragma once
#include "types.h"
#include "../skel/window.h"

struct sReplayClock {
	enum { NUM_TIMES = 64 };
	bool running, haveLength, adjust;
	double start, length, next, period;
	double times[NUM_TIMES], sum, lastTime;
	uint32 numTimes;

	sReplayClock() : running(false), haveLength(false), period(CYCLES_PER_VBLANK), sum(0), numTimes(0) {}
	void Stop() { running = haveLength = false; }
	void Begin(double now, bool fix)
	{
		const double tick = 2.0 * CYCLES_PER_VBLANK;
		adjust = fix;
		if(!running || now > next + 3.0 * tick || next > now + 6.0 * tick){
			// Menu, pause or loading. Discard the previous scene's timing.
			if(adjust){
				period = CYCLES_PER_VBLANK;
				numTimes = 0;
				sum = 0.0;
			}
			start = next = lastTime = now;
			length = tick;
			running = true;
		}
	}
	float Fraction() const { return (float)Min((next - start) / length, 1.0); }
	uint64 SleepCycles(double now) const
	{
		const double least = 4.0 * CYCLES_PER_MS;	// a screen that does not hold us up
		if(now - lastTime < least && numTimes > NUM_TIMES && period < least)
			return (uint64)(lastTime + least - now) + CYCLES_PER_MS;
		return 0;
	}
	// Return true when another picture fits into the current tick.
	bool Picture(double now)
	{
		const double tick = 2.0 * CYCLES_PER_VBLANK;
		const double time = now - lastTime;
		lastTime = now;
		if(time > 0.0 && time <= 3.0 * tick){
			double &place = times[numTimes % NUM_TIMES];
			if(numTimes >= NUM_TIMES) sum -= place;
			place = time;
			sum += time;
			numTimes++;
			if(numTimes >= (adjust ? 8u : NUM_TIMES / 2))
				period = sum / Min(numTimes, (uint32)NUM_TIMES);
		}
		next += period;
		if(adjust){
			// Smooth queue jitter by up to half a blank. When draw cost
			// changes abruptly the moving average must not accumulate
			// enough drift to look like a pause and restart the clock.
			next = Clamp(next, now - tick * 0.25, now + tick * 0.25);
			if(next < start + length && now >= start + length)
				next = now;	// already late, skip the extra interpolation
		}
		if(next < start + length)
			return true;

		start += length;
		double late = next - start;
		if(late > 2.0 * tick){	// too slow even with the longest ticks
			start = next - tick;
			late = tick;
		}
		// Keep 30 game ticks per second when the screen can sustain them.
		// Extend a tick if no picture would otherwise fall into it.
		length = Max(tick, period);
		if(late > tick * 0.98)
			length = Max(length, late + period * 0.25);
		length = Min(length, adjust ? (double)MAX_TICK_CYCLES : 60.0 * CYCLES_PER_MS);
		haveLength = true;
		return false;
	}
	void FrameTime(uint32 *cycles)
	{
		if(haveLength)
			*cycles = (uint32)length;
		haveLength = false;
	}
};

struct sScreenClock {	// when does the screen begin with a refresh?
	double zero;	// the one with the number 0
	bool known;

	sScreenClock() : zero(0.0), known(false) {}
	static double Period() { return CYCLES_PER_MS * 1001.0 / 60.0; }	// by the clock of the Vita: off by less than a millionth
	void See(double now, uint32 refresh)	// it was at this one at that moment: that began a little before
	{
		const double begins = now - refresh * Period();
		if(!known || begins < zero || begins > zero + 1.25 * Period()){	// more: it has slept
			zero = begins;
			known = true;
		}else
			zero += 1e-6 * Period();
	}
	double At(uint32 refresh) const { return zero + refresh * Period(); }
	uint32 After(double time) const	// the first one that begins then or later
	{
		const double n = (time - zero) / Period() - 1e-4;
		const uint32 before = n > 0.0 ? (uint32)n : 0;
		return before < n ? before + 1 : before;
	}
};

// The same for two threads (Replay.cpp, DrawTick): the game works out a tick
// while the one before it is shown. So the length of a tick has to be known
// before the work on it begins, and it is shown from the end of the last one on,
// or as soon as it is ready.
struct sTickClock {	// of the game thread
	bool running, haveLength;
	double end;		// of the last tick that was given away
	double length, step;	// of the one that is worked on: how long it is shown, and how much time passes in the game
	double lost;		// how far the game is behind: ticks that were not ready in time
	double begun, work, spread;	// when the work on it began; how long that usually takes, and how far off that is
	double longest, needed, stood;	// with sShowClock: the longest work lately, when the other thread wants the tick, how long the game had stood still

	sTickClock() : running(false), haveLength(false) {}
	void Stop() { running = haveLength = false; }
	// A tick is ready. When and how long is it shown?
	void Ready(double now, double *start, double *time)
	{
		const double tick = 2.0 * CYCLES_PER_VBLANK;
		if(!running || now > end + 6.0 * tick){	// menu, pause or loading
			running = true;
			length = step = tick;
			work = 0.5 * tick;
			spread = lost = 0.0;
			end = now;
		}else{
			const double took = Min(now - begun, 3.0 * tick), off = took - work;
			work += off / 8.0;
			spread += ((off < 0.0 ? -off : off) - spread) / 4.0;
			if(now > end)
				lost = Min(lost + now - end, 6.0 * tick);
		}
		*start = Max(end, now);
		*time = length;
		end = *start + length;
	}
	// It is given away. When does the work on the next one begin? Late enough that it is ready only a little before
	// it is needed: that work starts with a look at the pad
	double Begin() const { return end - work - Max(2.0 * spread, 4.0 * CYCLES_PER_MS); }
	// It begins. period: of the pictures. Each tick is to be seen
	void Next(double now, double period)
	{
		begun = now;
		length = Clamp(Max(work + 1.5 * spread, period), 2.0 * CYCLES_PER_VBLANK, (double)MAX_TICK_CYCLES);
		// The sound does not stand still when a tick comes late. Catch up a tenth faster than usual
		const double more = Min(Min(lost, length * 0.1), MAX_TICK_CYCLES - length);
		lost -= more;
		step = length + more;
		haveLength = true;
	}
	void FrameTime(uint32 *cycles)
	{
		if(haveLength)
			*cycles = (uint32)step;
		haveLength = false;
	}

	// The same with sShowClock, which decides itself when a tick is shown
	void Done(double now)	// a tick is ready
	{
		if(!running){
			running = true;
			length = step = 2.0 * sScreenClock::Period();
			work = longest = 0.5 * length;
			spread = lost = stood = 0.0;
			return;
		}
		const double took = Min(now - begun, 6.0 * sScreenClock::Period()), off = took - work;
		work += off / 8.0;
		spread += ((off < 0.0 ? -off : off) - spread) / 4.0;
		longest = Max(took, longest - 0.4 * CYCLES_PER_MS);
	}
	void Give(double now, const struct sShowClock &shown);	// to the other thread, which waits for it
	double BeginLate() const { return needed - Max(work + Max(2.0 * spread, 4.0 * CYCLES_PER_MS), Min(longest + 1.0 * CYCLES_PER_MS, work + 12.0 * CYCLES_PER_MS)); }
	void Next(double now, const struct sShowClock &shown);
};

struct sPictureClock {	// of the drawing thread, until 0.24
	enum { NUM_TIMES = 64, LEAST_TIMES = 8 };
	bool running;
	double start, length;	// of the tick
	double next, period, lastTime;	// the moment that the next picture shows, the time between two
	double times[NUM_TIMES], sum;
	uint32 numTimes;

	sPictureClock() : running(false), period(CYCLES_PER_VBLANK) {}
	void Begin(double now, double tickStart, double tickLength)
	{
		const double tick = 2.0 * CYCLES_PER_VBLANK;
		if(!running || tickStart > start + length + 6.0 * tick){
			running = true;
			period = CYCLES_PER_VBLANK;
			sum = 0.0;
			numTimes = 0;
			next = lastTime = now;
		}else
			next += tickStart - (start + length);	// it came late: the time stood still
		start = tickStart;
		length = tickLength;
		next = Clamp(next, now - tick * 0.25, now + tick * 0.25);
	}
	float Fraction() const { return (float)Clamp((next - start) / length, 0.0, 1.0); }
	bool IsLast() const { return next + period >= start + length; }	// most likely no other picture of this tick after this one
	uint64 SleepCycles(double now) const	// a screen that does not hold us up
	{
		const double least = 4.0 * CYCLES_PER_MS;
		if(now - lastTime < least && numTimes > NUM_TIMES && period < least)
			return (uint64)(lastTime + least - now) + CYCLES_PER_MS;
		return 0;
	}
	bool Picture(double now)	// one was shown. Does another one belong to this tick?
	{
		const double tick = 2.0 * CYCLES_PER_VBLANK, time = now - lastTime;
		lastTime = now;
		if(time > 0.0 && time <= 3.0 * tick){
			double &place = times[numTimes % NUM_TIMES];
			if(numTimes >= NUM_TIMES) sum -= place;
			place = time;
			sum += time;
			if(++numTimes >= LEAST_TIMES)
				period = sum / Min(numTimes, (uint32)NUM_TIMES);
		}
		next = Clamp(next + period, now - tick * 0.25, now + tick * 0.25);
		return next < start + length;
	}
};

// ----- a picture for a refresh of the screen (0.25)
// Until then a picture began when the one before the last went to the screen, was ready after 12 to 20 ms, and was seen 50 ms after its beginning.
// Now each one is drawn for a certain refresh. It begins only so long before that as pictures take at the moment, with something in reserve, and it
// shows the moment of the game at which it will be seen.

struct sShowClock {	// of the drawing thread. The game thread looks at it only while that one waits for a tick
	enum { FIRST, OTHER, KINDS };	// the first picture of a tick has more to do than the others
	sScreenClock screen;
	bool running;
	double start, end;	// of the tick, on the screen
	uint32 refresh;		// the one that the last picture was drawn for
	double usual[KINDS];	// from the beginning of a picture to the card being done
	double longest;		// lately
	double busy;		// this thread, for a picture
	double interval;	// between two pictures
	double lead;		// the last picture began so long before its refresh
	double stood;		// so long did the game stand still, all in all
	float fraction;

	sShowClock() : running(false), refresh(0), longest(1.25 * sScreenClock::Period()), busy(0.5 * sScreenClock::Period()), interval(sScreenClock::Period()), stood(0.0)
	{
		usual[FIRST] = usual[OTHER] = sScreenClock::Period();
		lead = Ahead();
	}
	void Stop() { running = false; }
	static double Margin() { return 1.0 * CYCLES_PER_MS; }
	static double Reserve() { return 8.0 * CYCLES_PER_MS; }
	double Ahead() const { return Min(longest + Reserve(), 3.0 * sScreenClock::Period()); }
	// With time to spare a picture begins late. Without, the thread goes on at once: all of its time is needed
	bool HasTime() const { return busy < 0.93 * sScreenClock::Period(); }
	uint32 Reach(double now, uint32 kind, uint32 every) const	// the first refresh for which a picture can be ready
	{
		const uint32 next = refresh + every, ready = screen.After(now + usual[kind] + Margin());
		return (int32)(ready - next) > 0 ? ready : next;
	}
	void Tick(double now, double length)	// here is one
	{
		const double period = sScreenClock::Period();
		if(!running || now > end + 12.0 * period || end > now + 12.0 * period){	// menu, pause or loading
			running = true;
			refresh = screen.After(now + usual[FIRST] + Margin()) - 1;
			end = screen.At(refresh);
		}
		start = Max(end, screen.At(refresh));	// the last picture stayed on the screen for longer than its tick is long
		stood += start - end;
		end = start + length;
	}
	double Picture(double now, uint32 kind, uint32 every)	// the next one: for which refresh, what does it show? When does it begin?
	{
		const uint32 last = refresh;
		refresh = Reach(now, kind, every);
		const double at = screen.At(refresh);
		fraction = (float)Clamp((at - start) / (end - start), 0.0, 1.0);
		interval += (Min((refresh - last) * sScreenClock::Period(), 6.0 * sScreenClock::Period()) - interval) / 16.0;
		const double begin = refresh == last + every && HasTime() ? Max(now, at - Ahead()) : now;
		lead = at - begin;
		return begin;
	}
	// It is drawn. Will the next one show the next tick?
	bool IsLast(double now, uint32 every) const { return screen.At(Reach(now, OTHER, every)) > end + 0.125 * sScreenClock::Period(); }
	// One is ready, so long after its beginning, and will be seen from that refresh on. waited: perhaps it is since long, it was not its turn on the
	// screen. more: so many were drawn after it, they come after it, too
	void Took(double time, uint32 kind, bool waited, uint32 seen, uint32 more)
	{
		if((int32)(seen + more - refresh) > 0)
			refresh = seen + more;
		time = Min(time, 4.0 * sScreenClock::Period());
		if(waited)
			time = Min(time, usual[kind]);
		usual[kind] += (time - usual[kind]) / 8.0;
		longest = Max(time, longest - 0.2 * CYCLES_PER_MS);
	}
	void Drew(double time) { busy += (Min(time, 4.0 * sScreenClock::Period()) - busy) / 16.0; }
};

inline void
sTickClock::Give(double now, const sShowClock &shown)
{
	if(shown.running && now < shown.end + 12.0 * sScreenClock::Period()){
		lost = Clamp(lost + shown.stood - stood, 0.0, 12.0 * sScreenClock::Period());
		end = Max(Max(shown.end, shown.screen.At(shown.refresh)) + length, shown.screen.At(shown.Reach(now, sShowClock::FIRST, 1)));
	}else{
		lost = 0.0;
		end = shown.screen.At(shown.screen.After(now + shown.usual[sShowClock::FIRST] + sShowClock::Margin()) - 1) + length;
	}
	stood = shown.stood;
	needed = shown.screen.At(shown.screen.After(end + 0.125 * sScreenClock::Period())) - (shown.HasTime() ? shown.Ahead() : shown.lead);
}

inline void
sTickClock::Next(double now, const sShowClock &shown)
{
	const double least = 2.0 * sScreenClock::Period(), want = Max(work + 1.5 * spread, shown.interval);
	begun = now;
	if(want <= least)	// it ends with a refresh: its last picture shows all of it
		length = shown.screen.At(shown.screen.After(end + least - 0.125 * sScreenClock::Period())) - end;
	else
		length = Min(want, (double)MAX_TICK_CYCLES);
	const double more = Min(Min(lost, length * 0.1), MAX_TICK_CYCLES - length);
	lost -= more;
	step = length + more;
	haveLength = true;
}
