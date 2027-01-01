// The help for the sight of the free aiming (src/extras/aimassist.h): who is brought into the sight, that he is followed, and that the player gets away from him.
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <cmath>
#include "../../src/extras/aimassist.h"

static const float TICK = 1.6666667f, SPEED = 0.03f;	// of a stick that is pushed all the way, for a unit of time: 86 degrees a second
static float degrees(float r) { return r * 57.29578f; }

struct sScene {
	sAimView view; sAimAssist help; sAimBody body; float length, moved;
	sScene(float beta, float alpha, float length = TICK) : length(length), moved(0) { view.beta = view.alpha = 0; help.Begin(); body = { this, beta, alpha, 0.03f, 0.065f, 0.11f }; }
	void
	Tick(float side = 0, float up = 0)
	{
		const sAimView before = view;
		const float much = sqrtf(side * side + up * up), gain = help.Gain(view, body) * much * length * SPEED, stick[2] = { side, up };
		view.beta += side * gain; view.alpha += up * gain;
		help.Step(&view, body, stick, length);
		moved = hypotf(view.beta - before.beta, view.alpha - before.alpha);
	}
	float Side() const { return degrees(AimTurn(body.beta - view.beta)); }
};

static void
brought()	// the same with short and long ticks, never past him, also across the seam of the angle
{
	for(float length : { 0.8f, TICK, 2.5f }) for(float start : { 0.25f, -0.25f }) for(float turn : { 0.0f, 3.1f, -3.1f }){
		sScene s(start + turn, 0.05f, length);
		s.view.beta = turn;
		s.help.Bring(s.body);
		float time = 0, last = fabsf(s.Side());
		for(; s.help.phase == sAimAssist::AIM_BROUGHT; time += length){ s.Tick(); assert(fabsf(s.Side()) <= last + 1e-3f); last = fabsf(s.Side()); assert(time < 40); }
		assert(s.help.phase == sAimAssist::AIM_STAYS && last < 0.2f && time >= 8 && time <= 22);
	}
	sScene away(0.3f, 0);	// the stick against it
	away.help.Bring(away.body);
	away.Tick(-1);
	assert(!away.help.Holds());
	for(int i = 0; i < 30; i++) away.Tick(-1);
	assert(away.Side() > 40 && away.help.phase == sAimAssist::AIM_ALONE);
	sScene with(0.3f, 0);	// and with it: he is not overrun at once
	with.help.Bring(with.body);
	for(int i = 0; i < 12; i++) with.Tick(1);
	assert(with.help.Holds() && fabsf(with.Side()) < 2);
}

static void
followed()
{
	sScene s(0.1f, 0);
	s.help.Bring(s.body);
	for(int i = 0; i < 20; i++) s.Tick();
	for(int i = 0; i < 100; i++){ s.body.beta += 0.02f * sinf(i * 0.1f); s.body.alpha += 0.004f * cosf(i * 0.07f); s.Tick(); assert(s.help.Holds() && fabsf(s.Side()) < 0.2f); }
	for(int i = 0; i < 12; i++) s.Tick(0, 0.45f);	// to his head, and there it stays
	const float head = s.view.alpha - s.body.alpha;
	assert(head > 0.03f && head < 0.09f && s.help.Holds());
	for(int i = 0; i < 60; i++){ s.body.beta += 0.01f; s.body.alpha += 0.001f; s.Tick(); }
	assert(s.help.Holds() && fabsf(s.view.alpha - s.body.alpha - head) < 0.02f && s.view.alpha - s.body.alpha > 0.03f);
	// away from him while he runs: no jump, nothing pulls back, and then he is forgotten
	float worst = 0, last = s.moved; int ticks = 0;
	for(; s.help.phase != sAimAssist::AIM_ALONE; ticks++){ s.body.beta += 0.01f; s.Tick(-1); worst = fmaxf(worst, fabsf(s.moved - last)); last = s.moved; assert(ticks < 40); }
	assert(ticks < 30 && worst < 0.04f);
	const float beta = s.view.beta;
	for(int i = 0; i < 20; i++){ s.body.beta += 0.01f; s.Tick(); }
	assert(s.view.beta == beta);
	sScene far(0.1f, 0);	// somebody who is thrown away is not followed
	far.help.Bring(far.body);
	for(int i = 0; i < 20; i++) far.Tick();
	const float was = far.view.beta;
	far.body.beta += 1; far.Tick();
	assert(far.view.beta == was && !far.help.Holds());
}

static void
passed()	// one who walks through a sight that rests, or through one that looks for another
{
	sScene s(0.3f, 0);
	for(int i = 0; i < 60; i++){ s.body.beta -= 0.01f; s.Tick(); assert(s.view.beta == 0 && !s.help.Holds()); }
	// the player himself brings the sight to one who walks, and lets go of the stick
	sScene t(0.12f, 0);
	int i = 0;
	for(; fabsf(t.Side()) > 0.6f; i++){ t.body.beta += 0.002f; t.Tick(0.8f); assert(i < 60); }
	for(i = 0; i < 40; i++){ t.body.beta += 0.002f; t.Tick(); }
	assert(t.help.Holds() && fabsf(t.Side()) < 1.8f);
	t.help.LetGo();
	for(i = 0; i < 30; i++) t.Tick();
	assert(t.help.phase == sAimAssist::AIM_ALONE);
	// slower where he is, with full speed elsewhere
	assert(t.help.Gain(t.view, t.body) < 0.6f);
	t.body.beta += 0.5f; assert(t.help.Gain(t.view, t.body) == 1.0f);
	t.body.who = 0; t.body.beta -= 0.5f; assert(t.help.Gain(t.view, t.body) == 1.0f);
	t.Tick(1); assert(t.help.phase == sAimAssist::AIM_ALONE);
}

static void
chosen()
{
	float a, b;
	assert(AimCost(0.05f, 0, 10, 50, false, &a) && AimCost(0.15f, 0, 10, 50, false, &b) && a < b);
	assert(AimCost(0.15f, 0, 10, 50, true, &b) && b < a);		// the one who shoots at the player comes first
	assert(AimCost(0.0f, 0, 10, 50, false, &a) && AimCost(0.0f, 0, 30, 50, false, &b) && a < b);
	assert(!AimCost(0.4f, 0, 20, 50, true, &a) && AimCost(0.5f, 0, 3, 50, false, &a));	// close: also further to the side
	assert(!AimCost(0, 0.6f, 20, 50, true, &a) && !AimCost(0, 0, 51, 50, true, &a));
	assert(AimCostNext(0.2f, 0, 10, 50, 1, &a) && AimCostNext(0.5f, 0, 10, 50, 1, &b) && a < b && !AimCostNext(0.2f, 0, 10, 50, -1, &a) && !AimCostNext(0, 0, 10, 50, 1, &a));
}

int main() { brought(); followed(); passed(); chosen(); puts("aim assist: brought to him, followed, left, passed by, chosen"); }
