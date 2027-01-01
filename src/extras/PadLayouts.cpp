#include "types.h"
#include "pad.h"
#include "timer.h"
#include "camera.h"
#include "world.h"
#include "vehicle.h"
#include "playerinfo.h"
#include "ped.h"
#include "pedtype.h"
#include "wanted.h"
#include "modelinfo.h"
#include "general.h"
#include "text.h"
#include "padlayouts.h"
#include "modernaim.h"

enum { L = 1, R = 2, UP = 4, DOWN = 8, LEFT = 0x10, RIGHT = 0x20, CROSS = 0x40, CIRCLE = 0x80, SQUARE = 0x100 };

static const uint16 gActions[NUM_PADACTIONS][3] = {	// A, B, C
	{ R, R, L },			// ACTION_TARGET
	{ CIRCLE, CIRCLE, CIRCLE | R },	// ACTION_FIRE. Drivers: ActionValue
	{ SQUARE, SQUARE, SQUARE },	// ACTION_JUMP
	{ CROSS, CROSS, CROSS },	// ACTION_SPRINT
	{ L, L, L },			// ACTION_BEHIND: C aims with it
	{ L, L, UP },			// ACTION_PICKUP
	{ DOWN, DOWN, DOWN },		// ACTION_LOOKBACK: not while he aims
	{ DOWN, DOWN, DOWN },		// ACTION_FREEAIM: while he aims
	{ LEFT, LEFT, LEFT },		// ACTION_PREVWEAPON
	{ RIGHT, RIGHT, RIGHT },	// ACTION_NEXTWEAPON
	{ CROSS, R, R },		// ACTION_GAS
	{ SQUARE, SQUARE, L },		// ACTION_BRAKE
	{ R, CROSS, CROSS },		// ACTION_HANDBRAKE
	{ L, L, 0 },			// ACTION_LOOK: with the left stick
	{ 0, 0, SQUARE },		// ACTION_CARLOOKBACK
	{ DOWN, DOWN, DOWN },		// ACTION_HORN
	{ LEFT, LEFT, LEFT },		// ACTION_PREVSTATION
	{ RIGHT, RIGHT, RIGHT },	// ACTION_NEXTSTATION
	{ L, L, SQUARE },		// ACTION_HOP: with a BMX
	{ UP, UP, UP },			// ACTION_JOB
};

static int16
ValueOf(const CControllerState &state, uint16 buttons)
{
	static int16 CControllerState::*const members[] = { &CControllerState::LeftShoulder1, &CControllerState::RightShoulder1, &CControllerState::DPadUp, &CControllerState::DPadDown,
		&CControllerState::DPadLeft, &CControllerState::DPadRight, &CControllerState::Cross, &CControllerState::Circle, &CControllerState::Square };
	int16 value = 0;
	for(uint32 i = 0; i < ARRAY_SIZE(members); i++)
		if(buttons & 1 << i && state.*members[i] > value)
			value = state.*members[i];
	return value;
}

static CVehicle *
VehicleOfPlayer()
{
	CVehicle *remote = CWorld::Players[CWorld::PlayerInFocus].m_pRemoteVehicle;
	return remote ? remote : FindPlayerPed() ? FindPlayerVehicle() : nil;
}

bool
PlayerFlies()
{
	CVehicle *vehicle = VehicleOfPlayer();
	if(vehicle == nil)
		return false;
	const int32 kind = vehicle->GetVehicleAppearance();
	return kind == VEHICLE_APPEARANCE_HELI || kind == VEHICLE_APPEARANCE_PLANE && vehicle->GetModelIndex() != 198;	// 198 hovers and is steered like a car
}

bool
PlayerDrives()
{
	CVehicle *vehicle = VehicleOfPlayer();
	return vehicle && (vehicle->pDriver == FindPlayerPed() || CWorld::Players[CWorld::PlayerInFocus].m_pRemoteVehicle == vehicle);
}

static uint16
ButtonsOf(ePadAction action)
{
	switch(action){
	case ACTION_FIRE:
		if(PlayerDrives())	// R accelerates
			return CIRCLE;
		break;
	case ACTION_GAS:
		if(PlayerFlies())
			return CROSS;
		break;
	case ACTION_BRAKE:
		if(PlayerFlies())
			return SQUARE;
		break;
	case ACTION_CARLOOKBACK:
		if(PadLayout() == LAYOUT_C && VehicleOfPlayer() && VehicleOfPlayer()->GetVehicleType() == VEHICLE_TYPE_BICYCLE)
			return DOWN;	// Square hops
		break;
	case ACTION_SPRINT:
		if(VehicleOfPlayer())	// the pedals of a bicycle
			return gActions[ACTION_GAS][PadLayout() - LAYOUT_A];
		break;
	default:
		break;
	}
	return gActions[action][PadLayout() - LAYOUT_A];
}

