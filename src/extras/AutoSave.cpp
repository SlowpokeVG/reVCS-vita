// The game saves by itself after each mission that was passed: a handheld with an empty battery must not cost an evening. The PS2 has nothing like it.
// A save holds no running script, only the variables that the script marks for it. So it may be made wherever the player is as free as in front of a safehouse, if the
// script for the story has done all that follows a passed mission (the next contact, the next chapter). After loading, the script gives the player his place, weapons
// and armour back from variables which it fills in the safehouse; here they are filled for the place where he is (idea and variables: MissionRetry.cpp of reVCS).
// The file is written by a thread of its own (CardFiles.cpp) into a ninth slot, which is for this save alone: MenuRows.cpp shows it in the lists for loading and deleting, not in that for saving
#include "formats.h"
#include "camera.h"
#include "cutscenemgr.h"
#include "game.h"
#include "genericgamestorage.h"
#include "hud.h"
#include "libmc.h"
#include "memorycard.h"
#include "menu.h"
#include "pad.h"
#include "pickups.h"
#include "playerinfo.h"
#include "script.h"
#include "timer.h"
#include "vehicle.h"
#include "sprite2d.h"
#include "world.h"
#include "autosave.h"
#include "graphicsrows.h"
#include "settings.h"
#include "../skel/skel.h"

extern bool gbGameRestarted, gbWantToRestart;	// Game.cpp

enum {
	QUIET = 90,		// ticks in a row in which nothing may be in the way: 3 s
	WORDS_WAIT = 30 * 60,	// a message that something went wrong waits so long for a free place on the screen
	DISK_TICKS = 75, DISK_FADE = 8	// the disk in the corner: so long, or until the file is written
};
// variables of the script MAIN that its part for the safehouses fills before it opens the menu for saving
enum {
	VAR_GAME_LOADED = 4,	// 1 in a saved game
	VAR_WEAPON_TYPES = 134,	// 10 each
	VAR_WEAPON_AMMO = 144,
	VAR_WEAPON_MODELS = 154,
	VAR_CURRENT_WEAPON = 164,
	VAR_ARMOUR,
	VAR_MONEY,
	VAR_SAFEHOUSE = 171,	// -1, or in which one he is: the script loads it, then puts him to his position
	VAR_BUSINESS,		// the same for the buildings of his empire
	VAR_POSITION = 174,	// x, y, z
	VAR_HEADING = 177,	// degrees
	VAR_BUSY = 684,		// a mission or the like
	FIRST_VAR = VAR_GAME_LOADED,
	NUM_VARS = VAR_HEADING + 1 - FIRST_VAR,
	NUM_WEAPONS = 10
};
// of the only MAIN.SCM that is known; in another one the variables may have other numbers
enum { MAIN_SCRIPT_SIZE = 248547, VARIABLE_SPACE = 25588 };
enum { STORY_WAITS = 195794, STORY_WAITS_AFTER_LOADING = 195560 };	// behind the two WAITs of STORYSC where it has nothing to do

static bool gPassed;
static int32 gQuiet;
static uint8 *gData;	// until the thread for the file is done with it
static bool gMadeDirectory;
static int32 gDisk;	// ticks that it is still to be seen
static const char *gWords;	// still to be shown
static int32 gWordsWait, gWordsShown, gFree;	// ticks: left, since it is on the screen, without other words

static int32 *Vars() { return (int32*)CTheScripts::ScriptSpace; }

static bool
IsStoryWaiting()
{
	for(CRunningScript *s = CTheScripts::pActiveScripts; s; s = s->GetNext())
		if(strncasecmp(s->m_abScriptName, "STORYSC", 8) == 0)
			return s->m_nIp == STORY_WAITS || s->m_nIp == STORY_WAITS_AFTER_LOADING;
	return false;
}

