#include "timer.h"
#include "game.h"
#include "dmaudio.h"

#define CYCLES_PER_MILLISECOND 147456

#ifdef __vita__
#include "../skel/window.h"
extern bool gRealTime;
extern "C" char *getenv(const char *);

bool CTimer::ms_bFrameRateFixEnabled;
float CTimer::ms_fTickScale = 1.0f, CTimer::ms_fPreviousTickScale = 1.0f, CTimer::ms_fTickStep = 1.0f;
uint32 CTimer::ms_nTickCount = 1, CTimer::ms_nTickOffset, CTimer::ms_nTickMilliseconds = 20;

// PSP Recomp tools/fps/vcs_fps.hpp, frame_begin and ms_clock. The
// simulation counts 33 game ms per two PSP blanks. The scheduler and
// unscaled clocks still measure the actual duration of a Vita picture.
static const uint32 PSP_TICK_US = 2 * 16683;
static const float PSP_STEP = PSP_TICK_US / 20000.0f;
// Keep the scaled float tick directly in fixed point. 28 fractional bits
// represent every normal step from the 0.1 floor to the two-tick ceiling.
// Converting it back to whole bus cycles first shifts event boundaries.
static const uint32 TICK_UNITS = 1u << 28;
static double gameFraction;
static uint32 unclippedFraction, pauseFraction, tickFraction;
static uint32 tickStartPhase, tickUnits = TICK_UNITS;

// Integer ramps: the difference between the rounded totals at the ends
// of this tick. All consumers see the same amount without per-object state.
uint32 CTimer::GetTickAmount(uint32 step)
{
	if(tickUnits == TICK_UNITS)
		return step;
	const uint64 phase = ((uint64)tickStartPhase * step + TICK_UNITS / 2) % TICK_UNITS;
	return (uint32)((phase + (uint64)tickUnits * step) / TICK_UNITS);
}

static uint32 Milliseconds(uint32 cycles, uint32 &fraction)
{
	fraction += cycles % CYCLES_PER_MILLISECOND;
	uint32 ms = cycles / CYCLES_PER_MILLISECOND;
	if(fraction >= CYCLES_PER_MILLISECOND){
		fraction -= CYCLES_PER_MILLISECOND;
		ms++;
	}
	return ms;
}
#endif

extern uint32 suspendDepth;

// 0x3D72B8.. in this order: the file's initialised data
uint32 CTimer::m_snTimeInMillisecondsPauseMode = 1;
int32 unk_3D72BC = 0;	// not referenced here
static int32 timerHandle = -1;
int32 CTimer::m_sbInstalledVBlankCounter = 0;
uint32 CTimer::m_snVBlankCount = 0;
static uint64 lastTimerValue = 0;

extern "C" int32 InitTimers(int32 mode);	// 0x3681B0..: the timer library of the SDK, names ours
extern "C" int32 AllocTimer();	// 0x368C98
extern "C" int32 SetTimer(int32 handle, uint64 value);	// 0x368DC8

// Handlers of the hardware interrupts: a cause is enabled as long as it has a handler. Names ours, the extern "C" ones are the SDK's
extern "C" int32 AddIntcHandler2(int32 cause, int32 (*handler)(int32), int32 next, void *arg);	// 0x467390, system call 16
extern "C" int32 RemoveIntcHandler(int32 cause, int32 id);	// 0x4673A0, system call 17
extern "C" int32 EnableIntc(int32 cause);	// 0x467F78
extern "C" int32 DisableIntc(int32 cause);	// 0x467F10
static int32 numInterruptHandlers[16];	// 0x520648

int32 AddInterruptHandler(int32 cause, int32 (*handler)(int32), int32 next, void *arg)
{
	int32 id = AddIntcHandler2(cause, handler, next, arg);
	if(++numInterruptHandlers[cause] == 1)
		EnableIntc(cause);
	return id;
}

int32 RemoveInterruptHandler(int32 cause, int32 id)
{
	if(--numInterruptHandlers[cause] == 0)
		DisableIntc(cause);
	return RemoveIntcHandler(cause, id);
}

void SetupPerformanceCounters()
{
	if(timerHandle < 0){
		InitTimers(0);
		timerHandle = AllocTimer();
		SetTimer(timerHandle, 0);
	}
	StartTimer(timerHandle);
}

void StartGameTimer() { StartTimer(timerHandle); }

int32 VBlankCounter(void*) { CTimer::m_snVBlankCount++; PC_ONLY(return 0;) }	// no return value, nobody reads it

