#pragma once
#include "trace_marks.h"

namespace revcs::fps { struct Batch; }
namespace revcs::trace {
struct Options;
void openLogs();
void start(const Options &options);
void stop();
void readerThread(int id);
void audioThread(int id);
void audioBlock(bool late);
void slept(unsigned us);
void drawCost(unsigned setup, unsigned issue, bool direct);
// flip: the blank that showed the picture three before this one, 0 if not known
void presented(unsigned long long end, unsigned swapUs, unsigned vblank, unsigned flip, unsigned meant);
void tap();
void toggleHud();
void mark();
bool hudVisible();
fps::Batch &overlay(unsigned long long now);
void hudCost(unsigned us);
}
