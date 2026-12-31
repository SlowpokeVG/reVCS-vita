// Exercise the actual drivetrain and suspension coefficients outside the game.
#include "timer.h"
#include "vehicle_timing.h"
#include "handling.h"
#include "physical.h"
#include "sprite_skip.h"
#include <assert.h>
extern "C" int puts(const char *);

float CTimer::ms_fTimeStep, CTimer::ms_fTickScale, CTimer::ms_fPreviousTickScale;
uint32 CTimer::ms_nTickCount;

static void closeTo(float actual, float expected)
{
	assert(Abs(actual - expected) < 0.00001f);
}

static void step(float ticks, float previous = 1.0f)
{
	CTimer::ms_fTickScale = ticks;
	CTimer::ms_fPreviousTickScale = previous;
	CTimer::ms_fTimeStep = ticks * 1.668327f;
}

static void vehicleSteps()
{
	using namespace VehicleTiming;
	step(1.0f);
	// A reference tick must reproduce the original constants exactly.
	assert(blend<750>() == 0.75f && blend<100>() == 0.1f && blend<200>() == 0.2f);
	assert(doorVelocity(0.0f, 0.2f, false) == 0.2f * 0.945f);
	const float intervals[] = {0.5f, 1.0f, 1.25f, 1.5f, 2.0f};
	for(unsigned i=0; i<sizeof(intervals)/sizeof(*intervals); ++i){
		const float k = intervals[i];
		step(k);
		closeTo(1.0f - blend<750>(), Pow(0.25f, k));
		closeTo(1.0f - blend<100>(), Pow(0.9f, k));
		closeTo(1.0f - blend<200>(), Pow(0.8f, k));
		// A slow rise should retain the water impulse even on short
		// frames. A fast one must still be cut on the longest frame.
		closeTo(buoyancy(2.0f * k, 7.9f), 2.0f * k);
		assert(buoyancy(2.0f * k, 8.1f) == 0.0f);
		closeTo(doorVelocity(0.0f, 0.25f*k, false), Min(0.3f, 0.2f*k*Pow(0.945f,k)));
		closeTo(doorVelocity(0.1f, 0.0015f*k, true), 0.1f*Pow(0.98f,k));
		assert(dustCount(true) == 9);
		assert(dustCount(false) == (int32)MaxF(16.0f - 4.0f*CTimer::GetTimeStep(), 2.0f));
		float v = 0, angle = 0;
		carWheel(v, angle, 1);
		closeTo(v, -0.1f*k);
		closeTo(angle, v*CTimer::GetTimeStep());
		carWheel(v, angle, -1);
		closeTo(v, -0.05f*k);
		carWheel(v, angle, 0);
		closeTo(v, -0.05f*k*Pow(0.95f,k));
	}
	// Ground contact wrote 0.4 radians over two ticks. Switching to
	// half a tick in the air must not turn that delta into a new speed.
	float delta = 0.4f, angle = 0;
	step(0.5f, 2.0f);
	bikeWheel(delta, angle, 1, false);
	closeTo(delta, 0.05f);
	step(1.5f, 0.5f);
	bikeWheel(delta, angle, -1, false);
	closeTo(delta, 0.375f);
	closeTo(angle, 0.425f);
	step(2.0f, 1.5f);
	bikeWheel(delta, angle, 0, true);
	closeTo(delta, 0.5f*0.95f*0.95f);

	uint8 horn = 1;
	uint16 lift = 20;
	int8 collision = 1;
	CTimer::ms_nTickCount = 0;
	assert(!countDown(horn) && horn == 1);
	CTimer::ms_nTickCount = 2;
	assert(countDown(horn) && !horn && countDown(collision) && !collision);
	for(int i=0; i<9; ++i) assert(!countDown(lift));
	assert(countDown(lift) && !lift);
}

static void suspension()
{
	step(1.0f);
	SuspensionStep base(0.1f, false);
	assert(base.passes == 1 && base.step == CTimer::GetTimeStep());
	assert(base.damping == 0.1f * base.step);
	SuspensionStep heavy(0.1f, true);
	assert(heavy.damping == 0.25f);
	const float durations[] = { 0.5f, 0.75f, 1.01f, 1.25f, 1.5f, 1.998f, 2.0f };
	for(unsigned i = 0; i < sizeof(durations) / sizeof(float); i++){
		float ticks = durations[i];
		step(ticks);
		SuspensionStep s(0.1f, false);
		assert(s.passes == (ticks > 1.05f ? 2 : 1));
		closeTo(s.step * s.passes, CTimer::GetTimeStep());
		closeTo(Pow(1.0f - s.damping, s.passes), Pow(1.0f - base.damping, ticks));
	}
}

struct Engine {
	float rev, force, shiftTime;
	DriveHistory history;
	uint8 gear;
	Engine() : rev(0.5f), force(0.4f), shiftTime(0.0f), gear(1) {
		history.shiftLeft = 0.0f;
		history.target = 1.0f;
	}
	float drive(cTransmission &box, float velocity, bool fix = true, uint8 wheels = 2) {
		return box.CalculateDriveAcceleration(1.0f, gear, shiftTime, velocity, &rev, &force, wheels, 0, fix ? &history : nil);
	}
};