void CTimer::Initialise()
{
#ifdef __vita__
	const char *fix = getenv(GAME_ENV "FPS_FIX");
	ms_bFrameRateFixEnabled = gRealTime && !(fix && fix[0] == '0');
	ms_fPreviousTickScale = ms_fTickScale = ms_fTickStep = 1.0f;
	ms_nTickCount = 1;
	ms_nTickOffset = 0;
	ms_nTickMilliseconds = 20;
	gameFraction = 0.5;
	unclippedFraction = pauseFraction = 0;
	tickFraction = TICK_UNITS / 2;	// round cumulative ticks to nearest
	tickUnits = TICK_UNITS;
#endif
	if(!m_sbInstalledVBlankCounter){
		AddVBlankCallback(VBlankCounter, nil);
		m_sbInstalledVBlankCounter = 1;
	}
	m_UserPause = false;
	m_CodePause = false;
	m_snTimeInMilliseconds = 1;
	m_snPreviousTimeInMilliseconds = 0;
	ms_fTimeScale = 1.0f;
	ms_fTimeStep = 1.0f;
	suspendDepth = 0;
	m_snFrameTimeInScanLines = 0;
	m_snTimeInMillisecondsNonClipped = 0;
	m_snFrameTimeInCycles = 0;
	SetupPerformanceCounters();
	if(timerHandle >= 0)
		StopTimer(timerHandle);
	m_FrameCounter = 0;
	m_snTimeInMilliseconds = m_snPreviousTimeInMilliseconds;
	DMAudio.ResetTimers(m_snTimeInMilliseconds);
}

void CTimer::Shutdown()
{
	StopTimer(timerHandle);
}

void CTimer::Update()
{
#ifdef __vita__
	ms_fPreviousTickScale = ms_fTickScale;
#endif
	m_snPreviousTimeInMilliseconds = m_snTimeInMilliseconds;
	uint64 now = ReadTimer(timerHandle);
	m_snFrameTimeInCycles = (uint32)(now - lastTimerValue);
	lastTimerValue = now;
	REPLAY(ReplayFrameTime(&m_snFrameTimeInCycles);)
#ifdef __vita__
	const uint32 elapsed = m_snFrameTimeInCycles;
	if(ms_bFrameRateFixEnabled)
		m_snTimeInMillisecondsPauseMode += Milliseconds(m_snFrameTimeInCycles, pauseFraction);
	else
#endif
		m_snTimeInMillisecondsPauseMode += m_snFrameTimeInCycles / CYCLES_PER_MILLISECOND;
	if(m_UserPause || m_CodePause){
		ms_fTimeStepPauseMode = m_snFrameTimeInCycles * ms_fTimeScale * (0.05f / CYCLES_PER_MILLISECOND);
		m_snFrameTimeInCycles = 0;
	}
#ifdef __vita__
	const bool adjust = ms_bFrameRateFixEnabled && CRecordDataForGame::RecordingState != 2;
	if(adjust){
		const uint32 scaled = (uint32)(ms_fTimeScale * m_snFrameTimeInCycles);
		m_snTimeInMillisecondsNonClipped += Milliseconds(scaled, unclippedFraction);
	}else
#endif
	{
		const uint32 ms = (uint32)(ms_fTimeScale * m_snFrameTimeInCycles * (1.0f / CYCLES_PER_MILLISECOND));
		m_snTimeInMilliseconds += ms;
		m_snTimeInMillisecondsNonClipped += ms;
	}
	ms_fTimeStep = m_snFrameTimeInCycles * ms_fTimeScale * (0.05f / CYCLES_PER_MILLISECOND);
#ifdef __vita__
	// Replay supplies exactly two PS2 blanks on a normal game update.
	// Treat that as one PSP step, preserving the k == 1 fast paths.
	if(adjust && m_snFrameTimeInCycles == 2 * CYCLES_PER_VBLANK)
		ms_fTimeStep = PSP_STEP * ms_fTimeScale;
#endif
	SetupPerformanceCounters();
	// Short updates without a displayed picture must not simulate 10 ms
	// of movement per update. Keep the old guard for recordings.
	float floor = 0.5f;
#ifdef __vita__
	if(adjust) floor = StepFloor();
#endif
	if(ms_fTimeStep < floor && !m_UserPause && !m_CodePause && !CSpecialFX::bSnapShotActive)
		ms_fTimeStep = floor;
	ms_fTimeStepNonClipped = ms_fTimeStep;
	SetupPerformanceCounters();
	if(CRecordDataForGame::RecordingState != 2){
		ms_fTimeStep = MinF(50.0f * (1.0f / 15.0f), ms_fTimeStep);
		if(!IsFrameRateFixEnabled())
			m_snTimeInMilliseconds = Min(m_snTimeInMilliseconds, m_snPreviousTimeInMilliseconds + 60);
	}
	if(CRecordDataForChase::Status == 1){
		ms_fTimeStep = 1.0f;
		m_snTimeInMilliseconds = m_snPreviousTimeInMilliseconds + 16;
	}
#ifdef __vita__
	ms_fTickScale = 1.0f;
	tickUnits = TICK_UNITS;
	ms_nTickCount = 1;
	ms_fTickStep = ms_fTimeStep;
	ms_nTickMilliseconds = (uint32)(ms_fTimeStep * 20.0f);
	if(adjust && CRecordDataForChase::Status != 1){
		if(ms_fTimeStep > 0.0f){
			// Use the final scaled and clipped physics step including the
			// short-frame floor. Distribute whole game ms independently
			// of the number of frames presented or collision substeps.
			ms_fTickScale = ms_fTimeStep * (1.0f / PSP_STEP);
			tickUnits = (uint32)(ms_fTickScale * TICK_UNITS);
			// PSP Recomp computes game ms from the step at double
			// precision independently of its single-precision tick scale.
			gameFraction += 33.0 * ((double)ms_fTimeStep / PSP_STEP);
			ms_nTickMilliseconds = (uint32)gameFraction;
			gameFraction -= ms_nTickMilliseconds;
			m_snTimeInMilliseconds += ms_nTickMilliseconds;
		}else{
			// Frozen photo and pause keep menus and sound advancing.
			// No game ms accrue and no fractional game time is discarded.
			const float raw = MinF(elapsed * (30.0f / (1000 * CYCLES_PER_MILLISECOND)), 2.0f);
			// A backend with no delta must not produce an invalid divisor.
			if(raw > 0.0f) ms_fTickScale = raw;
			tickUnits = (uint32)(TICK_UNITS * raw);
		}
		tickStartPhase = (tickFraction + TICK_UNITS / 2) % TICK_UNITS;
		tickFraction += tickUnits;
		ms_nTickCount = tickFraction / TICK_UNITS;
		tickFraction %= TICK_UNITS;
		ms_nTickOffset += ms_nTickCount - 1;
	}
#endif
	m_FrameCounter++;
}

