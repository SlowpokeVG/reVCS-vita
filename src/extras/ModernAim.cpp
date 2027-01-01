#include "types.h"
#include "pad.h"
#include "timer.h"
#include "camera.h"
#include "world.h"
#include "vehicle.h"
#include "object.h"
#include "playerinfo.h"
#include "ped.h"
#include "pools.h"
#include "weapon.h"
#include "weaponeffects.h"
#include "general.h"
#include "animation.h"
#include "animblend.h"
#include "aimassist.h"
#include "modernaim.h"
#include "aimpose.h"

bool IsAimTargetAttackingPlayer(tAimTarget *target);	// PlayerAim.cpp
bool IsAimTargetAttackingGang(tAimTarget *target);

static const float HIGHEST = DEGTORAD(45.0f), LOWEST = -DEGTORAD(42.0f);	// the arm and the back of the player reach that far
static const float SPEED = 0.62f;	// of the stick, against the camera behind the player
static const float MOST_BESIDE = DEGTORAD(70.0f);
static const float SEEN = 60.0f;	// metres, at least: the sight shows what it is on further away than a bullet goes, too

static struct {
	bool on, camera, begun;		// begun: the point has its place
	sAimView view;
	float turning, rising;		// speeds of the stick
	CVector centre;			// the camera turns around it
	sAimAssist help;
	CEntity *held, *sees;		// references
	float chest, hidden;		// of the one who is held: its height, and how long nobody could see it
	bool walks;
	float walk;			// to where, in the world
	int32 side;			// with which animations: 0 forward, 1 to the left, 2 backwards, 3 to the right
} gAim;

static void
Refer(CEntity **to, CEntity *entity)
{
	if(*to == entity) return;
	if(*to) (*to)->CleanUpOldReference(to);
	*to = entity;
	if(entity) entity->RegisterReference(to);
}

bool ModernAiming(const CEntity *ped) { return gAim.on && ped == FindPlayerPed() && ((CPlayerPed*)ped)->m_bFreeAim && !((CPlayerPed*)ped)->InVehicle(); }
bool ModernAimCamera() { return gAim.camera; }
void ModernAimCameraGone() { gAim.camera = false; }

bool
ModernAimLeft(float *beta, float *alpha)
{
	if(!gAim.camera) return false;
	*beta = gAim.view.beta;
	*alpha = gAim.view.alpha;
	return true;
}

CEntity*
ModernAimTarget(const CPed *ped)
{
	if(!ModernAiming(ped)) return ped->m_pPointGunAt;
	return gAim.sees ? gAim.sees : gAim.help.Holds() ? gAim.held : nil;
}

int32
ModernAimStick(int32 raw, int32 read)
{
	enum { RESTS = 24 };	// of 127. In the game 42
	if(!gAim.on) return read;
	const int32 v = raw - 128;
	return v > RESTS ? (v - RESTS) * 127 / (127 - RESTS) : v < -RESTS ? Max((v + RESTS) * 127 / (127 - RESTS), -127) : 0;
}

float
ModernAimHealth()
{
	if(gAim.sees == nil || !gAim.sees->IsPed()) return -1.0f;
	const CPed *ped = (CPed*)gAim.sees;
	return Max(ped->m_fHealth / Max(ped->m_fMaxHealth, 1.0f), 0.0f);
}

static bool
FitsWeapon(CPlayerPed *player)
{
	const eWeaponType type = player->GetWeapon()->m_eWeaponType;
	CWeaponInfo *info = CWeaponInfo::GetWeaponInfo(type);
	if(!info->IsFlagSet(WEAPONFLAG_CANAIM) || info->m_eWeaponFire == WEAPON_FIRE_MELEE || info->m_eWeaponFire == WEAPON_FIRE_CAMERA) return false;
	return type != WEAPONTYPE_ROCKETLAUNCHER && type != WEAPONTYPE_SNIPERRIFLE && type != WEAPONTYPE_LASERSCOPE && type != WEAPONTYPE_UNK_38;
}

static bool
Fits(CPlayerPed *player)
{
	return GetSetting(SETTING_AIMING) != AIMING_LOCK && player == FindPlayerPed() && !player->InVehicle() && !player->bUnkCCE_5 && !player->m_attachedTo && FitsWeapon(player);
}

// ----- whom he may aim at
static bool
MayBeAimedAt(CPlayerPed *player, CPed *ped)	// as for the lock (CollectAimTargets)
{
	if(ped == player || ped->DyingOrDead() || ped->bNeverEverTargetThisPed || !ped->bIsVisible) return false;
	if(ped->InVehicle() && !(ped->m_pMyVehicle && ped->m_pMyVehicle->m_vehType == VEHICLE_TYPE_BIKE)) return false;
	return ped->m_leader != player || ped->bUnk1D0_57;
}