int16 ActionValue(const CPad *pad, ePadAction action) { return ValueOf(pad->NewState, ButtonsOf(action)); }
bool ActionHeld(const CPad *pad, ePadAction action) { return ActionValue(pad, action) != 0; }
bool ActionJustDown(const CPad *pad, ePadAction action) { const uint16 b = ButtonsOf(action); return ValueOf(pad->NewState, b) && !ValueOf(pad->OldState, b); }
bool ActionJustUp(const CPad *pad, ePadAction action) { const uint16 b = ButtonsOf(action); return !ValueOf(pad->NewState, b) && ValueOf(pad->OldState, b); }

// ----- the right stick as a button
enum { STICK_PUSHED = 96, STICK_KEPT = 1000 };	// of 128; milliseconds

int32
SideOfStick(const CPad *pad)
{
	static int32 side;
	static uint32 last;
	const uint32 now = CTimer::GetTimeInMilliseconds();
	const int16 x = pad->NewState.RightStickX;
	if(Abs((int32)x) > STICK_PUSHED){
		side = x < 0 ? -1 : 1;
		last = now;
	}else if(now - last > STICK_KEPT)
		side = 0;
	return side;
}

bool
FlickJustDown(const CPad *pad, int32 side)
{
	return !ModernAiming(FindPlayerPed()) && pad->NewState.RightStickX * side > STICK_PUSHED && pad->OldState.RightStickX * side <= STICK_PUSHED;
}

bool
BehindHeld(const CPad *pad)
{
	static bool turned;
	if(ActionJustDown(pad, ACTION_BEHIND))
		turned = false;
	if(PadLayout() == LAYOUT_C && (pad->NewState.RightStickX || pad->NewState.RightStickY))
		turned = true;
	return ActionHeld(pad, ACTION_BEHIND) && !turned;
}

// ----- shooting out of a car with C. The PS2 shoots to the side to which L2 or R2 make the camera look. Here the thumb that turns the camera is also the one that shoots, and the camera stays
// where it is: the side is that of the camera when it has been turned away from the road, otherwise that of an enemy who is near, otherwise the same as before
enum { GUN_KEPT = 700, SIDE_KEPT = 400 };	// milliseconds: the arm stays out after a shot; before another enemy changes the side
static uint32 gLastShot, gLastSide;
static int32 gGunSide = -1;	// -1 left, 0 ahead, 1 right
static bool gGunOut, gShotWaits, gSideOfCamera;

static bool
IsEnemy(CPed *ped)
{
	if(ped == nil || ped->DyingOrDead())
		return false;
	if(ped->m_nPedType == PEDTYPE_COP && FindPlayerPed()->m_Wanted.GetWantedLevel() > 0)
		return true;
	return ped->GetPedInObjective() == FindPlayerPed() && (ped->GetObjective() == OBJECTIVE_KILL_CHAR_ON_FOOT || ped->GetObjective() == OBJECTIVE_KILL_CHAR_ANY_MEANS);
}

// -1, 0 or 1; 2: nobody
static int32
SideOfEnemy(CVehicle *vehicle, bool ahead)
{
	enum { NONE = 2, MAX = 15 };
	const float RANGE = 30.0f;
	CEntity *entities[MAX + 1];
	int16 num = 0;
	int32 side = NONE;
	float nearest = RANGE;
	CWorld::FindObjectsInRange(vehicle->GetPosition(), RANGE, true, &num, MAX, entities, false, true, true, false, false);
	for(int32 i = 0; i < num; i++){
		CEntity *e = entities[i];
		if(e == vehicle || !IsEnemy(e->IsPed() ? (CPed*)e : e->IsVehicle() ? ((CVehicle*)e)->pDriver : nil))
			continue;
		const CVector to = e->GetPosition() - vehicle->GetPosition();
		const float distance = to.Magnitude(), right = DotProduct(to, vehicle->GetRight()), forward = DotProduct(to, vehicle->GetForward());
		if(distance >= nearest)
			continue;
		if(Abs(right) > 0.5f * distance)
			side = right < 0.0f ? -1 : 1;
		else if(ahead && forward > 0.0f)
			side = 0;
		else
			continue;	// neither the windows nor the handlebars point there
		nearest = distance;
	}
	return side;
}

