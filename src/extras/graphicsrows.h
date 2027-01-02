// GraphicsRows.cpp: what the pages "GRAPHICS" (how the picture comes to this screen) and "PS2 GRAPHICS" (what it looks like on the PS2) of the menu let the player choose, for both games.
// The pages themselves are in MenuRows.cpp and MenuEntries.cpp, because the two menus have nothing in common
#pragma once
#include "types.h"
#include "settings.h"
enum { FIRST_OWN_PREFERENCE = 100 };	// from here on the numbers are ours, not those of the game
enum { OWN_PS2GRAPHICS = FIRST_OWN_PREFERENCE, OWN_FRAMERATE, OWN_RESOLUTION, OWN_SHAPE, OWN_SCALING, OWN_SHADERS, OWN_SOFTENING, OWN_COLOURS16, OWN_GLOW, OWN_FILTER, OWN_PS2RESOLUTION, OWN_TRAILS, OWN_ORIGINAL, OWN_PANEL, OWN_CAMERA, OWN_TITLES, OWN_COUNTER, OWN_LOOK, OWN_LAYOUT, OWN_AIMING, OWN_AUTOSAVE, OWN_SOUNDS, OWN_WEATHER, OWN_CUTCONTENT, OWN_PSPSOUNDS, OWN_HUDSIZE, OWN_LITTER, OWN_TOUCH };
struct sGraphicsRow {
	int32 option;
	const char *label;	// keys of texts, see FindOwnText. nil: one word in the middle that is pressed
	const char *choices[7];
	eSetting setting;	// NUM_SETTINGS: not simply the value of one
	bool needsPs2;		// dark and without effect while PS2 graphics are off
};
enum { PAGE_GRAPHICS, PAGE_PS2GRAPHICS, NUM_GRAPHICS_PAGES, MAX_GRAPHICS_ROWS = 10 };
struct sGraphicsPage {
	const char *title, *entry;	// entry: the row that leads there, in the page for the display
	sGraphicsRow rows[MAX_GRAPHICS_ROWS];
	int32 num;
};
extern const sGraphicsPage gGraphicsPages[NUM_GRAPHICS_PAGES];
#ifdef VITA_ROWS	// the page for the display has rows of ours itself. The page "GRAPHICS" would have nothing that does something there
#if defined(REVCS_TRACE) && !defined(REVCS_RELEASE)
#define TRACE_LAUNCHER
enum { NUM_DISPLAY_ROWS = 6 };
#else
enum { NUM_DISPLAY_ROWS = 7 };
#endif
extern const sGraphicsRow gDisplayRows[NUM_DISPLAY_ROWS];
extern const sGraphicsRow gAimingRow, gTouchRow;	// in the page for the controls
#endif
extern const sGraphicsRow gAutoSaveRow;	// in the page for loading
extern const sGraphicsRow gSoundsRow, gCutContentRow, gPspSoundsRow;	// in the page for the sound
const sGraphicsRow *FindGraphicsRow(int32 id);	// nil: not one of ours
bool IsRowDark(const sGraphicsRow &row);		// has no effect just now
int32 GetOwnPreference(int32 id);
void SetOwnPreference(int32 id, int32 value);
void LikeTheOriginal();
uint16 *FindOwnText(const char *key);	// nil: not one of ours (Text.cpp)
#ifdef VITA_ROWS
uint16 *FindVitaText(const char *key);	// instead of one of the disc (VitaTexts.cpp)
#else
inline uint16 *FindVitaText(const char*) { return nil; }
#endif
