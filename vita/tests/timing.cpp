#include "timer.h"
#include "vehicle_timing.h"
#include "game.h"
#include "dmaudio.h"
#include "window.h"
#include "display.h"
#include "hud.h"
#include "watercannon.h"
#include "replayclock.h"
#include <assert.h>

// Replace the clock, interrupt and drawing backends, leaving the game's own
// Initialise/Update and EndFrame in the test.
bool gRealTime = true;
bool CSpecialFX::bSnapShotActive;
int16 CRecordDataForGame::RecordingState;
uint8 CRecordDataForChase::Status;
cDMAudio DMAudio;
void cDMAudio::ResetTimers(uint32) {}
static uint64 now;
static int waits;
extern "C" int setenv(const char*, const char*, int);
extern "C" int32 AllocTimer() { return 0; }
extern "C" int32 InitTimers(int32) { return 0; }
extern "C" int32 SetTimer(int32, uint64) { return 0; }
void StartTimer(int32) {}
void StopTimer(int32) {}
uint64 ReadTimer(int32) { return now; }
void AddVBlankCallback(int32 (*)(void*), void*) {}
void WaitForVBlank() { waits++; gDisplayList.VBlank(); }
void PlatformSpend(uint64) {}
void FlushState() {}
struct sPictureSurfaces;
void GetPictureSurfaces(sPictureSurfaces*) {}
void ShowPicture(const sPictureSurfaces&, int32) {}
void NextPicture() {}
void ReplayOnce() {}
bool ReplayTick() { return false; }
CSprite2d::CSprite2d() {}
CSprite2d::~CSprite2d() {}
cHudBar::cHudBar() {}

static void Advance(uint32 cycles)
{
	now += cycles;
	CTimer::Update();
}

// Feed the same picture scheduler used by ReplayTick. A rate of zero
// alternates between fast and slow scenes every 30 pictures.
static void CheckPacing(int rate)
{
	sReplayClock clock;
	uint64 wall = 0, game = 0;
	int pictures = 0, updates = 0;
	while(pictures < 600){
		clock.Begin((double)wall, true);
		do{
			assert(clock.Fraction() >= 0.0f && clock.Fraction() <= 1.0f);
			int hz = rate ? rate : (pictures / 30) % 2 ? 15 : 60;
			wall += 1000 * CYCLES_PER_MS / hz;
			pictures++;
		}while(clock.Picture((double)wall));
		uint32 cycles = 0;
		clock.FrameTime(&cycles);
		assert(cycles >= 2 * CYCLES_PER_VBLANK && cycles <= MAX_TICK_CYCLES);
		game += cycles;
		updates++;
		cycles = 123;
		clock.FrameTime(&cycles);
		assert(cycles == 123);	// only one update consumes each duration
	}
	// Less than half a percent of drift including startup.
	assert(game * 1000 > wall * 995 && game * 1000 < wall * 1005);
	if(rate >= 30){
		const double hz = updates * 1000.0 * CYCLES_PER_MS / wall;
		assert(hz > 29.8 && hz < 30.1);
	}
	clock.Stop();
	clock.Begin((double)wall, true);
	assert(clock.Fraction() == 0.0f);
	assert(clock.Picture((double)(wall + CYCLES_PER_VBLANK)));
	assert(!clock.Picture((double)(wall + 2 * CYCLES_PER_VBLANK)));
}

// The clocks of the game thread and the drawing thread (Replay.cpp). Both kinds
// of work take some ms, more or less by a fifth, and every 25th tick has to load
// something for 45 ms. A picture waits for the blank, one more can be drawn
// meanwhile.
struct sTwoThreads {
	double ticks, pictures;	// a second
	double speed;		// of the game against the screen
	double uneven;		// ms: what the game moves on between two pictures against the time between them, on average
	double wait;		// ms from the pad to the screen
};
static double Size(double x) { return x < 0.0 ? -x : x; }
static uint32 noise = 1;
static double Work(double ms)
{
	noise = noise * 1103515245 + 12345;
	return ms * (0.8 + 0.4 * (noise >> 16 & 1023) / 1023) * CYCLES_PER_MS;
}

