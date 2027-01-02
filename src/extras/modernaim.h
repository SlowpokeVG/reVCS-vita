// Aiming as in the later games of the series (GTA IV and V), SETTING_AIMING: the camera over the shoulder is the sight, the right stick turns it, and the player walks
// to all sides meanwhile. With the help of aimassist.h the sight begins on the one the camera looks at. The PS2 has the lock on a target, and a free sight with
// which the player stands still; they stay for everything this is not for: fists and blades, cars, the weapons one looks through
#pragma once
#include "types.h"
#include "settings.h"
class CPed;
class CPlayerPed;
class CPad;
class CCam;
class CEntity;
class CVector;
class CVector2D;
enum { AIMING_LOCK, AIMING_ASSISTED, AIMING_FREE };	// SETTING_AIMING

bool ModernAiming(const CEntity *ped);			// this one aims like that now
bool ModernAimWeapon(CPlayerPed *player, CPad *pad);	// his tick, in place of what the PS2 does while the button is held. false: this is not for him
void ModernAimControl(CPlayerPed *player, CPad *pad);	// where he looks and walks
int32 ModernAimWalk(CPlayerPed *player);		// the group of animations for that, -1: the usual one
void ModernAimMoved(const CPed *ped, CVector2D *moved);	// the way of this tick, turned to where the stick points
void ModernAimView(CCam *cam, CPlayerPed *player, CVector *centre);	// the camera of the tick: beta, alpha and the point it turns around
bool ModernAimCamera();					// it is the last one that was seen
void ModernAimCameraGone();
bool ModernAimLeft(float *beta, float *alpha);		// where it looked; the camera behind the player goes on from there
CEntity *ModernAimTarget(const CPed *ped);		// at whom he points his gun: whoever is in the sight. For all others: m_pPointGunAt
int32 ModernAimStick(int32 raw, int32 read);	// the right stick (0 to 255) as the sight wants it: it rests in less of its way than in the game. read: what the game makes of it
float ModernAimHealth();				// of the one in the sight, less than 0: nobody is
float FollowPedPitch();					// (Cam.cpp) so much does the camera behind the player look down when it is left alone
