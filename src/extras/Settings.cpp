#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "settings.h"

static const int gFrameRates[] = { 30, 40, 60, 90, 120, 0 };	// 0: that of the screen
#ifdef VITA_ROWS
enum { NUM_RATES = 3, RATE_AT_FIRST = 60 };	// its screen shows 60
#else
enum { NUM_RATES = sizeof(gFrameRates) / sizeof(gFrameRates[0]), RATE_AT_FIRST = 0 };
#endif

#ifdef __aarch64__
enum { SIMPLE_AT_FIRST = 1 };	// the handhelds
#else
enum { SIMPLE_AT_FIRST = 0 };
#endif

#ifdef __vita__
enum { LAYOUT_AT_FIRST = 3 };	// it has no L2 and no R2: setup C, which was made for it (padlayouts.h)
#else
enum { LAYOUT_AT_FIRST = 0 };
#endif

static struct sSetting {
	const char *name, *environment;
	int value, ps2;		// ps2: value for tests (virtual clock)
	int last;		// 0 to last; -1: one of gFrameRates
	bool fixed;		// by the environment: the file keeps its value (file)
	int file;
	bool chosen;		// in the menu
} gSettings[NUM_SETTINGS] = {	// order of eSetting
	{ "widescreen", GAME_ENV "WIDE", 1, 0, 1 },
	{ "framerate", GAME_ENV "FRAMERATE", RATE_AT_FIRST, 30, -1 },
	{ "fullscreen", GAME_ENV "FULLSCREEN", 0, 0, 1 },
	{ "simpleshaders", GAME_ENV "SIMPLE", SIMPLE_AT_FIRST, 0, 1 },
	{ "ps2graphics", GAME_ENV "PS2GRAPHICS", 1, 1, 1 },
	{ "glow", GAME_ENV "GLOW", 1, 1, 5 },
	{ "colourfilter", GAME_ENV "COLOURFILTER", 1, 1, 1 },
	{ "scale", GAME_ENV "SCALE", SCALE_FULL, SCALE_FULL, SCALE_FULL },
	{ "sharpscaling", GAME_ENV "SHARPSCALING", 0, 0, 1 },
	{ "tvsoftening", GAME_ENV "TVSOFTENING", 0, 0, 1 },
	{ "colours16bit", GAME_ENV "COLOURS16BIT", 0, 0, 1 },
	{ "ps2resolution", GAME_ENV "PS2RESOLUTION", 0, 0, 1 },
	{ "newcamera", GAME_ENV "NEWCAMERA", 2, 0, 2 },
	{ "panel", GAME_ENV "PANEL", 1, 0, 2 },
	{ "subtitles", GAME_ENV "SUBTITLES", 1, 0, 1 },
	{ "invertlook", GAME_ENV "INVERTLOOK", 0, 1, 1 },
	{ "psptitles", GAME_ENV "PSPTITLES", 1, 1, 1 }, { "psplook", GAME_ENV "PSPLOOK", 0, 0, 1 },
	{ "layout", GAME_ENV "LAYOUT", LAYOUT_AT_FIRST, 0, 3 },
	{ "aiming", GAME_ENV "AIMING", 0, 0, 2 },
	{ "autosave", GAME_ENV "AUTOSAVE", 1, 0, 1 },
	{ "soundfixes", GAME_ENV "SOUNDFIXES", 1, 0, 1 },
	{ "enginefixes", GAME_ENV "ENGINEFIXES", 1, 0, 1 },
	{ "lessrain", GAME_ENV "LESSRAIN", 0, 0, 1 },
	{ "cutcontent", GAME_ENV "CUTCONTENT", 1, 0, 1 }, { "pspsounds", GAME_ENV "PSPSOUNDS", 1, 1, 1 },
	{ "fpscounter", GAME_ENV "FPSCOUNTER", 0, 0, 1 },
	{ "hudsize", GAME_ENV "HUDSIZE", HUDSIZE_AS_IT_IS, HUDSIZE_AS_IT_IS, 6 },
	{ "litter", GAME_ENV "LITTER", 1, 1, 2 },
	{ "touch", GAME_ENV "TOUCH", 1, 0, 1 },
};
enum { VERSION = 2 };	// of the file. Without that line: up to 1.0
static char gPath[600];
static bool gRealTime;

static bool
IsAllowed(const sSetting &s, int value)
{
	if(s.last >= 0)
		return value >= 0 && value <= s.last;
	for(int rate : gFrameRates)
		if(rate == value) return true;
	return false;
}

