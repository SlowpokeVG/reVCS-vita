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
	bool running, haveLength, anew;
	double end;		// of the last tick that was given away
	double length, step;	// of the one that is worked on: how long it is shown, and how much time passes in the game
	double lost;		// how far the game is behind: ticks that were not ready in time
	double begun, work, spread;	// when the work on it began; how long that usually takes, and how far off that is
	double ready, longest, needed, stood;	// with sShowClock: when the tick was ready, the longest work lately, when the other thread wants the tick, how
						// long the game had stood still
	enum { LATELY = 5, EACH = 32 };
	double lately[LATELY];	// the longest work of every EACH ticks: five seconds are remembered. In a ride one tick of thirty is ten milliseconds longer than the others (houses, models). Until
	uint32 numTicks;	// 0.53 that was forgotten after a second, and the next one came too late
	double handing;		// what comes after Done and before Next, without waiting. Until 0.36 nobody knew of it

	sTickClock() : running(false), haveLength(false), anew(false), ready(0.0), numTicks(0), handing(0.0) {}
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
		ready = now;
		if(!running){	// after a menu, a pause or loading
			running = true;
			length = step = 2.0 * sScreenClock::Period();
			work = longest = 0.5 * length;
			spread = 0.0;
			for(int32 i = 0; i < LATELY; i++) lately[i] = 0.0;
			return;
		}
		const double took = Min(now - begun, 6.0 * sScreenClock::Period()), off = took - work;
		numTicks++;
		double &these = lately[numTicks / EACH % LATELY];
		if(numTicks % EACH == 0) these = 0.0;
		these = Max(these, took);
		work += off / 8.0;
		spread += ((off < 0.0 ? -off : off) - spread) / 4.0;
		longest = 0.0;
		for(int32 i = 0; i < LATELY; i++) longest = Max(longest, lately[i]);
	}
	void Give(double now, const struct sShowClock &shown);	// to the other thread, which waits for it
	void Handed(double time) { handing += (time - handing) / 8.0; }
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
	double usual[KINDS], spread[KINDS];	// from the beginning of a picture to the card being done; how far off that is
	uint32 alone;		// so many ticks had a single picture
	double longest;		// lately
	double lately[KINDS][3];	// the last ones, as in usual
	uint32 numLately[KINDS];
	double busy;		// this thread, for a picture
	double own[KINDS];	// for one of these
	double interval;	// between two pictures. single: as long as it would be if the game were always in time
	double apart;		// single: as long as it is
	double lead;		// the last picture began so long before its refresh
	double stood;		// so long did the game stand still, all in all
	float fraction;
	bool single;		// one picture for each tick, of its end (30 a second)
	bool deep;		// a picture may begin while the card still has the two before it
	bool nimble;		// it does not take long to see that pictures are fast again
	bool roomy;		// a tick begins a little later when that is all its second picture needs
	uint32 singles;		// so many ticks in a row had one picture
	uint32 numRooms;	// so often was it done

	sShowClock() : running(false), refresh(0), alone(0), longest(1.25 * sScreenClock::Period()), busy(0.5 * sScreenClock::Period()), interval(sScreenClock::Period()), apart(sScreenClock::Period()), stood(0.0), single(false), deep(false), nimble(false), roomy(false), singles(0), numRooms(0)
	{
		usual[FIRST] = usual[OTHER] = sScreenClock::Period();
		spread[FIRST] = spread[OTHER] = 0.0;
		own[FIRST] = own[OTHER] = 0.5 * sScreenClock::Period();
		numLately[FIRST] = numLately[OTHER] = 0;
		lead = Ahead();
	}
	void Stop() { running = false; }
	static double Margin() { return 1.0 * CYCLES_PER_MS; }
	static double Reserve() { return 10.0 * CYCLES_PER_MS; }
	double Ahead() const { return Min(longest + Reserve(), (single || deep ? 4.0 : 3.0) * sScreenClock::Period()); }	// deep: with three, a card that is too slow had nothing to do in between
	// With time to spare a picture begins late. Without, the thread goes on at once: all of its time is needed
	bool HasTime() const { return busy < (single ? 1.86 : 0.93) * sScreenClock::Period(); }
	uint32 Reach(double now, uint32 kind) const	// the first refresh for which a picture can be ready
	{
		const uint32 next = refresh + 1, ready = screen.After(now + usual[kind] + Max(Margin(), 1.5 * spread[kind]));
		return (int32)(ready - next) > 0 ? ready : next;
	}
	// The last picture can stay on the screen for longer than its tick is long: so much later the next tick starts, and the game moves on from where
	// it is. That is made up for slowly. When it happens all the time and the game is that far behind, one refresh does not count. With one picture for
	// each tick it never does: ticks of 40 ms are seen for two and three refreshes in turn, not always for three
	double Late(double lost) const
	{
		const double period = sScreenClock::Period();
		return Max(screen.At(refresh) - end - (single || lost > 2.0 * period ? period : 0.0), 0.0);
	}
	static double Most() { return 12.0 * sScreenClock::Period(); }	// that is made up for
	void Tick(double now, double length, double lost)	// here is one. The game is behind by so much
	{
		if(!running || now > end + Most() || end > now + Most()){	// menu, pause, loading or a picture that took very long
			const double before = running ? end : now;
			running = true;
			refresh = screen.After(now + usual[FIRST] + Margin()) - 1;
			end = screen.At(refresh);
			stood += Clamp(end - before, 0.0, Most());
		}
		const double late = Late(lost) + Room(now, length, Late(lost));
		stood += late;
		start = end + late;
		end = start + length;
	}
	// A game that needs 35 ms for a tick, and a thread that needs 22 and 7 ms for two pictures of it: there is time for both. But when the first one is ready just for
	// the end of the tick there is nothing left for a second one to show, so this thread waits for the next tick, which comes as late as this one did: it
	// stayed at one picture a tick, 30 a second, for seconds (until 0.36). Two such ticks in a row, and the next one begins as much later as a second picture needs,
	// a refresh at the most. That is made up for slowly, as what Late() says
	double Room(double now, double length, double late)
	{
		if(!roomy || single || singles < 2 || own[FIRST] + own[OTHER] >= length)
			return 0.0;
		const double period = sScreenClock::Period();
		const double first = screen.At(Reach(now, FIRST)), ready = now + own[FIRST] + usual[OTHER] + Max(Margin(), 1.5 * spread[OTHER]);
		const double second = Max(first + period, screen.At(screen.After(ready)));
		const double more = second - (end + late + length + 0.125 * period) + 0.02 * period;	// IsLast
		if(more <= 0.0 || more > 1.05 * period)
			return 0.0;
		numRooms++;
		return more;
	}
	void Ticked(uint32 pictures) { singles = pictures == 1 ? singles + 1 : 0; }	// it had so many
	double Picture(double now, uint32 kind)	// the next one: for which refresh, what does it show? When does it begin?
	{
		const uint32 last = refresh;
		refresh = Reach(now, kind);
		double shown = (refresh - last) * sScreenClock::Period();
		apart += (Min(shown, 6.0 * sScreenClock::Period()) - apart) / 16.0;
		if(single){	// how long would a tick have to be for this thread and the card? A picture that is late because the game was does not count
			const uint32 due = screen.After(end - 0.125 * sScreenClock::Period());
			const bool there = now < screen.At(due) - Ahead() + 2.0 * CYCLES_PER_MS;
			if((int32)(due - refresh) >= 0) refresh = due;
			shown = refresh == due || there ? (2 + refresh - due) * sScreenClock::Period() : interval;
		}
		const double at = screen.At(refresh);
		fraction = single ? 1.0f : (float)Clamp((at - start) / (end - start), 0.0, 1.0);
		interval += (Min(shown, 6.0 * sScreenClock::Period()) - interval) / 16.0;
		const double begin = (single || refresh == last + 1) && HasTime() ? Max(now, at - Ahead()) : now;
		lead = at - begin;
		return begin;
	}
	// It is drawn. Will the next one show the next tick?
	bool IsLast(double now) const { return single || screen.At(Reach(now, OTHER)) > end + 0.125 * sScreenClock::Period(); }
	// One is ready, so long after its beginning, and will be seen from that refresh on. waited: perhaps it is since long, it was not its turn on the
	// screen. more: so many were drawn after it, they come after it, too
	void Took(double time, uint32 kind, bool waited, uint32 seen, uint32 more)
	{
		if((int32)(seen + more - refresh) > 0)
			refresh = seen + more;
		time = Min(time, 4.0 * sScreenClock::Period());
		if(waited)
			time = Min(time, usual[kind]);
		const double off = time - usual[kind];
		usual[kind] += off / 8.0;
		spread[kind] += ((off < 0.0 ? -off : off) - spread[kind]) / 8.0;
		longest = Max(time, longest - 0.2 * CYCLES_PER_MS);
		alone = kind == FIRST ? alone + 1 : 0;
		if(nimble){
			// When the card has been too slow for a while all pictures wait for each other. That is over within three of them, but an average took half a second
			// to see it: they were drawn for refreshes too far away, and the game and this thread waited for them
			lately[kind][numLately[kind]++ % 3] = time;
			if(numLately[kind] >= 3){
				const double most = Max(Max(lately[kind][0], lately[kind][1]), lately[kind][2]);
				if(usual[kind] > most + 2.0 * CYCLES_PER_MS){	// less is only noise
					usual[kind] = most;
					spread[kind] = Min(spread[kind], 2.0 * CYCLES_PER_MS);
				}
			}
			// With a single picture for each tick nothing is heard of the others any more. What comes after this thread is the same for both
			const double most = usual[FIRST] - Max(own[FIRST] - own[OTHER], 0.0);
			if(alone > 1 && usual[OTHER] > most){
				usual[OTHER] += (most - usual[OTHER]) / 4.0;
				spread[OTHER] += (Min(spread[FIRST], spread[OTHER]) - spread[OTHER]) / 4.0;
			}
			return;
		}
		// Until 0.34: it stayed like that when their last times had been long
		if(alone > 8 && usual[OTHER] > 1.15 * usual[FIRST]){
			usual[OTHER] += (usual[FIRST] - usual[OTHER]) / 8.0;
			spread[OTHER] += (Min(spread[FIRST], spread[OTHER]) - spread[OTHER]) / 8.0;
		}
	}
	void Drew(double time, uint32 kind)
	{
		time = Min(time, 4.0 * sScreenClock::Period());
		busy += (time - busy) / 16.0;
		own[kind] += (time - own[kind]) / 8.0;
	}
};

