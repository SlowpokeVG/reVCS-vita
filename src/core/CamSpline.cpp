// CamSpline.cpp: position on the splines of the cutscene cameras (in the original in front of the code of Cam.cpp)
#include "camera.h"
#include "debug.h"

#define MS(t) (uint32)((t) * 1000.0f)

const CVector &
EntityPos(CEntity *entity)
{
	return entity->GetPosition();
}

void
FindSplinePathPositionVector(CVector *out, float *spline, uint32 time, uint32 &marker)
{
	// marker is at time
	uint32 numFrames = spline[0];
	bool canAdvance = true;
	if((marker - 1) / 10 > numFrames){
		canAdvance = false;
		marker = 10 * (numFrames - 1) + 1;
	}
	uint32 i = marker;
	uint32 timeDelta = MS(spline[i] - spline[i - 10]);
	uint32 endTime = MS(spline[10 * (numFrames - 1) + 1]);
	if(time < endTime){
		// skips short pieces
		while(timeDelta <= 75 && canAdvance == true){
			marker += 10;
			if((marker - 1) / 10 > numFrames){
				canAdvance = false;
				marker = 10 * (numFrames - 1) + 1;
			}
			i = marker;
			timeDelta = MS(spline[i] - spline[i - 10]);
		}
	}

	if((marker - 1) / 10 > numFrames){
		// here was a debug message
	}

	if((float)timeDelta <= 0.0f)
		timeDelta = 0;
	uint32 startTime = MS(spline[i - 10]);
	float a = ((float)time - (float)startTime) / (float)timeDelta;
	if(a > 1.0f)
		a = 1.0f;
	if(a < 0.0f)
		a = 0.0f;
	if(time > endTime)
		a = 1.0f;
	float b = 1.0f - a;
	bool linear = false;
	float b2 = b * b;
	float b3 = b2 * b;
	CVector p1, p2;
	p1.x = spline[marker - 3];
	p1.y = spline[marker - 2];
	p1.z = spline[marker - 1];
	p2.x = spline[marker + 4];
	p2.y = spline[marker + 5];
	p2.z = spline[marker + 6];
	if(p1.x == spline[marker - 9] && p1.y == spline[marker - 8] && p1.z == spline[marker - 7])	// new in LCS
		linear = true;
	if(!linear){
		b2 *= 3.0f;
		out->x = b3 * spline[marker - 9] + a * b2 * p1.x + a * (a * 3.0f) * p2.x * b + a * a * a * spline[marker + 1];
		out->y = b3 * spline[marker - 8] + a * b2 * p1.y + a * (a * 3.0f) * p2.y * b + a * a * a * spline[marker + 2];
		out->z = b3 * spline[marker - 7] + a * b2 * p1.z + a * (a * 3.0f) * p2.z * b + a * a * a * spline[marker + 3];
	}else{
		out->x = spline[marker - 9] + a * (spline[marker + 1] - spline[marker - 9]);
		out->y = spline[marker - 8] + a * (spline[marker + 2] - spline[marker - 8]);
		out->z = spline[marker - 7] + a * (spline[marker + 3] - spline[marker - 7]);
	}
	*out += TheCamera.m_vecCutSceneOffset;
}

void
FindSplinePathPositionFloat(float *out, float *spline, uint32 time, uint32 &marker)
{
	uint32 numFrames = spline[0];
	bool canAdvance = true;
	if((marker - 1) / 4 > numFrames){
		canAdvance = false;
		marker = 4 * (numFrames - 1) + 1;
	}
	float duration = (spline[marker] - spline[marker - 4]) * 1000.0f;
	uint32 timeDelta = duration;
	if(timeDelta == 0)
		timeDelta = -floorf(-duration);	// round up
	uint32 endTime = MS(spline[4 * (numFrames - 1) + 1]);
	uint32 i = marker;
	if(time < endTime){
		while(timeDelta <= 75 && canAdvance == true){
			marker += 4;
			if((marker - 1) / 4 > numFrames){
				canAdvance = false;
				marker = 4 * (numFrames - 1) + 1;
			}
			i = marker;
			timeDelta = MS(spline[i] - spline[i - 4]);
		}
	}
	uint32 startTime = MS(spline[i - 4]);
	float a = ((float)time - (float)startTime) / (float)timeDelta;
	if(a > 1.0f)
		a = 1.0f;
	if(a < 0.0f)
		a = 0.0f;
	if(time > endTime)
		a = 1.0f;
	float b = 1.0f - a;
	float b2 = b * b;
	float b3 = b2 * b;
	bool linear = false;
	float p1 = spline[i - 1];
	float p2 = spline[i + 2];
	if(p1 == spline[i - 3])	// new in LCS
		linear = true;
	if(!linear)
	{
		b2 *= 3.0f;
		*out = b3 * spline[i - 3] + a * b2 * p1 + a * (a * 3.0f) * p2 * b + a * a * a * spline[i + 1];
	}	else
		*out = spline[i - 3] + a * (spline[i + 1] - spline[i - 3]);
}

#ifdef LCS_LIBRW
void PlatformLog(const char *format, ...);

