// Every switch measured in one run. The ticks of a test are cut into short
// windows: every second one runs with the options as they were chosen, and
// between them one switch at a time is turned over. The reader compares a
// window with the two around it, so a street that fills up with time cancels out.
#pragma once
#include "trace_menu.h"

namespace revcs::trace {
constexpr unsigned seriesTicks = 10; // of a window, the reader skips the first two
void prepareSeries(const Options &options);
const char *seriesNames(); // "base,-renderWorker,+cityMerge,...", empty without a series
void runSeries(bool on); // from the events of the test, takes effect with the next tick
unsigned seriesNow(); // 0: no window, otherwise the place in seriesNames, from 1
}