static sTwoThreads RunTwoThreads(double work, double draw, bool loads)
{
	const double blank = CYCLES_PER_VBLANK, second = 1000.0 * CYCLES_PER_MS;
	sTickClock game;
	sPictureClock screen;
	static double at[30000], moment[30000];
	unsigned pictures = 0;
	double begun = second, released = 0.0, finished = 0.0, flip = 0.0, time = 0.0, wait = 0.0;
	const int NUM_TICKS = 3000;
	for(int i = 0; i < NUM_TICKS; i++){
		uint32 cycles = 2 * CYCLES_PER_VBLANK, again = 123;
		game.FrameTime(&cycles);
		game.FrameTime(&again);
		assert(again == 123);	// only one update consumes each duration
		assert(cycles >= 2 * CYCLES_PER_VBLANK && cycles <= MAX_TICK_CYCLES);
		const double pad = begun, ready = begun + Work(work) + (loads && i % 25 == 24 ? 45 * CYCLES_PER_MS : 0);
		double start, length;
		game.Ready(ready, &start, &length);
		assert(start >= ready && length >= 2 * blank && length <= MAX_TICK_CYCLES);
		const double given = Max(ready, released);
		double now = Max(given, finished);
		screen.Begin(now, start, length);
		bool more;
		do{
			const float fraction = screen.Fraction();
			assert(fraction >= 0.0f && fraction <= 1.0f);
			const bool last = screen.IsLast();
			now += Work(draw);
			if(last)
				released = now;
			now = Max(now, flip);
			flip = Max(((uint64)(now / blank) + 1) * blank, flip + blank);
			assert(pictures < 30000);
			at[pictures] = flip;
			moment[pictures++] = time + fraction * cycles;
			wait += flip - pad;
			more = screen.Picture(now) && !last;
			if(!more)
				released = Max(released, last ? 0.0 : now);
		}while(more);
		finished = now;
		time += cycles;
		begun = Max(given, game.Begin());
		game.Next(begun, screen.period);
	}
	const unsigned from = pictures / 10, n = pictures - from - 1;
	const double wall = at[pictures-1] - at[from];
	sTwoThreads out = { NUM_TICKS * second / (finished - second), n * second / wall, (moment[pictures-1] - moment[from]) / wall, 0.0, wait / pictures / CYCLES_PER_MS };
	for(unsigned i = from + 1; i < pictures; i++)
		out.uneven += Size(moment[i] - moment[i-1] - (at[i] - at[i-1]) * out.speed) / n / CYCLES_PER_MS;
	return out;
}

static void CheckTwoThreads()
{
	for(int work = 6; work <= 54; work += 4)
		for(int draw = 3; draw <= 27; draw += 4)
			for(int loads = 0; loads < 2; loads++){
				const sTwoThreads r = RunTwoThreads(work, draw, loads);
				// The game keeps pace with the sound, also when both threads are slow
				assert(r.speed > (work <= 50 && draw <= 23 ? 0.995 : 0.96) && r.speed < 1.005);
				if(work <= 26 && draw <= 15 && !loads)
					assert(r.ticks > 29.8 && r.ticks < 30.1);
				// However long the game takes, the pictures come at the pace of the screen
				if(draw <= 15){
					assert(r.pictures > (loads ? 57.0 : 59.8));
					assert(r.uneven < (loads ? 2.0 : 0.6));
				}
				// The pad is not read long before the tick is needed
				assert(r.wait < Max(work, 33) * 1.2 + 65);
			}

	// A menu: the clock begins anew, nothing has to be made up for
	sTickClock clock;
	double start, length;
	uint32 cycles;
	clock.Ready(1000.0 * CYCLES_PER_MS, &start, &length);
	assert(start == 1000.0 * CYCLES_PER_MS && length == 2 * CYCLES_PER_VBLANK && clock.step == length && clock.lost == 0.0);
	clock.Next(1010.0 * CYCLES_PER_MS, CYCLES_PER_VBLANK);
	clock.Ready(9000.0 * CYCLES_PER_MS, &start, &length);
	assert(start == 9000.0 * CYCLES_PER_MS && clock.lost == 0.0);
	// A tick that comes 100 ms late: ten ticks of a tenth more
	clock.Next(9000.0 * CYCLES_PER_MS, CYCLES_PER_VBLANK);
	clock.Ready(clock.end + 100.0 * CYCLES_PER_MS, &start, &length);
	assert(Size(clock.lost - 100.0 * CYCLES_PER_MS) < 1.0);
	double more = 0.0;
	for(int i = 0; i < 60; i++){
		clock.Next(clock.end - 25.0 * CYCLES_PER_MS, CYCLES_PER_VBLANK);
		cycles = 0;
		clock.FrameTime(&cycles);
		assert(cycles <= clock.length * 1.1 + 1 && cycles <= MAX_TICK_CYCLES);
		more += cycles - clock.length;
		clock.Ready(clock.end - 5.0 * CYCLES_PER_MS, &start, &length);
	}
	assert(Size(more - 100.0 * CYCLES_PER_MS) < 100.0 && clock.lost < 1.0);
}

