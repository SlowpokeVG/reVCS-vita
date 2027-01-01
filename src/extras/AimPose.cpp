#include "animblend.h"
#include "aimpose.h"

static const float SOFT = 0.2f;		// seconds until a change is over
enum { MOST = 32, CHEST = 3, LEG = 41 };	// bones: the chest hangs on 0 (root), 1 and 2, the legs as well. All that comes between the two in the list hangs on the chest

struct sTurn { float x, y, z, w; };
static sTurn
operator*(const sTurn &a, const sTurn &b)	// first b, then a
{
	return { a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y + a.y * b.w + a.z * b.x - a.x * b.z,
		a.w * b.z + a.z * b.w + a.x * b.y - a.y * b.x, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z };
}
static sTurn Back(const sTurn &a) { return { -a.x, -a.y, -a.z, a.w }; }
static sTurn
Unit(const sTurn &a)
{
	const float length = Sqrt(a.x * a.x + a.y * a.y + a.z * a.z + a.w * a.w);
	if(length < 1e-6f) return { 0.0f, 0.0f, 0.0f, 1.0f };
	return { a.x / length, a.y / length, a.z / length, a.w / length };
}
static void
Add(sTurn *sum, const CQuaternion &q, float much)
{
	if(sum->x * q.x + sum->y * q.y + sum->z * q.z + sum->w * q.w < 0.0f) much = -much;
	sum->x += q.x * much; sum->y += q.y * much; sum->z += q.z * much; sum->w += q.w * much;
}

static struct {
	CAnimBlendElementGroupData *body;	// only compared
	int32 weapon;
	bool walks, aims, known, change;	// aims: AimPoseWalk was there for this tick
	float legs;			// so much of them belongs to the walk
	float ended;			// seconds since he has stopped to aim
	float turn;			// of them
	float left;			// of the change, 1 to 0
	sTurn last[MOST], beside[MOST];	// the pose as it was shown, and what it was beside the next one when that began. The chest: in the space of the body
	CVector lastRoot, besideRoot;
} gPose;

void
AimPoseWalk(CAnimBlendElementGroupData *body, int32 weapon, bool walks)
{
	if(body != gPose.body){
		gPose.known = gPose.change = false;
		gPose.left = gPose.legs = gPose.turn = 0.0f;
	}
	gPose.body = body;
	gPose.weapon = weapon;
	gPose.walks = walks;
	gPose.aims = true;
	gPose.ended = 0.0f;
}

void AimPoseChange() { if(gPose.body) gPose.change = true; }

