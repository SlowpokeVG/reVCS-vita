#include "handling.h"
#include "timer.h"

// names ours
float ENGINE_FREE_REV_RATE = 0.1f, ENGINE_FORCE_SMOOTHING = 0.85f;
float CHEAT1_SPEED_MULT = 1.2f, CHEAT2_ACCELERATION_MULT = 2.0f, CHEAT1_INERTIA_MULT = 0.75f, CHEAT2_INERTIA_MULT = 0.5f;
float GEAR_SPEED_LIMIT_RANGE = 0.05f;

// Integrate x <- a*x + (1-a)*target over part of a tick. The engine keeps
// the final x, while the tyres receive the mean of the post-update forces.
static float
DriveTicks(float &x, float target, float ticks)
{
	const float a = ENGINE_FORCE_SMOOTHING;
	if(ticks == 1.0f){
		x = a * x + (1.0f - a) * target;
		return x;
	}
	if(ticks <= 0.0f) return 0.0f;
	const float decay = Pow(a, ticks);
	const float sum = ticks * target + (x - target) * (a * (1.0f - decay) / (1.0f - a));
	x = target + (x - target) * decay;
	return sum;
}

static float
EngineLoad(cTransmission &box, uint8 gear, float speed, uint8 cheat, float &rev, float &force,
           DriveHistory *history)
{
	const cGear &band = box.Gears[gear];
	float r;
	if(gear <= 1){
		const float f = box.fMaxVelocity / box.nNumberOfGears * 0.3333f;
		r = gear == 0 ? (f - speed) / (f - band.fShiftDownVelocity) : (speed + f) / (band.fShiftUpVelocity + f);
	}else
		r = (speed - band.fShiftDownVelocity) / (band.fShiftUpVelocity - band.fShiftDownVelocity);

	const float ticks = history ? CTimer::GetTickScale() : 1.0f;
	float d = r - rev;
	// Speed was integrated during the previous step. The jump between
	// two different gear bands, however, always lasts one original tick.
	if(history && history->shiftLeft == 0.0f && CTimer::GetPreviousTickScale() != 1.0f)
		d /= CTimer::GetPreviousTickScale();
	if(cheat == 1) d *= CHEAT1_INERTIA_MULT;
	else if(cheat == 2) d *= CHEAT2_INERTIA_MULT;
	const float target = MaxF(MinF(1.0f - d * box.fEngineInertia, 1.0f), 0.1f);
	if(history && history->shiftLeft > 0.0f){
		const float full = MinF(ticks, MaxF(history->shiftLeft - 1.0f, 0.0f));
		const float jump = MinF(ticks - full, MinF(history->shiftLeft, 1.0f));
		float sum = full + DriveTicks(force, target, jump);
		sum += DriveTicks(force, history->target, ticks - full - jump);
		history->shiftLeft = MaxF(history->shiftLeft - ticks, 0.0f);
		if(history->shiftLeft == 0.0f) rev = r;
		return sum / ticks;
	}
	if(history) history->target = target;
	rev = r;
	return DriveTicks(force, target, ticks) / ticks;
}

float cTransmission::CalculateDriveAcceleration(const float &gasPedal, uint8 &gear, float &gearChangeCount, const float &velocity, float *engineRev, float *engineForce, uint8 nDriveWheels, uint8 cheat, DriveHistory *history)
{
	static float fAcceleration = 0.0f;
	static float fVelocity;
	static float fCheat;

	fVelocity = velocity;
	if(fVelocity < fMaxReverseVelocity)
		return 0.0f;
	if(fVelocity > fMaxVelocity)
		return 0.0f;

	if(history && !nDriveWheels) history->shiftLeft = 0.0f;
	const uint8 before = gear;
	if(fVelocity > Gears[gear].fShiftUpVelocity){
		if(gear != 0 || gasPedal > 0.0f) gear++;
	}else if(fVelocity < Gears[gear].fShiftDownVelocity && gear != 0){
		if(gear != 1 || gasPedal < 0.0f) gear--;
	}
	if(gear != before){
		// The original shift is one tick at full drive followed by one
		// tick of inertia. A long update may include part of both.
		const float full = CalculateDriveAcceleration(gasPedal, gear, gearChangeCount, fVelocity, nil, nil, 0, 0);
		if(!history || !engineRev || !engineForce || !nDriveWheels) return full;
		history->shiftLeft = 2.0f;
		if(CTimer::GetTickScale() <= 1.0f){
			history->shiftLeft -= CTimer::GetTickScale();
			return full;
		}
		return full * EngineLoad(*this, gear, fVelocity, cheat, *engineRev, *engineForce, history);
	}

	float speedMul, accelMul;
	if(nNumberOfGears == 1){
		speedMul = 1.0f;
		accelMul = 1.0f;
	}else if(gear == 0){
		accelMul = 1.0f;
		speedMul = 4.5f;
	}else{
		float f = 1.0f - (gear - 1.0f) / (nNumberOfGears - 1.0f);
		if(Flags & TRANSMISSION_FLAG_1)
			speedMul = 5.0f * f * f + 1.0f;
		else if(Flags & TRANSMISSION_FLAG_2)
			speedMul = 4.0f * f * f + 1.0f;
		else
			speedMul = 3.0f * f * f + 1.0f;
		accelMul = 1.0f;
	}

	fCheat = 1.0f;
	if(cheat == 1)
		fCheat = CHEAT1_SPEED_MULT;
	else if(cheat == 2)
		accelMul *= CHEAT2_ACCELERATION_MULT;

	float acceleration = fEngineAcceleration * accelMul * speedMul * fCheat * 0.4f;
	fAcceleration = gasPedal * acceleration * CTimer::GetTimeStep();
	if(engineRev && engineForce){
		if(nDriveWheels == 0){
			*engineRev = MinF(*engineRev + ENGINE_FREE_REV_RATE * Abs(gasPedal) * CTimer::GetTimeStep() / fEngineInertia, 1.0f);
			*engineForce = 0.1f;
		}else{
			fAcceleration *= EngineLoad(*this, gear, fVelocity, cheat, *engineRev, *engineForce, history);
		}
	}

	float limit;
	if(Gears[gear].fMaxVelocity < 0.0f && fVelocity < (limit = fCheat * Gears[gear].fMaxVelocity))
		fAcceleration *= 1.0f - MinF((limit - fVelocity) / GEAR_SPEED_LIMIT_RANGE, 1.0f);
	else if(Gears[gear].fMaxVelocity > 0.0f && fVelocity > (limit = fCheat * Gears[gear].fMaxVelocity))
		fAcceleration *= 1.0f - MinF((fVelocity - limit) / GEAR_SPEED_LIMIT_RANGE, 1.0f);
	return fAcceleration;
}

void cTransmission::CalculateGearForSimpleCar(float speed, uint8 &gear)
{
	int32 current = gear;
	if(speed > Gears[current].fShiftUpVelocity)
	{
		int32 n = nNumberOfGears, next = current + 1;
		gear = n < next ? n : next;
	}
	else if(speed < Gears[current].fShiftDownVelocity)
		gear = MaxR(current - 1, 0);
}
