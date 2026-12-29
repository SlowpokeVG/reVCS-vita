// Camera state measured in original game ticks. On a long update test
// visibility once and use that result for all its ticks.
#pragma once
#include "timer.h"

namespace CameraTicks {
inline bool CheckCollision(int32 &phase, int32 interval)
{
	bool check = false;
	for(uint32 i = 0; i < CTimer::GetTickCount(); ++i){
		if(++phase > interval)
			phase = 1;
		if(phase == 1)
			check = true;
	}
	return check;
}

inline bool LostSight(int32 &remaining, int32 limit, bool clear)
{
	// These six shots test the old counter (post-increment/decrement).
	// Keep the original extra clear tick and expire on the first blocked
	// tick that started at zero, even if it was the second tick of a frame.
	for(uint32 i = 0; i < CTimer::GetTickCount(); ++i){
		if(clear){
			if(remaining++ > limit)
				remaining = limit;
		}else if(remaining-- == 0)
			return true;
	}
	return false;
}

inline uint32 Shake(uint32 random)
{
	// Always consume the game's random word. Only hold the visible sample.
	static uint32 last;
	if(CTimer::GetTickCount())
		last = random;
	return last;
}

inline float CeilingBlend(uint32 phase)
{
	// PS2 divides by six despite a twelve-tick probe interval, so the
	// second half extrapolates through the roof. Match the PSP blend.
	return (phase + 1) / (CTimer::IsFrameRateFixEnabled() ? 12.0f : 6.0f);
}
}
