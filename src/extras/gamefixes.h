// GameFixes.cpp: what the PS2 version gets wrong, compared with the PSP version and with what its code means. All of it can be switched off: soundfixes and enginefixes in settings.txt
#pragma once
#include "types.h"
#include "settings.h"
inline uint32 FixedSample(uint32 ps2, uint32 meant) { return GetSetting(SETTING_SOUNDFIXES) ? meant : ps2; }	// when the samples got new numbers for the PS2 some places got the wrong one
uint32 FixedRate(uint32 sample, uint32 frequency);	// the loud samples of some engines were made smaller for the PS2, with fewer values a second, but the code still plays as many a second as before
inline bool EngineFixes() { return GetSetting(SETTING_ENGINEFIXES) != 0; }
bool OnlyLooksDown();		// the camera looks down because the player turned it so, it does not hang above the street as in the first two games
void CheckTraffic();		// every four seconds: do the counters of the cars agree with the cars that are there
int32 WeatherOfHour(int32 hour, int32 type);	// (SETTING_LESSRAIN) fewer wet and grey hours in the list of the weather