static void
Write()
{
	char temporary[620];
	if(gPath[0] == 0) return;
	snprintf(temporary, sizeof(temporary), "%s.new", gPath);
	FILE *f = fopen(temporary, "w");
	if(f == nullptr) return;
	bool good = fprintf(f, "version %d\n", VERSION) > 0;
	for(const sSetting &s : gSettings) good &= fprintf(f, "%s %d%s\n", s.name, s.fixed ? s.file : s.value, s.chosen ? " chosen" : "") > 0;
	good &= fclose(f) == 0;
#if defined(_WIN32) || defined(__vita__)
	if(good) remove(gPath);	// rename does not replace
#endif
	if(good) rename(temporary, gPath);
	else remove(temporary);
}

void
SettingsInit(const char *directory, bool realTime)
{
	gRealTime = realTime;
	if(!realTime)
		for(sSetting &s : gSettings) s.value = s.ps2;
	else if(directory && *directory){
		snprintf(gPath, sizeof(gPath), "%s/settings.txt", directory);
		if(FILE *f = fopen(gPath, "r")){
			char line[200], name[100], more[100];
			int value, version = 1;
			while(fgets(line, sizeof(line), f)){
				const int words = sscanf(line, "%99s %d %99s", name, &value, more);
				if(words >= 2){
					if(strcmp(name, "version") == 0)
						version = value;
					if(strcmp(name, "highrate") == 0)	// up to version 1.1: 0 for 30 pictures, 1 for as many as the screen shows
						gSettings[SETTING_FRAMERATE].value = value ? 0 : 30;
					if(strcmp(name, "resolution") == 0)	// up to version 1.1: 0: 640 x 448, 1: 1280 x 896, 2: that of the screen
						gSettings[SETTING_PS2RESOLUTION].value = value == 0;
					for(sSetting &s : gSettings)
						if(strcmp(s.name, name) == 0 && IsAllowed(s, value)){
							s.value = value;
							s.chosen = &s == &gSettings[SETTING_SIMPLE] && words == 3 && strcmp(more, "chosen") == 0;
						}
				}
			}
			fclose(f);
			if(version < VERSION)	// it was off at first, and the file has kept that
				gSettings[SETTING_CUTCONTENT].value = 1;
#ifdef VITA_ROWS
			int &rate = gSettings[SETTING_FRAMERATE].value;
			if(version < VERSION || rate <= 0 || rate > 60)	// the files of the first versions have 30. And its menu had 90, 120 and "same as screen"
				rate = 60;
#endif
		}
		Write();	// so that there is something to edit, also what is new since then
	}
	for(sSetting &s : gSettings){
		const char *e = getenv(s.environment);
		s.file = s.value;
		if(e && *e && !s.chosen && IsAllowed(s, atoi(e))){ s.value = atoi(e); s.fixed = true; }
	}
	if(const char *e = getenv(GAME_ENV "HIFPS"))		// 0/1, as "highrate"
		if(*e){ gSettings[SETTING_FRAMERATE].value = atoi(e) ? 0 : 30; gSettings[SETTING_FRAMERATE].fixed = true; }
}

int GetSetting(eSetting which) { return gSettings[which].value; }

int
GlowPercent()
{
	static const int percent[] = { 0, 100, 25, 50, 75, 150 };	// 1 was all there was up to 1.0.4
	return percent[gSettings[SETTING_GLOW].value];
}

float HudScale() { return 1.0f + 0.1f * (gSettings[SETTING_HUDSIZE].value - HUDSIZE_AS_IT_IS); }

void
SetSetting(eSetting which, int value)
{
	sSetting &s = gSettings[which];
	if(s.value == value || !IsAllowed(s, value)) return;
	s.value = value;
	s.fixed = false;	// the player has decided
	s.chosen = which == SETTING_SIMPLE;	// the start scripts of the handhelds set the environment every time: from now on that does not count any more
	Write();
}

void
SetSettingForNow(eSetting which, int value)
{
	sSetting &s = gSettings[which];
	if(!IsAllowed(s, value)) return;
	if(!s.fixed) s.file = s.value;
	s.value = value;
	s.fixed = true;
}

int
FrameRateIndex()
{
	for(int i = 0; i < NUM_RATES; i++)
		if(gFrameRates[i] == gSettings[SETTING_FRAMERATE].value)
			return i;
	return NUM_RATES - 1;	// what the launcher calls "unlocked"
}

void SetFrameRateIndex(int index) { if(index >= 0 && index < NUM_RATES) SetSetting(SETTING_FRAMERATE, gFrameRates[index]); }

bool
SettingSize(unsigned int *width, unsigned int *height)
{
	static const char *size = getenv(GAME_ENV "SIZE");
	return size && sscanf(size, "%ux%u", width, height) == 2 && *width >= 64 && *height >= 64 && *width <= 8192 && *height <= 8192;
}
bool SettingAdapt() { unsigned int w, h; return gRealTime || SettingSize(&w, &h); }
