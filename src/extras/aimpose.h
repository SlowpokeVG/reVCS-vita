// The body of the player while he aims as in the later games (modernaim.h): the legs walk, whatever the animation of the weapon wants them to do, and may be turned
// against the chest; and where one way of walking takes the place of another the body does not jump but gets there within a few ticks
#pragma once
#include "types.h"
class CAnimBlendElementGroupData;
struct AnimBlendUpdateData;
void AimPoseWalk(CAnimBlendElementGroupData *body, int32 weapon, bool walks);	// every tick while he aims. weapon: the group of its animations
void AimPoseChange();			// the next pose has nothing to do with the last one
float AimPoseTurn();			// (ModernAim.cpp) the legs against the chest, in radians
bool AimPose(CAnimBlendElementGroupData *body, AnimBlendUpdateData *update, float seconds, bool visible);	// makes the pose. false: this is not for that body
