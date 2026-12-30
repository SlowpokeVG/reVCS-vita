// RslTAnim.cpp : skeletons on rw::HAnimHierarchy and rw::Animation. The matrices are computed as in the original, with its order of the operations
#include "rsllib.h"
#include "native.h"
#include <vector>
#include "../skel/phase.h"

#ifdef REVCS_TRACE
// ANM-2. There are no pointers into the live interpolation frames here.
// The identity fields are compared only, the destination always comes from
// the current caller. Never evict the unread pose of a different hierarchy.
namespace {
enum { MAX_NODES = 32, SLOTS = 128, WAYS = 4 };
struct Pose {
	RslMatrix root;
	uint8 flags[MAX_NODES];
	struct { RslQuat q; RslV3 t; } frames[MAX_NODES];
};
struct Slot {
	RslTAnimTree *tree;
	RslMatrix *out;
	RslTAnimNodeInfo *info;
	int32 count;
	bool read, pending;
	bool matches(RslTAnimTree *t) const {
		return out == t->matrices && info == t->nodeInfo && count == t->numNodes;
	}
};
static Slot slots[SLOTS];
static Pose poses[SLOTS];

static Slot *FindSlot(RslTAnimTree *tree, bool create)
{
	const uintptr key = (uintptr)tree >> 4;
	const unsigned base = ((key ^ (key >> 7)) & (SLOTS / WAYS - 1)) * WAYS;
	Slot *freeSlot = nil;
	for(unsigned i = base; i < base + WAYS; i++){
		if(slots[i].tree == tree)
			return &slots[i];
		if(!slots[i].tree && !freeSlot)
			freeSlot = &slots[i];
	}
	return create ? freeSlot : nil;
}

static bool Defer(RslTAnimTree *tree, const RslMatrix &root)
{
	Slot *s = FindSlot(tree, true);
	if(!s) return false;
	const bool same = s->tree == tree && s->matches(tree);
	const bool defer = same && !s->read;
	if(same && s->pending)
		revcs::trace::hit(revcs::trace::LazyBones); // actual work saved
	*s = {tree, tree->matrices, tree->nodeInfo, tree->numNodes, false, false};
	if(!defer || tree->numNodes <= 0 || tree->numNodes > MAX_NODES ||
	   tree->flags & (RslTAnimTree::SUBHIERARCHY | RslTAnimTree::NOMATRICES) ||
	   tree->interpolator->currentInterpKeyFrameSize != sizeof(RslTAnimInterpFrame))
		return false;

	Pose &pose = poses[s - slots];
	int depth = 0;
	for(int32 i = 0; i < tree->numNodes; i++){
		// Attached frames have observable matrix and dirty-bit writes.
		if(tree->nodeInfo[i].frame) return false;
		const int op = tree->nodeInfo[i].flags & 3;
		if(op == RslTAnimTree::PUSH && ++depth >= 32) return false;
		if(op == RslTAnimTree::POP && --depth < 0 && i+1 != tree->numNodes) return false;
		pose.flags[i] = op;
		const RslTAnimInterpFrame *frame = RslTAnimTreeGetFrame(tree, i);
		pose.frames[i].q = frame->q;
		pose.frames[i].t = frame->t;
	}
	pose.root = root;
	s->pending = true;
	return true;
}

static void Materialize(RslTAnimTree *tree)
{
	Slot *s = FindSlot(tree, false);
	if(!s) return;
	s->read = true;
	if(!s->pending) return;
	s->pending = false;
	if(!s->matches(tree)) return;
	REVCS_PHASE(Bones);
	const Pose &pose = poses[s - slots];
	const RslMatrix *stack[MAX_NODES], *parent = &pose.root;
	int depth = 0;
	for(int32 i = 0; i < s->count; i++){
		RslMatrix local;
		RslQuatConvertToMatrix(&pose.frames[i].q, &local);
		local.pos = pose.frames[i].t;
		RslMatrix *matrix = &tree->matrices[i];
		RslMatrixMultiply(matrix, &local, parent);
		switch(pose.flags[i]){
		case 0: parent = matrix; break;
		case RslTAnimTree::POP: if(depth) parent = stack[--depth]; break;
		case RslTAnimTree::PUSH: stack[depth++] = parent; parent = matrix; break;
		}
	}
}
}

// librw's frame plugin can free a hierarchy without RslTAnimTreeDestroy.
void ReVCSForgetPose(RslTAnimTree *tree)
{
	if(Slot *s = FindSlot(tree, false)){
		if(s->pending && s->matches(tree))
			revcs::trace::hit(revcs::trace::LazyBones);
		*s = {};
	}
}
#endif

void
RslTAnimTreeInitFrames(RslTAnimTree *tree)	// name ours: librw leaves them unset
{
	tree->interpolator->currentInterpKeyFrameSize = sizeof(RslTAnimInterpFrame);
	for(int32 i = 0; i < tree->numNodes; i++){
		RslTAnimInterpFrame *frame = RslTAnimTreeGetFrame(tree, i);
		memset(frame, 0, sizeof(*frame));
		frame->q.real = 1.0f;
	}
}

