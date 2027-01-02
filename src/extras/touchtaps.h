// Taps on what the HUD shows: on the radar for the map, on the weapon for the next one. Nothing else of the game listens to the screen
#pragma once
enum eTap { TAP_NONE, TAP_RADAR, TAP_WEAPON };
void TouchState(unsigned int fingers, float x, float y);	// by the platform, once for each refresh of the screen: how many fingers, where the first is, 0 to 1 of the screen
void TouchTick();		// by the game, at the beginning of each tick: a tap counts for one
bool IsTapped(eTap what);	// in this tick
