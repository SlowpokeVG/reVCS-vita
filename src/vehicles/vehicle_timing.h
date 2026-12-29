#pragma once
#include "timer.h"

// Quantities in the original vehicle code are a mix of 30 Hz increments,
// actual time steps and deltas left in memory by the previous update.
namespace VehicleTiming {

// One power per distinct coefficient per update, shared by all vehicles.
// All these calls run on the game thread.
template<unsigned permille>
inline float decay()
{
	const float k = CTimer::GetTickScale();
	if(k == 1.0f) return permille / 1000.0f;
	static float previous = 0.0f, keep = 1.0f;
	if(previous != k){
		previous = k;
		keep = Pow(permille / 1000.0f, k);
	}
	return keep;
}

template<unsigned permille>
inline float blend()
{
	// Keep the literal 0.1 / 0.2 at 30 Hz (1 - 0.9 / 0.8 rounds differently).
	if(CTimer::GetTickScale() == 1.0f) return permille / 1000.0f;
	return 1.0f - decay<1000 - permille>();
}

// Car bombs and blocked traffic count truncated 1/60-second units of
// the physics step. Preserve the original 27 per normal tick, including
// when the simulation covers two ticks at once. Respect slow motion.
inline uint32 timerAmount()
{
	const float step = CTimer::GetTimeStep() * (1000.0f / 60.0f);
	const float k = CTimer::GetTickScale();
	if(k == 1.0f) return (uint32)step;
	return k > 0.0f ? CTimer::GetTickAmount((uint32)(step / k)) : 0;
}

inline int32 dustCount(bool perTick)
{
	const float k = perTick ? CTimer::GetTickScale() : 1.0f;
	const float step = k > 0.0f ? CTimer::GetTimeStep() / k : 0.0f;
	return (int32)MaxF(16.0f - 4.0f*step, 2.0f);
}

template<class T> inline bool countDown(T &remaining)
{
	const int32 n = CTimer::GetTickCount();
	remaining = (int32)remaining > n ? remaining - n : 0;
	return remaining == 0;
}

inline void carWheel(float &speed, float &angle, float drive)
{
	const float k = CTimer::GetTickScale();
	if(drive > 0.0f){
		if(speed < 1.0f) speed -= 0.1f * k;
	}else if(drive < 0.0f){
		if(speed > -1.0f) speed += 0.05f * k;
	}else
		speed *= decay<950>();
	angle += speed * CTimer::GetTimeStep();
}

// Unlike the car, the bike stores the angle traversed in the last frame
// (ProcessWheelRotation already includes the step). Convert back to tick
// units before changing it, then store this frame's angle delta.
inline void bikeWheel(float &delta, float &angle, float drive, bool front)
{
	const float k = CTimer::GetTickScale();
	const float previous = CTimer::GetPreviousTickScale();
	if(previous != 1.0f && previous > 0.0f) delta /= previous;
	if(front)
		delta *= decay<950>();
	else if(drive > 0.0f && delta < 2.0f)
		delta -= 0.2f * k;
	else if(drive < 0.0f && delta > -2.0f)
		delta += 0.1f * k;
	if(k > 0.0f){
		delta *= k;
		angle += delta;
	}
}

inline float buoyancy(float impulse, float momentum)
{
	// Compare momentum with one tick's upward force, then subtract in
	// the same units as this update's impulse.
	momentum *= CTimer::GetTickScale();
	return 4.0f * impulse < momentum ? Max(0.0f, impulse - momentum) : impulse;
}

inline float doorVelocity(float velocity, float impulse, bool boat)
{
	// Delta-v already covers the whole interval. Only the clamp and
	// threshold are specified per reference tick.
	const float k = CTimer::GetTickScale();
	if(k != 1.0f && k > 0.0f) impulse /= k;
	impulse = Clamp(impulse, -0.2f, 0.2f);
	if(Abs(impulse) > 0.002f)
		velocity += impulse * k;
	velocity *= boat ? decay<980>() : decay<945>();
	return Clamp(velocity, -0.3f, 0.3f);
}
}
