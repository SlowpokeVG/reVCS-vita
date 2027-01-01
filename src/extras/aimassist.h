// Help for the sight of the free aiming, as in the later games of the series: when the aiming begins the sight is brought to the one the camera looks at, and from
// then on it is the player's. It goes along with that body while it stays on it, leaves it without a pull back, and turns more slowly where somebody is.
// All of it are angles seen from the point the camera turns around. beta: to the left, alpha: up, times in the unit of the game (1/50 s).
// No other part of the program is needed here, for the test (vita/tests/aim_assist.cpp)
#pragma once
#include <math.h>

struct sAimView { float beta, alpha; };
// Somebody, from there. beta, alpha: the chest. wide: half of the width, above, below: from the chest to the ends. who: nil for nobody
struct sAimBody { const void *who; float beta, alpha, wide, above, below; };

inline float AimTurn(float angle) { const float PI2 = 6.2831853f; return angle - PI2 * floorf(angle / PI2 + 0.5f); }

struct sAimAssist {
	enum ePhase { AIM_ALONE, AIM_BROUGHT, AIM_STAYS, AIM_LEAVES };	// nobody is held; on the way to him; on him; he is let go
	ePhase phase;
	const void *who;	// whose motion was seen last
	float beta, alpha;	// and where that one was
	float follow;		// how much of his motion the sight takes over
	float time;		// in this phase
	float still;		// since the stick was used last; more than RECENT: not for a while
	float calm;		// what is left of the time after he was reached, when the stick turns slowly

	static const float &Time(int i) { static const float times[] = { 3.0f, 20.0f, 7.0f, 5.0f, 10.0f, 16.0f }; return times[i]; }
	// the way to him: 60 ms until a third is left; 0.4 s at most; to let go: 0.14 s; to take hold: 0.1 s; the last use of the stick: 0.2 s; calm: 0.32 s
	enum { BRINGS, AT_MOST, LETS_GO, TAKES_HOLD, RECENT, CALM };

	void Begin() { phase = AIM_ALONE; who = 0; beta = alpha = follow = time = calm = 0.0f; still = 2.0f * Time(RECENT); }
	void Bring(const sAimBody &to) { phase = AIM_BROUGHT; time = 0.0f; follow = 1.0f; who = to.who; beta = to.beta; alpha = to.alpha; }
	void LetGo() { if(phase == AIM_BROUGHT || phase == AIM_STAYS){ phase = AIM_LEAVES; time = 0.0f; } }
	bool Holds() const { return phase == AIM_BROUGHT || phase == AIM_STAYS; }
	const void *Held() const { return phase == AIM_ALONE ? 0 : who; }

	// How far the sight is from the body: 1 at its edge, 0 in the chest
	static float
	Away(const sAimView &v, const sAimBody &b)
	{
		const float x = AimTurn(b.beta - v.beta) * cosf(v.alpha) / b.wide, y = v.alpha - b.alpha;
		const float z = y / (y > 0.0f ? b.above : b.below);
		return sqrtf(x * x + z * z);
	}
	static float Near(float away) { return away <= 1.0f ? 1.0f : away >= 2.5f ? 0.0f : (2.5f - away) / 1.5f; }

	// The part of its speed that the stick has now
	float
	Gain(const sAimView &v, const sAimBody &b) const
	{
		const float SLOW = 0.1f, AT_HIM = 0.55f;	// SLOW: a stick that was pushed towards him goes on for another quarter of a second, until the hand knows
		if(phase == AIM_BROUGHT) return SLOW;
		float gain = b.who ? 1.0f - (1.0f - AT_HIM) * Near(Away(v, b)) : 1.0f;
		if(calm > 0.0f) gain += (SLOW - gain) * (calm > 0.5f * Time(CALM) ? 1.0f : 2.0f * calm / Time(CALM));
		return gain;
	}

