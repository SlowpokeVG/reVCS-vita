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
