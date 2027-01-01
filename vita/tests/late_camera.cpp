// The camera that the stick turns from picture to picture (src/fakersl/latecamera.h): its formulas, and the game and its pictures together.
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include "../../src/fakersl/latecamera.h"

static const double PI = 3.14159265358979;
static double degrees(double r) { return r * 180 / PI; }

// The same in very small steps
static void
steps(sLookState *s, const sLookFilter &f, double side, double up, double time)
{
	enum { NUM = 20000 };
	const double h = time / NUM;
	double v = s->turning, w = s->rising, y = s->behind;
	for(int i = 0; i < NUM; i++){	// midpoints
		const double v1 = v + (side - v) * f.turn * h / 2, w1 = w + (up - w) * f.speed * h / 2, y1 = y + (w - y * f.follow) * h / 2;
		s->beta += v1 * h; s->alpha += y1 * f.follow * h;
		v += (side - v1) * f.turn * h; y += (w1 - y1 * f.follow) * h; w += (up - w1) * f.speed * h;
	}
	s->turning = v; s->rising = w; s->behind = y; s->at += time;
}

static void
formulas()
{
	const sLookFilter filters[] = { { 0.27f, 1.33f, 0.187f }, { 0.186f, 0.186f, 0.41f }, { 0.3f, 0.25f, 0.25f }, { 0.3f, 0.25f, 0.2500001f } };
	for(const sLookFilter &f : filters){
		sLookState a, b;
		a.Begin(100.0); b = a;
		const double inputs[][3] = { { 0.05, -0.03, 1.667 }, { -0.05, 0.03, 0.8 }, { 0.0, 0.0, 3.3 }, { 0.01, 0.0, 0.1 }, { 0.0, 0.02, 1.0 } };
		for(auto &i : inputs){
			a.Advance(f, i[0], i[1], a.at + i[2]);
			steps(&b, f, i[0], i[1], i[2]);
			assert(fabs(a.at - b.at) < 1e-9 && fabs(a.beta - b.beta) < 2e-6 && fabs(a.alpha - b.alpha) < 2e-6);
			assert(fabs(a.turning - b.turning) < 2e-6 && fabs(a.rising - b.rising) < 2e-6 && fabs(a.behind - b.behind) < 2e-6);
		}
		for(int i = 0; i < 200; i++) a.Advance(f, 0.0f, 0.0f, a.at + 1.0);
		assert(a.Rests());	// it stops, and what was still to go is not lost
		sLookState c = a;
		a.Advance(f, 0.0f, 0.0f, a.at + 50.0);
		assert(a.beta == c.beta && a.alpha == c.alpha);
	}
}

static void
turning()
{
	for(int n = 0; n < 1000; n++){
		auto any = [](double most){ return (rand() / (double)RAND_MAX * 2 - 1) * most; };
		sLookTurn t = { (float)any(0.06), (float)any(0.06), { (float)any(1000), (float)any(1000), (float)any(50) }, 1.0f };
		const double beta = any(PI), alpha = any(1.2), far = 2 + any(1.5);
		auto front = [](double b, double a, double *f){ f[0] = -cos(b) * cos(a); f[1] = -sin(b) * cos(a); f[2] = sin(a); };	// as CCam has it
		double f[3], g[3];
		front(beta, alpha, f);
		front(beta + t.beta, alpha + t.alpha, g);
		float at[3], position[3], right[3] = { (float)-sin(beta), (float)cos(beta), 0 }, up[3];
		for(int i = 0; i < 3; i++){ at[i] = f[i]; position[i] = t.target[i] - far * f[i]; }
		up[0] = right[1] * at[2]; up[1] = -right[0] * at[2]; up[2] = right[0] * at[1] - right[1] * at[0];
		float *const axes[3] = { right, up, at };
		TurnPose(t, position, axes);
		for(int i = 0; i < 3; i++) assert(fabs(at[i] - g[i]) < 2e-5 && fabs(position[i] - (t.target[i] - far * g[i])) < 3e-4);
		assert(fabs(right[2]) < 2e-5 && fabs(at[0] * up[0] + at[1] * up[1] + at[2] * up[2]) < 2e-5 && fabs(right[0] * at[0] + right[1] * at[1]) < 2e-5);
	}
}

// ----- the game and its pictures: ticks of 1.667 units, two pictures for each, drawn when the game is already busy with the next ticks. quick: the camera "NEW, FAST".
// late: when the first picture of a tick begins, in ms after it. 39 on the stand; the console was at 38 on average and at 85 in the worst case
static double stickAt(int kind, double ms)
{
	if(kind == 0) return ms > 500 && ms < 1300 ? 127 : 0;
	if(kind == 1) return ms > 500 && ms < 2500 ? (((int)((ms - 500) / 350) & 1) ? -127 : 127) : 0;
	return ms > 500 && ms < 3000 ? 100 * sin((ms - 500) / 900 * 2 * PI) : 0;
}

struct sGame {
	enum { TICKS = 200 };
	sLookTick ticks[TICKS];
	double beta[TICKS], alpha[TICKS];	// what the camera of the game shows
};

