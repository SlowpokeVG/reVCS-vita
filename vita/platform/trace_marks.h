// Included from both GNU C++98 game code and the C++17 platform. The game
// thread owns the phase, the trace worker only reads it. No clock per scope.
#pragma once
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
 X(WaterWaves) X(WaterFar) X(RenderQueueWait)

// Experiments are selected once before GameMain. Only a series of a test turns
// some of them, always between two ticks (trace_series.cpp).
// The counters are owned by the game thread and published at the next swap.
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
 X(BackgroundPrep, backgroundPrep)

// Statistics share the per-frame hit array but have no launcher switch.
#define REVCS_STATISTICS(X) \
 X(GxmVariantHits, gxmVariantHits) X(GxmRebuilds, gxmRebuilds) X(CityFallbacks, cityFallbacks) \
 X(CityPrepared, cityPrepared) X(CityLookMiss, cityLookMiss) X(SectorWaits, sectorWaits)

namespace revcs { namespace trace {
#define REVCS_OPTION(id, field) id,
enum Experiment { REVCS_EXPERIMENTS(REVCS_OPTION) REVCS_STATISTICS(REVCS_OPTION) ExperimentCount };
#undef REVCS_OPTION
extern bool experiments[ExperimentCount];
extern unsigned hits[ExperimentCount];
inline bool enabled(Experiment id) { return experiments[id]; }
inline void hit(Experiment id) { ++hits[id]; }
#define REVCS_ENUM(name) name,
enum Phase { REVCS_PHASES(REVCS_ENUM) PhaseCount };
#undef REVCS_ENUM
extern unsigned current;
inline unsigned phase() { return __atomic_load_n(&current, __ATOMIC_RELAXED); }
inline void setPhase(unsigned id) { __atomic_store_n(&current, id, __ATOMIC_RELAXED); }
struct Scope {
	unsigned previous;
	explicit Scope(Phase id) : previous(phase()) { setPhase(id); }
	~Scope() { setPhase(previous); }
};
enum Stage { TimeGame, TimeScene, TimeEffects, TimeLink, TimeReplay, StageCount };
struct StageTimer {
	Stage stage;
	unsigned long long start;
	StageTimer(Stage which);
	~StageTimer();
};
void tick();
void nextTick(); // everything of the last tick is shown, nothing of the next is drawn
struct Stops {
	unsigned reads, disc, sound, models, textures;
};
Stops readStops();
void resetStops();
} }

#define REVCS_JOIN_I(x,y) x##y
#define REVCS_JOIN(x,y) REVCS_JOIN_I(x,y)
#define REVCS_PHASE(name) ::revcs::trace::Scope REVCS_JOIN(tracePhase_,__LINE__)(::revcs::trace::name)
#define REVCS_PHASE_SET(name) ::revcs::trace::setPhase(::revcs::trace::name)
#define REVCS_TIME(name) ::revcs::trace::StageTimer REVCS_JOIN(traceTime_,__LINE__)(::revcs::trace::Time##name)
