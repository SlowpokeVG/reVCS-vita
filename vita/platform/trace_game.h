#pragma once
// Hooks called by the original (GNU C++98) game sources.
namespace revcs { namespace trace {
bool testIntro();
void skipIntro();
void processTest();
void cancelTest();
} }