static void
together(int kind, bool car, float quick, double late)
{
	static sGame g;
	memset(&g, 0, sizeof(g));
	const double DT = 5.0 / 3.0, TICK = 1000 / 30.0;
	const double keep = pow(car ? 0.85 : 0.8, DT), kept = car ? keep : 1 - keep, follow = 1 - pow(car ? 0.5 : 0.8, DT);
	const double gain = 0.007 * 0.007 / 14 / 80 * 70 * (car ? 0.8 : 1);
	sLookState own, shown, looking;
	own.Begin(0); looking.Begin(0); shown.Begin(0);
	sLookLag lag = { 0, 0 };
	double old = 0, oldSpeed = 0, oldAlpha = 0, oldTarget = 0, oldRise = 0;	// the filter of the game as it was
	double lastBeta = 0, lastStep = 0, most = 0, roughest = 0, moved = 0, worstEnd = 0, longest = 0, lagged = 0;
	double target = 0, alpha = 0, beta = 0;
	bool haveShown = false;
	for(int n = 1; n < sGame::TICKS; n++){
		// tick n begins at its time; its pictures are drawn 39 and 56 ms later
		const double begin = n * TICK;
		sLookTick &k = g.ticks[n];
		k.epoch = 1;
		k.filter = { (float)((1 - keep) / keep / DT) * quick, (float)((1 - kept) / kept / DT) * quick, (float)(follow / DT) * quick };
		k.length = DT; k.end = n * DT;
		k.sideGain = -gain; k.upGain = 0.6 * gain; k.upMore = car ? 0.5f : 1.0f;
		k.stick[0] = stickAt(kind, begin); k.stick[1] = -k.stick[0] * 0.8;
		k.low = -10; k.high = 10;
		for(int i = 0; i < 4; i++) k.reach[0][i] = k.reach[1][i] = 1;
		k.beta[0] = g.ticks[n - 1].beta[1]; k.alpha[0] = g.ticks[n - 1].alpha[1];
		sLookState s = haveShown ? shown : own;
		k.room = (!s.Rests() || k.stick[0] != 0 ? LOOK_ROOM : LOOK_ROOM_AT_REST) * 0.01f;
		s.Advance(k.filter, k.Side(k.stick), k.Up(k.stick), k.end);
		k.beta[1] = s.beta; k.alpha[1] = s.alpha;
		beta += s.beta - own.beta; alpha += s.alpha - own.alpha; target += s.Target() - own.Target();
		own = s;
		k.angle[0] = g.alpha[n - 1]; k.angle[1] = alpha;
		g.beta[n] = beta; g.alpha[n] = alpha;
		// the game as it was
		const double side = k.Side(k.stick), up = k.Up(k.stick);
		oldSpeed = keep * oldSpeed + (1 - keep) * side; old += oldSpeed * DT;
		oldAlpha += follow * (oldTarget - oldAlpha);
		oldRise = kept * oldRise + (1 - kept) * up; oldTarget += oldRise * DT;
		// the pictures of the tick before: they are drawn before the next tick begins
		if(n > 1){
			const sLookTick &p = g.ticks[n - 1];
			for(int i = 1; i <= 2; i++){
				const double when = begin - TICK + late + (i - 1) * TICK / 2;
				const float stick[2] = { (float)stickAt(kind, when), (float)(-stickAt(kind, when) * 0.8) };
				const sLookTurn t = LookOn(&looking, &lag, p, stick, i * 0.5f);
				const double view = g.beta[n - 2] + (g.beta[n - 1] - g.beta[n - 2]) * i * 0.5 + t.beta;
				assert(fabs(view + lag.beta - looking.beta) < 1e-5 && fabs(t.beta) <= p.room);	// one turn
				lagged = fmax(lagged, fabs(lag.beta));
				most = fmax(most, fabs(t.beta));
				const double step = view - lastBeta;
				roughest = fmax(roughest, fabs(step - lastStep));
				longest = fmax(longest, fabs(step));
				lastBeta = view; lastStep = step;
				moved += fabs(step);
				if(when > 4000) worstEnd = fmax(worstEnd, fabs(t.beta) + fabs(t.alpha));
			}
			shown = looking;
			haveShown = true;
		}
	}
	// at rest again: nothing remains, and the stick has turned the camera as far as it always did (it was read at other times: one tick's worth of turning)
	assert(worstEnd == 0 && looking.Rests() && own.Rests() && lag.beta == 0 && lag.alpha == 0);
	assert(fabs(own.beta - beta) < 1e-6 && fabs(own.alpha - alpha) < 1e-6);
	const double allowed = gain * 127 * 127 * DT * (kind == 1 ? 12 : 1.5) * (quick > 1 ? 2 : 1);
	assert(fabs(beta - old) < allowed && fabs(alpha - oldAlpha) < allowed);
	assert(most < LOOK_ROOM * 0.01 + 1e-6 && moved > 0.3);
	// no picture makes up for the ones before it in a jump
	const double steady = gain * 127 * 127 * DT / 2;
	assert(longest < steady * 1.1 && roughest < steady * (quick > 1 ? 0.6 : 0.37));
	printf("late camera, %s%s, stick %d, %.0f ms: turned %.1f degrees (as it was: %.1f), at most %.2f beside the game's camera, steps up to %.2f (steady %.2f), change by up to %.2f, held back %.2f\n",
		car ? "car" : "on foot", quick > 1 ? ", fast" : "", kind, late, degrees(beta), degrees(old), degrees(most), degrees(longest), degrees(steady), degrees(roughest), degrees(lagged));
}

