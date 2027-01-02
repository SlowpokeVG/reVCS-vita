#include "types.h"
#include "camera.h"
#include "hud.h"
#include "menu.h"
#include "preferences.h"
#include "settings.h"
#include "touchtaps.h"
#include "../fakersl/gameside.h"

// A tap: one finger, put down, taken away again soon and at the same place. Thumbs that lie on the edge of the glass do not count, and no swipe does
enum { LONGEST = 20 };		// refreshes of the screen
static const float FARTHEST = 0.03f;	// of its width
static volatile uint32 gTapped;	// for the game: 1 + x, y in 1 / 1000. 0: nothing. By another thread, maybe

void
TouchState(unsigned int fingers, float x, float y)
{
	static uint32 down, most;
	static float startX, startY;
	static bool moved;
	if(fingers){
		if(down++ == 0){
			startX = x;
			startY = y;
			moved = false;
			most = 0;
		}
		most = Max(most, (uint32)fingers);
		if(Abs(x - startX) > FARTHEST || Abs(y - startY) > FARTHEST)
			moved = true;
		return;
	}
	if(down && down <= LONGEST && !moved && most == 1)
		gTapped = 1 + (uint32)(Clamp(startX, 0.0f, 1.0f) * 1000.0f) + ((uint32)(Clamp(startY, 0.0f, 1.0f) * 1000.0f) << 16);
	down = 0;
}

static bool
IsIn(float x, float y, int32 placeX, int32 placeY, float left, float top, float right, float bottom)	// of the HUD, 480 x 272
{
	enum { AROUND = 8 };	// a finger is wider than that
	left -= AROUND;
	top -= AROUND;
	right += AROUND;
	bottom += AROUND;
	HudToPicture(placeX, placeY, &left, &top);
	HudToPicture(placeX, placeY, &right, &bottom);
	return x >= left && x <= right && y >= top && y <= bottom;
}

static eTap gTap;

void
TouchTick()
{
	const uint32 last = gTapped;
	gTap = TAP_NONE;
	if(last == 0)
		return;
	gTapped = 0;
	if(!GetSetting(SETTING_TOUCH) || TheCamera.m_WideScreenOn || cMenu::Instance()->IsActive() || !CHud::Instance()->m_Wants_To_Draw_Hud)
		return;
	float x = ((last - 1) & 0xFFFF) / 1000.0f;
	const float y = ((last - 1) >> 16) / 1000.0f;
	if(!IsWideWanted())	// the picture is 4:3 and in the middle of a screen of 16:9
		x = 0.5f + (x - 0.5f) * (4.0f / 3.0f);
	CHud *hud = CHud::Instance();
	if(cPreferences::Instance()->GetRadarMode() != 2 && IsIn(x, y, -1, 1, hud->GetRadarPosX(), hud->GetRadarPosY(), hud->GetRadarPosX() + hud->GetRadarSizeX(), hud->GetRadarPosY() + hud->GetRadarSizeY()))
		gTap = TAP_RADAR;
	else if(cPreferences::Instance()->GetShowHud() && IsIn(x, y, 1, -1, 416.0f, 16.0f, 468.0f, 60.0f))	// CHud::DrawWeapon
		gTap = TAP_WEAPON;
}

bool IsTapped(eTap what) { return gTap == what; }