static bool
IsPlayerFree(CPlayerInfo *info)
{
	CPlayerPed *player = info->m_pPed;
	if(player == nil || player->DyingOrDead() || info->m_WBState != WBSTATE_PLAYING || TheCamera.GetFading() || TheCamera.m_WideScreenOn ||
	   CPad::GetPad(0)->ArePlayerControlsDisabled() || CCutsceneMgr::Instance()->IsRunning() || cMenu::Instance()->IsActive())
		return false;
	if(player->InVehicle()){	// after loading he stands there on his feet: not in the sea and not in the air
		CVehicle *v = player->m_pMyVehicle;
		return (v->IsCar() || v->IsBike()) && !v->GetIsInWater() && v->GetStatus() != STATUS_WRECKED;
	}
	return !player->bIsInTheAir && !player->GetIsInWater();
}

// Outside, or in a house where the game itself can be saved: the script finds the way back into these after loading. Not in a shop or in a place of a mission
static bool
IsPlaceKnown()
{
	const bool inside = Vars()[VAR_SAFEHOUSE] != -1 || Vars()[VAR_BUSINESS] != -1;
	return inside == (CGame::currArea != AREA_MAIN_MAP);
}

static bool
MayBeSaved(CPlayerInfo *info)
{
	return IsPlayerFree(info) && !CTheScripts::IsPlayerOnAMission() && !CTheScripts::bAlreadyRunningAMissionScript && Vars()[VAR_BUSY] == 0 &&
		IsPlaceKnown() && IsStoryWaiting();
}

static bool
Save(CPlayerInfo *info)
{
	enum { SIZE = 0x18000 };
	CPlayerPed *player = info->m_pPed;
	int32 *vars = Vars(), old[NUM_VARS];
	gData = (uint8*)malloc(SIZE);
	if(gData == nil)
		return false;
	memcpy(old, &vars[FIRST_VAR], sizeof(old));
	vars[VAR_GAME_LOADED] = 1;
	for(int32 i = 0; i < NUM_WEAPONS; i++){
		const CWeapon &weapon = player->m_weapons[i];
		const bool kept = weapon.m_eWeaponType != WEAPONTYPE_DETONATOR;	// it comes with the bombs
		vars[VAR_WEAPON_TYPES + i] = kept ? weapon.m_eWeaponType : 0;
		vars[VAR_WEAPON_AMMO + i] = kept ? weapon.m_nAmmoTotal : 0;
		vars[VAR_WEAPON_MODELS + i] = kept ? CPickups::ModelForWeapon(weapon.m_eWeaponType) : 0;
	}
	vars[VAR_CURRENT_WEAPON] = player->GetWeapon()->m_eWeaponType;
	vars[VAR_ARMOUR] = (int32)player->m_fArmour;
	vars[VAR_MONEY] = info->m_nMoney;
	const CEntity *who = player->InVehicle() ? (const CEntity*)player->m_pMyVehicle : player;
	memcpy(&vars[VAR_POSITION], &who->GetPosition(), 3 * sizeof(float));
	float heading = RADTODEG(who->GetForward().Heading());
	if(heading < 0.0f)
		heading += 360.0f;
	memcpy(&vars[VAR_HEADING], &heading, sizeof(heading));
	const uint64 start = StopClock();
	CardCatch(gData, SIZE);
	const bool ok = GenericSave(CARD_MEMORY) && CardCaught() == SIZE;
	CardCatch(nil, 0);
	printf("auto save: made in %.1f ms\n", (StopClock() - start) / 1000.0);
	memcpy(&vars[FIRST_VAR], old, sizeof(old));
	if(!ok){
		free(gData);
		gData = nil;
		return false;
	}
	char valid[sizeof(ValidSaveName)], name[40];	// the name of the mission as every save has it, "1 Soldier", without the number of the slot
	strcpy(valid, ValidSaveName);
	MakeValidSaveName(0);
	strcpy(name, ValidSaveName + 2);
	strcpy(ValidSaveName, valid);
	enum { LONGEST = 19 };	// with "9 AUTO " as long as the longest of the game
	if(strlen(name) > LONGEST) strcpy(name + LONGEST - 3, "...");
	gMadeDirectory = false;
	CardOwnSave(TheMemoryCard.Cards[CARD_ONE].dir, name, gData, SIZE);
	return true;
}

static void Say(const char *key) { gWords = key; gWordsWait = WORDS_WAIT; gWordsShown = gFree = 0; }

