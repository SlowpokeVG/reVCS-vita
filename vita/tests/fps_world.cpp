#include "preferences.h"
#include "particle_rate.h"
#include "scan_ticks.h"
#include <assert.h>
extern "C" int puts(const char *);

uint32 CTimer::m_FrameCounter, CTimer::ms_nTickOffset;
bool CTimer::ms_bFrameRateFixEnabled = true;
bool CTimer::m_UserPause, CTimer::m_CodePause;
float CTimer::ms_fTickScale, CTimer::ms_fTimeStep;
uint32 CTimer::ms_nTickCount;

static void update(uint32 frame, uint32 tick, uint32 n, float scale)
{
	CTimer::m_FrameCounter = frame;
	CTimer::ms_nTickOffset = tick - frame;
	CTimer::ms_nTickCount = n;
	CTimer::ms_fTickScale = scale;
	CTimer::ms_fTimeStep = 1.6683f * scale;
}

static void checkRate(uint32 hz)
{
	cHudBar bar, ref;
	bar.Flash(21);
	ref.Flash(21);
	uint32 last = 0, visits = 0, attempts = 0;
	float slow = 0.5f, fast = 0.5f;
	int32 slowTotal = 0, fastTotal = 0;
	const float scale = 30.0f / hz;
	for(uint32 frame = 1; frame <= hz * 4; ++frame){
		const uint32 end = (frame*30 + hz/2)/hz;
		update(frame, end, end-last, scale);
		bar.Update(0.0f);
		for(ScanTicks scan; scan.any(); scan.next()){
			assert(scan.current() == ++attempts);
			visits += (scan.current() & 63) == 63;
		}
		// A short, slow trail must be allowed to emit nothing. A longer
		// trail should retain the truncation of the original 30 Hz step.
		slowTotal += ParticleEmitter::lineCount(0.125f * scale, slow);
		fastTotal += ParticleEmitter::lineCount(3.25f * scale, fast);
		for(uint32 tick = last+1; tick <= end; ++tick){
			update(tick, tick, 1, 1.0f);
			ref.Update(0.0f);
		}
		if(end != last) assert(bar.m_alpha == ref.m_alpha && bar.m_state == ref.m_state && bar.m_count == ref.m_count);
		last = end;
	}
	assert(visits == 1 && attempts == 120);
	assert(slowTotal == 120 && fastTotal == 360);
}

int main()
{
	const uint32 rates[] = {15, 20, 30, 40, 50, 60};
	for(unsigned i = 0; i < sizeof(rates)/sizeof(*rates); ++i) checkRate(rates[i]);
	// Scheduling must visit both ticks. A one-shot event tests only one
	// of them so the odds don't double or collapse to zero at 15 Hz.
	unsigned shots = 0, checks = 0;
	for(uint32 i = 1; i <= 1024; ++i){
		update(i, i*2, 2, 2.0f);
		shots += (CTimer::GetEventTick() & 3) == 0;
		checks += CTimer::TickMatches(3);
	}
	assert(shots >= 250 && shots <= 262 && checks == 512);
	float carry = 0.5f;
	update(1, 0, 0, 0.35f);
	assert(ParticleEmitter::lineCount(0.0f, carry) == 0);
	CTimer::ms_bFrameRateFixEnabled = false;
	assert(ParticleEmitter::lineCount(0.0f, carry) == 1);
	puts("World timing: HUD blink, staggered scans, single-shot gates and rocket trails at six rates OK");
}