// ----- The cuts of a path, ours. A piece of at most 75 ms is one: the two functions above skip it, and the track jumps as soon as the path is
// at the first key of the piece. Field of view, roll, position and target are tracks with keys of their own (in this order), and at eight of the
// 868 cuts on the disc a track jumps apart from the position (JERA1 by 33 ms): a tick that falls between shows one shot from the place of the other
static const uint32 gKeySizes[MAX_NUM_OF_SPLINETYPES] = { 4, 4, 10, 10 };
static const char *const gTrackNames[MAX_NUM_OF_SPLINETYPES] = { "field of view", "roll", "position", "target" };
enum { PATH_POSITION = 2, LONGEST_CUT = 75, MOST_APART = LONGEST_CUT / 2 };	// half: two cuts of a track are further from each other

static bool IsShort(const float *track, uint32 size, uint32 key) { return MS(track[key] - track[key - size]) <= LONGEST_CUT; }	// the piece that ends there

// Often two keys with one value stand at the same time (the roll has one such pair at most cuts of the position, and more where nothing is cut): nothing jumps there
static bool
IsJump(const float *track, uint32 size, uint32 key)
{
	const uint32 values = size == 4 ? 1 : 3;
	for(uint32 i = 1; i <= values; i++)
		if(fabsf(track[key + i] - track[key - size + i]) > 0.01f)
			return true;
	return false;
}

// Has one of the tracks jumped? Markers as in CCam::Process_FlyBy: the end of the piece that is shown, 0: none
bool
PassedPathCut(const CCamPathSplines *path, const uint32 *before, const uint32 *now)
{
	for(int32 i = 0; i < MAX_NUM_OF_SPLINETYPES; i++)
		if(before[i] != 0)
			for(uint32 key = before[i]; key < now[i]; key += gKeySizes[i])
				if(IsShort(path[i].m_arr_PathData, gKeySizes[i], key) && IsJump(path[i].m_arr_PathData, gKeySizes[i], key))
					return true;
	return false;
}

// The first millisecond at which CCam::Process_FlyBy is past the key
static uint32
KeyPassed(const float *track, uint32 key)
{
	const float ms = (track[key] - track[1]) * 1000.0f;
	const uint32 whole = ms;
	return (float)whole < ms ? whole + 1 : whole;
}

static bool
FindCut(const float *track, uint32 size, uint32 *first, uint32 *last)	// the next one from the key *first on
{
	const uint32 end = 1 + size * (uint32)track[0];
	for(uint32 key = *first; key + size < end; key += size)
		if(IsShort(track, size, key + size)){
			*first = key;
			for(key += size; key + size < end && IsShort(track, size, key + size); key += size);
			*last = key;
			return true;
		}
	return false;
}

// Moves the keys of a cut. false: it would not be the same path with another moment of the cut, and nothing has changed
static bool
MoveCut(float *track, uint32 size, uint32 first, uint32 last, float by, uint32 wanted)
{
	const uint32 end = 1 + size * (uint32)track[0];
	uint32 key;
	for(key = first; key <= last; key += size) track[key] += by;
	bool good = KeyPassed(track, first) == wanted && !IsShort(track, size, first) && (last + size >= end || !IsShort(track, size, last + size));
	for(key = first + size; key <= last; key += size) good = good && IsShort(track, size, key);
	if(!good)
		for(key = first; key <= last; key += size) track[key] -= by;
	return good;
}

// The cuts of the position one after the other, for CutsceneMoves.cpp: the first millisecond at which the camera shows the new shot. 0: no more. *key: 0 for the first one
uint32
NextPathCut(const CCamPathSplines *path, uint32 *key)
{
	const float *position = path[PATH_POSITION].m_arr_PathData;
	const uint32 step = gKeySizes[PATH_POSITION];
	uint32 cut = *key ? *key : 1 + step, cutEnd;
	if(!FindCut(position, step, &cut, &cutEnd))
		return 0;
	*key = cutEnd + step;
	return KeyPassed(position, cut);
}

// Once for each path: the other tracks jump when the position does
void
AlignPathCuts(CCamPathSplines *path)
{
	const float *position = path[PATH_POSITION].m_arr_PathData;
	const uint32 step = gKeySizes[PATH_POSITION];
	for(uint32 cut = 1 + step, cutEnd; FindCut(position, step, &cut, &cutEnd); cut = cutEnd + step){
		const uint32 wanted = KeyPassed(position, cut);
		for(int32 i = 0; i < MAX_NUM_OF_SPLINETYPES; i++){
			float *track = path[i].m_arr_PathData;
			const uint32 size = gKeySizes[i];
			if(i == PATH_POSITION)
				continue;
			for(uint32 first = 1 + size, last; FindCut(track, size, &first, &last); first = last + size){
				const int32 late = KeyPassed(track, first) - wanted;
				if(late > MOST_APART)
					break;
				if(late < -MOST_APART || late == 0)
					continue;
				const bool moved = MoveCut(track, size, first, last, track[1] + (position[cut] - position[1]) - track[first], wanted);
				PlatformLog("camera path: at %u ms the %s jumped %d ms %s, %s\n", wanted, gTrackNames[i], late < 0 ? -late : late, late < 0 ? "early" : "late",
				            moved ? "moved" : "no room to move it");
				break;
			}
		}
	}
}
#endif
