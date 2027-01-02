// What lies on the disc and is never used, as an option (CutContent.cpp)
#pragma once
#include "types.h"
#include "settings.h"
#include "../skel/audio/audiolib.h"
inline bool CutContent() { return GetSetting(SETTING_CUTCONTENT) != 0; }
enum { MODEL_FBI_RANCHER = 268, MODEL_TEARGAS = 343 };
uint32 PspSound(uint32 sample, uint32 psp);	// the one of the PSP (../skel/audio/audiolib.h) if its files are there
bool HasPspSound();
bool HasPspEngines();
uint32 MoneyPhrase(class CPed *player, int32 act, int32 mood);	// 0: none
void CutContentTick();	// passengers about a jump
