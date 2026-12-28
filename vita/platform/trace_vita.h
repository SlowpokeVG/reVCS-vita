#pragma once
#include "trace_marks.h"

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
void presented(unsigned long long end, unsigned swapUs, unsigned vblank);
void touch(bool center);
int overlay(char *text, unsigned capacity, unsigned fps, unsigned long long now);
}