static int32
SideOfCamera(CVehicle *vehicle)
{
	const CVector &front = TheCamera.Cams[TheCamera.ActiveCam].Front;
	const float right = DotProduct(front, vehicle->GetRight()), forward = DotProduct(front, vehicle->GetForward());
	if(Abs(right) < 0.36f * Abs(forward))	// less than 20 degrees away from the way of the car, before it or behind it
		return 0;
	return right < 0.0f ? -1 : 1;
}

bool
DriveByView(CVehicle *vehicle, bool ahead, bool *left, bool *right)
{
	if(PadLayout() != LAYOUT_C || *left || *right)	// the camera in the car looks to the side as on the PS2
		return false;
	const uint32 now = CTimer::GetTimeInMilliseconds();
	if(CPad::GetPad(0)->GetCarGunFired()){
		if(CPad::GetPad(0)->CarGunJustDown())
			gShotWaits = true;
		const int32 camera = SideOfCamera(vehicle);
		if(camera != 0){
			gGunSide = camera;
			gSideOfCamera = true;
			gLastSide = now;
		}else if(!gGunOut || now - gLastSide >= SIDE_KEPT){
			const int32 enemy = SideOfEnemy(vehicle, ahead);
			gSideOfCamera = false;
			if(enemy != 2)
				gGunSide = enemy;
			else if(ahead)
				gGunSide = 0;
			else if(gGunSide == 0)
				gGunSide = -1;	// his own window
			gLastSide = now;
		}
		if(!ahead && gGunSide == 0)
			gGunSide = -1;
		gLastShot = now;
		gGunOut = true;
	}else if(now - gLastShot > GUN_KEPT)
		gGunOut = gShotWaits = false;
	*left = gGunOut && gGunSide < 0;
	*right = gGunOut && gGunSide > 0;
	return true;
}

bool IsDriveByOn() { return PadLayout() == LAYOUT_C && gGunOut && VehicleOfPlayer() && CTimer::GetTimeInMilliseconds() - gLastShot <= GUN_KEPT; }
bool DriveByHoldsCamera() { return gSideOfCamera && IsDriveByOn(); }
bool IsShotWaiting() { return PadLayout() == LAYOUT_C && gShotWaits; }
void ShotFired() { gShotWaits = false; }

// ----- the names of the buttons in the help texts. The disc has them in all languages for the pads of the PS2 and the PSP; ours are put together from those:
//	letters as in gNames below; + and / stand between two; the rest is a button that the font draws
static const struct { char letter; const char *key; } gNames[] = {
	{ 'L', "C0ANS" }, { 'R', "C2VEHB" }, { 'U', "C1VETU" }, { 'D', "C1VETD" }, { '<', "C0AMLEF" }, { '>', "C0AMRIG" }, { 'H', "C0VEWEL" }, { 'r', "C0PDLOO" },
	{ 'a', "C1AMLEF" }, { 'b', "C1AMRIG" }, { 'c', "C2VETD" },	// the left stick to the left, to the right, back
	{ '1', "OWN_KLE" }, { '2', "OWN_KRI" },
};
static const struct { const char *name, *buttons[3]; } gTexts[] = {
	{ "ANS", { "L", "L", "U" } }, { "DOARM", { "H", "H", "H" } }, { "FLDN", { ">", ">", ">" } }, { "FLUP", { "<", "<", "<" } }, { "FREE1", { "D", "D", "D" } }, { "FREE2", { "r", "r", "r" } },
	{ "HERO", { "L/R", "L/R", "L/R" } }, { "PDBAK", { "D", "D", "D" } }, { "PDCTL", { "H", "H", "H" } }, { "PDCWE", { "H", "H", "H" } }, { "PDFW", { "O", "O", "R" } },
	{ "PDLT", { "R", "R", "L" } }, { "PUTE", { "R", "R", "L" } }, { "PUCF", { "L", "L", "U" } }, { "TAXJU", { "D", "D", "D" } }, { "TGSUB", { "U", "U", "U" } }, { "VEACC", { "X", "R", "R" } },
	{ "VEBRK", { "S", "S", "L" } }, { "VEHB", { "R", "X", "X" } }, { "VECRS", { "H", "H", "H" } }, { "VEHN", { "D", "D", "D" } }, { "VELB", { "L+c", "L+c", "S" } },
	{ "VELL", { "L+a", "L+a", "r1" } }, { "VELR", { "L+b", "L+b", "r2" } }, { "VEWE2", { "S+X", "S+X", "S+X" } },
};

