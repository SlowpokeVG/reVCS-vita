#pragma once
// Hooks called by the original (GNU C++98) game sources.
class CPed;
namespace revcs { namespace trace {
bool testIntro();
void skipIntro();
void processTest();
void beginJump(CPed *ped);
void sampleJumps();
void cancelTest();
} }
