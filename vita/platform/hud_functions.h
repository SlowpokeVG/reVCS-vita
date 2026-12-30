#pragma once
#include "trace_marks.h"

namespace revcs::trace {
// Mirrors REVCS_PHASES. Each sample identifies the innermost instrumented
// scope on the game thread. Shared scopes use a group label.
inline constexpr const char *phaseFunctions[] = {
	"Startup / other",          // Other
	"GameCoreTick / CGame",     // Game
	"CPad::UpdatePads",         // Input
	"CTheScripts::Process",     // Scripts
	"CStreaming::Update",       // Streaming
	"CPopulation::Update",      // Population
	"Effects update / draw",    // Effects
	"CWorld::Process",          // World
	"UpdateAnim / cutscene",    // Animation
	"Ped ProcessControl",       // Peds
	"Vehicle ProcessControl",   // Vehicles
	"Control / ProcessShift",   // Physics
	"ProcessCollision",         // Collision
	"Line of sight / Z rays",   // Raycast
	"CCamera::Process",         // Camera
	"DMAudio.Service",          // Audio
	"RenderScene / end frame",  // BuildScene
	"ConstructRenderList",      // Visibility
	"cWorldStream::Render",     // City
	"Render non-road objects",  // Entities
	"RenderWater",              // Water
	"Render2dStuff / menus",    // Hud
	"ReplayTick / Link",        // ReplayLink
	"JoinCity",                 // CityJoin
	"Replay / city draws",      // ReplayDraw
	"ShowPicture",              // Present
	"Frame cap / VBlank",       // Limiter
	"vglSwapBuffers",           // Swap
	"ReadSectors / disc sync",  // DiscWait
	"SkelAudioCall",            // SoundRPC
	"rasterUnlock",             // Texture
	"Shader::create",           // Shader
	"DrawMesh / im2D",          // Submit
	"WindowSleep",              // Sleep
	"CWeather::Update",         // Weather
	"CParticle::Update",        // ParticleSim
	"CarCtrl / roadblocks",     // Traffic
	"cWorldStream::Update",     // SectorUpdate
	"UpdateZoneModels",         // ZoneModels
	"UpdateCollision",          // ColStream
	"ProcessRequests",          // Requests
	"ConvertBuffer",            // Convert
	"CStreaming::LoadScene",    // SceneLoad
	"Player ProcessControl",    // PlayerCtrl
	"CPed::BuildPedLists",      // PedLists
	"CPed::ScanForThreats",     // Threats
	"CPed::ProcessObjective",   // Objective
	"CCarAI::UpdateCarAI",      // CarAI
	"DoPathSearch",             // Routes
	"ProcessColModels",         // ColModels
	"CheckCollision",           // CheckCol
	"Skinned node updates",     // SkinBlend
	"Offscreen node updates",   // Offscreen
	"TAnimTreeUpdateMatrices",  // Matrices
	"Materialize",              // Bones
	"CPed::PreRender",          // PedPrep
	"CPed::Render",             // PedDraw
	"CAutomobile::PreRender",   // AutoPrep
	"CAutomobile::Render",      // AutoDraw
	"CRenderer::PreRender",     // PreRender
	"RenderReflections",        // Reflections
	"CRenderer::RenderRoads",   // Roads
	"RenderFadingInEntities",   // Fading
	"RenderStaticShadows",      // StaticShad
	"RenderStoredShadows",      // StoredShad
	"RenderVehicles",           // VehDraw
	"RenderAlphaEntities",      // AlphaDraw
	"RenderRainStreaks",        // Rain
	"CCoronas::Render",         // Coronas
	"CParticle::Render",        // ParticleDraw
	"RenderFogEffect",          // Fog
	"RenderMotionBlur",         // MotionBlur
	"PrepareNextSector",        // SectorPrep
	"GetBoxes",                 // CityBoxes
	"AddIndices / upload",      // CityIndices
	"ReplayMesh",               // MeshReplay
	"ReplayWorld",              // WorldReplay
	"ReplayScreen",             // ScreenReplay
	"TRACE HUD",                // TraceHUD
	"PrepareDirectCity",        // DirectCityPrep
	"FlushDirectCity",          // DirectCityFlush
	"CalcWaves",                // WaterWaves
	"Far water traversal",      // WaterFar
	"GPU submission wait",      // RenderQueueWait
	"Wait for the next tick",   // DrawIdle
};
static_assert(sizeof(phaseFunctions) / sizeof(*phaseFunctions) == PhaseCount);
static_assert([] {
	for (const char *name : phaseFunctions) {
		if (!*name) return false;
		for (unsigned n = 0; name[n]; ++n)
			if (n >= 23 || name[n] < ' ' || name[n] > '~') return false;
	}
	return true;
}(), "HUD function labels must fit in 23 ASCII columns");
}
