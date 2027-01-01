#include "trace_series.h"
#include "trace_marks.h"
#include "draw_thread.h"
#include "render_submit.h"
#include "gl3_vita.h"
#include "../extras/settings.h"
#include <cstdio>

namespace revcs::trace {
namespace {
// Only switches that are safe to turn between two ticks, the costly ones first.
#define REVCS_SERIES(X) \
 X(DrawThread, drawThread) X(Pacing, pacing) X(SteadyThirty, steadyThirty) X(RenderWorker, renderWorker) X(AsyncSwap, asyncSwap) X(DeepQueue, deepQueue) X(AsyncUploads, asyncUploads) \
 X(PrecompiledMaterials, precompiledMaterials) X(NativeCity, nativeCity) \
 X(PrebuiltCommands, prebuiltCommands) X(GxmVariants, gxmVariants) \
 X(MeshPassCache, meshPassCache) X(StaticUniforms, staticUniforms) \
 X(UniformMatrixCache, uniformMatrixCache) X(BoneUploads, boneUploads) \
 X(ParallelWater, parallelWater) X(ParallelCity, parallelCity) X(LazyBones, lazyBones) \
 X(AnimCache, animCache) X(ScriptArgs, scriptArgs) X(FastBoxCull, fastBoxCull) \
 X(WaveNoiseCache, waveNoiseCache) X(WaterMeshes, waterMeshes) \
 X(SkipReplaySetup, skipReplaySetup) X(LeanEffects, leanEffects) X(GlowInFilter, glowInFilter) \
 X(LeanDepth, leanDepth) X(TickMirror, tickMirror) X(OwnMirror, ownMirror) X(ThinMirror, thinMirror) X(LeanWorld, leanWorld) X(LeanSprites, leanSprites) X(TrimSprites, trimSprites) X(SmallRain, smallRain) X(SheetDepth, sheetDepth) X(SoftSprites, softSprites) X(LeafTest, leafTest) X(LeafCores, leafCores) X(CutLeaves, cutLeaves) X(CardVertices, cardVertices) X(DrawAhead, drawAhead) X(NimbleClock, nimbleClock) X(RoomyTicks, roomyTicks) X(LateJoin, lateJoin) X(ScreenPass, screenPass) X(WarmQueue, warmQueue) X(KeptPackets, keptPackets) X(KeptGround, keptGround) X(KeptFade, keptFade) X(LeanTick, leanTick) X(SharedJoin, sharedJoin) X(SortedLight, sortedLight) X(SoftenPicture, softenPicture) X(CityMerge, cityMerge)
struct Switch { Experiment id; const char *key; bool Options::*field; };
#define REVCS_SWITCH(id, field) {id, #field, &Options::field},
constexpr Switch switches[] = { REVCS_SERIES(REVCS_SWITCH) };
#undef REVCS_SWITCH
constexpr unsigned switchCount = sizeof(switches) / sizeof(switches[0]);
enum : unsigned { FrameRate = switchCount, Everything }; // not a single switch

bool chosen[switchCount], unlocked;
unsigned turns[switchCount + 2], turnCount;
char names[1344];
bool wanted;
unsigned now, window, ticksLeft;

void add(unsigned turn, char sign, const char *key)
{
	static_assert(sizeof(names) >= (switchCount + 3) * 23);
	turns[turnCount++] = turn;
	unsigned n = 0;
	while(names[n]) ++n;
	snprintf(names + n, sizeof(names) - n, ",%c%s", sign, key);
}

void set(Experiment id, bool on)
{
	if(experiments[id] == on) return;
	draw::own(); // the last tick is still being drawn with the switches as they were
	experiments[id] = on;
	if(id == RenderWorker) gpu::use(on);
	if(id == GxmVariants) rw::gl3::VitaFragmentVariants(on);
}

void apply(unsigned configuration)
{
	const unsigned turn = configuration > 1 ? turns[configuration - 2] : ~0u;
	for(unsigned i = 0; i < switchCount; ++i)
		set(switches[i].id, turn == i ? !chosen[i] : chosen[i] && turn != Everything);
	const bool unlock = unlocked != (turn == FrameRate);
	if(unlock != SettingHighRate()) SetSettingForNow(SETTING_FRAMERATE, unlock ? 0 : 30);
}
}

void prepareSeries(const Options &options)
{
	wanted = false;
	now = window = turnCount = 0;
	names[0] = 0;
	if(!options.test.series || !options.test.active()) return;
	snprintf(names, sizeof(names), "base");
	for(unsigned i = 0; i < switchCount; ++i){
		const Switch &s = switches[i];
		chosen[i] = options.*s.field;
		const bool thread = options.drawThread && options.renderWorker, recorded = options.unlock || (options.steadyThirty && thread);
		if(s.id == TickMirror && !options.unlock) continue; // one picture a tick
		if((s.id == OwnMirror || s.id == ThinMirror || s.id == Pacing || s.id == LateJoin) && !recorded) continue;
		if(s.id == SteadyThirty && (options.unlock || !thread)) continue;
		if((s.id == Pacing || s.id == LateJoin) && !thread) continue;
		if(s.id == KeptPackets && !(thread && options.unlock)) continue; // the second picture of a tick, on the way through both threads
		if(s.id == WarmQueue && !options.renderWorker) continue;
		// Off in the menu stays off: its thread or storage was never made.
		// The merged city can be tried without preparation. The softened picture is not tried any more: its cost
		// is known, and a window that is softer than the others looks like a fault of the far trees.
		if(chosen[i] ? options.renderWorker || (s.id != AsyncSwap && s.id != AsyncUploads && s.id != DrawThread) :
		   (s.id == CityMerge && options.city))
			add(i, chosen[i] ? '-' : '+', s.key);
	}
	unlocked = options.unlock;
	add(FrameRate, unlocked ? '-' : '+', "unlock");
	add(Everything, '-', "all");
}

const char *seriesNames() { return names; }
void runSeries(bool on) { wanted = on && turnCount; }
unsigned seriesNow() { return now; }

void nextTick()
{
	if(!wanted){
		if(now) apply(1);
		now = window = 0;
		return;
	}
	if(now && --ticksLeft) return;
	now = window & 1 ? 2 + window / 2 % turnCount : 1;
	++window;
	ticksLeft = seriesTicks;
	apply(now);
}
}
