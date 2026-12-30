// CutsceneMoves.cpp : a part of the unlocked frame rate (Replay.cpp). In a few cutscenes the animators put a person or a thing to another place at a cut, and the
// animation goes there within some key frames: for a tick or two it flies through the new shot or through the end of the old one. Jerry's head through the camera 36.3 s
// into JERA1, the first cutscene of the game; Vic from the dead man into the helicopter 81.7 s into DIAC5B. The PS2 shows it for one to four pictures of 1/30 s, and with
// pictures in between it becomes a movement. Here the animation of such a thing waits before the move until the cut and goes on behind it with the first picture of the
// new shot. As soon as its own time has reached the end of the move, everything is as before: nothing is lost and nothing comes later.
#include "animation.h"
#include "animblend.h"
#include "cutscenemgr.h"
#include "object.h"
#include "camera.h"
#include "../skel/window.h"
#include <math.h>

uint32 NextPathCut(const CCamPathSplines *path, uint32 *key);	// CamSpline.cpp

// A move: faster than anybody runs, far enough to be seen, over within a few ticks, and near a cut. In all 49 cutscenes of the disc there are eight of them; and in nearly
// every animation the way from the first key frame, which lies somewhere else, to the second
static const float FASTEST = 9.0f, SHORTEST = 0.8f, LONGEST = 0.15f, NEAR_CUT = 0.1f;	// m/s, m, s, s
struct sMove { int32 object; float from, to; uint32 cut; };	// seconds of the animation; cut: ms of the camera's path
static sMove gMoves[128];
static int32 gNumMoves;

static CAnimBlendAssociation *FirstAnimation(CCutsceneObject *object) { return RslAnimBlendElementGroupGetFirstAssociation((RslElementGroup*)object->m_rslObject); }

static CVector
PlaceOf(const KeyFrameTrans &key)
{
	return CVector((float)key.translation.x, (float)key.translation.y, (float)key.translation.z);
}

static CAnimBlendSequence*	// the track that moves the whole thing: of its first node
GetRoot(CAnimBlendAssociation *a)
{
	CAnimBlendSequence *root = a->hierarchy ? a->hierarchy->sequences : nil;
	return root && root->HasTranslation() && root->numFrames > 1 && a->GetNode(0)->sequence == root ? root : nil;
}

static const char*
NameOf(int32 object)	// for the log. Some lines of the list are further animations of the object before
{
	const CCutsceneMgr *mgr = CCutsceneMgr::Instance();
	for(int32 i = 0; i < mgr->m_numLoadObjectNames; i++)
		if(!mgr->m_pData->m_bAnimOnly[i] && object-- == 0)
			return mgr->m_pData->m_cLoadObjectName[i];
	return "?";
}

static void
FindMoves(int32 object, const CAnimBlendSequence *root, const uint32 *cuts, int32 numCuts)
{
	const KeyFrameTrans *keys = (const KeyFrameTrans*)root->keyFrames;
	float time = 0.0f, from = 0.0f;	// time: of key frame i - 1
	int32 first = -1;
	for(int32 i = 1; i <= root->numFrames; i++){
		const float length = i < root->numFrames ? (float)keys[i].deltaTime : 0.0f;
		const bool fast = length > 0.0f && (PlaceOf(keys[i]) - PlaceOf(keys[i - 1])).Magnitude() >= FASTEST * length;
		if(fast && first < 0){
			first = i - 1;
			from = time;
		}else if(!fast && first >= 0){
			const float way = (PlaceOf(keys[i - 1]) - PlaceOf(keys[first])).Magnitude();
			first = -1;
			if(way >= SHORTEST && time - from <= LONGEST)
				for(int32 k = 0; k < numCuts; k++){
					const float cut = cuts[k] * 0.001f;
					if(cut < from - NEAR_CUT || cut > time + NEAR_CUT || gNumMoves == ARRAY_SIZE(gMoves))
						continue;
					const sMove m = { object, from, time, cuts[k] };
					gMoves[gNumMoves++] = m;
					if(cuts[k] != 0)
						PlatformLog("cutscene: %s goes %.2f m between %.0f and %.0f ms: at once, with the cut at %u ms\n", NameOf(object), way, from * 1000.0f, time * 1000.0f, cuts[k]);
					break;
				}
		}
		time += length;
	}
}

// All objects have got their animations, and none has moved
void
CutsceneMovesStart()
{
	const CCutsceneMgr *mgr = CCutsceneMgr::Instance();
	uint32 cuts[128], key = 0;
	int32 numCuts = 1;
	cuts[0] = 0;	// the beginning is one
	if(mgr->m_loaded)
		while(numCuts < (int32)ARRAY_SIZE(cuts) && (cuts[numCuts] = NextPathCut(TheCamera.m_arrPathArray, &key)) != 0)
			numCuts++;
	gNumMoves = 0;
	for(int32 i = 0; i < mgr->m_numCutsceneObjs; i++){
		CCutsceneObject *o = mgr->m_pData->m_pCutsceneObjects[i];
		CAnimBlendAssociation *a = o->m_pAttachNode || o->m_pAttachTo ? nil : FirstAnimation(o);
		if(const CAnimBlendSequence *root = a ? GetRoot(a) : nil)
			FindMoves(i, root, cuts, numCuts);
	}
}

// The time that the animation shows: of the key frame its first node goes to, without what is left of the way
static float
GetShownTime(CAnimBlendAssociation *a, const CAnimBlendSequence *root)
{
	const KeyFrameTrans *keys = (const KeyFrameTrans*)root->keyFrames;
	const int32 goal = a->GetNode(0)->frameA / (int32)sizeof(KeyFrameTrans);
	float time = 0.0f;
	for(int32 i = 1; i <= goal && i < root->numFrames; i++) time += (float)keys[i].deltaTime;
	return time - a->GetNode(0)->remainingTime;
}

// In each tick, after the time of the cutscene (ms) has gone on and before anything moves. CAnimBlendNode::Update goes on by the step that the association has got in the
// tick before, up to currentTime. Only that step is changed here, never currentTime
void
CutsceneMovesStep(uint32 ms)
{
	const CCutsceneMgr *mgr = CCutsceneMgr::Instance();
	for(int32 i = 0, end; i < gNumMoves; i = end){	// the moves of one object together
		const int32 object = gMoves[i].object;
		for(end = i + 1; end < gNumMoves && gMoves[end].object == object; end++);
		CAnimBlendAssociation *a = object < mgr->m_numCutsceneObjs ? FirstAnimation(mgr->m_pData->m_pCutsceneObjects[object]) : nil;
		const CAnimBlendSequence *root = a ? GetRoot(a) : nil;
		if(root == nil || (a->flags & ASSOC_RUNNING) == 0)
			continue;
		const float now = a->currentTime;
		float wanted = now;
		bool isNear = false;
		for(int32 k = i; k < end; k++){
			const sMove &m = gMoves[k];
			if(now < m.from - 2.0f * NEAR_CUT || now > m.to + 2.0f * NEAR_CUT)
				continue;
			isNear = true;
			if(ms < m.cut)
				wanted = Min(wanted, m.from);
			else
				wanted = Max(wanted, m.to);
		}
		if(!isNear)
			continue;
		const float shown = GetShownTime(a, root);
		if(wanted == now && fabsf(shown + a->timeStep - now) < 0.0005f)
			continue;	// goes by itself
		for(CAnimBlendAssociation *b = a; b; b = b->next)
			b->timeStep = Max(wanted - shown, 0.0f);
	}
}