// Since 0.25 (ShowInTime): each picture is drawn for a refresh of the screen. The card needs some ms for one as well, and has three buffers:
// one is on the screen, one waits for its refresh, one is drawn to
enum { EVEN, LOADS, LONG_PICTURE, LONG_TICK, WHOLE, SPELLS, DEAF, RIDE };	// a tick in 25 takes 45 ms more; half a second more for one picture, as when a shader is new; or for one tick. WHOLE: the card begins when all of a picture is there
// SPELLS: as WHOLE, but in each second the card needs 11 ms more for a picture during ten ticks: that much of the screen was smoke. DEAF: as WHOLE, and once in two seconds the clock believes that the second pictures take long
// first: the time of the thread for the first picture of a tick, if it is another one. ahead: so many pictures are on their way to the screen when the next one begins (draw::ahead)
static double gHanding;	// ms, after a tick is ready: the clock sees it only as Handed
static sTwoThreads RunInTime(double work, double draw, double card, int what, bool single = false, double first = 0.0, unsigned ahead = 2, bool nimble = true, bool roomy = true)
{
	if(single) ahead = 1;
	if(first == 0.0) first = draw;
	const double period = sScreenClock::Period(), second = 1000.0 * CYCLES_PER_MS, zero = 0.3 * period;
	sTickClock game;
	sShowClock screen, shown, given;	// the drawing thread's; that one when a tick was drawn; what the game has seen of it
	screen.single = shown.single = given.single = single;
	screen.deep = shown.deep = given.deep = ahead > 1;
	screen.nimble = shown.nimble = given.nimble = nimble;
	screen.roomy = shown.roomy = given.roomy = roomy && ahead > 1;
	static double at[30000], moment[30000], from[30000], gone[30000];
	static uint32 refresh[30000], kind[30000];
	unsigned pictures = 0, taken = 0;
	double begun = second, released = 0.0, finished = 0.0, free = 0.0, time = 0.0, wait = 0.0;
	const int NUM_TICKS = 3000;
	for(int i = 0; i < NUM_TICKS; i++){
		uint32 cycles = 2 * CYCLES_PER_VBLANK;
		game.FrameTime(&cycles);
		assert(cycles >= 1.85 * CYCLES_PER_VBLANK && cycles <= MAX_TICK_CYCLES);
		const double pad = begun, more = what == RIDE && i % 40 == 39 ? 10 : what == LOADS && i % 25 == 24 ? 45 : what == LONG_TICK && i == 1000 ? 500 : 0;
		const double ready = begun + Work(work) + more * CYCLES_PER_MS;
		game.Done(ready);
		const double length = game.length, hand = Max(ready + gHanding * CYCLES_PER_MS, released);
		if(roomy) game.Handed(gHanding * CYCLES_PER_MS);
		assert(length >= 1.85 * period && length <= MAX_TICK_CYCLES);
		const uint32 seen = (uint32)((hand - zero) / period);
		shown.screen.See(zero + seen * period + Work(0.1), seen);	// told a little late
		game.Give(hand, given = shown);
		double now = Max(hand, finished);
		screen.screen.See(zero + seen * period + Work(0.1), seen);
		screen.Tick(now, length, game.lost);
		if(what == DEAF && i % 60 == 30){ screen.usual[sShowClock::OTHER] = 60.0 * CYCLES_PER_MS; screen.spread[sShowClock::OTHER] = 12.0 * CYCLES_PER_MS; }
		const unsigned begins = pictures;
		bool last;
		do{
			for(; taken < pictures && gone[taken] <= now; taken++)
				screen.Took(gone[taken] - from[taken], kind[taken], taken && gone[taken] == at[taken-1], refresh[taken], pictures - 1 - taken);
			const unsigned p = pictures++;
			assert(p < 30000);
			kind[p] = p == begins ? sShowClock::FIRST : sShowClock::OTHER;
			from[p] = screen.Picture(now, kind[p]);
			assert(from[p] >= now && screen.fraction >= 0.0f && screen.fraction <= 1.0f);
			const uint32 meant = screen.refresh;
			now = from[p] + Work(p == begins ? first : draw) + (what == LONG_PICTURE && i == 1000 && p == begins ? 500 * CYCLES_PER_MS : 0);
			screen.Drew(now - from[p], kind[p]);
			free = Max(Max(free, what >= WHOLE ? now : from[p]) + Work(what == SPELLS && i % 30 < 10 ? card + 11 : card), now);
			if(p >= 2)
				free = Max(free, at[p-2] + Work(card) * 0.1);
			gone[p] = p ? Max(free, at[p-1]) : free;
			refresh[p] = Max(meant, (uint32)((gone[p] - zero) / period + 1e-6) + 1);
			assert(p == 0 || refresh[p] > refresh[p-1]);
			at[p] = zero + refresh[p] * period;
			moment[p] = time + screen.fraction * cycles;
			wait += at[p] - pad;
			last = screen.IsLast(now);
			if(last){
				shown = screen;
				released = now;
			}
			if(p >= ahead)
				now = Max(now, gone[p-ahead]);
		}while(!last);
		finished = now;
		screen.Ticked(pictures - begins);
		time += cycles;
		begun = Max(hand, game.BeginLate());
		game.Next(begun, given);
	}
	const unsigned begin = pictures / 10, n = pictures - begin - 1;
	const double wall = at[pictures-1] - at[begin];
	sTwoThreads out = { NUM_TICKS * second / (finished - second), n * second / wall, (moment[pictures-1] - moment[begin]) / wall, 0.0, wait / pictures / CYCLES_PER_MS };
	for(unsigned i = begin + 1; i < pictures; i++)
		out.uneven += Size(moment[i] - moment[i-1] - (at[i] - at[i-1]) * out.speed) / n / CYCLES_PER_MS;
	return out;
}

