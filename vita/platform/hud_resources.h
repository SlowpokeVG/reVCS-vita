#pragma once

namespace revcs::trace {
enum ResourceSection : unsigned {
	ResourceClocks = 1,
	ResourceMemory = 2,
	ResourceWorld = 4
};

struct Resources {
	static constexpr unsigned unknown = ~0u;

	unsigned cpuMHz = unknown, gpuMHz = unknown, busMHz = unknown, xbarMHz = unknown;

	// KiB. Free kernel memory excludes the blocks already reserved by vitaGL.
	unsigned userFree = unknown, cdramFree = unknown, phyFree = unknown;
	unsigned glRamFree = unknown, glRamTotal = unknown;
	unsigned glVramFree = unknown, glVramTotal = unknown;
	unsigned glPhyFree = unknown, glPhyTotal = unknown;
	// The trace worker supplies newlib arena stats. The HUD only reads the configured limit.
	unsigned heapUsed = unknown, heapFree = unknown, heapTotal = unknown, heapLimit = unknown;
	unsigned mainFree = unknown, mainTotal = unknown;
	unsigned smallFree = unknown, smallTotal = unknown;
	unsigned levelFree = unknown, levelTotal = unknown;

	unsigned peds = unknown, pedLimit = unknown, cars = unknown, carLimit = unknown;
	unsigned objects = unknown, objectLimit = unknown, scripts = unknown;
	unsigned streamUsed = unknown, requests = unknown; // streaming KiB, request count
};

// Game thread only. Refresh selected sections and leave the rest untouched.
void readResources(Resources &out, unsigned sections);
}