static void transmission()
{
	cTransmission box = {};
	box.nNumberOfGears = 2;
	box.fMaxReverseVelocity = -1.0f;
	box.fMaxVelocity = 2.0f;
	box.fEngineAcceleration = 0.5f;
	box.fEngineInertia = 0.7f;
	box.Gears[1].fShiftUpVelocity = 1.0f;
	box.Gears[1].fMaxVelocity = 1.1f;
	box.Gears[2].fShiftDownVelocity = 0.8f;
	box.Gears[2].fShiftUpVelocity = box.Gears[2].fMaxVelocity = 2.0f;
	step(1.0f);
	Engine original, fixed;
	const float v[] = { 0.4f, 0.6f, 1.01f, 1.02f, 1.12f, 0.7f, 0.6f, 0.5f };
	for(unsigned i = 0; i < sizeof(v) / sizeof(float); i++){
		assert(original.drive(box, v[i], false) == fixed.drive(box, v[i]));
		assert(original.gear == fixed.gear && original.rev == fixed.rev && original.force == fixed.force);
	}
	// One full-drive tick and one inertia tick, across the shift boundary.
	Engine single, two, fractional;
	float sum = single.drive(box, 1.05f);
	sum += single.drive(box, 1.05f);
	step(2.0f);
	closeTo(two.drive(box, 1.05f), sum);
	closeTo(two.force, single.force);
	closeTo(two.rev, single.rev);
	step(1.5f);
	float part = fractional.drive(box, 1.05f);
	assert(fractional.history.shiftLeft == 0.5f);
	step(0.5f, 1.5f);
	part += fractional.drive(box, 1.05f);
	closeTo(part, sum);
	closeTo(fractional.force, single.force);
	closeTo(fractional.rev, single.rev);
	step(1.5f);
	Engine airborne;
	airborne.drive(box, 1.05f);
	airborne.drive(box, 1.05f, true, 0);
	assert(airborne.history.shiftLeft == 0.0f && airborne.force == 0.1f);
	// A change in revs comes from the previous step, not the new one.
	Engine a, b;
	step(1.0f);
	a.drive(box, 0.6f);
	step(1.0f, 2.0f);
	const float f = 0.3333f;
	const float delta = (0.6f + f) / (1.0f + f) - b.rev;
	b.drive(box, (b.rev + delta * 2) * (1.0f + f) - f);
	closeTo(a.force, b.force);
}

static void quads()
{
	using namespace gfx;
	State s = {};
	ScreenVertex v[4] = {};
	s.prim = 0x50;
	s.alpha = 0x48;
	s.frame = 255ull << 56;
	s.zbuf = 1ull << 32;
	assert(InvisibleQuad(s, v, 4));
	v[3].colour[3] = 1;
	assert(!InvisibleQuad(s, v, 4)); // black but not alpha zero
	v[3].colour[3] = 0;
	s.frame = 0;
	assert(!InvisibleQuad(s, v, 4));
	s.frame = 255ull << 56;
	s.zbuf = 0;
	assert(!InvisibleQuad(s, v, 4));
	s.test = 1 | 6 << 1;
	assert(InvisibleQuad(s, v, 4)); // GREATER 0 with KEEP
	s.test |= 1 << 12;
	assert(!InvisibleQuad(s, v, 4));
	s.test = 1 | 6 << 1 | 1 << 14;
	assert(!InvisibleQuad(s, v, 4));
	s.test = 1 | 6 << 1;
	s.tex0 = 1ull << 35;
	assert(!InvisibleQuad(s, v, 4));
	// black that is added
	s = {};
	s.prim = 0x50;
	s.alpha = 0x68;
	s.zbuf = 1ull << 32;
	for(ScreenVertex &corner : v) corner.colour[3] = 128;
	assert(AddsItsColour(s) && IsBlack(v, 4));
	v[2].colour[1] = 1;
	assert(!IsBlack(v, 4));
	assert(IsBlack(v, 2));
	s.alpha = 0x44; // black that covers
	assert(!AddsItsColour(s));
	s.alpha = 0x48;
	assert(AddsItsColour(s));
	s.prim = 0x70; // fog has a colour of its own
	assert(!AddsItsColour(s));
	s.prim = 0x10; // nothing is added without the blending
	assert(!AddsItsColour(s));
	s.prim = 0x50;
	s.tex0 = 2ull << 35; // HIGHLIGHT adds the alpha to the colour
	assert(!AddsItsColour(s));
	s.tex0 = 0;
	s.zbuf = 0; // it writes its depth
	assert(!AddsItsColour(s));
	s.zbuf = 1ull << 32;
	s.test = 1 << 14;
	assert(!AddsItsColour(s));
}

int main()
{
	vehicleSteps();
	suspension();
	transmission();
	quads();
	puts("Vehicle timing: wheel spin, boat input, buoyancy, doors, dust, counters, gear changes and suspension passed. Sprite write guards passed.");
}
