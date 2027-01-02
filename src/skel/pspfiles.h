// Files of the PSP version that somebody has put beside those of the PS2. Nothing of them is needed; what is there is used (PspFiles.cpp)
#pragma once
struct tPspSample;
void PspFilesInit();	// behind DiscInit, before the sound
const tPspSample *PspSampleTable();	// for the sound library (audio/audiolib.h); nil: there is none
// name: "MOVIES/TITLES.PMF". Result: nil or its path, kept until the next call
const char *PspFile(const char *inPackage, const char *name);	// first: its directory in PSP_GAME/USRDIR, "AUDIO/SET1/"
