// CTimer
#pragma once
#include "types.h"
class CTimer { public:
	static uint32 m_snVBlankCount, m_snTimeInMilliseconds, m_snPreviousTimeInMilliseconds, m_snTimeInMillisecondsNonClipped, m_snTimeInMillisecondsPauseMode;
	static uint32 m_snFrameTimeInCycles, m_snFrameTimeInScanLines, m_FrameCounter, m_snTotalTimePlayedInMilliseconds;
	static float ms_fTimeScale, ms_fTimeStep, ms_fTimeStepNonClipped;
	static float ms_fTimeStepPauseMode;	// 4cd174, only set while the game is paused; name ours
	static bool m_UserPause, m_CodePause;
	static int32 m_sbInstalledVBlankCounter;
	static void Initialise();
	static void Shutdown();
	static void Update();
	static void Suspend();
	static void Resume();
	static void Stop();
	static void StartUserPause();
	static void EndUserPause();
	static uint32 GetCyclesPerMillisecond();
	static uint64 GetCyclesPerFrame();
	static bool GetIsSlowMotionActive();
	static bool GetIsPaused() { return m_UserPause || m_CodePause; }
	static uint32 GetTimeInMillisecondsPauseMode() { return m_snTimeInMillisecondsPauseMode; }
	static uint32 GetTimeInMilliseconds() { return m_snTimeInMilliseconds; }
	static uint32 GetTimeInMillisecondsNonClipped() { return m_snTimeInMillisecondsNonClipped; }
	static const uint32 &GetFrameCounter() { return m_FrameCounter; }
	static float GetTimeStepInMillisecondsF() { return ms_fTimeStep / 50.0f * 1000.0f; }	// name ours; the form in the ped code
	static float GetTimeStep() { return ms_fTimeStep; }
	static void SetTimeStep(float step) { float &timeStep = ms_fTimeStep; timeStep = step; }
	// Amount of work for quantities defined per original game tick. Pictures
	// interpolated between ticks never advance these values.
#ifdef __vita__
	static bool ms_bFrameRateFixEnabled;
	static float ms_fTickScale, ms_fPreviousTickScale, ms_fTickStep;
	static uint32 ms_nTickCount, ms_nTickOffset, ms_nTickMilliseconds;
	static bool IsFrameRateFixEnabled() { return ms_bFrameRateFixEnabled; }
	static float GetTickScale() { return ms_fTickScale; }
	static float GetPreviousTickScale() { return ms_fPreviousTickScale; }
	static uint32 GetTickCount() { return ms_nTickCount; }
	static uint32 GetTickCounter() { return m_FrameCounter + ms_nTickOffset; }
	static uint32 GetTickAmount(uint32 step);
#else
	static bool IsFrameRateFixEnabled() { return false; }
	static float GetTickScale() { return 1.0f; }
	static float GetPreviousTickScale() { return 1.0f; }
	static uint32 GetTickCount() { return 1; }
	static uint32 GetTickCounter() { return m_FrameCounter; }
	static uint32 GetTickAmount(uint32 step) { return step; }
#endif
	// Gates on continuous emitters are evaluated once for the whole update.
	// Alternate the selected tick on long frames without consuming game RNG.
	static uint32 GetEventTick() {
		const uint32 ticks = GetTickCount();
		if(ticks <= 1) return GetTickCounter();
		const uint32 sequence = m_FrameCounter * 0x9E3779B9u;
		return GetTickCounter() - (ticks-1) + (uint32)(((uint64)sequence*ticks) >> 32);
	}
	static float StepFloor(float original = 0.5f) {
		return IsFrameRateFixEnabled() ? 0.1f : original;
	}
	// For a power-of-two period, mask = period - 1. Include all ticks
	// crossed this frame so a two-tick frame cannot skip a staggered job.
	static bool TickMatches(uint32 mask, uint32 offset = 0) {
		return ((GetTickCounter() + offset) & mask) < GetTickCount();
	}
	static uint32 GetTimeStepInMilliseconds() {
#ifdef __vita__
		// Physical.cpp can temporarily replace the step during collision tests.
		if(ms_bFrameRateFixEnabled && ms_fTimeStep == ms_fTickStep)
			return ms_nTickMilliseconds;
#endif
		return (uint32)(ms_fTimeStep * 20.0f);
	}
	static float GetTimeStepInSeconds() { return ms_fTimeStep / 50.0f; }
	static float GetTimeStepNonClipped() { return ms_fTimeStepNonClipped; }
	static uint32 GetPreviousTimeInMilliseconds() { return m_snPreviousTimeInMilliseconds; }
	static float GetTimeStepNonClippedInSeconds() { return ms_fTimeStepNonClipped / 50.0f; }
	static void SetTimeScale(float ts) { ms_fTimeScale = ts; }
};

// Timer functions of the PS2 layer. The handle is one of the hardware counters, extended to 64 bits
void AddVBlankCallback(int32 (*function)(void*), void *data);	// 0x2D9390
int32 VBlankCounter(void*);
void StartTimer(int32 handle);
void StopTimer(int32 handle);
uint64 ReadTimer(int32 handle);
uint64 ReadCycleCounter();
void SetupPerformanceCounters();
void StartGameTimer();
