// PadLayouts.cpp: the setups A, B and C for a pad without L2 and R2 and without sticks that can be pressed: the Vita. CPad (Pad.cpp) asks here before it looks at its Mode.
// The actions of the PS2 that lie on those four buttons are on the directional buttons, as in the PSP version of the game. What differs between the three is the driving:
//	A	the buttons of the PS2: Cross accelerates, Square brakes, R is the hand brake; L and the left stick look around in a car
//	B	R accelerates, Cross is the hand brake; everything else like A
//	C	R accelerates, L brakes, Cross is the hand brake, Square looks back; a driver shoots to the side to which the camera has been turned. On foot L aims and R shoots
// In helicopters and planes all three are the same: L and R turn, Cross and Square are the engine.
#pragma once
#include "types.h"
#include "settings.h"
class CPad;
class CVehicle;
enum { LAYOUT_PS2, LAYOUT_A, LAYOUT_B, LAYOUT_C };	// SETTING_LAYOUT
enum ePadAction {
	// on foot
	ACTION_TARGET, ACTION_FIRE, ACTION_JUMP, ACTION_SPRINT, ACTION_BEHIND, ACTION_PICKUP, ACTION_LOOKBACK, ACTION_FREEAIM, ACTION_PREVWEAPON, ACTION_NEXTWEAPON,
	// in a car
	ACTION_GAS, ACTION_BRAKE, ACTION_HANDBRAKE, ACTION_LOOK, ACTION_CARLOOKBACK, ACTION_HORN, ACTION_PREVSTATION, ACTION_NEXTSTATION, ACTION_HOP,
	// both
	ACTION_JOB,
	NUM_PADACTIONS
};
inline int32 PadLayout() { return GetSetting(SETTING_LAYOUT); }
int16 ActionValue(const CPad *pad, ePadAction action);	// 0 to 255
bool ActionHeld(const CPad *pad, ePadAction action);
bool ActionJustDown(const CPad *pad, ePadAction action);
bool ActionJustUp(const CPad *pad, ePadAction action);
bool PlayerFlies();		// L and R turn the helicopter or the plane
bool PlayerDrives();		// and is not a passenger
int32 SideOfStick(const CPad *pad);	// C: -1 left, 1 right: the right stick has just been pushed there. It stays for a moment, so that the thumb can go to Circle
bool FlickJustDown(const CPad *pad, int32 side);	// the right stick, for the next target
bool DriveByView(CVehicle *vehicle, bool ahead, bool *left, bool *right);	// C: to which side the driver shoots. ahead: he can shoot forwards. false: as the camera of the PS2 looks
bool IsDriveByOn();		// C: his arm is out
bool DriveByHoldsCamera();	// C: and it was the camera that chose the side: it stays there
bool IsShotWaiting();	// C: Circle was pressed and let go before the arm was out: one shot all the same
void ShotFired();
bool BehindHeld(const CPad *pad);	// the camera goes behind the player. C aims with the same button: only until the right stick turns it
const uint16 *PadLayoutText(const char *name);	// what the help texts call the buttons of an action: ~k~ ~VEACC~. nil: as the text for the PS2 says
const char *PadLayoutLabel(int32 button, bool car);	// the picture in the menu: the key of the text for a button, one of ePadButton. nil: none
const char *PadLayoutHint(int32 line, bool car);	// what else there is to say, line by line. nil: no more
enum ePadButton { PADBUTTON_L, PADBUTTON_UP, PADBUTTON_SIDES, PADBUTTON_DOWN, PADBUTTON_LEFTSTICK, PADBUTTON_SELECT, PADBUTTON_R, PADBUTTON_TRIANGLE, PADBUTTON_CIRCLE, PADBUTTON_CROSS, PADBUTTON_SQUARE, PADBUTTON_RIGHTSTICK, PADBUTTON_START, NUM_PADBUTTONS };