void CTimer::Suspend()
{
	++suspendDepth;
}

void CTimer::Resume()
{
	if(--suspendDepth)
		return;
	StartGameTimer();
}

uint32 CTimer::GetCyclesPerMillisecond() { return CYCLES_PER_MILLISECOND; }
uint64 CTimer::GetCyclesPerFrame() { return ReadCycleCounter(); }
bool CTimer::GetIsSlowMotionActive() { return ms_fTimeScale < 1.0f; }
void CTimer::Stop() { StopTimer(timerHandle); }
void CTimer::StartUserPause() { m_UserPause = true; }
void CTimer::EndUserPause() { m_UserPause = false; }

// Not in Vice City, names ours
uint32 GetTimeInMicroseconds()	// 0x2B50D0
{
	uint32 milliseconds = CTimer::GetCyclesPerFrame() / CTimer::GetCyclesPerMillisecond();
	return milliseconds * 1000;
}

float GetTimeInSeconds()	// 0x2B5118
{
	uint32 milliseconds = CTimer::GetCyclesPerFrame() / CTimer::GetCyclesPerMillisecond();
	return milliseconds / 1000.0f;
}

// Data that is declared elsewhere; values from the original executable (pc/data.py)
uint32 CTimer::m_snTotalTimePlayedInMilliseconds;	// 0x488284, saved
uint32 suspendDepth;	// 0x3D99EC
uint32 CTimer::m_FrameCounter;	// 0x3D9B6C
uint32 CTimer::m_snTimeInMilliseconds;	// 0x3D9B70
float CTimer::ms_fTimeStep;	// 0x3D9B8C
float CTimer::ms_fTimeStepPauseMode;	// 0x4CD174, name ours
uint32 CTimer::m_snPreviousTimeInMilliseconds;	// 0x3D9BC4
bool CTimer::m_CodePause;	// 0x3D9C68
bool CTimer::m_UserPause;	// 0x3D9CB4
float CTimer::ms_fTimeScale;	// 0x3D9CE4
float CTimer::ms_fTimeStepNonClipped;	// 0x3D9D9C
uint32 CTimer::m_snTimeInMillisecondsNonClipped;	// 0x3DA0D4
uint32 CTimer::m_snFrameTimeInCycles;	// 0x3DA0D8
uint32 CTimer::m_snFrameTimeInScanLines;	// 0x3DA0DC

// Data that other files use (values and addresses from the original program)
