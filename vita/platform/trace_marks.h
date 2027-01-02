// Included from both GNU C++98 game code and the C++17 platform. The game
// thread and the one that draws (draw_thread.h) own a phase each, the trace
// worker only reads them. No clock per scope.
#pragma once
#include "draw_thread.h"
// Append only. The numeric IDs are stored in trace.bin. Update hud_functions.h too.
#define REVCS_PHASES(X) \
 X(Other) X(Game) X(Input) X(Scripts) X(Streaming) X(Population) X(Effects) \
 X(World) X(Animation) X(Peds) X(Vehicles) X(Physics) X(Collision) X(Raycast) \
 X(Camera) X(Audio) X(BuildScene) X(Visibility) X(City) X(Entities) X(Water) \
 X(Hud) X(ReplayLink) X(CityJoin) X(ReplayDraw) X(Present) X(Limiter) \
 X(Swap) X(DiscWait) X(SoundRPC) X(Texture) X(Shader) X(Submit) X(Sleep) \
 X(Weather) X(ParticleSim) X(Traffic) X(SectorUpdate) X(ZoneModels) X(ColStream) \
 X(Requests) X(Convert) X(SceneLoad) X(PlayerCtrl) X(PedLists) X(Threats) \
 X(Objective) X(CarAI) X(Routes) X(ColModels) X(CheckCol) X(SkinBlend) \
 X(Offscreen) X(Matrices) X(Bones) X(PedPrep) X(PedDraw) X(AutoPrep) \
 X(AutoDraw) X(PreRender) X(Reflections) X(Roads) X(Fading) X(StaticShad) \
 X(StoredShad) X(VehDraw) X(AlphaDraw) X(Rain) X(Coronas) X(ParticleDraw) \
 X(Fog) X(MotionBlur) X(SectorPrep) X(CityBoxes) X(CityIndices) X(MeshReplay) \
 X(WorldReplay) X(ScreenReplay) X(TraceHUD) X(DirectCityPrep) X(DirectCityFlush) \
 X(WaterWaves) X(WaterFar) X(RenderQueueWait) X(DrawIdle)

// Experiments are selected once before GameMain. Only a series of a test turns
// some of them, always between two ticks (trace_series.cpp).
// Each of the two threads counts for itself. The counters only grow, and the
// swap publishes what has been added since the last one.
#define REVCS_EXPERIMENTS(X) \
 X(LazyBones, lazyBones) X(AnimCache, animCache) X(RandomRate, randomRate) \
 X(ParticleRate, particleRate) X(PedPush, pedPush) X(AiTicks, aiTicks) X(SoftAlpha, softAlpha) \
 X(TrimSprites, trimSprites) X(Scale75, scale75) X(DrawTimers, drawTimers) \
 X(AudioFlex, audioFlex) X(TraceFlex, traceFlex) X(SyncDisc, syncDisc) X(AudioOne, audioOne) \
 X(ScriptArgs, scriptArgs) X(CityMerge, cityMerge) X(SkipReplaySetup, skipReplaySetup) \
 X(WaveNoiseCache, waveNoiseCache) X(UniformMatrixCache, uniformMatrixCache) \
 X(ParallelWater, parallelWater) X(ParallelCity, parallelCity) X(RenderWorker, renderWorker) \
 X(MeshPassCache, meshPassCache) X(DeepQueue, deepQueue) X(FastBoxCull, fastBoxCull) X(WaterMeshes, waterMeshes) \
 X(BoneUploads, boneUploads) X(PrecompiledMaterials, precompiledMaterials) X(NativeCity, nativeCity) \
 X(StaticUniforms, staticUniforms) X(GxmVariants, gxmVariants) X(PrebuiltCommands, prebuiltCommands) \
 X(SectorPrewarm, sectorPrewarm) X(AsyncSwap, asyncSwap) X(AsyncUploads, asyncUploads) \
 X(BackgroundPrep, backgroundPrep) X(DrawThread, drawThread) \
 X(LeanEffects, leanEffects) X(GlowInFilter, glowInFilter) X(SoftGlow, softGlow) X(LeanDepth, leanDepth) X(OwnMirror, ownMirror) X(LeanWorld, leanWorld) X(LeanSprites, leanSprites) X(SmallRain, smallRain) \
 X(TickMirror, tickMirror) X(SoftenPicture, softenPicture) X(GpuTimers, gpuTimers) X(Pacing, pacing) X(SteadyThirty, steadyThirty) X(ThinMirror, thinMirror) X(CardVertices, cardVertices) \
 X(LateJoin, lateJoin) X(ScreenPass, screenPass) X(WarmQueue, warmQueue) X(KeptPackets, keptPackets) X(KeptGround, keptGround) X(LeanTick, leanTick) X(KeptFade, keptFade) X(SharedJoin, sharedJoin) X(SortedLight, sortedLight) X(SheetDepth, sheetDepth) X(SoftSprites, softSprites) X(DrawAhead, drawAhead) X(NimbleClock, nimbleClock) X(LeafTest, leafTest) X(RoomyTicks, roomyTicks) X(LeafCores, leafCores) X(CutLeaves, cutLeaves)

