// The camera that follows the stick picture by picture. The game reads the pad once in a tick and smooths what it reads; two pictures later that is to be seen.
// Here the smoothing goes on between the ticks as well: each picture reads the stick when it is begun, and what the stick has done to the camera until then is
// kept in this state. The game takes over the same state, goes on with it to the end of its tick as if the stick stayed where it is, and turns its own camera by
// that. So there is one turn, not two that would have to be brought together again: a picture differs from the camera of the tick only by what the stick did since.
// No other part of the program is needed here, for the test (vita/tests/late_camera.cpp)
#pragma once
#include <math.h>

struct sLookFilter { float turn, speed, follow; };	// 1 / time constant: of the turn to the side; up and down: of the speed, and of the camera behind it
struct sLookState {
	double at;		// time in the game, in units of 1/50 s like all here
	double beta, alpha;	// how far the stick has turned the camera since the state began
	float turning, rising, behind;	// speeds; behind: how far alpha still has to go
	void Begin(double when) { at = when; beta = alpha = 0.0; turning = rising = behind = 0.0f; }
	bool Rests() const { return turning == 0.0f && rising == 0.0f && behind == 0.0f; }
	double Target() const { return alpha + behind; }

	// The stick asks for these speeds until then
	void
	Advance(const sLookFilter &f, float side, float up, double until)
	{
		const double t = until - at;
		if(!(t > 0.0)) return;
		at = until;
		if(turning != 0.0f || side != 0.0f){
			const double e = exp(-f.turn * t), rest = turning - side;
			beta += side * t + rest * (1.0 - e) / f.turn;
			turning = (float)(side + rest * e);
			if(side == 0.0f && fabsf(turning) < LEAST) turning = 0.0f;
		}
		if(rising != 0.0f || behind != 0.0f || up != 0.0f){
			const double a = f.speed, b = f.follow, e = exp(-a * t), g = exp(-b * t), rest = rising - up;
			const double both = fabs(b - a) * t < 1e-3 ? t * e : (e - g) / (b - a);
			const double way = up * t + rest * (1.0 - e) / a, late = behind * g + up * (1.0 - g) / b + rest * both;
			alpha += way + behind - late;
			rising = (float)(up + rest * e);
			behind = (float)late;
			if(up == 0.0f && fabsf(rising) < LEAST && fabsf(behind) < LEAST){ alpha += behind; rising = behind = 0.0f; }
		}
	}
	// The camera cannot rise any further
	void Stop() { rising = behind = 0.0f; }
private:
	static constexpr float LEAST = 2e-5f;
};

// The camera of one tick, as far as its pictures have to know it. [0]: at the end of the tick before, [1]: of this one
struct sLookTick {
	enum { NUM_SIDES = 4 };		// beta less, more, alpha less, more
	unsigned int epoch;		// changes when the state begins anew. 0: the stick does not turn this camera
	bool asked, moves;		// asked: the game had its turn. moves: the stick is or was moved
	sLookState start;		// at the end of the tick before
	sLookFilter filter;
	double end;
	float length, sideGain, upGain, upMore;	// speed for the stick times its amount; upMore: another factor when it is above 0
	float stick[2];			// what the game took, -127 to 127
	float beta[2], alpha[2];	// how far the stick has turned the camera of the game
	float target[2][3];		// the camera turns around this point
	float angle[2], low, high;	// alpha of the camera and what it may be
	float reach[2][NUM_SIDES];	// so much of the distance is free when it stands LOOK_PROBE further to this side
	float room;			// no picture may turn it further than that: nothing else has been drawn

	float Side(const float *s) const { return sideGain * fabsf(s[0]) * s[0]; }
	float Up(const float *s) const { const float v = upGain * fabsf(s[1]) * s[1]; return v > 0.0f ? v * upMore : v; }
};
// 1/100. The stick is a tick and a half older for the game than for the picture, and half as much again when the console is busy. A push from rest turns the
// camera by 0.07 to 0.13 in that time when it follows quickly, a stick that is torn to the other side by twice as much. What is drawn for the wider view is
// next to nothing: 2 draws of 420 in Ocean Drive, and none in Little Haiti. LOOK_PROBE: there the game looks for walls, LOOK_SIDE in platform.h
enum { LOOK_PROBE = 6, LOOK_ROOM = 24, LOOK_ROOM_AT_REST = 12 };

// What the stick has done and the pictures do not show yet, as there was no room for it. It fades away instead of coming back in one jump with the next tick
struct sLookLag {
	float beta, alpha;
	static constexpr float TIME = 2.0f;	// 40 ms

	// More than half of the room is given less and less willingly, so that no picture stands still at its end
	static float
	Within(float turn, float room)
	{
		const float half = room * 0.5f, much = fabsf(turn);
		if(much <= half) return turn;
		const float given = half + half * (1.0f - expf(-(much - half) / half));
		return turn < 0.0f ? -given : given;
	}
	static float
	Give(float *lag, float turn, float room, float kept)
	{
		const float LEAST = 1e-5f;
		*lag *= kept;
		if(fabsf(*lag) < LEAST) *lag = 0.0f;
		const float given = Within(turn - *lag, room);
		*lag = turn - given;
		return given;
	}
};

struct sLookTurn { float beta, alpha, target[3], distance; bool Any() const { return beta != 0.0f || alpha != 0.0f; } };	// distance: factor