static bool tell;
static void CheckInTime()
{
	for(int work = 6; work <= 54; work += 4)
		for(int draw = 3; draw <= 27; draw += 4)
			for(int card = 7; card <= 23; card += 4)
				for(int loads = 0; loads < 2; loads++){
					const sTwoThreads r = RunInTime(work, draw, card, loads);
					// The game keeps pace with the sound, whatever is slow
					assert(r.speed > 0.999 && r.speed < 1.001);
					if(work <= 22 && draw <= 11 && card <= 11){
						// Each refresh shows exactly its moment
						assert(r.pictures > (loads ? 57.0 : 59.9) && r.uneven < (loads ? 0.8 : 0.01));
						assert(loads || r.ticks > 29.9);
						// and what the pad does is seen soon
						assert(r.wait < work + draw + card + (loads ? 34 : 22.5));
					}
					// The drawing thread is too slow for the screen: the pictures still show the moments at which they are seen
					if(draw >= 19 && card <= 15 && !loads)
						assert(r.uneven < (draw < 21 ? 0.8 : draw < 25 ? 1.0 : 1.4));
					// and the game is not held back by it: a tick is shown about as long as the game needs for one
					if(!loads)
						assert(r.ticks > 0.8 * Min(1000.0 / 33.367, 1000.0 / work));
				}
	// One picture for each tick, of its end (30 a second)
	for(int work = 6; work <= 54; work += 4)
		for(int draw = 3; draw <= 27; draw += 4)
			for(int card = 7; card <= 27; card += 4)
				for(int loads = 0; loads < 2; loads++){
					const sTwoThreads r = RunInTime(work, draw, card, loads, true);
					assert(r.speed > 0.997 && r.speed < 1.003);
					assert(r.pictures > r.ticks * 0.98 && r.pictures < r.ticks * 1.02);
					if(work <= 28){		// all of it at the same time: 33 ms for each of the three
						assert(r.ticks > (loads ? 27.5 : 29.9) && r.uneven < (loads ? 5.0 : 0.05));
						assert(r.wait < work + draw + card + (loads ? 48 : 20));
					}
					assert(r.ticks > 0.8 * Min(1000.0 / 33.367, 1000.0 / work) - (loads ? 1.5 : 0.0));
				}
	// The first picture of a tick takes the thread longer than a refresh, both together have the time, and the card gets most of its work at the end. Who waits for the card with the
	// picture before then loses one in six. A card that is too slow for the screen has enough to do with two of them, too
	for(int work = 6; work <= 28; work += 11)
		for(int card = 7; card <= 27; card += 2){
			const sTwoThreads even = RunInTime(work, 7, card, EVEN, false, 18, 2), one = RunInTime(work, 7, card, WHOLE, false, 18, 1), two = RunInTime(work, 7, card, WHOLE, false, 18, 2);
			const double most = Min(59.94, 1000.0 / card);
			assert(even.pictures > most * 0.97 && two.pictures > most * 0.95 && two.pictures > one.pictures - 1.0 && even.speed > 0.999 && two.speed > 0.999);
			if(card == 15 || card == 17)
				assert(two.pictures > (card == 15 ? 59.8 : 58.0) && one.pictures < (card == 15 ? 59.0 : 55.5));
			if(card <= 15)
				assert(two.wait < one.wait + 2.0);
		}
	// After a spell with a slow card, or when the clock has a wrong idea of the second pictures, all refreshes have one again at once
	for(int work = 6; work <= 34; work += 7)
		for(int first = 12; first <= 24; first += 6)
			for(int card = 11; card <= 15; card += 2)
				for(int what = SPELLS; what <= DEAF; what++){
					const sTwoThreads old = RunInTime(work, 7, card, what, false, first, 2, false, false), now = RunInTime(work, 7, card, what, false, first);
					if(tell) __builtin_printf("%s work %d first %d card %d: %.1f -> %.1f pictures, %.1f -> %.1f ticks, wait %.1f -> %.1f, uneven %.2f -> %.2f\n", what == SPELLS ? "spells" : "deaf", work, first, card, old.pictures, now.pictures, old.ticks, now.ticks, old.wait, now.wait, old.uneven, now.uneven);
					assert(now.pictures > old.pictures + (what == DEAF ? 7.0 : 0.0) && now.wait < old.wait + 4.5);
					if(what == DEAF) assert(now.pictures > (first < 24 ? 57.0 : 50.0));
				}
	// A game that needs a little more than two refreshes for a tick, and a first picture that is ready just for its end: both pictures of a tick are seen all the same
	for(int work = 30; work <= 39; work++)
		for(int first = 16; first <= 24; first += 2)
			for(int card = 11; card <= 19; card += 2)
				for(int what = WHOLE; what <= SPELLS; what++){
					gHanding = 1.0;
					const sTwoThreads old = RunInTime(work, 7, card, what, false, first, 2, true, false), now = RunInTime(work, 7, card, what, false, first);
					if(tell) __builtin_printf("room%s work %d first %d card %d: %.1f -> %.1f pictures, %.1f -> %.1f ticks, wait %.1f -> %.1f, uneven %.2f -> %.2f\n", what == SPELLS ? " spells" : "", work, first, card, old.pictures, now.pictures, old.ticks, now.ticks, old.wait, now.wait, old.uneven, now.uneven);
					assert(now.pictures > old.pictures - 0.6);
					if(what == WHOLE && first == 24 && work <= 32 && card <= 17) assert(old.pictures < 52.0 && now.pictures > 54.0 && now.wait < old.wait + 9.0);
				}
	gHanding = 0.0;
	for(int work = 6; work <= 30; work += 8)
		for(int draw = 3; draw <= 19; draw += 8){
			// The sound went on while one picture was drawn: a fifth of a second is made up for. When the game has loaded something, nothing is
			const double seconds = 0.9 * 3000 * 1.001 / 30.0;
			const double picture = (1.0 - RunInTime(work, draw, 7, LONG_PICTURE).speed) * seconds, tick = (1.0 - RunInTime(work, draw, 7, LONG_TICK).speed) * seconds;
			assert(picture > 0.2 && picture < 0.31 && tick > 0.4 && tick < 0.52);
		}
	// A ride: one tick in forty takes ten milliseconds longer, for the next houses. The clock has to remember that, or a picture stands twice each time
	for(int work = 8; work <= 16; work += 2)
		for(int card = 7; card <= 11; card += 2){
			const sTwoThreads r = RunInTime(work, 7, card, RIDE, false, 11);
			if(tell) __builtin_printf("ride work %d card %d: %.2f pictures, uneven %.3f, wait %.1f\n", work, card, r.pictures, r.uneven, r.wait);
			assert(r.pictures > 59.935 && r.uneven < 0.001 && r.wait < work + 11 + card + 34);
		}
}