static float
Chest(CPed *ped)
{
	CVector chest(0.0f, 0.0f, 0.0f);
	ped->m_pedIK.GetComponentPosition(chest, PED_MID);
	return Clamp(chest.z - ped->GetPosition().z, -0.6f, 0.6f);
}

static float
MakeBody(CEntity *entity, float chest, sAimBody *b)	// its distance
{
	CVector to = entity->GetPosition() - gAim.centre;
	to.z += chest;
	const float ground = Max(to.Magnitude2D(), 0.1f), distance = to.Magnitude();
	b->who = entity;
	b->beta = Atan2(-to.y, -to.x);
	b->alpha = Atan2(to.z, ground);
	b->wide = Max(0.32f / ground, 0.016f);	// further away they are never smaller than that for the stick
	b->above = Max(0.55f / ground, 0.02f);
	b->below = Max(0.9f / ground, 0.03f);
	return distance;
}

static bool
CanBeSeen(CEntity *entity, float chest)	// what bullets go through does not hide anybody
{
	CVector to = entity->GetPosition();
	to.z += chest;
	CColPoint point;
	CEntity *between = nil;
	return !CWorld::ProcessLineOfSight(gAim.centre, to, point, between, true, false, false, true, false, false, false, true, false) || between == entity;
}

static float Range(CPlayerPed *player) { return CWeaponInfo::GetWeaponInfo(player->GetWeapon()->m_eWeaponType)->m_fRange; }

// The best one: to begin with (to 0), or the next one on a side
static CPed*
Choose(CPlayerPed *player, int to)
{
	enum { TRIES = 4 };
	CPed *tried[TRIES];
	const float range = Min(Range(player), SEEN);
	for(int32 n = 0; n < TRIES; n++){
		CPed *best = nil;
		float least = 0.0f;
		CPedPool *pool = CPools::GetPedPool();
		for(int32 i = pool->GetSize(); i--; ){
			CPed *ped = pool->GetSlot(i);
			if(ped == nil || !MayBeAimedAt(player, ped) || (to && ped == gAim.held)) continue;
			bool again = false;
			for(int32 k = 0; k < n; k++) again |= tried[k] == ped;
			if(again || (ped->GetPosition() - gAim.centre).MagnitudeSqr() > SQR(range)) continue;
			sAimBody b;
			const float distance = MakeBody(ped, Chest(ped), &b), side = AimTurn(b.beta - gAim.view.beta), up = b.alpha - gAim.view.alpha;
			float cost;
			bool fits;
			if(to) fits = AimCostNext(side, up, distance, range, to, &cost);
			else{
				tAimTarget t;
				t.m_entity = ped; t.m_distance = distance; t.m_angle = Abs(side); t.m_heading = 0.0f; t.m_skip = false;
				fits = AimCost(side, up, distance, range, IsAimTargetAttackingPlayer(&t) || IsAimTargetAttackingGang(&t), &cost);
			}
			if(fits && (best == nil || cost < least)){ best = ped; least = cost; }
		}
		if(best == nil || CanBeSeen(best, Chest(best))) return best;
		tried[n] = best;
	}
	return nil;
}

static CPed*
Nearest(CPlayerPed *player, sAimBody *b)	// to the sight, as far as the stick is to know of somebody
{
	CPed *best = nil;
	float least = 2.5f;
	const float range = Min(Range(player), SEEN);
	CPedPool *pool = CPools::GetPedPool();
	for(int32 i = pool->GetSize(); i--; ){
		CPed *ped = pool->GetSlot(i);
		if(ped == nil || !MayBeAimedAt(player, ped) || (ped->GetPosition() - gAim.centre).MagnitudeSqr() > SQR(range)) continue;
		sAimBody one;
		MakeBody(ped, 0.25f, &one);
		const float away = sAimAssist::Away(gAim.view, one);
		if(away < least){ best = ped; least = away; *b = one; }
	}
	return best && CanBeSeen(best, 0.25f) ? best : nil;
}

static void
Hold(CPed *ped)
{
	Refer(&gAim.held, ped);
	gAim.hidden = 0.0f;
	if(ped) gAim.chest = Chest(ped);
}

// ----- the view
static CVector
Front()
{
	return CVector(-Cos(gAim.view.beta) * Cos(gAim.view.alpha), -Sin(gAim.view.beta) * Cos(gAim.view.alpha), Sin(gAim.view.alpha));
}

