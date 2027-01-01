#pragma once
#include "trace_tests.h"

namespace revcs::trace {

// The defaults are the fastest known set. TRIANGLE in the launcher returns to them.
struct Options {
	bool unlock = false; // pictures between the ticks, otherwise one for each: 30 a second
	bool direct = true, timing = true, city = true, overlay = true, sample = true;
	bool lazyBones = true, animCache = true;
	bool randomRate = true, particleRate = true, pedPush = true, aiTicks = true;
	bool trimSprites = true, softAlpha = false, scale75 = false, drawTimers = false;
	bool audioFlex = false, traceFlex = false, syncDisc = false, audioOne = false;
	bool scriptArgs = true, cityMerge = false, skipReplaySetup = true;
	bool waveNoiseCache = true, uniformMatrixCache = true;
	bool parallelWater = true, parallelCity = true, renderWorker = true;
	bool meshPassCache = true, deepQueue = true, fastBoxCull = true, waterMeshes = true, boneUploads = true;
	bool precompiledMaterials = true, nativeCity = true, staticUniforms = true;
	bool gxmVariants = true, prebuiltCommands = true, sectorPrewarm = true;
	bool asyncSwap = true, asyncUploads = true, backgroundPrep = true, drawThread = true;
	bool leanEffects = true, glowInFilter = true, softGlow = true, leanDepth = true, tickMirror = true, ownMirror = true, leanWorld = true;
	bool leanSprites = true, thinMirror = true, cardVertices = true;
	bool smallRain = true;
	bool softenPicture = false, gpuTimers = true, pacing = true;
	bool steadyThirty = true, lateJoin = true, screenPass = true;
	bool warmQueue = true, keptPackets = true, keptGround = true, leanTick = true, keptFade = true, sharedJoin = true, sortedLight = true, sheetDepth = true, softSprites = true, drawAhead = true, nimbleClock = true, leafTest = true, roomyTicks = true, leafCores = true, cutLeaves = true;
	bool films = true; // those at the start, INTRO MOVIES on the RUN page
	TestSetup test;
};

// Call after reading env.txt, before starting the game, vitaGL or worker threads.
void launchMenu(Options &options);

// Stable ASCII key:value pairs for the text log and trace header.
// As for snprintf, the length excludes the NUL even when truncated.
int describeOptions(char *out, unsigned capacity, const Options &options);

}
