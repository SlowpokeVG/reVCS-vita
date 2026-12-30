#pragma once
#include "trace_tests.h"

namespace revcs::trace {

struct Options {
	bool direct = true, timing = true, city = true, overlay = true, sample = true;
	bool lazyBones = true, animCache = true;
	bool randomRate = true, particleRate = true, pedPush = true, aiTicks = true;
	bool softAlpha = false, trimSprites = false, scale75 = false, drawTimers = false;
	bool audioFlex = false, traceFlex = false, syncDisc = false, audioOne = false;
	bool scriptArgs = true, cityMerge = false, skipReplaySetup = true;
	bool waveNoiseCache = true, uniformMatrixCache = true;
	bool parallelWater = false, parallelCity = false, renderWorker = false;
	bool meshPassCache = true, deepQueue = true, fastBoxCull = true, waterMeshes = true, boneUploads = true;
	bool precompiledMaterials = true, nativeCity = false, staticUniforms = true;
	bool gxmVariants = false, prebuiltCommands = true, sectorPrewarm = true;
	TestSetup test;
};

// Call after reading env.txt, before starting the game, vitaGL or worker threads.
void launchMenu(Options &options);

// Stable ASCII key:value pairs for the text log and trace header.
// As for snprintf, the length excludes the NUL even when truncated.
int describeOptions(char *out, unsigned capacity, const Options &options);

}
