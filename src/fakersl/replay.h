// replay.h : between the parts of fakersl. What it does: Replay.cpp. The functions that game code calls are declared in platform.h
#pragma once
#include "draw.h"

// Instead of the functions of gfx with the same names: done at once, or kept for the end of the tick
void SubmitScreen(const gfx::State &state, gfx::Primitive primitive, const gfx::ScreenVertex *vertices, uint32 numVertices, const uint16 *indices, uint32 numIndices);
void SubmitMesh(const gfx::State &state, uint32 stages, const gfx::Constants &constants, gfx::Mesh *mesh, uint32 part);
gfx::Constants *PlaceForConstants(gfx::Constants *own);	// for SubmitMesh: where they stay, if the draw is recorded. They are long, so they are not copied
// The same place, bones and most of the state as the draw before the last SubmitMesh of this model, see NextPartState. first: the number that LastMesh gave after that draw
int32 LastMesh();		// -1: not recorded as a model
const gfx::Constants &MeshConstants(int32 number);
gfx::State *SubmitNextPart(int32 before, uint32 stages, gfx::Mesh *mesh, uint32 part, gfx::Constants **other);	// other: nil, or gets a copy of the constants to be changed
void SubmitSecondPass(const gfx::State &state, uint32 stages);	// of the last mesh
struct sCityStart { int32 base, place, constants; };	// what the parts of a model have in common
bool StartCity(sCityStart *start, const gfx::State &state, uint32 stages, const gfx::Constants &constants);	// false: SubmitMesh for each part
bool SubmitKept(const sCityStart &start, gfx::Mesh *mesh, uint32 part, gfx::Texture *texture);
void SubmitWorld(const gfx::State &state, const gfx::Constants &constants, uint32 primitive, const cVertex3D *vertices, uint32 numVertices, const uint16 *indices, uint32 numIndices);
void SubmitClear(gfx::Surface *surface, bool colour, bool depth);
// What a kept draw may still need is destroyed when it has been drawn for the last time
void LaterDestroyMesh(gfx::Mesh *mesh);
void LaterDestroyTexture(gfx::Texture *texture);
void LaterDestroySurface(gfx::Surface *surface);

void SetDrawnThing(const void *element, const float *position = nil, const float *scale = nil);	// the model that the next meshes belong to, nil: one that does not move. position, scale: of the model in its frame
void BeginRecording();			// a new picture starts
bool ReplayTick();			// the end of a tick: shows its pictures until the next one is due. false: no world in it, to be shown once
void ReplayOnce();			// draws what was kept as it is
struct sPictureSurfaces { gfx::Surface *drawn, *shown; uint32 number; };	// number: of the tick
void GetPictureSurfaces(sPictureSurfaces *out);	// PictureManager.cpp
void ShowPicture(const sPictureSurfaces &surfaces, int32 part = -1);	// copy for the trails, file, window
void NextPicture();
void PrepareNextSector();		// WorldModels.cpp
#ifdef REVCS_TRACE
void PrepareDirectly();			// instead, for a tick without a recording
#endif

