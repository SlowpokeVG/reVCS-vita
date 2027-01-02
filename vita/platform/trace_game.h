#pragma once
// Hooks called by the original (GNU C++98) game sources.
class CPed;
namespace revcs { namespace trace {
#ifdef REVCS_RELEASE	// no tests in it
const int traceScriptSize = 0;
const unsigned char testStick = 128;
inline bool testIntro() { return false; }
inline void skipIntro() {}
inline void processTest() {}
inline void beginJump(CPed *) {}
inline void sampleJumps() {}
inline void cancelTest() {}
#else
const int traceScriptSize = 256; // bytes behind the scripts of the game for one of our own (TraceTests.cpp)
extern volatile unsigned char testStick; // the right stick to the side while the stress test looks around, 128: as the player holds it
bool testIntro();
void skipIntro();
void processTest();
void beginJump(CPed *ped);
void sampleJumps();
void cancelTest();
#endif
} }
