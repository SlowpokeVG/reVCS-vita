// What only the PC program lets the player choose: kept in settings.txt beside the save games. No header of the game or the system in it.
// Each has a variable of the environment that comes before the file: Settings.cpp. The pages "GRAPHICS" and "PS2 GRAPHICS" of the menu (GraphicsRows.cpp) have most of them
#pragma once
#if defined(__vita__) && !defined(VITA_ROWS)
#define VITA_ROWS	// the menu is that of the Vita. By hand: to look at it on a PC
#endif
enum eSetting {
	SETTING_WIDE,		// the picture fills the window, whatever its shape; otherwise 4:3 in the middle. Instead of the entry "wide screen" of the game's menu
	SETTING_FRAMERATE,	// pictures a second: 30 as on the PS2; others are made between the ticks of the game (fakersl/Replay.cpp); 0: that of the screen
	SETTING_FULLSCREEN,	// changed with Alt + Enter
	SETTING_SIMPLE,		// short shaders for slow graphics chips, not the last bit of the PS2 (rw/gfx.cpp). At the next start. The environment only says what it is until the player chooses in the menu
	SETTING_PS2GRAPHICS,	// what the PS2 does to the whole picture, all of it drawn by librw. Off: none of the ones below that say (PS2), and no trails
	SETTING_GLOW,		// (PS2) bright parts shine. 0: not, 1: as on the PS2, 2 and more: GlowPercent()
	SETTING_COLOURFILTER,	// (PS2) the picture over itself, softer and in the colour of the hour
	SETTING_SCALE,		// the size at which the picture is drawn, as a part of the one that is shown: PictureSize
	SETTING_SHARPSCALING,	// 1: pixels with hard edges
	SETTING_TVSOFTENING,	// (PS2) neighbouring lines are blended, as the video output does
	SETTING_COLOURS16BIT,	// (PS2) dithered
	SETTING_PS2RESOLUTION,	// (PS2) drawn with 640 x 448 pixels, whatever SETTING_SCALE says
	SETTING_NEWCAMERA,	// the right stick turns the camera from picture to picture instead of from tick to tick (fakersl/latecamera.h). 0: as on the PS2, 1: new, 2: new, and it follows the stick in half the time
	SETTING_PANEL,		// Vita: how many pixels are drawn. 1: the 960 x 544 of its screen, 0: 640 x 448, 2: the 480 x 272 of the PSP
	SETTING_SUBTITLES,	// these two are in the menu of the game. They belong to the machine and not to a save game
	SETTING_INVERTLOOK,	// stick down: look up. The PS2 begins like that
	SETTING_PSPTITLES,	// the opening titles of the PSP version, if its file is there (film/Film.cpp)
	SETTING_PSPLOOK,	// the colours of the PSP version, if its file is there (PspLook.cpp)
	SETTING_LAYOUT,		// the buttons: 0: the setups of the PS2, 1 to 3: A, B, C (padlayouts.h)
	SETTING_AIMING,		// 0: as on the PS2, 1: over the shoulder with some help, 2: without it (modernaim.h)
	SETTING_AUTOSAVE,	// after each mission that was passed (AutoSave.cpp)
	SETTING_SOUNDFIXES,	// the samples and the speeds that the PS2 version got wrong (GameFixes.cpp)
	SETTING_ENGINEFIXES,	// small mistakes in the code of the game itself (GameFixes.cpp)
	SETTING_LESSRAIN,	// about as often as in the PSP version
	SETTING_CUTCONTENT,	// lines and a car that are on the disc and never used (CutContent.cpp)
	SETTING_PSPSOUNDS,	// what the files of the PSP give the sound, if they are there. At the next start (skel/Sound.cpp)
	SETTING_FPSCOUNTER,	// Vita: pictures a second in the corner (platform/release_vita.cpp)
	SETTING_HUDSIZE,	// what is drawn over the game while it runs: HudScale() (fakersl/DrawImmediate.cpp)
	SETTING_LITTER,		// leaves and newspapers on the streets. 0: none, 1: as on the PS2, 2: as on the PSP (renderer/Rubbish.cpp)
	SETTING_TOUCH,		// Vita: taps on the radar and on the weapon (TouchTaps.cpp)
	NUM_SETTINGS
};
enum { HUDSIZE_AS_IT_IS = 4 };	// of 7: 60 % to 120 %
enum { SCALE_HALF, SCALE_THREE_QUARTERS, SCALE_FULL, NUM_SCALES };	// full: as many pixels as are shown
void SettingsInit(const char *directory, bool realTime);	// with the virtual clock (tests) everything is as on the PS2 unless the environment says otherwise
int GetSetting(eSetting which);
void SetSetting(eSetting which, int value);	// writes the file
void SetSettingForNow(eSetting which, int value);	// as the environment does: the file keeps its value
int FrameRateIndex();	// for the menu: 30, 40, 60, and where the screen may be faster than that of the Vita 90, 120, screen
void SetFrameRateIndex(int index);
int GlowPercent();
float HudScale();
inline bool SettingWide() { return GetSetting(SETTING_WIDE) != 0; }
inline bool SettingHighRate() { return GetSetting(SETTING_FRAMERATE) != 30; }
inline bool SettingSimple() { return GetSetting(SETTING_SIMPLE) != 0; }
inline bool SettingPs2(eSetting which) { return GetSetting(SETTING_PS2GRAPHICS) && GetSetting(which); }
bool SettingAdapt();		// the picture has the pixels of the window. LCS_SIZE=1280x800: this size, for tests without a window
bool SettingSize(unsigned int *width, unsigned int *height);	// LCS_SIZE
