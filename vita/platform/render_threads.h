#pragma once
namespace revcs::render {
void start();
void stop();
struct Stats {
	unsigned waterJobs, waterLate, cityJobs, cityLate;
	unsigned waterPrepUs, cityPrepUs, renderWorkUs, renderWaitUs;
	unsigned renderBarrierUs, renderBarriers, renderImmediateQueued, renderImmediateSync;
	unsigned renderPackets, renderCapacityWaits;
};
Stats takeStats();
int glThread(); // id of the vitaGL worker, -1: none
}

// Work that may take its time: a thread below all others does it on what they
// leave of CPU1 and CPU2, one task after the other. Everything here is for the
// game thread. Without the thread post() does the task itself.
namespace revcs::background {
struct Task {
	void (*run)(Task &);
	unsigned fp; // rounding mode of the thread that posts it
};
constexpr unsigned capacity = 64; // tasks that may be posted and not yet collected
void start();
void stop();
bool active();
void post(Task &task);
Task *collect(bool wait); // the oldest task once it is done. Null: there is none, or it needs more time
unsigned takeTime(); // microseconds of work since the last call
}
