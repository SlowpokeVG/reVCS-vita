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
};

struct sPictureClock {	// of the drawing thread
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
