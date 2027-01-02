// PspLook.cpp: the colours of the PSP version. Models and nearly all textures are the same in both; what makes the other look are the table of the hours and the weathers, and that the PSP
// draws the finished picture in the colour of the hour instead of letting it glow
#pragma once
class CTimeCycle;
enum { PSP_TRAIL = 28, NO_LIGHT = 512 };	// the lowest alpha of the picture before (32 on the PS2); a limit that leaves nothing of any picture
void PspLookInit(const CTimeCycle *ps2);	// the tables of the disc have been loaded
bool PspLookUpdate();	// true: the setting was changed, the tables are others now
bool HasPspLook();	// their file is there
bool IsPspLook();
