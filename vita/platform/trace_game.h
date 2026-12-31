#pragma once
// Hooks called by the original (GNU C++98) game sources.
class CPed;
namespace revcs { namespace trace {
const int traceScriptSize = 256; // bytes behind the scripts of the game for one of our own (TraceTests.cpp)
extern volatile unsigned char testStick; // the right stick to the side while the stress test looks around, 128: as the player holds it
bool testIntro();
void skipIntro();
void processTest();
void beginJump(CPed *ped);
void sampleJumps();
void cancelTest();
} }