RslTAnimTree *
#ifndef GTA_VCS
RslTAnimTreeCreate(int32 numNodes, uint32 *nodeFlags, int32 *nodeIDs, RslTAnimTreeFlag flags, int32 maxKeyFrameSize)
#else /* GTA_VCS */
RslTAnimTreeCreate(int32 numNodes, uint32 *nodeFlags, int32 *nodeIDs, RslTAnimTreeFlag flags)
#endif /* GTA_VCS */
{
#ifndef GTA_VCS
	if((uint32)maxKeyFrameSize < sizeof(RslTAnimInterpFrame))
		maxKeyFrameSize = sizeof(RslTAnimInterpFrame);
	RslTAnimTree *tree = RslTAnimTree::create(numNodes, (int32*)nodeFlags, nodeIDs, flags, maxKeyFrameSize);
#else /* GTA_VCS */
	RslTAnimTree *tree = RslTAnimTree::create(numNodes, (int32*)nodeFlags, nodeIDs, flags, sizeof(RslTAnimInterpFrame));
#endif /* GTA_VCS */
	RslTAnimTreeInitFrames(tree);
	return tree;
}

RslTAnimTree *RslTAnimTreeDestroy(RslTAnimTree *tree) { tree->destroy(); return nil; }

struct sAnimationPlace { RslTAnimAnimation *animation; void *place; };	// rw::Animation has no plugins. They are few: one for each person
static std::vector<sAnimationPlace> gAnimationPlaces;

RslTAnimAnimation *
RslTAnimAnimationCreate(int32 typeID, int32 numFrames, int32 flags, float duration)
{
	RslTAnimAnimation *anim = RslTAnimAnimation::create(rw::AnimInterpolatorInfo::find(typeID), numFrames, flags, duration);
	sAnimationPlace entry = { anim, HeapPlace(numFrames * sizeof(RslTAnimInterpFrame) + 0x14) };
	gAnimationPlaces.push_back(entry);
	return anim;
}

RslTAnimAnimation *
RslTAnimAnimationDestroy(RslTAnimAnimation *anim)
{
	for(size_t i = 0; i < gAnimationPlaces.size(); i++)
		if(gAnimationPlaces[i].animation == anim){
			FreeHeapPlace(gAnimationPlaces[i].place);
			gAnimationPlaces[i] = gAnimationPlaces.back();
			gAnimationPlaces.pop_back();
			break;
		}
	anim->destroy();
	return nil;
}

RslMatrix *RslTAnimTreeGetMatrixArray(RslTAnimTree *tree)
{
#ifdef REVCS_TRACE
	Materialize(tree);	// also a pose from before the switch was turned off
#endif
	return tree->matrices;
}
RslTAnimTree *RslTAnimFrameGetTree(RslNode *node) { return RslTAnimTree::get(node); }
int32 RslTAnimTreeSetCurrentAnim(RslTAnimTree *tree, RslTAnimAnimation *anim) { tree->interpolator->currentAnim = anim; return 1; }	// the frames stay as they are

int32
RslTAnimIDGetIndex(RslTAnimTree *tree, int32 id)
{
	int32 i = tree->getIndex(id);
	return i < 0 ? 0 : i;	// not -1 as in RenderWare
}

int32
RslTAnimTreeUpdateMatrices(RslTAnimTree *tree)
{
	REVCS_PHASE(Matrices);
	RslMatrix *stack[32];
	RslMatrix **sp = &stack[1];
	RslMatrix root, m;
	RslMatrix *parent = &root;
	stack[0] = parent; // the last node may pop once past the last push

	RslNode *node = tree->parentFrame ? RslNodeGetParent(tree->parentFrame) : nil;
	if(node == nil)
		RslMatrixSetIdentity(&root);
	else if(!RslNodeDirty(node))
		root = *RslNodeGetLTM(node);
	else{
		root = *RslNodeGetMatrix(node);
		for(node = RslNodeGetParent(node); node; node = RslNodeGetParent(node)){
			m = root;
			RslMatrixMultiply(&root, &m, RslNodeGetMatrix(node));
		}
	}

#ifdef REVCS_TRACE
	if(!revcs::trace::enabled(revcs::trace::LazyBones))
		ReVCSForgetPose(tree);
	else if(Defer(tree, root))
		return 1;
#endif
	RslMatrix *matrix = tree->matrices;
	RslTAnimNodeInfo *info = tree->nodeInfo;
	for(int32 i = 0; i < tree->numNodes; i++, matrix++, info++){
		RslTAnimInterpFrame *frame = RslTAnimTreeGetFrame(tree, i);
		RslQuatConvertToMatrix(&frame->q, &m);
		m.pos = frame->t;
		RslMatrixMultiply(matrix, &m, parent);
		if(info->frame){
			info->frame->matrix = m;
			info->frame->ltm = *matrix;
			info->frame->object.privateFlags &= ~RslNode::SUBTREESYNCLTM;
		}
		switch(info->flags & 3){
		case 0: parent = matrix; break;
		case RslTAnimTree::POP: parent = *--sp; break;
		case RslTAnimTree::PUSH: *sp++ = parent; parent = matrix; break;
		}
	}
	return 1;
}