static void
PlaceCentre(CPlayerPed *player, float fov, float length)	// beside his head, as for the free sight of the PS2 (GetFreeAimPositionAbovePlayer), but to the right of the view and not of his body
{
	const CVector &from = player->GetPosition();
	const float near = fov < 70.0f ? Min((70.0f - fov) / 35.0f, 1.0f) : 0.0f, side = 0.55f + 0.1f * near;
	CVector to = from + CVector(-Sin(gAim.view.beta) * side, Cos(gAim.view.beta) * side, (player->bIsDucking ? 0.25f : 0.6f) + 0.1f * Min(near * 1.75f, 1.0f));
	CColPoint point;
	CEntity *entity = nil;
	if(CWorld::ProcessLineOfSight(from, to, point, entity, true, false, false, false, false, false, false, false, false))
		to = point.GetPoint() + 0.1f * point.GetNormal();
	if(!gAim.begun || (to - gAim.centre).MagnitudeSqr() > SQR(2.0f)) gAim.centre = to;
	else{
		const float way = 1.0f - exp(-length / 3.0f), high = 1.0f - exp(-length / 5.0f);	// 60 and 100 ms: steps and corners
		gAim.centre.x += (to.x - gAim.centre.x) * way;
		gAim.centre.y += (to.y - gAim.centre.y) * way;
		gAim.centre.z += (to.z - gAim.centre.z) * high;
	}
	gAim.begun = true;
}

static void
Look(CPlayerPed *player)	// along the view, as the bullets do; there is the point he aims at
{
	const float FIRST = 2.5f;	// what is closer than that is too far to the side for the gun
	const float range = Max(Range(player), SEEN);
	const CVector front = Front();
	CColPoint point;
	CEntity *entity = nil;
	float distance = range;
	CWorld::pIgnoreEntity = player;
	CWorld::bIncludeDeadPeds = true;
	CWorld::bIncludeBikers = true;
	if(CWorld::ProcessLineOfSight(gAim.centre, gAim.centre + range * front, point, entity, true, true, true, true, true, false, false, true, false))
		distance = Max((point.GetPoint() - gAim.centre).Magnitude(), FIRST);
	else
		entity = nil;
	CWorld::bIncludeBikers = false;
	CWorld::bIncludeDeadPeds = false;
	CWorld::pIgnoreEntity = nil;
	if(entity && (entity == player->m_pFreeAimTarget || !(entity->IsPed() ? !((CPed*)entity)->DyingOrDead() : entity->IsObject()) || distance > Range(player))) entity = nil;
	Refer(&gAim.sees, entity);
	player->m_pFreeAimTarget->GetMatrix().SetTranslateOnly(gAim.centre + distance * front);
}

void
ModernAimView(CCam *cam, CPlayerPed *player, CVector *centre)
{
	const float length = CTimer::GetTimeStep();
	CPad *pad = CPad::GetPad(0);
	PlaceCentre(player, cam->FOV, length);

	sAimBody body = { nil, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f };
	const bool helped = GetSetting(SETTING_AIMING) == AIMING_ASSISTED;
	if(helped){
		if(gAim.help.Held()){
			CPed *held = (CPed*)gAim.held;
			if(held == nil || !MayBeAimedAt(player, held)) gAim.help.LetGo();
			else{
				gAim.hidden = CanBeSeen(held, gAim.chest) ? 0.0f : gAim.hidden + length;
				if(gAim.hidden > 25.0f) gAim.help.LetGo();
				gAim.chest += (Chest(held) - gAim.chest) * (1.0f - exp(-length / 8.0f));
				MakeBody(held, gAim.chest, &body);
			}
		}else{
			CPed *nearest = Nearest(player, &body);
			if(nearest != gAim.held){
				Hold(nearest);
				gAim.chest = 0.25f;
			}else if(nearest){
				gAim.chest += (Chest(nearest) - gAim.chest) * (1.0f - exp(-length / 8.0f));
				MakeBody(nearest, gAim.chest, &body);
			}
		}
	}

	const float gain = (helped ? gAim.help.Gain(gAim.view, body) : 1.0f) * SPEED;
	const float unit = SQR(0.007f) / 14.0f / 80.0f * cam->FOV, kept = Pow(0.75f, length);	// as the camera behind the player has it (Process_FollowPed_SA)
	const float x = pad->LookAroundLeftRight(), y = pad->LookAroundUpDown();
	sReplayLook look = { { (float)pad->NewState.RightStickX, (float)pad->NewState.RightStickY }, -unit * gain, (CPad::bInvertLook4Pad ? -0.6f : 0.6f) * unit * gain, 1.0f,
		kept, kept, 0.0f, LOWEST, HIGHEST, 0.0f, 0.0f, 0.0f };
	if(pad->ArePlayerControlsDisabled()) look.side = look.up = 0.0f;
	if(ReplayLook(&look, length)){
		gAim.view.beta += look.beta;
		gAim.view.alpha += look.alpha;
		gAim.turning = gAim.rising = 0.0f;
	}else{
		gAim.turning = kept * gAim.turning + (1.0f - kept) * -Abs(x) * x * unit * gain;
		gAim.rising = kept * gAim.rising + (1.0f - kept) * 0.6f * Abs(y) * y * unit * gain;
		gAim.view.beta += gAim.turning * length;
		gAim.view.alpha += gAim.rising * length;
	}
	if(helped){
		const float stick[2] = { -Abs(x) * x / SQR(127.0f), Abs(y) * y / SQR(127.0f) };
		gAim.help.Step(&gAim.view, body, stick, length);
		if(gAim.held && !gAim.help.Held() && body.who == nil) Hold(nil);
	}
	gAim.view.beta = CGeneral::LimitRadianAngle(gAim.view.beta);
	gAim.view.alpha = Clamp(gAim.view.alpha, LOWEST, HIGHEST);
	PlaceCentre(player, cam->FOV, 0.0f);	// it turned with the view
	Look(player);
	cam->Beta = gAim.view.beta;
	cam->Alpha = gAim.view.alpha;
	*centre = gAim.centre;
	gAim.camera = true;
}