// What a picture adds to the camera of its tick. part: where it lies in the tick, 0 to 1
inline sLookTurn
LookOn(sLookState *s, sLookLag *lag, const sLookTick &k, const float *stick, float part)
{
	const float LEAST = 1e-5f;
	sLookTurn t;
	const double last = s->at;
	#define MIX(v) (v[0] + (v[1] - v[0]) * part)
	s->Advance(k.filter, k.Side(stick), k.Up(stick), k.end - (1.0 - part) * k.length);
	const double alpha = k.alpha[0] + ((double)k.alpha[1] - k.alpha[0]) * part;
	t.beta = (float)(s->beta - (k.beta[0] + ((double)k.beta[1] - k.beta[0]) * part));
	t.alpha = (float)(s->alpha - alpha);
	const float angle = MIX(k.angle), high = k.high > angle ? k.high : angle, low = k.low < angle ? k.low : angle;
	if(angle + t.alpha > high || angle + t.alpha < low){
		const bool above = angle + t.alpha > high;
		t.alpha = (above ? high : low) - angle;
		s->alpha = alpha + t.alpha;
		if(above ? s->rising + s->behind > 0.0f : s->rising + s->behind < 0.0f) s->Stop();
	}
	const float kept = s->at > last ? expf((float)(last - s->at) / sLookLag::TIME) : 1.0f;
	t.beta = sLookLag::Give(&lag->beta, t.beta, k.room, kept);
	t.alpha = sLookLag::Give(&lag->alpha, t.alpha, k.room, kept);
	if(angle + t.alpha > high) t.alpha = high - angle;
	if(angle + t.alpha < low) t.alpha = low - angle;
	if(fabsf(t.beta) < LEAST) t.beta = 0.0f;
	if(fabsf(t.alpha) < LEAST) t.alpha = 0.0f;
	for(int i = 0; i < 3; i++) t.target[i] = k.target[0][i] + (k.target[1][i] - k.target[0][i]) * part;
	t.distance = 1.0f;
	const float turns[2] = { t.beta, t.alpha };
	for(int i = 0; i < 2; i++){
		const int side = 2 * i + (turns[i] > 0.0f);
		const float reach = k.reach[0][side] + (k.reach[1][side] - k.reach[0][side]) * part;
		// Along a wall that is a straight line, also beyond the place where the game has looked. But a post there is no wall, so it does not bring the camera to
		// the player's neck: less than half of the way is free only where the game has seen that
		const float much = fabsf(turns[i]) / (LOOK_PROBE * 0.01f), least = reach < 0.5f ? reach : 0.5f;
		if(much == 0.0f || reach >= 1.0f) continue;
		const float free = reach / (reach + (1.0f - reach) * much);
		t.distance *= free > least ? free : least;
	}
	#undef MIX
	return t;
}

// The pose of a camera, turned around that point: to the side around the axis that points up, then up around its own. axes: three vectors that turn with it
inline void
TurnPose(const sLookTurn &t, float *position, float *const axes[3])
{
	float away[3] = { position[0] - t.target[0], position[1] - t.target[1], position[2] - t.target[2] };
	const float ground = sqrtf(away[0] * away[0] + away[1] * away[1]);
	const float sine = sinf(t.beta), cosine = cosf(t.beta), sineUp = ground > 1e-3f ? sinf(t.alpha) : 0.0f, cosineUp = ground > 1e-3f ? cosf(t.alpha) : 1.0f;
	const float x = ground > 1e-3f ? -away[1] / ground : 0.0f, y = ground > 1e-3f ? away[0] / ground : 0.0f;	// to the right of the way to the target
	float *vectors[4] = { away, axes[0], axes[1], axes[2] };
	for(int i = 0; i < 4; i++){
		float *v = vectors[i];
		const float along = (v[0] * x + v[1] * y) * (1.0f - cosineUp);
		const float a = v[0] * cosineUp + y * v[2] * sineUp + x * along, b = v[1] * cosineUp - x * v[2] * sineUp + y * along;
		v[2] = v[2] * cosineUp + (x * v[1] - y * v[0]) * sineUp;
		v[0] = a * cosine - b * sine;
		v[1] = a * sine + b * cosine;
	}
	for(int i = 0; i < 3; i++) position[i] = t.target[i] + away[i] * t.distance;
}

// For the log: does the camera turn evenly on the screen? Of each picture how far the stick had turned it and the refresh it was shown at. The count of pictures
// a second says nothing about that: a picture that stands still and one that makes up for it are two pictures as well
struct sLookWatch {
	unsigned epoch, refresh, turning, jumps;
	double angle;
	float step, most, worst, held;
	bool have;
	void Begin() { turning = jumps = 0; most = worst = held = 0.0f; }
	void
	See(unsigned of, double turned, float lag, unsigned at)
	{
		enum { PAUSE = 4 };
		const float DEGREES = 57.29578f, JUMP = 1.5f;	// a stick that is torn to the other side changes the turn by 1.4 degrees from one refresh to the next
		const unsigned gap = at - refresh;
		if(of == 0 || of != epoch || gap == 0 || gap > PAUSE) have = false;
		else{
			const float now = (float)((turned - angle) / gap) * DEGREES, change = fabsf(now - step);
			if(now != 0.0f) turning++;
			if(fabsf(now) > most) most = fabsf(now);
			if(have){
				if(change > worst) worst = change;
				if(change > JUMP) jumps++;
			}
			if(fabsf(lag) * DEGREES > held) held = fabsf(lag) * DEGREES;
			step = now;
			have = true;
		}
		epoch = of; angle = turned; refresh = at;
	}
};
