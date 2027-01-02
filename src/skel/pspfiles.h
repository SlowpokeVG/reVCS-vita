// Files of the PSP version that somebody has put beside those of the PS2. Nothing of them is needed; what is there is used (PspFiles.cpp)
#pragma once
struct tPspSample;
void PspFilesInit();	// behind DiscInit, before the sound
const tPspSample *PspSampleTable();	// for the sound library (audio/audiolib.h); nil: there is none
// Two tables of the image of its memory, GAME.DTZ, as they are there. nil: there is none
enum { PSP_TIMECYCLE_SIZE = 0x2B00, PSP_PARTICLES_SIZE = 75 * 132 };
const unsigned char *PspTimeCycle();
const unsigned char *PspParticles();
// name: "MOVIES/TITLES.PMF". Result: nil or its path, kept until the next call
const char *PspFile(const char *inPackage, const char *name);	// first: its directory in PSP_GAME/USRDIR, "AUDIO/SET1/"
