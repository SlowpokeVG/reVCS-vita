// Per-update rolls only. Keep the caller's random draws and short-circuit order.
#pragma once
#include "timer.h"
#include "../skel/phase.h"

namespace FrameTrials {
inline float rollScale()
{
#ifdef REVCS_TRACE
	if(!revcs::trace::enabled(revcs::trace::RandomRate)) return 1.0f;
#endif
	return CTimer::IsFrameRateFixEnabled() && !CTimer::GetIsPaused() ? CTimer::GetTickScale() : 1.0f;
}

inline float chance(float p)
{
	const float k = rollScale();
	if(k == 1.0f || p <= 0.0f || p >= 1.0f) return p;
#ifdef REVCS_TRACE
	revcs::trace::hit(revcs::trace::RandomRate);
#endif
	return 1.0f - powf(1.0f - p, k);
}

inline uint32 threshold(uint32 below, uint32 range = 65536)
{
	if(rollScale() == 1.0f) return below;
	return (uint32)(chance((float)below / range) * range + 0.5f);
}

// A power-of-two residue test. Rotate the matching bucket to the start
// of the range, so small time changes only affect rolls at the margin.
inline bool masked(uint16 draw, uint32 range, uint32 target = 0)
{
	if(rollScale() == 1.0f) return (draw & (range - 1)) == target;
	const uint32 bucket = (draw - target) & (range - 1);
	return (bucket * (65536 / range) + draw / range) < threshold(65536 / range);
}

// A criminal first looks for a car and only then considers a pedestrian.
// Both outcomes restart the same timer. Preserve the split between outcomes
// as well as the combined probability, including the bias of r16 % 100.
struct CrimeRoll {
	uint32 first, second;
	bool scaled;
	CrimeRoll() {
		const float k = rollScale();
		scaled = k != 1.0f;
		if(!scaled) return;
#ifdef REVCS_TRACE
		revcs::trace::hit(revcs::trace::RandomRate);
#endif
		const float car = 6560.0f / 65536.0f;
		const float any = car + (1.0f - car) / 8.0f;
		const float combined = 1.0f - powf(1.0f - any, k);
		const float a = car * combined / any;
		first = (uint32)(a * 65536.0f + 0.5f);
		second = (uint32)((combined - a) / (1.0f - a) * 65536.0f + 0.5f);
	}
	bool car(uint16 draw) const {
		if(!scaled) return draw % 100 < 10;
		const uint32 bucket = draw % 100;
		return bucket * 655 + (bucket < 36 ? bucket : 36) + draw / 100 < first;
	}
	bool mug(uint16 draw) const {
		if(!scaled) return !(draw & 7);
		return (draw & 7) * 8192u + draw / 8 < second;
	}
};

// Apply only to the vehicle's linear and angular response. Long steps
// already increase the tyre grip limit, so never amplify a slow-frame push.
template <class Vector> inline void pedPush(Vector &force)
{
#ifdef REVCS_TRACE
	if(!revcs::trace::enabled(revcs::trace::PedPush)) return;
#endif
	if(CTimer::IsFrameRateFixEnabled() &&
	   !CTimer::GetIsPaused() && CTimer::GetTickScale() < 1.0f){
		force *= CTimer::GetTickScale();
#ifdef REVCS_TRACE
		revcs::trace::hit(revcs::trace::PedPush);
#endif
	}
}
}
