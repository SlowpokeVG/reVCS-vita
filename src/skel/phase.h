// Only the Vita trace build samples the current phase of the main thread.
#pragma once
#ifdef REVCS_TRACE
#include "trace_marks.h"
#else
#define REVCS_TIME(name) ((void)0)
#define REVCS_PHASE(name) ((void)0)
#define REVCS_PHASE_SET(name) ((void)0)
#endif