static void
SaySoon()	// not over what the game has to say: after a mission it often has, and then its words come over these
{
	if(gWords == nil)
		return;
	if(--gWordsWait <= 0){
		gWords = nil;
		return;
	}
	CHud *hud = CHud::Instance();
	uint16 *text = FindOwnText(gWords);
	if(gWordsShown){
		int32 i = 0;
		while(text[i] && text[i] == hud->m_HelpMessage[i]) i++;
		if(text[i] == hud->m_HelpMessage[i]){	// still these
			if(++gWordsShown > 30) gWords = nil;
			return;
		}
		gWordsShown = 0;
	}
	gFree = hud->IsHelpMessageBeingDisplayed() || TheCamera.m_WideScreenOn || TheCamera.GetFading() || cMenu::Instance()->IsActive() ? 0 : gFree + 1;
	if(gFree < 15)
		return;
	hud->SetHelpMessage(text, true, false, false);
	gWordsShown = 1;
}

static void
Collect()	// what has become of the file
{
	const int32 state = CardOwnSaveState();
	if(state == OWNSAVE_BUSY)
		return;
	if(state == OWNSAVE_NO_DIRECTORY && !gMadeDirectory){	// the first save on this card
		gMadeDirectory = true;
		if(MakeGameDirectory()){
			CardOwnSaveAgain();
			return;
		}
	}
	free(gData);
	gData = nil;
	if(state == OWNSAVE_DONE)
		printf("auto save: %s\n", CardOwnSaveName());
	else{
		PlatformLog("auto save: could not be written\n");	// into errors.txt on the Vita, the others into log.txt
		gDisk = 0;
		Say("OWN_ASF");
	}
}

// A floppy disk in the lower right corner, above the name of the district. In units of the HUD, 480 x 272
void
DrawAutoSaveDisk()
{
	if(gDisk <= 0 || TheCamera.m_WideScreenOn)
		return;
	static const struct { uint8 left, top, right, bottom, r, g, b; } parts[] = {
		{ 0, 1, 18, 17, 0, 0, 0 }, { 1, 0, 16, 18, 0, 0, 0 },		// the edge, without the corners
		{ 1, 1, 16, 17, 62, 104, 190 }, { 16, 3, 17, 17, 62, 104, 190 },	// the case, a corner cut off
		{ 5, 1, 14, 6, 205, 210, 220 }, { 10, 2, 12, 5, 40, 50, 80 },	// the shutter
		{ 4, 9, 14, 17, 240, 240, 240 }, { 5, 11, 13, 12, 130, 135, 150 }, { 5, 14, 13, 15, 130, 135, 150 }	// the label
	};
	const int32 alpha = 255 * Min(Min(gDisk, DISK_TICKS + 1 - gDisk), (int32)DISK_FADE) / DISK_FADE;
	const float x = 438.0f, y = 213.0f;
	for(const auto &p : parts)
		CSprite2d::DrawRect(CRect(x + p.left, y + p.top, x + p.right, y + p.bottom), CRGBA(p.r, p.g, p.b, alpha), true);
}

void AutoSaveMissionPassed() { gPassed = true; gQuiet = 0; }
void AutoSaveNotNeeded() { gPassed = false; }

void
ProcessAutoSave()
{
	if(gData)
		Collect();
	if(gDisk > 0 && (gDisk > DISK_FADE || !gData))
		gDisk--;
	SaySoon();
	if(gbGameRestarted || gbWantToRestart || b_FoundRecentSavedGameWantToLoad)
		gPassed = false;
	if(!gPassed || gData || !GetSetting(SETTING_AUTOSAVE))
		return;
	if(CTheScripts::MainScriptSize != MAIN_SCRIPT_SIZE || CTheScripts::GetSizeOfVariableSpace() != VARIABLE_SPACE)
		return;
	CPlayerInfo *info = &CWorld::Players[CWorld::PlayerInFocus];
	gQuiet = MayBeSaved(info) ? gQuiet + 1 : 0;
	if(gQuiet < QUIET)
		return;
	gPassed = false;
	gDisk = DISK_TICKS;
	if(!Save(info)){
		gDisk = 0;
		PlatformLog("auto save: could not be made\n");
		Say("OWN_ASF");
	}
}