int main(int argc, char **)
{
	tell = argc > 1;	// any argument: what the last ones of CheckInTime measure
	const int rates[] = { 60, 50, 40, 30, 27, 24, 20, 18, 16, 15, 0 };
	for(unsigned i = 0; i < sizeof(rates) / sizeof(rates[0]); i++)
		CheckPacing(rates[i]);
	CheckTwoThreads();
	CheckInTime();
	const uint32 tick = 2 * CYCLES_PER_VBLANK;
	const uint32 psp = (33366ull * CYCLES_PER_MS + 500) / 1000;
	setenv("VCS_FPS_FIX", "1", 1);
	CTimer::Initialise();
	uint32 ms = 0;
	for(int i = 0; i < 3000; i++){
		Advance(tick);
		assert(CTimer::GetTickScale() == 1.0f && CTimer::GetTickCount() == 1);
		ms += CTimer::GetTimeStepInMilliseconds();
		assert(CTimer::GetTimeStep() == 1.6683f);
		assert(ms == CTimer::GetTimeInMilliseconds() && ms == (i+1)*33u);
		assert(CTimer::GetTimeInMillisecondsNonClipped() == now / CYCLES_PER_MS);
	}
	CTimer::Initialise();
	uint32 ticks = 0, amount = 0, checks[4] = {};
	for(int i = 0; i < 200; i++){
		const float prev = CTimer::GetTickScale();
		Advance(50 * CYCLES_PER_MS);
		assert(CTimer::GetPreviousTickScale() == prev);
		assert(CTimer::GetTickScale() > 1.49f && CTimer::GetTickScale() < 1.50f);
		ticks += CTimer::GetTickCount();
		amount += CTimer::GetTickAmount(8);
		assert(ticks == CTimer::GetTickCounter());
		assert(CTimer::GetTickAmount(1) == CTimer::GetTickCount());
		for(int j = 0; j < 4; j++)
			checks[j] += CTimer::TickMatches(3, j);
	}
	for(int j = 0; j < 4; j++)
		assert(checks[j] == 75);
	assert(amount == (8 * 10000 * CYCLES_PER_MS + psp / 2) / psp);
	assert(ticks == 300 && CTimer::GetTimeInMilliseconds() == 9890);
	ms = 0;
	for(int i = 0; i < 150; i++){
		Advance(MAX_TICK_CYCLES);
		ms += CTimer::GetTimeStepInMilliseconds();
	}
	assert(ms == 9891 && CTimer::GetTimeInMilliseconds() == 19781);
	Advance(240 * CYCLES_PER_MS);
	assert(CTimer::GetTimeInMilliseconds() == 19847);
	assert(CTimer::GetTimeInMillisecondsNonClipped() == 20240);
	const uint32 pause = CTimer::GetTimeInMillisecondsPauseMode();
	CTimer::StartUserPause();
	Advance(40 * CYCLES_PER_MS);
	assert(CTimer::GetTimeInMillisecondsPauseMode() == pause + 40);
	assert(CTimer::GetTimeInMilliseconds() == 19847 && CTimer::GetTimeStepInMilliseconds() == 0);
	CTimer::EndUserPause();
	CTimer::SetTimeScale(0.5f);
	Advance(50 * CYCLES_PER_MS);
	assert(CTimer::GetTimeStepInMilliseconds() == 24 && CTimer::GetTimeInMilliseconds() == 19871);
	assert(CTimer::GetTickScale() > 0.749f && CTimer::GetTickScale() < 0.750f);
	CTimer::SetTimeStep(0.5f);
	assert(CTimer::GetTimeStepInMilliseconds() == 10);
	CRecordDataForChase::Status = 1;
	Advance(tick);
	assert(CTimer::GetTimeInMilliseconds() == 19887 && CTimer::GetTimeStep() == 1.0f);
	CRecordDataForChase::Status = 0;

	// PSP Recomp frame_begin: 33 game ms per 1.6683 units. Vary rendering
	// rates and time scales without resetting either fractional phase.
	CTimer::Initialise();
	double pspTicks = 0;
	for(int i = 0; i < 1200; i++){
		const int hz[] = {15, 60, 30, 20, 40, 50};
		const float factor = i % 7 == 0 ? 0.25f : i % 5 == 0 ? 0.5f : 1.0f;
		CTimer::SetTimeScale(factor);
		const uint32 cycles = 1000 * CYCLES_PER_MS / hz[i%6];
		Advance(cycles);
		pspTicks += cycles * (double)factor / (CYCLES_PER_MS * 33.366);
		assert(CTimer::GetTimeInMilliseconds() == (uint32)(pspTicks * 33 + 0.5));
		assert(CTimer::GetTickCounter() == (uint32)(pspTicks + 0.5));
		assert(CTimer::GetTickAmount(1) == CTimer::GetTickCount());
	}

	// Cross the same rounding boundaries as PSP Recomp frame_begin.
	// In particular, converting a step back to bus cycles before carrying
	// its fractional ms introduces single-ms errors on this sequence.
	CTimer::Initialise();
	double clock = 0.5, ticksPSP = 0.5;
	for(unsigned batch = 0; batch < 9; ++batch){
		const unsigned hz[] = {15, 20, 30, 40, 50, 60};
		CTimer::SetTimeScale(batch < 7 ? 1.0f : batch == 7 ? 0.5f : 0.25f);
		for(unsigned i = 0; i < 1200; ++i){
			Advance(1000 * CYCLES_PER_MS / hz[batch < 6 ? batch : i % 6]);
			const float step = CTimer::GetTimeStep();
			clock += 33.0 * ((double)step / 1.6683f);
			ticksPSP += step * (1.0f / 1.6683f);
			assert(CTimer::GetTimeInMilliseconds() == (uint32)clock);
			assert(CTimer::GetTickCounter() == (uint32)ticksPSP);
			assert(CTimer::GetTickAmount(1) == CTimer::GetTickCount());
		}
	}

	// A 120 Hz frame must not advance the simulation by a minimum of 10 ms.
	CTimer::Initialise();
	Advance(CYCLES_PER_VBLANK/2);
	assert(CTimer::GetTimeStep() > 0.416f && CTimer::GetTimeStep() < 0.418f);
	assert(CTimer::GetTimeStepInMilliseconds() == 8);
	Advance(CYCLES_PER_MS);
	assert(CTimer::GetTimeStep() == 0.1f);
	// Menu/audio continue at 30 Hz on pause, even though the game is frozen.
	CTimer::Initialise();
	CTimer::StartUserPause();
	const uint32 frozen = CTimer::GetTimeInMilliseconds();
	for(int n = 0; n < 60; ++n){
		Advance(CYCLES_PER_VBLANK);
		assert(CTimer::GetTimeStep() == 0.0f && CTimer::GetTimeStepInMilliseconds() == 0);
	}
	assert(CTimer::GetTickCounter() == 30 && CTimer::GetTimeInMilliseconds() == frozen);
	CTimer::EndUserPause();
	// A photo freeze still needs to expire. A repeated two-tick frame
	// must allow both emitter phases without touching the game RNG.
	CTimer::Initialise();
	CSpecialFX::bSnapShotActive = true;
	CTimer::SetTimeScale(0.0f);
	unsigned flashes = 0;
	for(int n = 0; n < 42; ++n){
		Advance(CYCLES_PER_VBLANK);
		flashes += CTimer::GetTickCount();
	}
	assert(flashes == 21 && CTimer::GetTimeStep() == 0.0f);
	CSpecialFX::bSnapShotActive = false;
	CTimer::Initialise();
	unsigned odd = 0, timer = 0;
	for(int n = 0; n < 120; ++n){
		Advance(MAX_TICK_CYCLES);
		const uint32 chosen = CTimer::GetEventTick();
		assert(CTimer::GetTickCounter() - chosen < CTimer::GetTickCount());
		odd += chosen & 1;
		timer += VehicleTiming::timerAmount();
	}
	assert(odd >= 58 && odd <= 62);
	assert(timer == (120ull * MAX_TICK_CYCLES * 27 + psp/2)/psp);

	// Two 15 Hz updates cover roughly four ticks. The water jet fills
	// the missed point even at the ring wrap and HUD counters saturate.
	CTimer::Initialise();
	Advance(MAX_TICK_CYCLES);
	Advance(MAX_TICK_CYCLES);
	assert(CTimer::GetTickCount() == 2);
	CHud hud;
	hud.mFadeHudAlphaDown = 1;
	hud.DoHudFade();
	assert(hud.m_HudAlpha == 193 && hud.mFadeHudAlphaDown == 0);
	hud.DoHudFade();
	assert(hud.m_HudAlpha == 209);
	Advance(MAX_TICK_CYCLES);
	CWaterCannon water = {};
	water.m_abUsed[14] = true;
	water.m_avecPos[14] = CVector(1.0f, 2.0f, 3.0f);
	water.m_avecVelocity[14] = CVector(0.0f, 0.0f, 1.0f);
	CVector pos(3.0f, 4.0f, 5.0f), vel(0.0f, 0.0f, 3.0f);
	water.Update_NewInput(&pos, &vel);
	assert(water.m_abUsed[15] && water.m_avecPos[15].x == 2.0f);
	assert(water.m_avecVelocity[15].z == 2.0f);
	water.m_abUsed[14] = water.m_abUsed[15] = false;
	water.Update_NewInput(&pos, &vel);
	assert(!water.m_abUsed[15]);

	gDisplayList.m_vblanks = 2;
	gDisplayList.EndFrame();
	assert(waits == 0);
	gDisplayList.EndFrame();
	assert(waits == 2);
	setenv("VCS_FPS_FIX", "0", 1);
	CTimer::Initialise();
	Advance(75 * CYCLES_PER_MS);
	assert(!CTimer::IsFrameRateFixEnabled() && CTimer::GetTimeInMilliseconds() == 60);
	assert(CTimer::GetTickScale() == 1.0f && CTimer::GetTickCount() == 1);
	gDisplayList.m_vblanks = 2;
	gDisplayList.EndFrame();
	assert(waits == 3);
	Advance(CYCLES_PER_VBLANK/2);
	assert(CTimer::GetTimeStep() == 0.5f && CTimer::StepFloor(1.0f) == 1.0f);
	assert(CTimer::GetEventTick() == CTimer::GetFrameCounter());
	setenv("VCS_FPS_FIX", "1", 1);
	gRealTime = false;
	CTimer::Initialise();
	assert(!CTimer::IsFrameRateFixEnabled());
}