// ----- the player
static void
Begin(CPlayerPed *player)
{
	const CCam &cam = TheCamera.Cams[TheCamera.ActiveCam];
	if(cam.Mode == CCam::MODE_FOLLOWPED){
		gAim.view.beta = cam.Beta;
		gAim.view.alpha = cam.Alpha + FollowPedPitch();
	}else if(!gAim.camera){
		const CVector front = TheCamera.GetForward();
		gAim.view.beta = Atan2(-front.y, -front.x);
		gAim.view.alpha = Atan2(front.z, front.Magnitude2D());
	}
	gAim.view.beta = CGeneral::LimitRadianAngle(gAim.view.beta);
	gAim.view.alpha = Clamp(gAim.view.alpha, LOWEST, HIGHEST);
	gAim.on = true;
	gAim.begun = false;
	gAim.turning = gAim.rising = 0.0f;
	gAim.walks = false;
	gAim.side = 0;
	PlaceCentre(player, cam.FOV, 0.0f);
	gAim.help.Begin();
	Hold(nil);
	if(GetSetting(SETTING_AIMING) == AIMING_ASSISTED) if(CPed *first = Choose(player, 0)){
		sAimBody body;
		Hold(first);
		MakeBody(first, gAim.chest, &body);
		gAim.help.Bring(body);
	}
	Look(player);

	// the same as for the free sight of the PS2 (StartFreeAim)
	player->unk_788 = -1;
	player->m_bFreeAim = true;
	player->bCanPointGunAtTarget = true;
	CWeaponEffects::MarkTarget(player->m_pFreeAimTarget->GetPosition(), 255, 255, 255, 255, 0.8f, player->m_pFreeAimTarget);
	player->SetWeaponLockOnTarget(player->m_pFreeAimTarget);
	CPlayerPed::bDontAllowWeaponChange = true;
	player->SetPointGunAt(player->m_pFreeAimTarget);
	TheCamera.SetNewPlayerWeaponMode(CCam::MODE_SYPHON, 0, 0);
}

static void
End()
{
	gAim.on = false;
	gAim.help.Begin();
	Refer(&gAim.held, nil);
	Refer(&gAim.sees, nil);
}

bool
ModernAimWeapon(CPlayerPed *player, CPad *pad)
{
	const bool fits = Fits(player);
	if(gAim.on && !player->m_bFreeAim) End();
	if(!fits){
		if(gAim.on){ End(); player->ClearWeaponTarget(); }
		return false;
	}
	if(!gAim.on){
		const int32 mode = TheCamera.Cams[TheCamera.ActiveCam].Mode;
		if(player->m_pPointGunAt || player->m_bFreeAim || mode != CCam::MODE_FOLLOWPED && mode != CCam::MODE_SYPHON) return false;	// a camera that does not follow him: he aims as on the PS2
		if(pad->GetTarget() && !pad->GetBehindBeforeTarget() && !player->IsOffBalance() && !player->Jumping() && player->m_nSelectedWepSlot == player->m_currentWeapon)
			Begin(player);
		return true;
	}
	if(player->m_nSelectedWepSlot != player->m_currentWeapon || TheCamera.Using1stPersonWeaponMode()){	// no more bullets: the next weapon has its turn first
		End();
		player->ClearWeaponTarget();
		return true;
	}
	if(player->m_pPointGunAt == nil){
		player->SetWeaponLockOnTarget(player->m_pFreeAimTarget);
		player->SetPointGunAt(player->m_pFreeAimTarget);
	}
	TheCamera.SetNewPlayerWeaponMode(CCam::MODE_SYPHON, 0, 0);
	TheCamera.UpdateAimingCoors(player->m_pFreeAimTarget->GetPosition());
	if(GetSetting(SETTING_AIMING) == AIMING_ASSISTED){
		const int to = pad->ShiftTargetLeftJustDown() ? 1 : pad->ShiftTargetRightJustDown() ? -1 : 0;
		if(to) if(CPed *next = Choose(player, to)){
			sAimBody body;
			Hold(next);
			MakeBody(next, gAim.chest, &body);
			gAim.help.Bring(body);
		}
	}
	return true;
}