inline void
sTickClock::Give(double now, const sShowClock &shown)
{
	const bool before = anew;	// then what the other thread says of the last tick does not count either
	anew = !shown.running || ready > shown.end + sShowClock::Most();	// a menu, a pause or loading
	lost = anew || before ? 0.0 : Clamp(lost + shown.stood - stood, 0.0, sShowClock::Most());
	stood = shown.stood;
	if(shown.running && now < shown.end + sShowClock::Most())
		end = Max(shown.end + shown.Late(lost) + length, shown.screen.At(shown.Reach(now, sShowClock::FIRST)));
	else
		end = shown.screen.At(shown.screen.After(now + shown.usual[sShowClock::FIRST] + sShowClock::Margin()) - 1) + length;
	const double next = shown.single ? Max(length, 2.0 * sScreenClock::Period()) - 0.125 * sScreenClock::Period() : 0.125 * sScreenClock::Period();	// after the end of this tick the first picture of the next one is seen
	needed = shown.screen.At(shown.screen.After(end + next)) - (shown.HasTime() ? shown.Ahead() : shown.lead);
}

inline void
sTickClock::Next(double now, const sShowClock &shown)
{
	const double least = 2.0 * sScreenClock::Period(), want = Max(work + handing + 0.5 * spread, shown.single ? Max(Max(shown.interval * 0.97, lost > sScreenClock::Period() ? shown.apart : 0.0), shown.busy) : shown.interval);
	begun = now;
	if(want <= least)	// it ends with a refresh: its last picture shows all of it
		length = shown.screen.At(shown.screen.After(end + least - 0.125 * sScreenClock::Period())) - end;
	else{
		// As long as the game needs. A whole number of pictures is better, then the other thread does not wait with nothing to draw, but not at any price: up to 0.27 a tick of 36 ms
		// was shown for 48 where a picture takes 24, and what the pad does was seen that much later
		length = want;
		if(!shown.HasTime() && !shown.single){
			const double whole = ceilf(want / shown.interval - 0.3) * shown.interval;
			if(whole > want && whole < 1.2 * want)
				length = whole;
		}
		length = Min(length, (double)MAX_TICK_CYCLES);
	}
	const double more = Min(Min(lost, length * 0.1), MAX_TICK_CYCLES - length);
	lost -= more;
	step = length + more;
	haveLength = true;
}