// Statistics share the per-frame hit array but have no launcher switch.
#define REVCS_STATISTICS(X) \
 X(GxmVariantHits, gxmVariantHits) X(GxmRebuilds, gxmRebuilds) X(CityFallbacks, cityFallbacks) \
 X(CityPrepared, cityPrepared) X(CityLookMiss, cityLookMiss) X(SectorWaits, sectorWaits)

namespace revcs { namespace trace {
#define REVCS_OPTION(id, field) id,
enum Experiment { REVCS_EXPERIMENTS(REVCS_OPTION) REVCS_STATISTICS(REVCS_OPTION) ExperimentCount };
#undef REVCS_OPTION
enum { Sides = 2 };	// the game thread, the drawing thread
#ifdef REVCS_RELEASE
// The build for playing (build.py with a version without "-trace"): the fastest known set for good, and nothing is counted
// or timed. These stand for what release_vita.cpp compares with the defaults of the launcher.
#if __cplusplus >= 201103L
constexpr
#endif
inline bool enabled(Experiment id)
{
	return id != SoftAlpha && id != Scale75 && id != DrawTimers && id != AudioFlex && id != TraceFlex && id != SyncDisc &&
		id != AudioOne && id != CityMerge && id != SoftenPicture && id != GpuTimers;
}
inline void hit(Experiment, unsigned = 1) {}
#else
extern bool experiments[ExperimentCount];
extern unsigned hits[Sides][ExperimentCount];
inline bool enabled(Experiment id) { return experiments[id]; }
inline void hit(Experiment id, unsigned times = 1) { hits[draw::here()][id] += times; }
#endif
#define REVCS_ENUM(name) name,
enum Phase { REVCS_PHASES(REVCS_ENUM) PhaseCount };
#undef REVCS_ENUM
#ifdef REVCS_RELEASE
inline unsigned phase() { return 0; }
struct Scope { explicit Scope(Phase) {} };
inline void tick() {}
inline void nextTick() {}
inline void shows(unsigned, unsigned, unsigned = 0) {}
#else
extern unsigned current[Sides];
void nextTick(); // everything of the last tick is shown, nothing of the next is drawn
inline unsigned phase() { return __atomic_load_n(&current[draw::here()], __ATOMIC_RELAXED); }
inline void setPhase(unsigned id) { __atomic_store_n(&current[draw::here()], id, __ATOMIC_RELAXED); }
struct Scope {
	unsigned *const place, previous;
	explicit Scope(Phase id) : place(&current[draw::here()]), previous(__atomic_load_n(place, __ATOMIC_RELAXED)) { __atomic_store_n(place, (unsigned)id, __ATOMIC_RELAXED); }
	~Scope() { __atomic_store_n(place, previous, __ATOMIC_RELAXED); }
};
enum Stage { TimeGame, TimeScene, TimeEffects, TimeLink, TimeReplay, StageCount };
struct StageTimer {
	Stage stage;
	unsigned long long start;
	StageTimer(Stage which);
	~StageTimer();
};
void tick();
// More pictures than ticks: which moment of the game the next picture shows, and
// when the pad was read for it. Both in microseconds, only differences count.
// lead: it was begun so long before the refresh that it is meant for
void shows(unsigned game, unsigned pad, unsigned lead = 0);
// From where a picture is drawn: to see whether the camera itself moves evenly, whatever the times of the pictures say
struct Look { unsigned tick; float part, camera[3], ahead[3], player[3]; };	// part: of the way from the tick before to this one
void looks(const Look &look);
#endif
struct Stops {
	unsigned reads, disc, sound, models, textures;
};
Stops readStops();
} }

#ifdef REVCS_RELEASE
#define REVCS_PHASE(name) ((void)0)
#define REVCS_PHASE_SET(name) ((void)0)
#define REVCS_TIME(name) ((void)0)
#else
#define REVCS_JOIN_I(x,y) x##y
#define REVCS_JOIN(x,y) REVCS_JOIN_I(x,y)
#define REVCS_PHASE(name) ::revcs::trace::Scope REVCS_JOIN(tracePhase_,__LINE__)(::revcs::trace::name)
#define REVCS_PHASE_SET(name) ::revcs::trace::setPhase(::revcs::trace::name)
#define REVCS_TIME(name) ::revcs::trace::StageTimer REVCS_JOIN(traceTime_,__LINE__)(::revcs::trace::Time##name)
#endif