const uint16 *
PadLayoutText(const char *name)
{
	static uint16 text[128];
	const char *buttons = nil;
	for(const auto &t : gTexts)
		if(strcmp(t.name, name) == 0)
			buttons = t.buttons[PadLayout() - LAYOUT_A];
	if(buttons == nil)
		return nil;
	uint32 n = 0;
	for(; *buttons; buttons++){
		char icon[] = "~X~", between[] = " + ";
		const uint16 *part = nil;
		for(const auto &name : gNames)
			if(name.letter == *buttons)
				part = TheText.Get(name.key);
		icon[1] = *buttons;
		between[1] = *buttons;
		const char *ascii = *buttons == '+' || *buttons == '/' ? between : icon;
		for(uint32 i = 0; n < ARRAY_SIZE(text) - 1 && (part ? part[i] : ascii[i]); i++)
			text[n++] = part ? part[i] : ascii[i];
	}
	text[n] = 0;
	return text;
}

// ----- the picture in the menu, see ControlPadMenuItem.cpp. All but two of the texts belong to the game
const char *
PadLayoutLabel(int32 button, bool car)
{
	static const struct { const char *foot[3], *car[3]; } labels[NUM_PADBUTTONS] = {
		{ { "FEC_LF", "FEC_LF", "FEC_TAR" }, { "OWN_KLO", "OWN_KLO", "FEC_BRA" } },	// L
		{ { "FEC_SMT", "FEC_SMT", "FEC_SMT" }, { "FEC_SMT", "FEC_SMT", "FEC_SMT" } },	// up
		{ { "FEC_CWT", "FEC_CWT", "FEC_CWT" }, { "FEC_RSC", "FEC_RSC", "FEC_RSC" } },	// left and right
		{ { "OWN_KFB", "OWN_KFB", "OWN_KFB" }, { "FEC_HOR", "FEC_HOR", "FEC_HOR" } },	// down
		{ { "FEC_MOV", "FEC_MOV", "FEC_MOV" }, { "FEC_VES", "FEC_VES", "FEC_VES" } },	// left stick
		{ { "FEC_CAM", "FEC_CAM", "FEC_CAM" }, { "FEC_CAM", "FEC_CAM", "FEC_CAM" } },	// Select
		{ { "FEC_TAR", "FEC_TAR", "FEC_ATT" }, { "FEC_HAB", "FEC_ACC", "FEC_ACC" } },	// R
		{ { "FEC_ENV", "FEC_ENV", "FEC_ENV" }, { "FEC_EXV", "FEC_EXV", "FEC_EXV" } },	// Triangle
		{ { "FEC_ATT", "FEC_ATT", "FEC_ATT" }, { "FEC_ATT", "FEC_ATT", "FEC_ATT" } },	// Circle
		{ { "FEC_RUN", "FEC_RUN", "FEC_RUN" }, { "FEC_ACC", "FEC_HAB", "FEC_HAB" } },	// Cross
		{ { "FEC_JUM", "FEC_JUM", "FEC_JUM" }, { "FEC_BRA", "FEC_BRA", "FEC_LB" } },	// Square
		{ { "FEC_LOF", "FEC_LOF", "FEC_LOF" }, { "FEC_LOF", "FEC_LOF", "FEC_LOF" } },	// right stick
		{ { "FEC_PAU", "FEC_PAU", "FEC_PAU" }, { "FEC_PAU", "FEC_PAU", "FEC_PAU" } },	// Start
	};
	const int32 layout = PadLayout() - LAYOUT_A;
	return layout < 0 ? nil : car ? labels[button].car[layout] : labels[button].foot[layout];
}

const char *
PadLayoutHint(int32 line, bool car)
{
	static const char *const flying[] = { "OWN_KA0", "OWN_KA1", "OWN_KA2" };
	if(!car)
		return nil;
	if(PadLayout() == LAYOUT_C && line-- == 0)
		return "OWN_KSH";
	return line < (int32)ARRAY_SIZE(flying) ? flying[line] : nil;
}