	// One tick, after the stick has turned the view. b: the one who is held, otherwise the nearest one. stick: -1 to 1, to the left and up
	void
	Step(sAimView *v, const sAimBody &b, const float *stick, float length)
	{
		const float much = sqrtf(stick[0] * stick[0] + stick[1] * stick[1]);
		const bool used = much > 0.02f;
		time += length;
		still = used ? 0.0f : still + length;
		if(calm > 0.0f) calm = calm > length ? calm - length : 0.0f;
		if(!b.who){
			if(phase != AIM_LEAVES || time > Time(LETS_GO) * 3.0f) phase = AIM_ALONE;
			if(phase == AIM_ALONE) who = 0;
			return;
		}
		const bool known = who == b.who;
		const float QUICK = 0.12f * length;	// 6 rad/s: nobody is followed any faster
		float dBeta = known ? AimTurn(b.beta - beta) : 0.0f, dAlpha = known ? b.alpha - alpha : 0.0f;
		if(dBeta * dBeta + dAlpha * dAlpha > QUICK * QUICK){ dBeta = dAlpha = 0.0f; LetGo(); }
		if(!known && phase != AIM_ALONE){ phase = AIM_ALONE; follow = 0.0f; }
		who = b.who; beta = b.beta; alpha = b.alpha;
		float part = follow;
		if(phase == AIM_ALONE) part = used ? 0.5f * Near(Away(*v, b)) : 0.0f;	// whoever walks through a sight that rests does not take it along
		v->beta += dBeta * part;
		v->alpha += dAlpha * part;
		float x = AimTurn(b.beta - v->beta), y = b.alpha - v->alpha;
		const float away = Away(*v, b);
		switch(phase){
		case AIM_BROUGHT: {
			const float distance = sqrtf(x * x + y * y);
			if(much > 0.35f && distance > 0.01f && x * stick[0] + y * stick[1] < -0.3f * much * distance){	// the player wants to go the other way
				if(away <= 1.5f) phase = AIM_STAYS; else LetGo();
				time = 0.0f;
				break;
			}
			const float way = 1.0f - expf(-length / Time(BRINGS));
			v->beta += x * way;
			v->alpha += y * way;
			if(distance * (1.0f - way) < 0.002f || time >= Time(AT_MOST)){ phase = AIM_STAYS; time = 0.0f; calm = Time(CALM); }
			break; }
		case AIM_STAYS: {
			const float AWAY = 1.5f, INSIDE = 0.8f;
			if(away > AWAY){ LetGo(); break; }
			follow = follow + length / Time(TAKES_HOLD) < 1.0f ? follow + length / Time(TAKES_HOLD) : 1.0f;
			if(away > INSIDE && still > Time(RECENT)){	// beside him and left alone: slowly onto his edge, no further
				const float way = (1.0f - INSIDE / away) * (1.0f - expf(-length / 12.0f));
				v->beta += x * way;
				v->alpha += y * way;
			}
			break; }
		case AIM_LEAVES:
			follow *= expf(-length / Time(LETS_GO));
			if(time > Time(LETS_GO) * 3.0f){ phase = AIM_ALONE; follow = 0.0f; }
			break;
		case AIM_ALONE:
			if(!used && still <= Time(RECENT) && away <= 1.0f){ phase = AIM_STAYS; time = follow = 0.0f; }	// the player has put it there himself
			break;
		}
	}
};

// Whom to bring the sight to. side, up: from it to him, distance and range: in metres. The one with the least cost; false: not this one.
// The closer he is the further to the side he may be: then the camera did not turn to him yet
inline bool
AimCost(float side, float up, float distance, float range, bool hostile, float *cost)
{
	const float WIDE = 0.30f, CLOSE = 0.61f, HIGH = 0.35f;	// 17, 35 and 20 degrees
	if(!(distance < range)) return false;
	const float close = distance <= 4.0f ? 1.0f : distance >= 12.0f ? 0.0f : (12.0f - distance) / 8.0f;
	const float x = side / (WIDE + (CLOSE - WIDE) * close), y = up / (HIGH + 0.2f * close), angle = sqrtf(x * x + y * y);
	if(angle > 1.0f) return false;
	*cost = angle + 0.5f * distance / range - (hostile ? 0.6f : 0.0f);
	return true;
}

// The same for the next one to a side (left: 1, right: -1)
inline bool
AimCostNext(float side, float up, float distance, float range, int to, float *cost)
{
	const float x = side * to;
	if(!(distance < range) || x < 0.005f || x > 1.6f || fabsf(up) > 0.6f) return false;
	*cost = x + 0.5f * fabsf(up) + 0.2f * distance / range;
	return true;
}