// The camera cannot rise above its limit, and leaves it at once when the stick says so
static void
limits()
{
	sLookTick k;
	memset(&k, 0, sizeof(k));
	k.epoch = 1; k.filter = { 0.27f, 1.33f, 0.187f }; k.length = 5 / 3.0f; k.end = k.length; k.upGain = 0.6e-5f; k.upMore = 1; k.room = 0.06f;
	k.angle[0] = k.angle[1] = 0.5f; k.low = -1; k.high = 0.51f;
	for(int i = 0; i < 4; i++){ k.reach[0][i] = 1; k.reach[1][i] = 0.5f; }
	sLookState s;
	s.Begin(0);
	sLookLag lag = { 0, 0 };
	const float up[2] = { 0, 127 }, down[2] = { 0, -127 };
	for(int i = 1; i <= 60; i++){
		const sLookTurn t = LookOn(&s, &lag, k, up, 1.0f);
		assert(k.angle[1] + t.alpha <= 0.51f + 1e-6);
		k.end += k.length / 2;
	}
	assert(fabs(s.alpha - 0.01) < 1e-6 && s.Rests());
	const sLookTurn t = LookOn(&s, &lag, k, down, 1.0f);
	assert(t.alpha < 0.0099f && t.distance < 1.0f && t.distance > 0.85f);
}

// A wall beside the camera: met by a turning line, and never nearer than half of the way for a post
static void
walls()
{
	sLookTick k;
	memset(&k, 0, sizeof(k));
	k.epoch = 1; k.filter = { 0.27f, 1.33f, 0.187f }; k.length = 5 / 3.0f; k.end = k.length; k.room = 0.24f; k.low = -1; k.high = 1;
	const float still[2] = { 0, 0 };
	const double AT = 0.3;	// the angle between the line to the camera and the wall, 1 along it is where the camera stands
	for(int kind = 0; kind < 3; kind++){
		for(int i = 0; i < 4; i++) k.reach[0][i] = k.reach[1][i] = kind == 0 ? sin(AT) / sin(AT + 0.06) : kind == 1 ? 0.3f : 0.0f;
		float last = 1.0f;
		for(int i = 0; i <= 24; i++){
			sLookState s;
			s.Begin(k.end);
			s.beta = i * 0.01;
			sLookLag lag = { 0, 0 };
			const sLookTurn t = LookOn(&s, &lag, k, still, 1.0f);
			assert(t.distance <= last && (i || t.distance == 1.0f));
			if(kind == 0) assert(fabs(t.distance - fmax(sin(AT) / sin(AT + t.beta), 0.5)) < 0.04);
			else assert(t.distance >= k.reach[0][0]);
			last = t.distance;
		}
		if(kind == 1) assert(last == 0.3f);
	}
}

// The line of the log: an even turn has no jumps, neither have a lost refresh and the pictures around a pause, when they are where they belong
static void
watching()
{
	sLookWatch w;
	memset(&w, 0, sizeof(w));
	unsigned at = 100;
	double turned = 0;
	for(int i = 0; i < 50; i++) w.See(1, turned += 0.04, 0, ++at);
	assert(w.turning == 49 && w.jumps == 0 && fabs(w.most - degrees(0.04)) < 1e-3);
	w.See(1, turned += 0.08, 0, at += 2);
	w.See(1, turned += 0.04, 0, ++at);
	assert(w.jumps == 0);
	w.See(1, turned, 0.04f, ++at);		// stands still, then twice as far
	w.See(1, turned += 0.08, 0, ++at);
	w.See(1, turned += 0.04, 0, ++at);
	assert(w.jumps == 3 && fabs(w.worst - degrees(0.08)) < 1e-3 && fabs(w.held - degrees(0.04)) < 1e-3);
	w.Begin();
	w.See(1, turned += 1, 0, at += 100);	// a pause, another camera, a camera that the stick does not turn
	w.See(2, 0, 0, ++at);
	w.See(0, 5, 0, ++at);
	w.See(2, 0, 0, ++at);
	assert(w.turning == 0 && w.jumps == 0);
}

int
main()
{
	watching();
	walls();
	formulas();
	turning();
	limits();
	for(int car = 0; car < 2; car++) for(int kind = 0; kind < 3; kind++)
		for(int quick = 1; quick <= 2; quick++) for(int late = 39; late <= 85; late += 23) together(kind, car, quick, late);
	return 0;
}