// CityPages.cpp: the models of the city at their places, all in one system of coordinates
#ifdef REVCS_TRACE
#include <stdlib.h>
bool IsRecording();
bool SkipCityReplaySetup();
bool DirectCityPassEnabled();
void DirectCityStartTick();
extern bool gDirectCityModel;
void SetDirectCityModel(bool enabled);
void FlushDirectCity();
void DrawDirectCityStrip(gfx::Mesh *mesh, uint32 part, bool allowMerge);
inline bool CityBatching()
{
	// Immutable for the whole run. Never change the interpretation of a recorded draw.
	static const bool enabled = !getenv(GAME_ENV "TRACE_CITY") || getenv(GAME_ENV "TRACE_CITY")[0] != '0';
	return enabled;
}
#else
inline bool CityBatching() { return true; }
#endif
struct sCityPlace { int32 page; uint32 first; const uint16 *indices; uint32 *tick, slot, version; };	// page -1: not there. first: is added to the indices of the mesh. tick: when it was drawn last. slot, version: for CityIsThere
#ifdef REVCS_TRACE
bool CityFindDirectPlace(sCityPlace *out, gfx::Mesh *mesh, const cVuMatrix &world, const CVuVector &offset);
#endif
uint32 GetNumRecorded();	// draws of this tick
bool RecordAgain(uint32 since);
uint16 *RebaseCityIndices(uint16 *to, const uint16 *from, uint32 num, uint32 base);
void CityStartTick();
bool CityFindPlace(sCityPlace *out, gfx::Mesh *mesh, const cVuMatrix &world, const CVuVector &offset);
void CityPrepare();		// for another sector now
bool CityPreparePlace(gfx::Mesh *mesh, const cVuMatrix &world, const CVuVector &offset);	// before it is drawn. false: enough for this tick
gfx::Mesh *CityPage(int32 page, float *origin);
int32 CityNumPages();
void CityKeepModel(gfx::Mesh *mesh, struct sBuiltModel *built);
void CityForgetModels(gfx::Mesh *const *meshes, uint32 num, void (*destroy)(gfx::Mesh*));	// before they are destroyed. destroy: is told what has to go with them
// For a plant that is large in the picture: its solid middles, or its triangles without what is empty in them (*cut), see leafcores.h. least: area of its triangles, in units of the game. nil: nothing, or not in this tick (*searched: see gfx::GetLeafParts)
gfx::Mesh *CityLeaves(gfx::Mesh *mesh, const cVuMatrix &world, uint32 first, uint32 num, int32 look, float least, bool *searched, bool *cut);
bool CityIsThere(uint32 slot, uint32 version);	// still at the place that was found before
bool CityFindSlot(uint32 *slot, gfx::Mesh *mesh, const cVuMatrix &world, const CVuVector &offset);	// false: not in a page. Changes nothing
uint32 CityTick();
bool IsSameCityState(bool keep);	// Display.cpp

// Replay.cpp: a model of the city that does not move is worked out once, and is one entry of the list as long as its textures and the state stay. instance: only to find it again
struct sKeptNeeds { int32 part, decal; };	// a model that is kept, but the state before it is another one: the strips whose state has to be set first, -1: none
bool DrawKeptModel(const void *instance, uint32 resource, gfx::Mesh *mesh, const cVuMatrix &world, bool mayMove, sKeptNeeds *needs);	// false: draw it. mayMove: its matrix may change where it is
bool DrawKeptStarted(const void *instance, bool mayMove);	// what it needed is set
bool StartCityDecal(const gfx::State &state, uint32 stages, const gfx::Constants &constants);	// as StartCity: the state of the decals
bool DrawKeptAgain(const void *instance);	// the short way for the next ones: true when it is the one of the tick before and nothing was set since the last one was drawn like this
void EndKeptRun();	// something may be set now
void CityChanged();	// a resource of the level, or the matrix of an instance, is another one now
uint32 CityPagesVersion();	// CityPages.cpp: another one: some model has left its page
struct sKeptPart { uint32 part; gfx::Texture *texture; uint32 resource; bool decal; };	// resource: of the texture. decal: lies on the parts before it, drawn with another range of depth
void CityStateChanges();	// the next models of the city have another state than those before
void CityDecal(bool on);	// the part that is drawn now is one, the rest of the state is that of its model
void KeepModel(const void *instance, uint32 resource, gfx::Mesh *mesh, const cVuMatrix &world, const sKeptPart *parts, uint32 num);	// after it was drawn, all its parts
bool IsKeepingModel(const void *instance, bool before = false);	// is it time to try that? before: nothing of it is drawn yet
void CityTexturesGone();	// a native object of the level is destroyed
bool IsWorldTexture(uint32 resource, const gfx::Texture *texture);	// WorldModels.cpp
bool IsWorldInstance(const void *instance, const gfx::Mesh *mesh, const cVuMatrix &world);	// this one too
