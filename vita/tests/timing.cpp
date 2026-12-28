#include "timer.h"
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
void ShowPicture(int32) {}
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

int main()
{
	const int rates[] = { 60, 50, 40, 30, 27, 24, 20, 18, 16, 15, 0 };
	for(unsigned i = 0; i < sizeof(rates) / sizeof(rates[0]); i++)
		CheckPacing(rates[i]);
	const uint32 tick = 2 * CYCLES_PER_VBLANK;
	setenv("VCS_FPS_FIX", "1", 1);
	CTimer::Initialise();
	uint32 ms = 0;
	for(int i = 0; i < 3000; i++){
		Advance(tick);
		assert(CTimer::GetTickScale() == 1.0f && CTimer::GetTickCount() == 1);
		ms += CTimer::GetTimeStepInMilliseconds();
		assert(ms == CTimer::GetTimeInMilliseconds() && ms == now / CYCLES_PER_MS);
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
	assert(amount == (8 * 10000 * CYCLES_PER_MS + tick / 2) / tick);
	assert(ticks == 300 && CTimer::GetTimeInMilliseconds() == 10000);
	ms = 0;
	for(int i = 0; i < 150; i++){
		Advance(MAX_TICK_CYCLES);
		ms += CTimer::GetTimeStepInMilliseconds();
	}
	assert(ms == 10000 && CTimer::GetTimeInMilliseconds() == 20000);
	Advance(240 * CYCLES_PER_MS);
	assert(CTimer::GetTimeInMilliseconds() == 20066);
	assert(CTimer::GetTimeInMillisecondsNonClipped() == 20240);
	const uint32 pause = CTimer::GetTimeInMillisecondsPauseMode();
	CTimer::StartUserPause();
	Advance(40 * CYCLES_PER_MS);
	assert(CTimer::GetTimeInMillisecondsPauseMode() == pause + 40);
	assert(CTimer::GetTimeInMilliseconds() == 20066 && CTimer::GetTimeStepInMilliseconds() == 0);
	CTimer::EndUserPause();
	CTimer::SetTimeScale(0.5f);
	Advance(50 * CYCLES_PER_MS);
	assert(CTimer::GetTimeStepInMilliseconds() == 25 && CTimer::GetTickScale() > 1.49f);
	CTimer::SetTimeStep(0.5f);
	assert(CTimer::GetTimeStepInMilliseconds() == 10);
	CRecordDataForChase::Status = 1;
	Advance(tick);
	assert(CTimer::GetTimeInMilliseconds() == 20107 && CTimer::GetTimeStep() == 1.0f);
	CRecordDataForChase::Status = 0;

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
	setenv("VCS_FPS_FIX", "1", 1);
	gRealTime = false;
	CTimer::Initialise();
	assert(!CTimer::IsFrameRateFixEnabled());
}