// How far the stick points beside the way he walks (forward, to the left, ...): the legs take that turn
static float
Beside(const CPed *player)
{
	return gAim.walks ? Clamp(CGeneral::LimitRadianAngle(gAim.walk - gAim.side * HALFPI - player->m_fRotationCur), -MOST_BESIDE, MOST_BESIDE) : 0.0f;
}

float
AimPoseTurn()
{
	const CPlayerPed *player = FindPlayerPed();
	return ModernAiming(player) ? Beside(player) : 0.0f;
}

void
ModernAimControl(CPlayerPed *player, CPad *pad)
{
	const float look = gAim.view.beta + HALFPI, length = CTimer::GetTimeStep();
	player->m_headingRate = 15.0f;
	player->m_fRotationDest = CGeneral::LimitRadianAngle(look);
	const float leftRight = pad->GetPedWalkLeftRight(), upDown = pad->GetPedWalkUpDown();
	const float most = CWeaponInfo::GetWeaponInfo(player->GetWeapon()->m_eWeaponType)->IsFlagSet(WEAPONFLAG_CANAIM_WITHARM) ? 1.7f : 1.3f;	// with two hands on the gun he does not run
	float speed = player->bIsDucking ? 0.0f : Min(CVector2D(leftRight, upDown).Magnitude() / 60.0f, most);
	if(speed < 0.15f) speed = 0.0f;
	if(speed > 0.0f){
		const float to = look + CGeneral::GetRadianAngleBetweenPoints(0.0f, 0.0f, -leftRight, upDown), by = CGeneral::LimitRadianAngle(to - gAim.walk);
		if(!gAim.walks || Abs(by) > DEGTORAD(60.0f)){	// another way: he slows down for that
			if(gAim.walks) player->m_fMoveSpeed = Min(player->m_fMoveSpeed, 0.6f);
			gAim.walk = to;
		}else gAim.walk += by * (1.0f - exp(-length / 4.0f));
		gAim.walk = CGeneral::LimitRadianAngle(gAim.walk);
		const float side = CGeneral::LimitRadianAngle(gAim.walk - player->m_fRotationCur);	// against the body as it stands: it may have to turn first
		if(!gAim.walks || Abs(CGeneral::LimitRadianAngle(side - gAim.side * HALFPI)) > DEGTORAD(53.0f)) gAim.side = (int32)floorf(side / HALFPI + 4.5f) & 3;
		gAim.walks = true;
	}else{
		gAim.walks = false;
		CAnimBlendAssociation *idle = player->GetAnimAssociation(player->GetClump(), ANIM_STD_IDLE);
		if(idle == nil || idle->blendAmount >= 0.99f) gAim.side = 0;
	}
	AimPoseWalk(RslElementGroupGetAnimBlend(player->GetClump()), CWeaponInfo::GetWeaponInfo(player->GetWeapon()->m_eWeaponType)->GetAnimToPlay(), gAim.walks);
	player->m_fMoveSpeed = Min(speed, player->m_fMoveSpeed + 0.07f * length);
	player->SetRealMoveAnim();
}

int32
ModernAimWalk(CPlayerPed *player)
{
	if(!ModernAiming(player) || gAim.side == 0) return -1;
	return ASSOCGRP_PLAYERBACK + (gAim.side == 2 ? 0 : gAim.side == 1 ? 1 : 2);
}

void
ModernAimMoved(const CPed *ped, CVector2D *moved)
{
	if(!ModernAiming(ped)) return;
	const float turn = Beside(ped), c = Cos(turn), s = Sin(turn), x = moved->x;
	moved->x = x * c - moved->y * s;
	moved->y = x * s + moved->y * c;
}