bool
AimPose(CAnimBlendElementGroupData *body, AnimBlendUpdateData *update, float seconds, bool visible)
{
	if(body != gPose.body) return false;
	if(!gPose.aims){
		gPose.ended += seconds;
		if(gPose.ended > 0.25f) gPose.walks = false;
		if(gPose.legs == 0.0f && gPose.left == 0.0f && !gPose.change){ gPose.body = nil; return false; }
	}
	gPose.aims = false;
	const int32 n = body->numNodes;
	int32 chest = -1, leg = -1;
	for(int32 i = 0; i < n; i++)
		if(body->nodes[i].nodeID == CHEST) chest = i;
		else if(body->nodes[i].nodeID == LEG) leg = i;
	CAnimBlendNode **anims = update->nodes;
	if(anims[0] == nil || n > MOST || chest != 3 || leg < chest || body->velocity2d == nil){ gPose.body = nil; return false; }

	// how much the weapon holds the legs. While it does not they change over at once
	float holds = 0.0f;
	for(CAnimBlendNode **a = anims; *a; a++)
		if((*a)->association->flags & ASSOC_PARTIAL && (*a)->association->groupId == gPose.weapon) holds += (*a)->association->blendAmount;
	const float wanted = gPose.walks ? 1.0f : 0.0f;
	if(holds < 0.01f) gPose.legs = wanted;
	else gPose.legs += Clamp(wanted - gPose.legs, -seconds / 0.15f, seconds / 0.15f);

	const float legsTurn = AimPoseTurn() * gPose.legs;
	const bool changed = (gPose.change || Abs(legsTurn - gPose.turn) > 0.35f) && gPose.known;
	gPose.turn = legsTurn;
	if(changed) gPose.left = 1.0f;
	gPose.change = false;
	const float t = gPose.left, still = t * t * (3.0f - 2.0f * t);
	gPose.left = Max(gPose.left - seconds / SOFT, 0.0f);

	sTurn hips = { 0.0f, 0.0f, 0.0f, 1.0f }, was = hips;	// what the chest hangs on, as it is made here and as the animations have it
	for(int32 i = 0; i < n; i++){
		AnimBlendNodeData *node = &body->nodes[i];
		const bool root = !!(node->flag & AnimBlendNodeData::VELOCITY_EXTRACTION);
		if(!visible && !root) continue;		// as the game: the others stand still
		const bool lower = i < chest || i >= leg;
		float partial = 0.0f, others = 0.0f;
		for(CAnimBlendNode **a = anims; *a; a++){
			CAnimBlendNode *track = *a + i;
			if(!(track->association->flags & ASSOC_PARTIAL) || track->GetSequence() == nil) continue;
			partial += track->association->blendAmount;
			if(track->association->groupId != gPose.weapon) others += track->association->blendAmount;
		}
		const float held = others + (partial - others) * (1.0f - gPose.legs);	// for the lower half
		sTurn turn = { 0.0f, 0.0f, 0.0f, 0.0f }, original = turn;
		CVector at(0.0f, 0.0f, 0.0f), way(0.0f, 0.0f, 0.0f), from(0.0f, 0.0f, 0.0f), end(0.0f, 0.0f, 0.0f);
		bool moves = false, looped = false;
		for(CAnimBlendNode **a = anims; *a; a++){
			CAnimBlendNode *track = *a + i;
			CAnimBlendSequence *sequence = track->GetSequence();
			if(sequence == nil) continue;
			const int32 flags = track->association->flags;
			float much = 1.0f - partial, here = much;
			if(flags & ASSOC_PARTIAL){
				much = here = 1.0f;
				if(lower && track->association->groupId == gPose.weapon) here = 1.0f - gPose.legs;
			}else if(lower) here = 1.0f - held;
			CVector v;
			CQuaternion q;
			const bool travels = root && sequence->type & CAnimBlendSequence::KF_TRANS && flags & ASSOC_HAS_TRANSLATION;
			if(travels){
				track->GetCurrentTranslation(v, 1.0f);
				from.y += v.y * here;
				if(flags & ASSOC_HAS_X_TRANSLATION) from.x += v.x * here;
			}
			const bool over = track->Update(v, q, 1.0f);
			Add(&turn, q, here);
			if(i < chest) Add(&original, q, much);
			if(sequence->type & CAnimBlendSequence::KF_TRANS){
				moves = true;
				at += v * here;
				if(travels){
					way.y += v.y * here;
					if(flags & ASSOC_HAS_X_TRANSLATION) way.x += v.x * here;
					if(over){
						looped = true;
						track->GetEndTranslation(v, 1.0f);
						end.y += v.y * here;
						if(flags & ASSOC_HAS_X_TRANSLATION) end.x += v.x * here;
					}
				}
			}
		}
		if(root){
			body->velocity2d->x = way.x - from.x + (looped ? end.x : 0.0f);
			body->velocity2d->y = way.y - from.y + (looped ? end.y : 0.0f);
			if(!visible) continue;
			at.x -= way.x;
			at.y -= way.y;
			if(at.z >= -0.8f) at.z += at.z < -0.4f ? (2.5f * at.z + 2.0f) * node->resetPos.z : node->resetPos.z;	// as in NodeUpdateCallBackWithVelocityExtractionSkinned
			at.x += node->resetPos.x;
			at.y += node->resetPos.y;
			if(changed) gPose.besideRoot = gPose.lastRoot - at;
			if(still > 0.0f) at += gPose.besideRoot * still;
			gPose.lastRoot = at;
			node->hanimFrame->t = at;
		}else if(moves) node->hanimFrame->t = at;
		else node->hanimFrame->t = node->resetPos;

		turn = Unit(turn);
		if(i < chest) was = was * Unit(original);
		if(i == 0){
			const float half = 0.5f * legsTurn;
			turn = sTurn{ 0.0f, 0.0f, Sin(half), Cos(half) } * turn;
		}
		if(i == chest) turn = was * turn;		// the chest stays where the animations want it
		if(changed) gPose.beside[i] = gPose.last[i] * Back(turn);
		if(still > 0.0f){
			const sTurn &b = gPose.beside[i];
			const float sign = b.w < 0.0f ? -still : still;
			turn = Unit(sTurn{ b.x * sign, b.y * sign, b.z * sign, b.w * sign + 1.0f - still }) * turn;
		}
		gPose.last[i] = turn;
		if(i < chest) hips = hips * turn;
		else if(i == chest) turn = Back(hips) * turn;
		if(node->flag & AnimBlendNodeData::IGNORE_ROTATION) continue;	// the head while CPedIK turns it
		node->hanimFrame->q.imag.x = turn.x;
		node->hanimFrame->q.imag.y = turn.y;
		node->hanimFrame->q.imag.z = turn.z;
		node->hanimFrame->q.real = turn.w;
	}
	if(visible) gPose.known = true;
	return true;
}
