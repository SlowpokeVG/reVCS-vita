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
