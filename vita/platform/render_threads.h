#pragma once
namespace revcs::render {
void start();
void stop();
struct Stats {
	unsigned waterJobs, waterLate, cityJobs, cityLate;
	unsigned waterPrepUs, cityPrepUs, renderWorkUs, renderWaitUs;
};
Stats takeStats();
}
