// Replay.cpp : more pictures than ticks. The game goes on counting, moving and drawing 30 times a second, exactly as on the PS2; it is not told about this.
// What it draws in a tick is kept as a list. At the end of the tick the list is drawn several times, each time a little further on the way from the last
// tick to this one: the camera, the models with their bones, shadows, lights, particles, the horizon. So the picture is one tick late, as in every game that
// does this (the user's reVC: docs/fixed30.md there). The displays (HUD) are the same in all pictures of a tick.
// How things of two ticks find each other: a model by its element and mesh; what the game draws from vertices by a key that it gives (ReplayKey ...,
// platform.h); without one it only follows the camera. Whatever jumps is not moved in between, and with a cut of the camera nothing is.
#include "vumath.h"
#include "rsl.h"
#include "replay.h"
#include "replayclock.h"
#include "latecamera.h"
#include "../skel/skel.h"
#include "../skel/phase.h"
#include "../core/timer.h"
#include "../skel/situation.h"
#include "../extras/settings.h"
#include <vector>
#include <unordered_map>
#include <algorithm>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#if defined(__vita__) && defined(REVCS_TRACE)
#include <arm_neon.h>
#endif

void WaitForVBlank();
void PlatformSpend(uint64 cycles);
extern bool gRealTime;
extern uint32 gNumPictures;

struct sMeshPlace { cVuMatrix world; float toScreen[16], pivot[3]; int32 view, from; uint32 worldSerial; sMeshPlace() {} };	// where a model stands, for all of its parts. from: of sTick::movers, -1. pivot: where the frame of the model lies in it, see SetDrawnThing
struct sConstants : gfx::Constants { sConstants() {} sConstants(const gfx::Constants &c) : gfx::Constants(c) {} };	// not set to 0 first
struct sMeshDraw { gfx::State state; gfx::Mesh *mesh; uint32 stages, part, key, place, constants; int32 bones; gfx::MeshKnown known; uintptr thing; sMeshDraw() {} };	// thing: whose model it is
struct sCityDraw { gfx::Mesh *mesh; gfx::Range range; int32 look, place, constants; sCityPlace at; float centre[3], half[3]; gfx::Mesh *leaves; bool cut; };	// a part of the world that does not move. leaves: of a plant that is large in the picture, its solid middles or (cut) what is drawn instead of it, see CityLeaves. nil
struct sPlace { cVuMatrix world; float toScreen[16]; int32 view; float width, height; };	// width, height: of the target
struct sCityConstants { float rows[gfx::CITY_ROWS][4]; };
struct sScreenDraw { gfx::State state; gfx::Primitive primitive; uint32 first, num, firstIndex, numIndices, key; int32 sprites, tile; uint32 perSprite; bool indexed; };	// tile: of the map on the radar, -1
// What the radar shows, and where its circle lies in the picture; half: y goes down. The corners of a tile of its map (x, y)
struct sRadar { bool there; float origin[2], angle, range, centre[2], half[2]; };
struct sRadarTile { float world[4][2]; };
struct sWorldDraw { gfx::State state; gfx::Constants constants; cVuMatrix world; uint32 primitive, first, num, key; int32 view, before; bool moves; float position[3]; };	// before: the same vertices in the last tick, from this one of sTick::points on; -1: see the links
struct sClearing { gfx::Surface *surface; bool colour, depth; };
struct sSprite { float world[3], x, y, w, flare, visible; uintptr key; };	// a point of the world and where it lies on the screen; w 0: none, -1: none, it moves on the screen (drops on the glass). flare 1: the sprite goes with it. visible: see FadeCloud
enum { DRAW_MESH, DRAW_CITY, DRAW_SCREEN, DRAW_WORLD, CLEAR, DRAW_JOINED, DRAW_KEPT, DRAW_LEAVES, DRAW_LEAF_EDGES };
struct sJoined { int32 look, place, constants, page; uint32 first, num, firstOfMirror, mirror; };	// many parts of the city that look the same; first, num: of the indices of the tick. The last two: for the reflection of the cars, the same ones or a list of its own without the specks
struct sKeptDraw { int32 look; uint32 serial; const uint16 *indices; uint32 num; bool free, decal, leaves; float centre[3], half[3]; };	// free: may be drawn in any order. decal: see sKeptPart. The box lies in the coordinates of the page
struct sKeptModel {
	int32 page; uint32 first;
	std::vector<sKeptDraw> draws;		// empty: not kept. Joining (StartJoin) needs no more than these three
	uint32 *tick;
	gfx::Mesh *mesh; uint32 resource; cVuMatrix world; CVuVector offset;	// what it was made from
	int32 base, decalBase;		// decalBase: of its decals, -1: it has none
	uint32 slot, slotVersion, looksVersion, texturesVersion, tried;	// tried: tick. Another version: look whether something of this model has gone
	bool used;			// it was good for a later tick at least once
	bool leaves;			// one of its draws has solid middles, see AskForLeafCores
	int32 firstPart, firstDecal;	// the strips that show the state of the others, see sKeptNeeds
	const uint16 *indices;		// of the whole model
	std::vector<sKeptPart> parts;
};
struct sKeptUse { const sKeptModel *model; int32 place[2], constants[2]; };	// 1: of the decals
struct sCommand { uint32 kind, index; };

// The draws of a tick by their key: those with the same one hang together in the order in which they were drawn. For the next tick, see LinkKeys
struct sKeys {
	struct sGroup { uintptr key; int32 first, last; uint32 num; };	// num 0: a free place
	std::vector<sGroup> groups;		// a table by the key, at most half full
	std::vector<uint16> used;		// its places that are taken
	std::vector<int32> next;		// with the same key, -1: none
	uint32 shift;				// of the number made from the key

	sKeys(void) : shift(32) {}
	uint32 Place(uintptr key) const { return (uint32)(key ^ (uint64)key >> 32) * 0x9E3779B1u >> shift; }
	void Start(uint32 num)
	{
		for(uint32 i = 0; i < used.size(); i++) groups[used[i]].num = 0;
		used.clear();
		next.resize(num);
		uint32 size = groups.empty() ? 64 : groups.size();
		while(size < num * 2 && size < 0x10000) size *= 2;
		if(size == groups.size()) return;
		groups.assign(size, sGroup());
		for(shift = 32; size > 1; size /= 2) shift--;
	}
	void Add(uintptr key, int32 index)
	{
		const uint32 mask = groups.size() - 1;
		uint32 at = Place(key);
		while(groups[at].num && groups[at].key != key) at = (at + 1) & mask;
		sGroup &g = groups[at];
		if(g.num++ == 0){
			if(used.size() == mask){	// never: more than 65534 keys
				g.num = 0;
				return;
			}
			g.key = key; g.first = index;
			used.push_back(at);
		}else
			next[g.last] = index;
		g.last = index;
		next[index] = -1;
	}
	const sGroup *Find(uintptr key) const
	{
		if(groups.empty()) return nil;
		const uint32 mask = groups.size() - 1;
		uint32 at = Place(key);
		while(groups[at].num && groups[at].key != key) at = (at + 1) & mask;
		return groups[at].num ? &groups[at] : nil;
	}
};
struct sCityPage { gfx::Mesh *mesh; float origin[3]; };
struct sLeafDraw { bool kept, cut; uint32 index, draw; int32 look, constants, view, joined; gfx::Mesh *mesh; cVuMatrix world; };	// sCityDraw::leaves of something in a page: of sTick::kept or city. joined: the middles come before this one, -1: it is not in the picture
struct sPictureViews {	// the camera of one picture
	std::vector<sView> views;		// those of the tick, moved
	std::vector<cVuMatrix> matrices;	// world -> screen
};
struct sTick {
	std::vector<sCommand> commands;
	std::vector<sMeshDraw> meshes;
	std::vector<sMeshPlace> meshPlaces;
	std::vector<sConstants> constants;	// of the meshes, without the matrix. One after the other often has the same
	std::vector<sCityDraw> city;
	std::vector<sKeptUse> kept;
	std::vector<uint32> keptLeaves;	// those of them that may have solid middles
	std::vector<sLeafDraw> leaves;
	std::vector<sKeptModel*> others;	// numOthers of them: kept models as they look in this tick only, see UseInBase
	uint32 numOthers;
	std::vector<cVuMatrix> movers;	// where models of the city that move were in the last tick, in the coordinates of this one
	std::vector<sPlace> places;
	std::vector<sCityConstants> cityConstants;
	std::vector<sScreenDraw> screens;
	std::vector<sWorldDraw> worlds;
	std::vector<sClearing> clears;
	std::vector<sView> views;
	std::vector<float> bones;	// 16 for each; all parts of a model have the same ones
	uint32 lastBones, lastBoneSerial;	// where the last ones start and their number
	uint32 viewSerial; int32 lastView;	// the last one that was asked for, see CurrentView
	std::vector<gfx::ScreenVertex> vertices;
	std::vector<uint16> indices;
	std::vector<cVertex3D> points;
	std::vector<sSprite> sprites;
	std::vector<sRadarTile> tiles;
	sRadar radar;
	bool radarMoves;		// it can be shown between the tick before and this one
	sKeys meshKeys, screenKeys, worldKeys, spriteKeys;	// for the next tick
	int32 camera;			// view of the world, -1: none was drawn
	// Made at the end of the tick for its pictures (Link, StartJoin). They are drawn from what is here and in the tick before, nothing else of the game is looked at
	const sTick *before;
	bool cut, complete;		// complete: the rest of this is made, too. Else the drawing thread does it before its first picture, see CompleteTick
	int32 joinStep;			// how far that is, see CompleteStep
	gfx::TickNeeds needs;
	sLookTick look;			// what the stick does to the camera
	std::vector<int32> meshLinks, screenLinks, worldLinks, spriteLinks;	// this one -> the one before, -1
	std::vector<sCommand> drawn;		// in this order
	std::vector<sJoined> joined;
	std::vector<int32> sameView;		// views of one camera that differ only in the origin of the coordinates: the first of them
	std::vector<sCityPage> pages;
	gfx::Mesh *joinedIndices;
	cVuMatrix pointViewport;		// for GetPointMatrix
	sPictureSurfaces surfaces;
#ifdef REVCS_TRACE
	// For the drawing thread
	std::vector<gfx::Mesh*> oldMeshes;	// to be destroyed after its last picture
	std::vector<gfx::Texture*> oldTextures;
	std::vector<gfx::Surface*> oldSurfaces;
	double start, length;			// cycles; when it is to be seen
	double begun, from, step, lost;	// when the work on it began; the time in the game before it, how much passes in it, and how far the game is behind
	bool timed;				// each of its pictures has its refresh of the screen
	bool single;				// it has only one, of its end
	uint32 numPictures;			// what became of it
	double drawing, showing;
#ifndef REVCS_RELEASE
	float player[3];			// where the player was at its end
#endif
#endif
	void Clear() { commands.clear(); meshes.clear(); meshPlaces.clear(); constants.clear(); city.clear(); kept.clear(); keptLeaves.clear(); leaves.clear(); movers.clear(); places.clear(); cityConstants.clear(); screens.clear(); worlds.clear(); clears.clear(); views.clear(); bones.clear(); vertices.clear(); indices.clear(); points.clear(); sprites.clear(); tiles.clear(); radar.there = radarMoves = false; lastBones = lastBoneSerial = numOthers = viewSerial = 0; camera = lastView = -1; }
};
static sTick gTicks[3], *gNew = &gTicks[0], *gOld = &gTicks[1], *gSpare = &gTicks[2];	// gSpare: while another thread draws the last tick it needs the one before that as well
static bool gRecording;
static bool gSingle;		// 30 pictures a second: one for each tick, of its end. The other thread draws it while the game goes on
static bool gCutTold;		// ReplayCut: the game knows that its camera jumps, also if it does not go far
bool gReplaying;

static const float SPECK = 32.0f;	// pixels of the small picture that the cars reflect, for the box. 2 until 0.30. In Ocean Drive 312 -> 201 draws a tick; of the 286720 pixels on the screen 100 at most change by more than 2 steps of 255, all on cars
static const float JUMP = 5.0f;		// units in a tick (150 a second): not a movement
static const float GLASS_JUMP = 100.0f;	// the same on the screen: a drop of rain falls up to 67 of its 448 lines
static const float CAMERA_JUMP = 20.0f, CAMERA_TURN = 0.9f;	// the same for the camera; cosine
static const float RADAR_TURN = 0.5f;

static float DistanceSqr(const float *a, const float *b) { float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2]; return x * x + y * y + z * z; }

// ----- keeping
static std::vector<gfx::Mesh*> gOldMeshes;
static std::vector<gfx::Texture*> gOldTextures;
static std::vector<gfx::Surface*> gOldSurfaces;
void LaterDestroyMesh(gfx::Mesh *mesh)
{
	if(mesh == nil) return;
#ifdef REVCS_TRACE
	FlushDirectCity();
#endif
	if(gRecording) gOldMeshes.push_back(mesh);
	else{
		CityForgetModels(&mesh, 1, gfx::DestroyMesh);
		gfx::DestroyMesh(mesh);
	}
}
void LaterDestroyTexture(gfx::Texture *texture)
{
	if(texture == nil) return;
#ifdef REVCS_TRACE
	FlushDirectCity();
#endif
	if(gRecording) gOldTextures.push_back(texture);
	else{
		gfx::ForgetLooks(&texture, 1);
		gfx::StartPictures();
		gfx::DestroyTexture(texture);
	}
}
void LaterDestroySurface(gfx::Surface *surface)
{
	if(surface == nil) return;
#ifdef REVCS_TRACE
	FlushDirectCity();
#endif
	if(gRecording) gOldSurfaces.push_back(surface);
	else{
		gfx::ForgetLooks();
		gfx::StartPictures();
		gfx::DestroySurface(surface);
	}
}

static uintptr gThing, gKey;
static bool gMoves;
static float gMovePosition[3];
static sSprite gProjected[2], gBuffered[256];	// the last two points (a trail projects its end as well); the sprites in the buffer of CSprite
static const sSprite *gWaiting = gBuffered;
static uint32 gNumWaiting, gFirstWaiting;	// of gWaiting: belong to the next draws
static float gFlare;
static bool gFixed, gOnGlass;

static float gPivot[3];
static int32 gFrom = -1;	// the model that is drawn now, of gNew->movers

void
SetDrawnThing(const void *element, const float *position, const float *scale)
{
	gThing = (uintptr)element;
	for(int32 i = 0; i < 3; i++)
		gPivot[i] = position && scale[i] != 0.0f ? -position[i] / scale[i] : 0.0f;
}
void ReplayKey(uintptr key) { gKey = key; gMoves = false; }
void ReplayMoves(uintptr key, const float *position) { gKey = key; gMoves = true; memcpy(gMovePosition, position, sizeof(gMovePosition)); }
void ReplayFlare(float factor) { gFlare = factor; }
void ReplayFixed() { gFixed = true; }
void ReplayOnGlass() { gOnGlass = true; }

void
ReplayProjected(const float *world, const float *screen)	// CSprite::CalcScreenCoors
{
	sSprite &p = gProjected[0];
	gProjected[1] = p;
	memcpy(p.world, world, sizeof(p.world));
	p.x = screen[0]; p.y = screen[1]; p.w = screen[2];
	p.key = gKey;
}

void ReplayFlush(int32 num) { gNumWaiting = num; gFirstWaiting = 0; gWaiting = gBuffered; }
void
ReplayFlushSome(const uint8 *which, int32 num)
{
	static sSprite some[256];
	for(int32 i = 0; i < num; i++) some[i] = gBuffered[which[i]];
	gNumWaiting = num; gFirstWaiting = 0; gWaiting = some;
}
bool ReplaySortsLight() { return gfx::SortsLight(); }

void
ReplaySprite(float x, float y, int32 index)	// CSprite: a sprite with this centre is the next one of the buffer; index -1: is drawn at once
{
	sSprite &s = gBuffered[index < 0 ? 0 : index];
	if(gOnGlass){
		gOnGlass = false;
		memset(&s, 0, sizeof(s));
		s.x = x; s.y = y; s.w = -1.0f;
		s.key = gKey;
		if(index < 0)
			ReplayFlush(1);
		return;
	}
	if(gFixed){
		gFixed = false;
		gFlare = 0.0f;
		memset(&s, 0, sizeof(s));
		if(index < 0)
			ReplayFlush(1);
		return;
	}
	const bool second = gFlare == 0.0f && (x != gProjected[0].x || y != gProjected[0].y);
	s = gProjected[second];
	s.flare = gFlare != 0.0f ? gFlare : 1.0f;
	if(second && (x != s.x || y != s.y)){	// belongs to no point (the picture of the weapon). Without its key too: that of a cloud made it fade in between two ticks
		s.w = 0.0f;
		s.key = 0;
	}
	gFlare = 0.0f;
	if(index < 0)
		ReplayFlush(1);
}

// The radar turns with the camera, 30 times a second until 0.42 while the world behind it turned 60 times. Its map is laid out again for each picture, from the whole tiles:
// the mask and the scissors cut them. What lies on the map goes from its old place on the screen to the new one. As reVCS itself does since January 2027
const uintptr KEY_BLIPS = 0x700, NUM_BLIP_KEYS = 0x80;
static bool gRadarNext, gTileNext;
void
ReplayRadar(const float *origin, float angle, float range)
{
	if(!gRecording) return;
	sRadar &r = gNew->radar;
	r.origin[0] = origin[0]; r.origin[1] = origin[1]; r.angle = angle; r.range = range;
	gRadarNext = true;
}
void
ReplayRadarTile(const float *world)
{
	if(!gRecording || !gNew->radar.there) return;
	sRadarTile t;
	memcpy(t.world, world, sizeof(t.world));
	gNew->tiles.push_back(t);
	gTileNext = true;
}
void ReplayBlip(int32 blip, uint32 version) { ReplayKey((uintptr)(version & 0xFFFF) << 16 | (KEY_BLIPS + blip)); }
static bool IsBlip(uintptr key) { return (key & 0xFFFF) >= KEY_BLIPS && (key & 0xFFFF) < KEY_BLIPS + NUM_BLIP_KEYS; }

static void
AddCommand(uint32 kind, uint32 index)
{
	sCommand c = { kind, index };
	gNew->commands.push_back(c);
}

static int32
CurrentView()
{
	const uint32 serial = GetCameraSerial();
	if(serial == gNew->viewSerial)
		return gNew->lastView;
	gNew->viewSerial = serial;
	sView v;
	GetView(&v);
	const uint32 *x = (const uint32*)&v;
	const uint32 depth = offsetof(sView, viewport.at.z) / 4, limit = offsetof(sView, viewport.pos.z) / 4, position = offsetof(sView, position) / 4;
	uint32 i = 0;
	while(i < gNew->views.size()){	// each of them once: some eighty take turns in a tick, and only ten or so are different. Each picture needs the matrix of all
		const uint32 *y = (const uint32*)&gNew->views[i];
		if(x[depth] == y[depth] && x[limit] == y[limit] && x[position] == y[position] && memcmp(x, y, sizeof(v)) == 0)
			break;
		i++;
	}
	if(i == gNew->views.size())
		gNew->views.push_back(v);
	return gNew->lastView = i;
}

// Clouds are pictures as well, 40 metres above the camera or more. When the camera turns, one comes near its plane and would be tens of thousands of pixels large:
// the sky flashes for one picture. The GS cannot draw more than 2048 pixels, so nobody saw that on the PS2. Here such a cloud fades away.
// Between two ticks it can be small although it is too large in both or was behind the camera: there it is never more visible than on the way from the one to the other
const uintptr KEY_CLOUDS = 0x620, KEY_FLUFFY = 0x640, KEY_HIGHLIGHTS = 0x680, KEY_CLOUDS_END = 0x6C0;	// Clouds.cpp

static bool IsCloud(uintptr key) { return key >= KEY_CLOUDS && key < KEY_CLOUDS_END; }

static float
CloudVisible(const gfx::ScreenVertex *v, uint32 num)
{
	const float MOST = 2048.0f;
	float left = v[0].x, right = left, top = v[0].y, bottom = top;
	for(uint32 i = 1; i < num; i++){
		left = Min(left, v[i].x); right = Max(right, v[i].x);
		top = Min(top, v[i].y); bottom = Max(bottom, v[i].y);
	}
	return Clamp(2.0f - Max(right - left, bottom - top) / MOST, 0.0f, 1.0f);
}

static void
FadeCloud(gfx::ScreenVertex *v, uint32 num, uintptr key, float visible)
{
	if(visible >= 1.0f)
		return;
	const bool mixed = key >= KEY_FLUFFY && key < KEY_HIGHLIGHTS;	// by their alpha; the others are added
	for(uint32 i = 0; i < num; i++){
		if(mixed)
			v[i].colour[3] = (gfx::Byte)(v[i].colour[3] * visible);
		else
			for(int32 k = 0; k < 3; k++) v[i].colour[k] = (gfx::Byte)(v[i].colour[k] * visible);
		if(visible == 0.0f)
			v[i].x = v[i].y = -100.0f;
	}
}

void
SubmitScreen(const gfx::State &state, gfx::Primitive primitive, const gfx::ScreenVertex *vertices, uint32 numVertices, const uint16 *indices, uint32 numIndices)
{
	if(!gRecording){
		gfx::DrawScreen(state, primitive, vertices, numVertices, indices, numIndices);
		return;
	}
	if(numVertices == 0)
		return;
	if(primitive == gfx::FANS && gNumWaiting < numVertices / 4){	// not all of them have a point: those are found again by the order of the draws, so each is one
		for(uint32 i = 0; i + 4 <= numVertices; i += 4)
			SubmitScreen(state, gfx::TRIANGLE_FAN, &vertices[i], 4, nil, 0);
		return;
	}
	sScreenDraw d;
	d.state = state; d.primitive = primitive; d.key = gKey;
	d.first = gNew->vertices.size(); d.num = numVertices;
	d.firstIndex = gNew->indices.size(); d.numIndices = numIndices; d.indexed = indices != nil;
	d.sprites = d.tile = -1; d.perSprite = 0;
	if(gRadarNext && numVertices == 8){	// the first corner of the mask: (1, -1), (1, 0) ... (0, -1)
		sRadar &r = gNew->radar;
		r.centre[0] = vertices[7].x; r.centre[1] = vertices[1].y;
		r.half[0] = vertices[0].x - r.centre[0]; r.half[1] = vertices[0].y - r.centre[1];
		r.there = true;
	}
	gRadarNext = false;
	if(gTileNext && numVertices == 4)
		d.tile = gNew->tiles.size() - 1;
	gTileNext = false;
	gNew->vertices.insert(gNew->vertices.end(), vertices, vertices + numVertices);
	if(indices)
		gNew->indices.insert(gNew->indices.end(), indices, indices + numIndices);
	if(gNumWaiting && !indices){
		d.perSprite = primitive == gfx::TRIANGLE_FAN || primitive == gfx::FANS ? 4 : 6;
		d.sprites = gNew->sprites.size();
		d.key = 0;
		const bool clouds = IsCloud(gWaiting[gFirstWaiting].key);
		for(uint32 i = 0; i < numVertices / d.perSprite; i++){
			if(i < gNumWaiting)
				gNew->sprites.push_back(gWaiting[gFirstWaiting + i]);
			else{
				sSprite none;
				memset(&none, 0, sizeof(none));
				gNew->sprites.push_back(none);
			}
			sSprite &s = gNew->sprites.back();
			s.visible = clouds || IsCloud(s.key) ? CloudVisible(&vertices[i * d.perSprite], d.perSprite) : 1.0f;	// only they are asked for it
		}
		const uint32 taken = Min(gNumWaiting, numVertices / d.perSprite);
		gFirstWaiting += taken;
		gNumWaiting -= taken;
	}
	gNew->screens.push_back(d);
	AddCommand(DRAW_SCREEN, gNew->screens.size() - 1);
}

// The city is drawn in small pieces with the short shaders. Their state is worked out here, once for all pictures of the tick, and those of one model that look the same become one draw
static void
SetCityPlace(sCityStart *start, const gfx::State &state, const gfx::Constants &constants)
{
	if(gNew->places.empty() || memcmp(gNew->places.back().toScreen, constants.toScreen, sizeof(constants.toScreen)) != 0 || memcmp((void*)&gNew->places.back().world, (void*)&GetWorldMatrix(), 64) != 0){
		sPlace p;
		p.world = GetWorldMatrix();
		memcpy(p.toScreen, constants.toScreen, sizeof(p.toScreen));
		p.view = CurrentView();
		gfx::Word width, height;
		gfx::GetSurfaceSize(state.target, &width, &height);
		p.width = width; p.height = height;
		gNew->places.push_back(p);
	}
	sCityConstants c;
	gfx::GetLookConstants(c.rows, state, constants);
	if(gNew->cityConstants.empty() || memcmp(&gNew->cityConstants.back(), &c, sizeof(c)) != 0)
		gNew->cityConstants.push_back(c);
	start->place = gNew->places.size() - 1;
	start->constants = gNew->cityConstants.size() - 1;
}

static void
AddCity(gfx::Mesh *mesh, const gfx::Range &range, int32 look, const sCityStart &start)
{
	const uint32 numCommands = gNew->commands.size(), num = gNew->city.size();
	for(uint32 i = 1; i <= num && i <= numCommands; i++){	// back to the first one of this model
		sCityDraw &o = gNew->city[num - i];
		if(gNew->commands[numCommands - i].kind != DRAW_CITY || o.mesh != mesh || o.place != start.place || o.constants != start.constants)
			break;
		if(o.look == look && (i == 1 || (o.range.solid && range.solid && o.range.group && o.range.group == range.group)) && gfx::JoinRange(&o.range, range))
			return;
		if(!o.range.solid || !range.solid)
			break;
	}
	sCityDraw d = { mesh, range, look, start.place, start.constants, { -1 } };
	if(num && gNew->city[num - 1].mesh == mesh && gNew->city[num - 1].place == start.place)
		d.at = gNew->city[num - 1].at;
	else if(CityBatching()){
		const sPlace &place = gNew->places[start.place];
		if(!CityFindPlace(&d.at, mesh, place.world, gNew->views[place.view].offset))
			d.at.page = -1;
	}
	gNew->city.push_back(d);
	AddCommand(DRAW_CITY, num);
}

uint32 GetNumRecorded() { return gRecording ? gNew->commands.size() : 0; }

// What was recorded since then once more, as if the game had drawn it again in the same state. false: it has to do so
bool
RecordAgain(uint32 since)
{
	if(!gRecording)
		return false;
#ifdef REVCS_TRACE
	if(!revcs::trace::enabled(revcs::trace::LeanTick))
		return false;
#endif
	const uint32 end = gNew->commands.size();
	for(uint32 i = since; i < end; i++)
		if(gNew->commands[i].kind != DRAW_CITY && gNew->commands[i].kind != DRAW_MESH)
			return false;
	for(uint32 i = since; i < end; i++){
		const sCommand c = gNew->commands[i];
		if(c.kind == DRAW_CITY){
			const sCityDraw d = gNew->city[c.index];
			gNew->city.push_back(d);
			AddCommand(DRAW_CITY, gNew->city.size() - 1);
		}else{
			const sMeshDraw d = gNew->meshes[c.index];
			gNew->meshes.push_back(d);
			AddCommand(DRAW_MESH, gNew->meshes.size() - 1);
		}
	}
	return true;
}

// The box of a part, in the coordinates of its page
static void
GetPageBox(float *centre, float *half, const gfx::Range &r, const cVuMatrix &world, const CVuVector &offset, const float *origin)	// origin: of the page
{
	const float *w = &world.right.x, *o = &offset.x;
	float c[3], h[3];
	for(int32 k = 0; k < 3; k++){
		c[k] = (r.low[k] + r.high[k]) * (0.5f / 32768.0f);
		h[k] = (r.high[k] - r.low[k]) * (0.5f / 32768.0f);
	}
	for(int32 k = 0; k < 3; k++){
		centre[k] = w[k] * c[0] + w[4 + k] * c[1] + w[8 + k] * c[2] + w[12 + k] - o[k] - origin[k];
		half[k] = fabsf(w[k]) * h[0] + fabsf(w[4 + k]) * h[1] + fabsf(w[8 + k]) * h[2];
	}
}

// ----- models of the city that can move: street lights and all else that can be knocked over, garage doors, the bridge, cranes
struct sMover { cVuMatrix world, old; CVuVector offset, oldOffset; uint32 tick; bool moved; };
static std::unordered_map<const void*, sMover> gMovers;

// While one stands it is drawn like the rest of the city. In a tick in which it moves its parts are drawn alone and go from the old place to the new one
void
ReplayMover(const void *thing, const float *matrix, const float *centre, const float *scale)
{
	gFrom = -1;
	gThing = 0;
	if(matrix == nil || !gRecording)
		return;
	const CVuVector offset = gNew->views[CurrentView()].offset;
	const uint32 tick = CityTick();
	std::unordered_map<const void*, sMover>::iterator it = gMovers.find(thing);
	if(it == gMovers.end()){
		if(gMovers.size() > 2048)
			gMovers.clear();
		it = gMovers.emplace(thing, sMover()).first;
		it->second.tick = tick - 2;
	}
	sMover &m = it->second;
	if(m.tick != tick){	// else drawn for the second time in this tick: its transparent part
		const bool known = m.tick + 1 == tick;
		m.old = m.world; m.oldOffset = m.offset;
		memcpy((void*)&m.world, matrix, 64);
		m.offset = offset;
		m.tick = tick;
		m.moved = false;
		if(known){
			const float *a = &m.world.pos.x, *b = &m.old.pos.x, *p = &m.offset.x, *q = &m.oldOffset.x;
			for(int32 i = 0; i < 3; i++)
				m.moved = m.moved || fabsf((a[i] - p[i]) - (b[i] - q[i])) > 0.0005f;	// the origin may be another one
			m.moved = m.moved || memcmp((const void*)&m.world, (const void*)&m.old, 48) != 0;
		}
	}
	if(!m.moved)
		return;
	cVuMatrix from = m.old;
	from.pos.x += offset.x - m.oldOffset.x; from.pos.y += offset.y - m.oldOffset.y; from.pos.z += offset.z - m.oldOffset.z;
	gFrom = gNew->movers.size();
	gNew->movers.push_back(from);
	gThing = (uintptr)thing;
	for(int32 i = 0; i < 3; i++)
		gPivot[i] = centre && scale[i] != 0.0f ? -centre[i] / scale[i] : 0.0f;
}

// ----- models that do not move
static std::unordered_map<const void*, sKeptModel> gKept;
static std::vector<const void*> gKeptAt;	// by the slot in the page: whose instance was kept there last
static uint32 gTexturesVersion;
static struct { bool any, decals; sCityStart start, decal; } gRun;	// the last model of the city that was worked out in this tick: what follows with the same state has the same base and constants

static bool gDecal;

void CityTexturesGone() { gTexturesVersion++; }
void CityStateChanges() { gRun.decals = false; }
void CityDecal(bool on) { gDecal = on; }

static bool
IsThere(sKeptModel &m)	// its place and its textures
{
	if(!CityIsThere(m.slot, m.slotVersion))
		return false;
	if(m.texturesVersion != gTexturesVersion){	// one that is there again is the same as before, see sKeptObject
		for(uint32 i = 0; i < m.parts.size(); i++)
			if(!IsWorldTexture(m.parts[i].resource, m.parts[i].texture))
				return false;
		m.texturesVersion = gTexturesVersion;
	}
	return true;
}

static bool
IsFresh(sKeptModel &m)
{
	if(!IsThere(m))
		return false;
	if(m.looksVersion != gfx::LooksVersion()){
		for(uint32 i = 0; i < m.draws.size(); i++)
			if(gfx::LookSerial(m.draws[i].look) != m.draws[i].serial)
				return false;
		m.looksVersion = gfx::LooksVersion();
	}
	return true;
}

static bool
HasSameBase(const sKeptModel &m)	// as what is drawn now
{
	return !m.draws.empty() && m.base == gRun.start.base && (m.decalBase < 0 || (gRun.decals && m.decalBase == gRun.decal.base));
}

static bool
IsDrawnAlready(const sKeptModel *m)	// in this tick
{
	for(uint32 i = 0; i < gNew->kept.size(); i++)
		if(gNew->kept[i].model == m)
			return true;
	return false;
}

// ----- the same ones again
// Most of the city is what it was in the tick before, hundreds of models one after the other with nothing between them. In such a run (DrawKeptModel has found one to be right and nobody has set
// any state since) the next one needs no look at its resource, its matrix and its parts, each in another corner of the memory, when its entry was made under the same number
struct sKeptEntry { const void *instance; uint32 number, head[3]; sKeptModel *model; uint32 *tick; int16 base, decalBase; };	// head: of the instance: what it is, where, hidden or not
enum { NUM_ENTRIES = 4096 };
static sKeptEntry gEntries[NUM_ENTRIES + 2] __attribute__((aligned(32)));	// the last two: nobody's, for the look ahead
static uint32 gRunNumber, gCityChanges;		// 0: no run

void EndKeptRun() { gRunNumber = 0; }
void CityChanged() { gCityChanges++; }

static sKeptEntry &
GetEntry(const void *instance)	// instances lie side by side, 0x50 bytes each, and so do their entries: the factor is the inverse of 5
{
	return gEntries[(uint32)((uintptr)instance >> 4) * 0xCCCCCCCDu % NUM_ENTRIES];
}

static void
ForgetEntry(const void *instance)
{
	sKeptEntry &e = GetEntry(instance);
	if(e.instance == instance)
		e.number = 0;
}

// Before a model that the last tick may have drawn is changed: the thread that draws may still be reading it (CompleteTick). Most often it is done long before
static void
WaitForJoin()
{
#ifdef REVCS_TRACE
	if(revcs::draw::prepared(0))
		return;
	REVCS_PHASE(RenderQueueWait);
	while(!revcs::draw::prepared(2000)) {}
#endif
}

// Those of sectors that are gone, a few in each tick. All of them at once took 20 ms, and everything in sight had to be worked out again in the same tick
static void
DropOldKept()
{
	enum { ENOUGH = 3072, BUCKETS = 32, UNUSED = 300 };	// UNUSED: ticks
	static uint32 bucket;
	if(gKept.size() <= ENOUGH)
		return;
	const void *old[BUCKETS];
	uint32 num = 0;
	for(uint32 i = 0; i < BUCKETS; i++, bucket++){
		if(bucket >= gKept.bucket_count())
			bucket = 0;
		for(std::unordered_map<const void*, sKeptModel>::local_iterator it = gKept.begin(bucket); it != gKept.end(bucket) && num < BUCKETS; ++it){
			const sKeptModel &m = it->second;
			if(m.draws.empty() ? CityTick() - m.tried > UNUSED : !CityIsThere(m.slot, m.slotVersion) || CityTick() - *m.tick > UNUSED)
				old[num++] = it->first;
		}
	}
	if(num)
		WaitForJoin();
	for(uint32 i = 0; i < num; i++){
		ForgetEntry(old[i]);	// it points to the model
		gKept.erase(old[i]);
	}
}

// While something fades, and for two seconds after it, looks go in every eighth tick, and with them all numbers. An entry whose number was given for the same place is asked about its own model only
static struct sNumber { uint32 number, where; } gNumbers[64];	// the last ones. where: a number for the offset and the changes alone

static uint32
FindNumber(const CVuVector &offset)	// for all that an entry does not look at. Several, as two sectors take turns while one of them fades
{
	struct sKnown { float offset[3]; uint32 changes, textures, looks, pages, number; };
	static sKnown known[4];
	static uint32 next, newest, newestWhere;
	const sKnown now = { { offset.x, offset.y, offset.z }, gCityChanges, gTexturesVersion, gfx::LooksVersion(), CityPagesVersion(), 0 };
	for(uint32 i = 0; i < ARRAY_SIZE(known); i++)
		if(known[i].number && memcmp(&known[i], &now, offsetof(sKnown, number)) == 0)
			return known[i].number;
	if(++newest == 0) newest = 1;
	uint32 where = 0;
	for(uint32 i = 0; i < ARRAY_SIZE(known) && where == 0; i++)
		if(known[i].number && memcmp(&known[i], &now, offsetof(sKnown, textures)) == 0){
			const sNumber &old = gNumbers[known[i].number % ARRAY_SIZE(gNumbers)];
			if(old.number == known[i].number)
				where = old.where;
		}
	const sNumber number = { newest, where ? where : ++newestWhere ? newestWhere : ++newestWhere };
	gNumbers[newest % ARRAY_SIZE(gNumbers)] = number;
	sKnown &k = known[next++ % ARRAY_SIZE(known)];
	k = now;
	return k.number = newest;
}

static bool
IsSamePlace(uint32 number)	// was it given for the place of the run?
{
	const sNumber &a = gNumbers[number % ARRAY_SIZE(gNumbers)], &b = gNumbers[gRunNumber % ARRAY_SIZE(gNumbers)];
	return number != 0 && a.number == number && b.number == gRunNumber && a.where == b.where;
}

static inline bool
KeepsFading()
{
#ifdef REVCS_TRACE
	return revcs::trace::enabled(revcs::trace::KeptFade);
#else
	return true;
#endif
}

static void
UseKept(const sKeptModel *m)
{
	const sKeptUse use = { m, { gRun.start.place, gRun.decal.place }, { gRun.start.constants, gRun.decal.constants } };
	if(m->leaves) gNew->keptLeaves.push_back(gNew->kept.size());
	gNew->kept.push_back(use);
	AddCommand(DRAW_KEPT, gNew->kept.size() - 1);
}

static bool UseInBase(sKeptModel *m, const void *instance, bool mayMove, const CVuVector &offset);

bool
DrawKeptAgain(const void *instance)
{
	if(gRunNumber == 0)
		return false;
	sKeptEntry *e = &GetEntry(instance);
	const uint32 *head = (const uint32*)instance;
	__builtin_prefetch(e + 2);
	if(e->instance != instance || e->head[0] != head[0] || e->head[1] != head[1] || e->head[2] != head[2])
		return false;
	bool good = e->number == gRunNumber;
	if(!good && KeepsFading()){
		if(!IsSamePlace(e->number) || !IsWorldInstance(instance, e->model->mesh, e->model->world))
			return false;
		if(IsFresh(*e->model)){
			e->number = gRunNumber;
			good = true;
		}
	}
	if(!good || e->base != gRun.start.base || (e->decalBase >= 0 && !(gRun.decals && e->decalBase == gRun.decal.base)))
		return KeepsFading() && UseInBase(e->model, instance, false, gNew->views[gNew->places[gRun.start.place].view].offset);
	__builtin_prefetch(e[1].tick);
	*e->tick = CityTick();
	UseKept(e->model);
	return true;
}

// The next sector has most of the houses of the one before, as instances of its own: what was worked out for the same house at the same place is right for this one, too.
// Without that all of them would be worked out again in the tick of the change
static sKeptModel *
TakeOver(sKeptModel *m, const void *instance, uint32 resource, gfx::Mesh *mesh, const cVuMatrix &world, const CVuVector &offset)	// m: of the instance, nil
{
	uint32 slot;
	if(!CityFindSlot(&slot, mesh, world, offset) || slot >= gKeptAt.size() || gKeptAt[slot] == nil)
		return nil;
	std::unordered_map<const void*, sKeptModel>::iterator it = gKept.find(gKeptAt[slot]);
	if(it == gKept.end())
		return nil;
	sKeptModel &other = it->second;
	if(!HasSameBase(other) || other.mesh != mesh || other.slot != slot || !IsFresh(other) || (m && IsDrawnAlready(m)))
		return nil;
	if(m == nil)
		m = &gKept[instance];	// the other one stays where it is
	if(m != &other){	// else this one lies where that one has been
		WaitForJoin();
		*m = other;
	}
	m->resource = resource; m->world = world; m->offset = offset;
	gKeptAt[slot] = instance;
	return m;
}

static void
UseKeptModel(sKeptModel *m, const void *instance, bool mayMove, const CVuVector &offset, const sKeptModel *drawn = nil)	// drawn: as it looks in this tick
{
	*m->tick = CityTick();
	m->used = true;
	UseKept(drawn ? drawn : m);
	gRunNumber = FindNumber(offset);
	if(!mayMove && m->base < 0x8000 && m->decalBase < 0x8000){
		sKeptEntry e = { instance, gRunNumber, {}, m, m->tick, (int16)m->base, (int16)m->decalBase };
		memcpy(e.head, instance, sizeof(e.head));
		GetEntry(instance) = e;
	}
}

// What a model draws in the state of these bases. make: also parts that were never drawn with them
static bool
FindDraws(std::vector<sKeptDraw> *draws, const sKeptModel &m, int32 base, int32 decalBase, bool make)
{
	struct sPart { int look; gfx::Range range; bool decal; };
	static std::vector<sPart> all;
	all.clear();
	for(uint32 i = 0; i < m.parts.size(); i++){
		const sKeptPart &part = m.parts[i];
		if(m.mesh->inst[part.part].numIndex == 0)
			continue;
		all.push_back(sPart());
		sPart &p = all.back();
		p.decal = part.decal;
		const int32 b = p.decal ? decalBase : base;
		if(!gfx::FindPart(m.mesh, part.part, b, part.texture, &p.look, &p.range) && !(make && gfx::MakePart(m.mesh, part.part, b, part.texture, &p.look, &p.range)))
			return false;
		bool joined = false;
		for(uint32 k = all.size() - 1; k-- > 0 && !joined; ){	// as in AddCity
			sPart &o = all[k];
			if(o.decal != p.decal)
				break;
			joined = o.look == p.look && (k + 2 == all.size() || (o.range.solid && p.range.solid && o.range.group && o.range.group == p.range.group)) && gfx::JoinRange(&o.range, p.range);
			if(!o.range.solid || !p.range.solid)
				break;
		}
		if(joined)
			all.pop_back();
	}
	float origin[3];
	CityPage(m.page, origin);
	draws->clear();
	for(uint32 i = 0; i < all.size(); i++){
		const gfx::Range &r = all[i].range;
		sKeptDraw d = { all[i].look, gfx::LookSerial(all[i].look), m.indices + r.firstIndex, r.numIndices, r.solid && !r.layer, all[i].decal, gfx::HasLeafParts(all[i].look) };
		GetPageBox(d.centre, d.half, r, m.world, m.offset, origin);
		draws->push_back(d);
	}
	return true;
}

static bool
HasLeaves(const sKeptModel &m)
{
	for(uint32 i = 0; i < m.draws.size(); i++)
		if(m.draws[i].leaves) return true;
	return false;
}

// A model that is kept for another state of the city than that of the run. What fades has another alpha in each tick: its parts and their place are the same, only the looks are others. Until 0.32
// all of it was worked out from the registers again, sixty ticks for each change of the sector. A state that was there in the last tick, too, is what it is kept for from now on
static bool
UseInBase(sKeptModel *m, const void *instance, bool mayMove, const CVuVector &offset)
{
	const int32 base = gRun.start.base, decalBase = m->decalBase < 0 ? -1 : gRun.decal.base;
	if(m->draws.empty() || (m->decalBase >= 0 && !gRun.decals) || !IsThere(*m))
		return false;
	if(gfx::IsSteadyBase(base) && (decalBase < 0 || gfx::IsSteadyBase(decalBase)) && !IsDrawnAlready(m)){
		ForgetEntry(instance);
		WaitForJoin();
		if(!FindDraws(&m->draws, *m, base, decalBase, true)){
			m->draws.clear();
			return false;
		}
		m->base = base; m->decalBase = decalBase; m->leaves = HasLeaves(*m);
		m->looksVersion = gfx::LooksVersion();
		UseKeptModel(m, instance, mayMove, offset);
		return true;
	}
	if(gNew->numOthers == gNew->others.size())
		gNew->others.push_back(new sKeptModel);
	sKeptModel *o = gNew->others[gNew->numOthers];
	if(!FindDraws(&o->draws, *m, base, decalBase, true))
		return false;
	o->page = m->page; o->first = m->first; o->leaves = false;	// joining needs no more
	gNew->numOthers++;
	UseKeptModel(m, instance, mayMove, offset, o);
#ifdef REVCS_TRACE
	revcs::trace::hit(revcs::trace::KeptFade);
#endif
	return true;
}

// Is the first model after another state kept, too? Then it takes the state of one strip to draw it, not all of them. The first one in each tick is the ground of the whole sector with more than
// a hundred strips, and there are some ten others: those took more time than all the rest of the city
static inline bool
KeepsGround()
{
#ifdef REVCS_TRACE
	return revcs::trace::enabled(revcs::trace::KeptGround);
#else
	return true;
#endif
}

bool
DrawKeptModel(const void *instance, uint32 resource, gfx::Mesh *mesh, const cVuMatrix &world, bool mayMove, sKeptNeeds *needs)
{
	needs->part = needs->decal = -1;
	if(!gRecording || gThing || (!gRun.any && !KeepsGround()))
		return false;
	ForgetEntry(instance);
	std::unordered_map<const void*, sKeptModel>::iterator it = gKept.find(instance);
	sKeptModel *m = it == gKept.end() ? nil : &it->second;
	const bool same = m && m->mesh == mesh && m->resource == resource && memcmp((const void*)&m->world, (const void*)&world, 64) == 0;
	if(!gRun.any){		// the first one in this tick
		if(same && !m->draws.empty() && IsFresh(*m)){
			needs->part = m->firstPart;
			needs->decal = m->firstDecal;
		}
		return false;
	}
	const bool fading = KeepsFading();
	const CVuVector offset = gNew->views[fading ? CurrentView() : gNew->places[gRun.start.place].view].offset;	// two sectors take turns while one of them fades: the last model can be of the other one
	if(same && memcmp((const void*)&m->offset, (const void*)&offset, 12) == 0){
		const bool sameState = IsSameCityState(false);
		if(!HasSameBase(*m) || !sameState || !IsFresh(*m)){
			if(fading && sameState && UseInBase(m, instance, mayMove, offset))
				return true;
			if(KeepsGround() && !m->draws.empty() && (IsFresh(*m) || (fading && IsThere(*m)))){
				needs->part = sameState && (fading || m->base == gRun.start.base) ? -1 : m->firstPart;
				needs->decal = m->firstDecal;
			}
			return false;
		}
	}else if((m = TakeOver(m, instance, resource, mesh, world, offset)) == nil || !IsSameCityState(false))
		return false;
	UseKeptModel(m, instance, mayMove, offset);
	return true;
}

bool
DrawKeptStarted(const void *instance, bool mayMove)
{
	std::unordered_map<const void*, sKeptModel>::iterator it = gKept.find(instance);
	if(!gRun.any || it == gKept.end())
		return false;
	const CVuVector offset = gNew->views[gNew->places[gRun.start.place].view].offset;
	sKeptModel &m = it->second;
	if(memcmp((const void*)&m.offset, (const void*)&offset, 12) != 0)
		return false;
	if(HasSameBase(m) && IsFresh(m))
		UseKeptModel(&m, instance, mayMove, offset);
	else if(!KeepsFading() || !UseInBase(&m, instance, mayMove, offset))
		return false;
#ifdef REVCS_TRACE
	revcs::trace::hit(revcs::trace::KeptGround);
#endif
	return true;
}

bool
IsKeepingModel(const void *instance, bool before)
{
	if(!gRecording || gThing || (before ? !KeepsGround() || !CityBatching() : !gRun.any))
		return false;
	std::unordered_map<const void*, sKeptModel>::iterator it = gKept.find(instance);
	if(it == gKept.end())
		return true;
	sKeptModel &m = it->second;
	const uint32 ago = CityTick() - m.tried;
	// Of some nothing that is kept is ever used: one that fades in has another state in every tick, and one that is always the first after a change of the state is never looked for.
	// They are tried now and then only
	return ago >= 8 || (ago != 0 && !m.draws.empty() && (m.used || ago >= 4 || !IsFresh(m)));
}

void
KeepModel(const void *instance, uint32 resource, gfx::Mesh *mesh, const cVuMatrix &world, const sKeptPart *parts, uint32 num)
{
	extern uint32 gCityKept; extern double gCityKeptMs;
	static const bool log = getenv(GAME_ENV "CITY") != nil;
	struct sTime { double from; ~sTime() { if(log){ gCityKept++; gCityKeptMs += ThreadTime() - from; } } } time = { log ? ThreadTime() : 0.0 };
	sKeptModel &m = gKept[instance];
	if(IsDrawnAlready(&m))	// with another state
		return;
	ForgetEntry(instance);
	WaitForJoin();
	m.draws.clear();
	m.tried = CityTick(); m.used = m.leaves = false;
	m.mesh = mesh; m.resource = resource; m.world = world;
	m.offset = gNew->views[gNew->places[gRun.start.place].view].offset;
	m.base = gRun.start.base; m.decalBase = m.firstPart = m.firstDecal = -1;
	sCityPlace at;
	if(!CityFindPlace(&at, mesh, world, m.offset))
		return;
	for(uint32 i = 0; i < num; i++){
		if(mesh->inst[parts[i].part].numIndex == 0)
			continue;
		if(parts[i].decal){
			if(!gRun.decals)	// none was drawn with this state
				return;
			m.decalBase = gRun.decal.base;
		}
		int32 &first = parts[i].decal ? m.firstDecal : m.firstPart;
		if(first < 0)
			first = parts[i].part;
	}
	if(m.firstPart < 0)
		m.firstPart = m.firstDecal;
	m.page = at.page; m.first = at.first; m.tick = at.tick; m.indices = at.indices;
	m.slot = at.slot; m.slotVersion = at.version; m.looksVersion = gfx::LooksVersion(); m.texturesVersion = gTexturesVersion;
	m.parts.assign(parts, parts + num);
	if(!FindDraws(&m.draws, m, m.base, m.decalBase, false))	// only what was drawn with just these states
		return;
	m.leaves = HasLeaves(m);
	if(at.slot >= gKeptAt.size())
		gKeptAt.resize(at.slot + 64);
	gKeptAt[at.slot] = instance;
}

static bool
SubmitCity(const gfx::State &given, uint32 stages, const gfx::Constants &constants, gfx::Mesh *mesh, uint32 part)
{
	if(!gfx::IsSimple() || stages & gfx::STAGE_SKIN)
		return false;
	gfx::State state = given;
	const gfx::Range range = gfx::GetRange(&state, stages, constants, mesh, part);
	if(range.numIndices == 0)
		return true;
	const int32 look = gfx::MakeLook(state, stages, constants, mesh, range.full);
	if(look < 0)
		return false;
	const int32 base = gfx::FindBase(given, stages, constants);
	if(base >= 0)
		gfx::KeepPart(mesh, part, base, given.texture, look, range);
	sCityStart start;
	SetCityPlace(&start, state, constants);
	if(gDecal && gRun.any && base >= 0){
		gRun.decal = start;
		gRun.decal.base = base;
		gRun.decals = true;
	}
	AddCity(mesh, range, look, start);
	return true;
}

// The same for a model of the world: its parts share everything but the texture, so that is looked at once. The original calls the display list that it recorded at the first time
bool
StartCity(sCityStart *start, const gfx::State &state, uint32 stages, const gfx::Constants &constants)
{
	if(!gRecording || gThing || !gfx::IsSimple() || (start->base = gfx::FindBase(state, stages, constants)) < 0)
		return false;
	SetCityPlace(start, state, constants);
	// Without pages, keep the ordinary per-model DRAW_CITY path, not DRAW_KEPT.
	gRun.any = CityBatching();
	gRun.start = *start;
	return true;
}

bool
StartCityDecal(const gfx::State &state, uint32 stages, const gfx::Constants &constants)
{
	sCityStart start;
	if(!gRun.any || (start.base = gfx::FindBase(state, stages, constants)) < 0)
		return false;
	SetCityPlace(&start, state, constants);
	gRun.decal = start;
	return gRun.decals = true;
}

bool
SubmitKept(const sCityStart &start, gfx::Mesh *mesh, uint32 part, gfx::Texture *texture)	// false: not drawn like this before
{
	int look;
	gfx::Range range;
	if(!gfx::FindPart(mesh, part, start.base, texture, &look, &range))
		return false;
	AddCity(mesh, range, look, start);
	return true;
}

static uint32 MeshKey(const gfx::Mesh *mesh, uint32 part, uint32 stages);

gfx::Constants *
PlaceForConstants(gfx::Constants *own)
{
	if(!gRecording || gThing == 0)
		return own;
	gNew->constants.emplace_back();
	return &gNew->constants.back();
}

void
SubmitMesh(const gfx::State &state, uint32 stages, const gfx::Constants &constants, gfx::Mesh *mesh, uint32 part)
{
	if(!gRecording){
		gfx::DrawMesh(state, stages, constants, mesh, part);
		return;
	}
	if(gThing == 0 && SubmitCity(state, stages, constants, mesh, part))
		return;
	const int32 view = CurrentView();
	const uint32 worldSerial = GetWorldSerial();
	const sMeshPlace *place = gNew->meshPlaces.empty() ? nil : &gNew->meshPlaces.back();
	if(place == nil || place->view != view || place->from != gFrom || place->worldSerial != worldSerial || place->pivot[0] != gPivot[0] || place->pivot[1] != gPivot[1] || place->pivot[2] != gPivot[2]){
		gNew->meshPlaces.emplace_back();
		sMeshPlace &p = gNew->meshPlaces.back();
		p.world = GetWorldMatrix(); p.view = view; p.from = gFrom; p.worldSerial = worldSerial;
		memcpy(p.toScreen, constants.toScreen, sizeof(p.toScreen));
		memcpy(p.pivot, gPivot, sizeof(p.pivot));
	}
	if(gNew->constants.empty() || &constants != &gNew->constants.back())
		gNew->constants.push_back(constants);
	gNew->meshes.emplace_back();
	sMeshDraw &d = gNew->meshes.back();
	d.state = state; d.mesh = mesh; d.stages = stages; d.part = part;
	d.place = gNew->meshPlaces.size() - 1; d.constants = gNew->constants.size() - 1;
	d.key = MeshKey(mesh, part, stages);
	d.thing = gThing;
	d.bones = -1;
	d.known.opaque = d.known.pass = 0;
	if(constants.bones && constants.numBones && (stages & gfx::STAGE_SKIN)){
		const uint32 num = constants.numBones * 16;	// the parts of a model come one after the other: kept with the first of them
		if(gNew->bones.size() - gNew->lastBones != num || ((!constants.boneSerial || constants.boneSerial != gNew->lastBoneSerial) && memcmp(&gNew->bones[gNew->lastBones], constants.bones, num * sizeof(float)) != 0)){
			gNew->lastBones = gNew->bones.size();
			gNew->bones.insert(gNew->bones.end(), constants.bones, constants.bones + num);
		}
		gNew->lastBoneSerial = constants.boneSerial;
		d.bones = gNew->lastBones;
	}
	if(d.constants > 0){	// most parts have those of the part before, and what has one address is sent once
		const gfx::Constants &before = gNew->constants[d.constants - 1];
		if(before.numBones == constants.numBones && memcmp(before.positionScale, constants.positionScale, offsetof(gfx::Constants, bones) - offsetof(gfx::Constants, positionScale)) == 0){
			gNew->constants.pop_back();
			d.constants--;
		}
	}
	AddCommand(DRAW_MESH, gNew->meshes.size() - 1);
}

static uint32
MeshKey(const gfx::Mesh *mesh, uint32 part, uint32 stages)
{
	return gThing && gFrom < 0 ? (gThing * 31 + (uintptr)mesh) * 31 + (part << 8 | stages) | 1 : 0;
}

int32 LastMesh() { return gRecording && gThing ? (int32)gNew->meshes.size() - 1 : -1; }
const gfx::Constants &MeshConstants(int32 number) { return gNew->constants[gNew->meshes[number].constants]; }

gfx::State *
SubmitNextPart(int32 before, uint32 stages, gfx::Mesh *mesh, uint32 part, gfx::Constants **other)
{
	gNew->meshes.emplace_back();
	sMeshDraw &d = gNew->meshes.back();
	const sMeshDraw &b = gNew->meshes[before];
	d.state = b.state; d.mesh = mesh; d.stages = stages; d.part = part;
	d.place = b.place; d.bones = b.bones;
	d.key = MeshKey(mesh, part, stages);
	d.thing = gThing;
	d.known.opaque = d.known.pass = 0;
	if(other){
		gNew->constants.push_back(gNew->constants[b.constants]);
		*other = &gNew->constants.back();
	}
	d.constants = gNew->constants.size() - 1;
	AddCommand(DRAW_MESH, gNew->meshes.size() - 1);
	return &d.state;
}

void
SubmitSecondPass(const gfx::State &state, uint32 stages)
{
	gNew->meshes.emplace_back();
	sMeshDraw &d = gNew->meshes.back();
	const sMeshDraw &b = gNew->meshes[gNew->meshes.size() - 2];
	d.state = state; d.mesh = b.mesh; d.stages = stages; d.part = b.part;
	d.place = b.place; d.constants = b.constants; d.bones = b.bones;
	d.key = MeshKey(b.mesh, b.part, stages);
	d.thing = gThing;
	d.known.opaque = d.known.pass = 0;
	AddCommand(DRAW_MESH, gNew->meshes.size() - 1);
}

// Many small things that move by themselves in one draw (paper in the wind). first: the corner in the list of the draw, not the vertex:
// DrawVertices3D has already written out the indices when the draw comes here (a sheet: 4 vertices, 6 corners)
enum { MAX_PART = 12 };	// corners: a streak of rain, a light
struct sPart { uintptr key; uint32 first; };
struct sPartBefore { uint32 tick, num; cVertex3D now[MAX_PART]; };
static std::vector<sPart> gPartLists[3], *gParts = gPartLists;	// the panes of glass fill two lists at the same time
static std::unordered_map<uintptr, sPartBefore> gPartsBefore;

void
ReplayPart(uintptr key, int32 first, int32 list)
{
	std::vector<sPart> &parts = gPartLists[list];
	if(first == 0)
		parts.clear();
	if(gRecording && (key || !parts.empty())){
		const sPart p = { key, (uint32)first };
		parts.push_back(p);
	}
}

void
ReplayParts(int32 list)
{
	gParts->clear();
	gParts = &gPartLists[list];
}

// Where the vertices of the draw were in the last tick
static void
GetPartsBefore(std::vector<cVertex3D> *out, const cVertex3D *vertices, uint32 numVertices)
{
	const uint32 tick = CityTick();
	out->assign(vertices, vertices + numVertices);
	if(gPartsBefore.size() > 1024)
		gPartsBefore.clear();
	const std::vector<sPart> &parts = *gParts;
	for(uint32 i = 0; i < parts.size(); i++){
		const uint32 first = parts[i].first, num = (i + 1 < parts.size() ? parts[i + 1].first : numVertices) - first;
		if(parts[i].key == 0 || first >= numVertices || num > MAX_PART)
			continue;
		sPartBefore &b = gPartsBefore[parts[i].key];
		const bool known = b.tick + 1 == tick && b.num == num && DistanceSqr(&b.now[0].x, &vertices[first].x) < JUMP * JUMP;
		if(known)
			for(uint32 k = 0; k < num; k++) (*out)[first + k] = b.now[k];
		for(uint32 k = 0; k < num; k++) b.now[k] = vertices[first + k];
		b.tick = tick; b.num = num;
	}
}

void
SubmitWorld(const gfx::State &state, const gfx::Constants &constants, uint32 primitive, const cVertex3D *vertices, uint32 numVertices, const uint16 *indices, uint32 numIndices)
{
	if(!gRecording){
		DrawWorldNow(state, constants, primitive, vertices, numVertices, indices, numIndices);
		return;
	}
	sWorldDraw d;
	d.state = state; d.constants = constants; d.primitive = primitive; d.key = gKey;
	d.world = GetWorldMatrix();
	d.view = CurrentView();
	d.moves = gMoves;
	memcpy(d.position, gMovePosition, sizeof(d.position));
	d.first = gNew->points.size();
	d.num = indices ? numIndices : numVertices;
	if(indices)
		for(uint32 i = 0; i < d.num; i++)
			gNew->points.push_back(vertices[indices[i]]);
	else
		gNew->points.insert(gNew->points.end(), vertices, vertices + d.num);
	d.before = -1;
	if(!gParts->empty() && indices == nil){
		static std::vector<cVertex3D> before;
		GetPartsBefore(&before, vertices, numVertices);
		d.before = gNew->points.size();
		gNew->points.insert(gNew->points.end(), before.begin(), before.begin() + d.num);
	}
	gNew->worlds.push_back(d);
	AddCommand(DRAW_WORLD, gNew->worlds.size() - 1);
}

static void
Clear(const sClearing &c)
{
	if(c.colour)
		gfx::ClearSurface(c.surface, 0, c.depth);
	else if(c.depth)
		gfx::ClearDepth(c.surface);
}

void
SubmitClear(gfx::Surface *surface, bool colour, bool depth)
{
	sClearing c = { surface, colour, depth };
	if(!gRecording){
		Clear(c);
		return;
	}
	gNew->clears.push_back(c);
	AddCommand(CLEAR, gNew->clears.size() - 1);
}

// ----- the camera
struct sPose { cVuMatrix axes; float position[3]; };	// columns: the three axes

static void
GetPose(sPose *p, const sView &v)
{
	p->axes.SetIdentity();
	p->axes.right = v.axes[0];
	p->axes.up = v.axes[1];
	p->axes.at = v.axes[2];
	p->position[0] = v.position.x - v.offset.x;
	p->position[1] = v.position.y - v.offset.y;
	p->position[2] = v.position.z - v.offset.z;
}

static float Dot3(const CVuVector &a, const CVuVector &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

static bool
IsCut(const sView &from, const sView &to)
{
	sPose a, b;
	GetPose(&a, from);
	GetPose(&b, to);
	return DistanceSqr(a.position, b.position) > CAMERA_JUMP * CAMERA_JUMP || Dot3(a.axes.at, b.axes.at) < CAMERA_TURN || Dot3(a.axes.up, b.axes.up) < CAMERA_TURN;
}

void ReplayCut() { gCutTold = true; }

bool	// DrawLastPicture: nothing of the old shot in the first picture of the new one
ReplayIsCut()
{
	return gCutTold || (gReplaying && gNew->camera >= 0 && gOld->camera >= 0 && IsCut(gOld->views[gOld->camera], gNew->views[gNew->camera]));
}

// The game leaves out what its camera does not see. In between the camera still looks a little to where it came from, so more has to be there
static float gTurn;

float
ReplayWiden(float window)
{
	return gTurn == 0.0f ? window : tanf(Min(atanf(window) + gTurn, 1.5f));
}

static void
SetTurn(float turn)
{
	if(turn != gTurn){
		gTurn = turn;
		RefreshCulling();
	}
}

void
ReplayScene()
{
	if(!gReplaying)
		return;
	gNew->camera = CurrentView();
	float turn = 0.0f;
	if(gOld->camera >= 0){
		const sView &from = gOld->views[gOld->camera], &to = gNew->views[gNew->camera];
		if(gSingle){	// as the game saw it
			if(!gCutTold && !IsCut(from, to) && gNew->look.epoch) turn = gNew->look.room;
		}else if(!gCutTold && !IsCut(from, to)){
			sPose a, b;
			GetPose(&a, from);
			GetPose(&b, to);
			const float least = Min(Dot3(a.axes.at, b.axes.at), Dot3(a.axes.up, b.axes.up));
			turn = acosf(Clamp(least, -1.0f, 1.0f)) + (gNew->look.epoch ? gNew->look.room : 0.03f);	// and a little for its way
		}
	}
	SetTurn(turn);
}

// ----- the camera that the stick turns (latecamera.h). The game's side
static struct {
	bool runs;
	uint32 epoch;
	double time;
	sLookState state;		// at the end of the last tick, as the game expected it
	float beta, alpha, target;	// how far it has turned its camera
} gLook;
static struct sLookShown { uint32 epoch; sLookState state; } gLookShown, gLookTaken;	// of the pictures, when the last one of a tick was drawn; what the game has of it

static bool
FollowsStick()
{
	return gReplaying && GetSetting(SETTING_NEWCAMERA);
}

void ReplayLookStop() { gLook.runs = false; }
float ReplayLookBehind() { return gLook.runs && FollowsStick() ? gLook.target - gLook.alpha : 0.0f; }

static float Rate(float kept, float time) { return Clamp((1.0f - kept) / (Max(kept, 1e-3f) * time), 1e-3f, 1e3f); }	// that lags as much behind as the filter of the game does with one step for each tick

bool
ReplayLook(sReplayLook *look, float time)
{
	if(!FollowsStick() || !(time > 1e-3f)){
		gLook.runs = false;
		return false;
	}
	sLookTick &k = gNew->look;
	if(!gLook.runs){
		gLook.runs = true;
		gLook.state.Begin(gLook.time);
		gLook.beta = gLook.alpha = gLook.target = 0.0f;
		gLook.epoch = 0;
	}
	sLookState s = gLook.state;
	if(k.asked || gLook.epoch == 0 || gOld->look.epoch != gLook.epoch){	// a new camera, or one that was away: from what is known about the stick
		static uint32 epochs;
		gLook.epoch = ++epochs ? epochs : ++epochs;
		s.beta = s.alpha = 0.0;
		gLook.beta = gLook.alpha = 0.0f;
		gLook.target = s.behind;
	}else if(gRealTime && gLookTaken.epoch == gLook.epoch)
		s = gLookTaken.state;
	k.asked = true;
	k.epoch = gLook.epoch;
	k.start = gLook.state;
	k.start.beta = gLook.beta; k.start.alpha = gLook.alpha; k.start.at = gLook.time;
	const float quick = GetSetting(SETTING_NEWCAMERA) == 2 ? 2.0f : 1.0f;
	k.filter.turn = Rate(look->turnKept, time) * quick;
	k.filter.speed = Rate(look->riseKept, time) * quick;
	k.filter.follow = Clamp((1.0f - look->alphaKept) / time, 1e-3f, 1e3f) * quick;
	k.length = time;
	k.end = gLook.time + time;
	k.sideGain = look->side; k.upGain = look->up; k.upMore = look->upMore;
	if(!gRealTime || !FreshStick(k.stick)){ k.stick[0] = look->stick[0]; k.stick[1] = look->stick[1]; }
	k.low = look->low; k.high = look->high;
	k.moves = !s.Rests() || k.stick[0] != 0.0f || k.stick[1] != 0.0f;
	k.room = (k.moves ? LOOK_ROOM : LOOK_ROOM_AT_REST) * 0.01f;
	k.beta[0] = gLook.beta; k.alpha[0] = gLook.alpha;
	s.Advance(k.filter, k.Side(k.stick), k.Up(k.stick), k.end);
	k.beta[1] = (float)s.beta; k.alpha[1] = (float)s.alpha;
	const float target = (float)s.Target();
	look->beta = k.beta[1] - k.beta[0];
	look->alpha = k.alpha[1] - k.alpha[0];
	look->target = target - gLook.target;
	gLook.beta = k.beta[1]; gLook.alpha = k.alpha[1]; gLook.target = target;
	gLook.state = s;
	gLook.time = k.end;
	return true;
}

bool ReplayLookMoves() { return gNew->look.epoch != 0 && gNew->look.moves; }

void
ReplayLookEnd(const float *target, float alpha, const float *reach)
{
	sLookTick &k = gNew->look;
	if(target == nil || !k.asked){
		k.epoch = 0;
		return;
	}
	const sLookTick &last = gOld->look;
	const bool goesOn = k.epoch != 0 && last.epoch != 0;
	memcpy(k.target[1], target, sizeof(k.target[1]));
	memcpy(k.target[0], goesOn ? last.target[1] : target, sizeof(k.target[0]));
	memcpy(k.reach[1], reach, sizeof(k.reach[1]));
	memcpy(k.reach[0], goesOn ? last.reach[1] : reach, sizeof(k.reach[0]));
	k.angle[1] = alpha;
	k.angle[0] = goesOn ? last.angle[1] : alpha;
}

// The side of the pictures
static struct { uint32 epoch; sLookState state; sLookLag lag; float beta, alpha; } gLooking;	// beta, alpha: what the last picture added

static sLookTurn
LookOn(const sTick &t, float a)
{
	sLookTurn turn;
	memset(&turn, 0, sizeof(turn));
	const sLookTick &k = t.look;
	if(k.epoch == 0 || t.before->look.epoch == 0){
		gLooking.epoch = 0;
		if(k.epoch == 0 && t.before->look.epoch != 0 && !t.cut){	// what the last camera has too much does not go away at once
			turn.beta = gLooking.beta * (1.0f - a); turn.alpha = gLooking.alpha * (1.0f - a); turn.distance = 1.0f;
			memcpy(turn.target, t.before->look.target[1], sizeof(turn.target));
		}
		return turn;
	}
	if(gLooking.epoch != k.epoch || !gRealTime){
		gLooking.epoch = k.epoch;
		gLooking.state = k.start;
		gLooking.lag.beta = gLooking.lag.alpha = 0.0f;
	}
	float stick[2];
	const bool fresh = gRealTime && FreshStick(stick);
	turn = LookOn(&gLooking.state, &gLooking.lag, k, fresh ? stick : k.stick, a);
	if(t.cut) turn.beta = turn.alpha = gLooking.lag.beta = gLooking.lag.alpha = 0.0f;
	gLooking.beta = turn.beta; gLooking.alpha = turn.alpha;
	return turn;
}

static void
TellLook()	// the last picture of a tick is drawn
{
	gLookShown.epoch = gLooking.epoch;
	gLookShown.state = gLooking.state;
}

// ----- which draw of the last tick is the same
template<class T, class GetKey> static void
FindKeys(sKeys *out, const std::vector<T> &from, GetKey key)
{
	const uint32 num = from.size();
	out->Start(num);
	for(uint32 i = 0; i < num; i++){
		AHEAD(&from.data()[i + 4]);
		if(uintptr k = key(from[i]))
			out->Add(k, i);
	}
}

// As many with the same key as before: in their order. Otherwise, or if order says nothing (byPlace): the nearest pairs first, each only once
template<class Distance> static void
LinkKeys(std::vector<int32> *links, uint32 num, const sKeys &to, const sKeys &from, bool byPlace, Distance distance)
{
	struct sPair { float distance; int32 to; uint32 from; bool operator<(const sPair &b) const { return distance < b.distance; } };	// from: of those with the key
	static std::vector<sPair> pairs;
	static std::vector<int32> others;
	static std::vector<uint8> used;
	links->assign(num, -1);
	for(uint32 n = 0; n < to.used.size(); n++){
		const sKeys::sGroup &a = to.groups[to.used[n]], *b = from.Find(a.key);
		if(b == nil)
			continue;
		if(!byPlace && a.num == b->num){
			for(int32 i = a.first, k = b->first; i >= 0; i = to.next[i], k = from.next[k])
				(*links)[i] = k;
			continue;
		}
		if(a.num * b->num > 10000)
			continue;
		others.clear();
		for(int32 k = b->first; k >= 0; k = from.next[k])
			others.push_back(k);
		pairs.clear();
		for(int32 i = a.first; i >= 0; i = to.next[i])
			for(uint32 k = 0; k < others.size(); k++){
				sPair p = { distance(i, others[k]), i, k };
				if(p.distance < JUMP * JUMP)
					pairs.push_back(p);
			}
		std::sort(pairs.begin(), pairs.end());
		used.assign(others.size(), 0);
		for(uint32 i = 0; i < pairs.size(); i++)
			if((*links)[pairs[i].to] < 0 && !used[pairs[i].from]){
				(*links)[pairs[i].to] = others[pairs[i].from];
				used[pairs[i].from] = 1;
			}
	}
}

static const CVuVector &
MeshPosition(const sTick &t, int32 i)
{
	const sMeshDraw &d = t.meshes[i];
	return d.bones >= 0 ? *(const CVuVector*)&t.bones[d.bones + 12] : t.meshPlaces[d.place].world.pos;
}

// A thing that is drawn with another model than in the last tick (a wheel at 20 m) still goes on from its old place. Without it the wheel stands for a picture
// where its car is only in the next one. As reVCS itself does since January 2027
static void
LinkOtherModels(sTick &t, const sTick &old)
{
	static std::vector<std::pair<uintptr, int32> > before;
	before.clear();
	for(uint32 i = 0; i < t.meshes.size(); i++){
		const sMeshDraw &d = t.meshes[i];
		if(d.key == 0 || t.meshLinks[i] >= 0 || d.bones >= 0)
			continue;
		if(before.empty()){
			for(uint32 k = 0; k < old.meshes.size(); k++)
				if(old.meshes[k].key && old.meshes[k].bones < 0)
					before.push_back(std::make_pair(old.meshes[k].thing, (int32)k));
			if(before.empty())
				return;
			std::sort(before.begin(), before.end());
		}
		const auto at = std::lower_bound(before.begin(), before.end(), std::make_pair(d.thing, (int32)0));
		if(at != before.end() && at->first == d.thing && DistanceSqr(&MeshPosition(t, i).x, &MeshPosition(old, at->second).x) < JUMP * JUMP)
			t.meshLinks[i] = at->second;
	}
}

static void
Link(sTick &t)
{
	const sTick &old = *t.before;
	FindKeys(&t.meshKeys, t.meshes, [](const sMeshDraw &d){ return d.key; });
	FindKeys(&t.screenKeys, t.screens, [](const sScreenDraw &d){ return d.key; });
	FindKeys(&t.worldKeys, t.worlds, [](const sWorldDraw &d){ return d.key; });
	FindKeys(&t.spriteKeys, t.sprites, [](const sSprite &s){ return s.w != 0.0f ? s.key : (uintptr)0; });
	if(t.cut)
		return;
	const sRadar &from = old.radar, &to = t.radar;
	t.radarMoves = from.there && to.there && memcmp(from.centre, to.centre, sizeof(to.centre)) == 0 && memcmp(from.half, to.half, sizeof(to.half)) == 0 &&
		fabsf(from.origin[0] - to.origin[0]) < CAMERA_JUMP && fabsf(from.origin[1] - to.origin[1]) < CAMERA_JUMP && cosf(to.angle - from.angle) > RADAR_TURN;
	LinkKeys(&t.meshLinks, t.meshes.size(), t.meshKeys, old.meshKeys, false, [&](int32 a, int32 b){ return DistanceSqr(&MeshPosition(t, a).x, &MeshPosition(old, b).x); });
	LinkOtherModels(t, old);
	LinkKeys(&t.screenLinks, t.screens.size(), t.screenKeys, old.screenKeys, false, [](int32, int32){ return 1e30f; });
	LinkKeys(&t.spriteLinks, t.sprites.size(), t.spriteKeys, old.spriteKeys, false, [&](int32 a, int32 b){ return DistanceSqr(t.sprites[a].world, old.sprites[b].world); });
	LinkKeys(&t.worldLinks, t.worlds.size(), t.worldKeys, old.worldKeys, true, [&](int32 a, int32 b){
		const sWorldDraw &x = t.worlds[a], &y = old.worlds[b];
		if(x.moves && y.moves) return DistanceSqr(x.position, y.position);
		if(x.moves != y.moves || x.num != y.num || x.primitive != y.primitive) return 1e30f;
		return DistanceSqr(&t.points[x.first].x, &old.points[y.first].x);
	});
}

// ----- in between. a: 0 the last tick, 1 this one
static float Mix(float from, float to, float a) { return from + (to - from) * a; }

// The turn in a matrix whose columns do not stand at right angles, and the stretch that comes after it (matrix = stretch * turn):
// a wide wheel is turned, tilted and only then stretched along the axle
static bool
SplitStretch(cVuMatrix *turn, float (*stretch)[3], const cVuMatrix &m)
{
	const CVuVector *from[3] = { &m.right, &m.up, &m.at };
	CVuVector *to[3] = { &turn->right, &turn->up, &turn->at };
	float q[3][3], c[3][3];
	for(int32 i = 0; i < 3; i++){ q[i][0] = from[i]->x; q[i][1] = from[i]->y; q[i][2] = from[i]->z; }
	for(int32 step = 0; ; step++){
		// halfway to the matrix's inverse, transposed, until both are the same: the nearest turn
		for(int32 i = 0; i < 3; i++){
			const float *u = q[(i + 1) % 3], *v = q[(i + 2) % 3];
			c[i][0] = u[1] * v[2] - u[2] * v[1]; c[i][1] = u[2] * v[0] - u[0] * v[2]; c[i][2] = u[0] * v[1] - u[1] * v[0];
		}
		const float volume = q[0][0] * c[0][0] + q[0][1] * c[0][1] + q[0][2] * c[0][2];
		if(!(fabsf(volume) > 1e-9f))
			return false;	// flat
		float change = 0.0f;
		for(int32 i = 0; i < 3; i++)
			for(int32 k = 0; k < 3; k++){
				const float next = 0.5f * (q[i][k] + c[i][k] / volume);
				change = Max(change, fabsf(next - q[i][k]));
				q[i][k] = next;
			}
		if(change < 1e-5f)
			break;
		if(step == 20)
			return false;
	}
	for(int32 i = 0; i < 3; i++){
		to[i]->x = q[i][0]; to[i]->y = q[i][1]; to[i]->z = q[i][2]; to[i]->w = 0.0f;
		for(int32 k = 0; k < 3; k++)
			stretch[i][k] = (&from[0]->x)[i] * q[0][k] + (&from[1]->x)[i] * q[1][k] + (&from[2]->x)[i] * q[2][k];
	}
	return true;
}

// Turns and moves; the lengths of the columns are kept. Columns that do not stand at right angles: the turn and the stretch each for itself
static void
MixRotation(cVuMatrix *out, const cVuMatrix &from, const cVuMatrix &to, float a, bool split = true)
{
	const CVuVector *columns[2][3] = { { &from.right, &from.up, &from.at }, { &to.right, &to.up, &to.at } };
	CVuVector *result[3] = { &out->right, &out->up, &out->at };
	float unit[2][3][3], length[2][3], q[2][4];
	bool good = true;
	for(int32 m = 0; m < 2; m++){
		float (*u)[3] = unit[m];
		for(int32 c = 0; c < 3; c++){
			const CVuVector &v = *columns[m][c];
			length[m][c] = sqrtf(Dot3(v, v));
			if(!(length[m][c] > 1e-8f)){ good = false; break; }
			u[c][0] = v.x / length[m][c]; u[c][1] = v.y / length[m][c]; u[c][2] = v.z / length[m][c];
		}
		if(!good) break;
		#define DOT(p, r) (u[p][0] * u[r][0] + u[p][1] * u[r][1] + u[p][2] * u[r][2])
		if(fabsf(DOT(0, 1)) > 0.02f || fabsf(DOT(0, 2)) > 0.02f || fabsf(DOT(1, 2)) > 0.02f){ good = false; break; }
		float side = u[0][0] * (u[1][1] * u[2][2] - u[1][2] * u[2][1]) - u[0][1] * (u[1][0] * u[2][2] - u[1][2] * u[2][0]) + u[0][2] * (u[1][0] * u[2][1] - u[1][1] * u[2][0]);
		if(side < 0.0f){	// a mirror: the first axis the other way round
			length[m][0] = -length[m][0];
			for(int32 k = 0; k < 3; k++) u[0][k] = -u[0][k];
		}
		// u[column][row] -> quaternion
		float trace = u[0][0] + u[1][1] + u[2][2], *p = q[m];
		if(trace > 0.0f){
			float s = sqrtf(trace + 1.0f) * 2.0f;
			p[3] = s * 0.25f; p[0] = (u[1][2] - u[2][1]) / s; p[1] = (u[2][0] - u[0][2]) / s; p[2] = (u[0][1] - u[1][0]) / s;
		}else{
			int32 i = u[0][0] > u[1][1] ? (u[0][0] > u[2][2] ? 0 : 2) : (u[1][1] > u[2][2] ? 1 : 2), j = (i + 1) % 3, k = (i + 2) % 3;
			float s = sqrtf(Max(1.0f + u[i][i] - u[j][j] - u[k][k], 1e-12f)) * 2.0f;
			p[i] = s * 0.25f; p[3] = (u[j][k] - u[k][j]) / s; p[j] = (u[i][j] + u[j][i]) / s; p[k] = (u[i][k] + u[k][i]) / s;
		}
	}
	cVuMatrix turns[2];
	float stretch[2][3][3];
	if(!good && split && SplitStretch(&turns[0], stretch[0], from) && SplitStretch(&turns[1], stretch[1], to)){
		cVuMatrix turn;
		MixRotation(&turn, turns[0], turns[1], a, false);
		const CVuVector *t[3] = { &turn.right, &turn.up, &turn.at };
		for(int32 c = 0; c < 3; c++){
			for(int32 i = 0; i < 3; i++)
				(&result[c]->x)[i] = Mix(stretch[0][i][0], stretch[1][i][0], a) * t[c]->x + Mix(stretch[0][i][1], stretch[1][i][1], a) * t[c]->y + Mix(stretch[0][i][2], stretch[1][i][2], a) * t[c]->z;
			result[c]->w = columns[1][c]->w;
		}
		return;
	}
	if(!good || (length[0][0] < 0.0f) != (length[1][0] < 0.0f)){
		for(int32 c = 0; c < 3; c++){
			result[c]->x = Mix(columns[0][c]->x, columns[1][c]->x, a);
			result[c]->y = Mix(columns[0][c]->y, columns[1][c]->y, a);
			result[c]->z = Mix(columns[0][c]->z, columns[1][c]->z, a);
			result[c]->w = columns[1][c]->w;
		}
		return;
	}
	float cosine = q[0][0] * q[1][0] + q[0][1] * q[1][1] + q[0][2] * q[1][2] + q[0][3] * q[1][3], sign = 1.0f;
	if(cosine < 0.0f){ cosine = -cosine; sign = -1.0f; }
	float w0 = 1.0f - a, w1 = a;
	if(cosine < 0.999f){
		float angle = acosf(cosine), s = sinf(angle);
		w0 = sinf(angle * w0) / s; w1 = sinf(angle * w1) / s;
	}
	float p[4], size = 0.0f;
	for(int32 i = 0; i < 4; i++){ p[i] = q[0][i] * w0 + q[1][i] * w1 * sign; size += p[i] * p[i]; }
	size = 1.0f / sqrtf(size);
	const float x = p[0] * size, y = p[1] * size, z = p[2] * size, w = p[3] * size;
	const float r[3][3] = {
		{ 1.0f - 2.0f * (y * y + z * z), 2.0f * (x * y + z * w), 2.0f * (x * z - y * w) },
		{ 2.0f * (x * y - z * w), 1.0f - 2.0f * (x * x + z * z), 2.0f * (y * z + x * w) },
		{ 2.0f * (x * z + y * w), 2.0f * (y * z - x * w), 1.0f - 2.0f * (x * x + y * y) } };
	for(int32 c = 0; c < 3; c++){
		const float l = Mix(length[0][c], length[1][c], a);
		result[c]->x = r[c][0] * l; result[c]->y = r[c][1] * l; result[c]->z = r[c][2] * l; result[c]->w = columns[1][c]->w;
	}
}

static void
MultiplyScreen(float *out, const cVuMatrix &view, const cVuMatrix &world)
{
	const float *a = &view.right.x, *b = &world.right.x;
	for(int32 i = 0; i < 16; i += 4)
		for(int32 k = 0; k < 4; k++)
			out[i + k] = a[k] * b[i] + a[4 + k] * b[i + 1] + a[8 + k] * b[i + 2] + a[12 + k] * b[i + 3];
}

static void
MoveViews(std::vector<sView> *views, const sTick &t, float a, const sLookTurn *turn)
{
	const sView &from = t.before->views[t.before->camera], &to = t.views[t.camera];
	sPose p, q, r;
	GetPose(&p, from);
	GetPose(&q, to);
	if(a < 1.0f){
		MixRotation(&r.axes, p.axes, q.axes, a);
		for(int32 i = 0; i < 3; i++)
			r.position[i] = Mix(p.position[i], q.position[i], a);
	}else
		r = q;
	if(turn && turn->Any()){
		float *const axes[3] = { &r.axes.right.x, &r.axes.up.x, &r.axes.at.x };
		TurnPose(*turn, r.position, axes);
	}
	for(uint32 i = 0; i < views->size(); i++){
		sView &v = (*views)[i];
		sPose own;
		GetPose(&own, v);
		if(DistanceSqr(own.position, q.position) > 0.01f || Dot3(own.axes.at, q.axes.at) < 0.9999f || Dot3(own.axes.up, q.axes.up) < 0.9999f)
			continue;	// another camera
		v.axes[0] = r.axes.right; v.axes[1] = r.axes.up; v.axes[2] = r.axes.at;
		v.position = CVuVector(r.position[0] + v.offset.x, r.position[1] + v.offset.y, r.position[2] + v.offset.z, 1.0f);
		if(v.width == to.width && v.height == to.height && from.width < to.width * 1.5f && to.width < from.width * 1.5f)
			v.width = Mix(from.width, to.width, a);
	}
}

static void
MixViews(sPictureViews *out, const sTick &t, float a, const sLookTurn *turn = nil)
{
	out->views = t.views;
	if(!t.cut && (a < 1.0f || (turn && turn->Any()))) MoveViews(&out->views, t, a, turn);
	out->matrices.resize(out->views.size());
	for(uint32 i = 0; i < out->views.size(); i++)
		GetScreenMatrix(&out->matrices[i], out->views[i]);
}

static void
GetPivot(float *out, const cVuMatrix &world, const float *p)
{
	out[0] = world.right.x * p[0] + world.up.x * p[1] + world.at.x * p[2] + world.pos.x;
	out[1] = world.right.y * p[0] + world.up.y * p[1] + world.at.y * p[2] + world.pos.y;
	out[2] = world.right.z * p[0] + world.up.z * p[1] + world.at.z * p[2] + world.pos.z;
}

static uint32 gPicture;	// number of the picture that is drawn, for SetBones

// What belongs to one picture and not to its tick: the matrices of the city's pages and of the models, and the bones. It has to stay until the card's thread has done the picture,
// which is known when the one after it has been shown. So there are two of them. The commands may refer to it by the place in it, see gfx::KeepPicture
struct sPictureMemory { float *at; uint32 size, used; void *whole; std::vector<float*> more; };	// size, used: in floats
static sPictureMemory gPictureMemories[2], *gMemory = &gPictureMemories[0];

static void
StartPictureMemory(const sTick &t)
{
	gMemory = &gPictureMemories[gMemory == &gPictureMemories[0]];
	sPictureMemory &m = *gMemory;
	for(uint32 i = 0; i < m.more.size(); i++) free(m.more[i]);
	m.more.clear();
	m.used = 0;
	// Each model once for the reflection and once for the picture, and in the next pictures once more: behind what the first one had
	const uint32 most = t.views.size() * t.pages.size() * 16 + 3 * (t.meshes.size() * 16 + t.bones.size()) + 1024;
	if(m.size >= most) return;
	free(m.whole);
	m.size = most + most / 4;
	m.whole = malloc(m.size * sizeof(float) + 64);
	m.at = (float*)(((uintptr)m.whole + 63) & ~(uintptr)63);
}

static float*
RoomInPicture(uint32 num)
{
	sPictureMemory &m = *gMemory;
	if(m.used + num <= m.size){
		m.used += num;
		return m.at + m.used - num;
	}
	m.more.push_back((float*)malloc(num * sizeof(float)));
	return m.more.back();
}

#if defined(__vita__) && defined(REVCS_TRACE)
// The first picture of a tick keeps the commands of most draws (gfx::StartKept), the next ones only make what those refer to: the matrix of a model, or bones. Each as in the
// first picture, at the same place of the memory
struct sFill { uint32 at; int32 place, old, to; uint32 num; float shift[3]; };	// place -1: num bones, from old of the tick before to `to`
struct sKeptCommands { uint32 from, end, fills, endFills; int32 part; };	// of sTick::drawn, of the fills
static struct { std::vector<sKeptCommands> parts; std::vector<sFill> fills; uint32 used; bool linked, beside; } gTape;	// used: of the memory, by the first picture. beside: something is not in it
static sKeptCommands gKeeps;	// the part that is made now
static bool gKeeping;		// there is one

static void
AddFill(const float *at, int32 place, int32 old, int32 to, uint32 num, const float *shift)
{
	const sFill f = { (uint32)(at - gMemory->at), place, old, to, num, { shift[0], shift[1], shift[2] } };
	gTape.beside |= f.at >= gMemory->size;
	gTape.fills.push_back(f);
	gfx::KeptNeeds(gTape.fills.size());
}
#endif

// Every vertex goes straight from one place to the other, so the parts of the body stay together
static void
MixBones(float *out, const float *from, const float *to, uint32 num, const float *shift, float a)
{
#if defined(__vita__) && defined(REVCS_TRACE)
	const float32x4_t move = { shift[0], shift[1], shift[2], 0.0f }, part = vdupq_n_f32(a);
	for(uint32 i = 0; i < num * 16; i += 16){
		__builtin_prefetch(from + i + 32);
		__builtin_prefetch(to + i + 32);
		for(uint32 k = 0; k < 16; k += 4){
			float32x4_t f = vld1q_f32(from + i + k);
			if(k == 12) f = vaddq_f32(f, move);
			vst1q_f32(out + i + k, vmlaq_f32(f, vsubq_f32(vld1q_f32(to + i + k), f), part));
		}
	}
#else
	for(uint32 i = 0; i < num * 16; i++)
		out[i] = Mix(from[i] + ((i & 15) >= 12 && (i & 15) < 15 ? shift[(i & 15) - 12] : 0.0f), to[i], a);
#endif
}

// A person has up to 40 parts with the same bones, one after the other: worked out for the first of them in each picture. from: in the bones of the tick before, -1: as they are
static struct { const float *bones; uint32 picture, num; int32 to, from; float shift[3]; } gLastBones;

static void
SetBones(gfx::Constants *c, const sTick &t, int32 to, int32 from, const float *shift, float a)
{
	static gfx::Word serial = 1;	// odd: see gBoneSets
	if(gLastBones.picture != gPicture || gLastBones.to != to || gLastBones.from != from || gLastBones.num != c->numBones || (from >= 0 && memcmp(gLastBones.shift, shift, sizeof(gLastBones.shift)) != 0)){
		gLastBones.picture = gPicture; gLastBones.to = to; gLastBones.from = from; gLastBones.num = c->numBones;
		gLastBones.bones = &t.bones[to];
		if(from >= 0){
			memcpy(gLastBones.shift, shift, sizeof(gLastBones.shift));
			const uint32 num = Min(c->numBones, (uint32)gfx::MAX_BONES);
			float *mixed = RoomInPicture(num * 16);
			MixBones(mixed, &t.before->bones[from], gLastBones.bones, num, shift, a);
			gLastBones.bones = mixed;
#if defined(__vita__) && defined(REVCS_TRACE)
			if(gKeeping) AddFill(mixed, -1, from, to, num, shift);
#endif
		}
		serial += 2;
	}
	c->bones = gLastBones.bones;
	c->boneSerial = serial;
}

// The matrices of the models of a picture. The parts of one come one after the other: worked out for the first of them
enum { AS_IT_IS = -1, AS_A_MOVER = -2, AS_IN_THE_TICK = -3 };
static uint32 gModelMatrixSerial;
static struct { uint32 picture, place; int32 old; const float *matrix; } gLastMatrix;

static void
PutModelMatrix(float *matrix, const sTick &t, const sPictureViews &views, const sMeshPlace &p, int32 old, const float *shift, float a)
{
	cVuMatrix world = p.world;
	if(old != AS_IT_IS){
		const cVuMatrix &oldWorld = old == AS_A_MOVER ? t.movers[p.from] : t.before->meshPlaces[old].world;
		// the frame goes straight, the model turns around it: its own middle may lie beside (wheels of bikes)
		float from[3], to[3], turned[3];
		GetPivot(from, oldWorld, p.pivot);
		GetPivot(to, p.world, p.pivot);
		for(int32 i = 0; i < 3; i++) from[i] += shift[i];
		if(DistanceSqr(from, to) < JUMP * JUMP){
			if(memcmp((void*)&oldWorld, (void*)&p.world, 48) != 0)
				MixRotation(&world, oldWorld, p.world, a);
			world.pos.x = world.pos.y = world.pos.z = 0.0f;
			GetPivot(turned, world, p.pivot);
			world.pos.x = Mix(from[0], to[0], a) - turned[0];
			world.pos.y = Mix(from[1], to[1], a) - turned[1];
			world.pos.z = Mix(from[2], to[2], a) - turned[2];
		}
	}
	MultiplyScreen(matrix, views.matrices[p.view], world);
}

static const float *
GetModelMatrix(const sTick &t, const sPictureViews &views, uint32 place, int32 old, const float *shift, float a)	// old: place in the tick before, or one of those above
{
	if(gLastMatrix.picture == gPicture && gLastMatrix.place == place && gLastMatrix.old == old)
		return gLastMatrix.matrix;
	const sMeshPlace &p = t.meshPlaces[place];
	gLastMatrix.picture = gPicture; gLastMatrix.place = place; gLastMatrix.old = old;
	if(++gModelMatrixSerial == 0) gModelMatrixSerial = 1;
	if(old == AS_IN_THE_TICK)
		return gLastMatrix.matrix = p.toScreen;
	float *matrix = RoomInPicture(16);
	PutModelMatrix(matrix, t, views, p, old, shift, a);
#if defined(__vita__) && defined(REVCS_TRACE)
	if(gKeeping) AddFill(matrix, place, old, 0, 0, shift);
#endif
	return gLastMatrix.matrix = matrix;
}

#if defined(__vita__) && defined(REVCS_TRACE)
// The records lie one after the other, what they point to does not, and most of it is not in the cache any more: asked for one or two draws before it is needed
static inline void
ReadAhead(const sTick &t, uint32 n, bool linked)
{
	if(n + 4 >= t.meshes.size()) return;
	const sMeshDraw *d = &t.meshes[n];
	for(uint32 k = 0; k < sizeof(*d); k += 32) __builtin_prefetch((const char*)(d + 4) + k);
	gfx::ReadAhead(d[2].state, d[2].mesh);
	__builtin_prefetch(&d[1].mesh->inst[d[1].part]);
	if(!linked) return;
	const int32 *links = &t.meshLinks[n];
	const sTick &before = *t.before;
	if(links[2] >= 0) __builtin_prefetch(&before.meshes[links[2]].place);
	if(links[1] >= 0){
		const sMeshPlace &p = before.meshPlaces[before.meshes[links[1]].place];
		__builtin_prefetch(&p.world); __builtin_prefetch(&p.world.at); __builtin_prefetch(&p.view);
	}
}
#endif

// What the cars reflect is a picture of 128 * 128 pixels that has the whole city in it once more, and most of the city is far away.
// What covers next to nothing there is left out
static bool
IsLarge(const float *m, const float *centre, const float *half, float pixels)		// m: to the pixels of the large picture, times w. Also true if it reaches behind the eye
{
	const float w = m[3] * centre[0] + m[7] * centre[1] + m[11] * centre[2] + m[15];
	const float close = w - fabsf(m[3]) * half[0] - fabsf(m[7]) * half[1] - fabsf(m[11]) * half[2];
	if(!(close > 0.0f))
		return true;
	const float q = 1.0f / w, x = (m[0] * centre[0] + m[4] * centre[1] + m[8] * centre[2] + m[12]) * q, y = (m[1] * centre[0] + m[5] * centre[1] + m[9] * centre[2] + m[13]) * q;
	const float width = fabsf(m[0] - x * m[3]) * half[0] + fabsf(m[4] - x * m[7]) * half[1] + fabsf(m[8] - x * m[11]) * half[2];
	const float height = fabsf(m[1] - y * m[3]) * half[0] + fabsf(m[5] - y * m[7]) * half[1] + fabsf(m[9] - y * m[11]) * half[2];
	return 4.0f * width * height >= pixels * close * close;	// 4: half * half
}

static bool
IsSpeck(const float *m, const float *centre, const float *half)
{
	return !IsLarge(m, centre, half, SPECK * (FAKERSL_PICTURE_WIDTH * FAKERSL_PICTURE_HEIGHT) / (128.0f * 128.0f));
}

static bool
ThinMirror()
{
#ifdef REVCS_TRACE
	return revcs::trace::enabled(revcs::trace::ThinMirror) && revcs::trace::enabled(revcs::trace::OwnMirror);
#else
	static const bool on = getenv(GAME_ENV "THINMIRROR") != nil;
	return on;
#endif
}

static bool gLinked;	// what is drawn now is not simply the picture of the tick: things lie between two ticks, or the camera was turned

static void
ReplayMesh(sTick &t, const sPictureViews &views, uint32 n, float a, bool thin)
{
#if defined(__vita__) && defined(REVCS_TRACE)
	ReadAhead(t, n, !t.cut && a < 1.0f);
#endif
	sMeshDraw &d = t.meshes[n];
	const sMeshPlace &p = t.meshPlaces[d.place];
	const sTick &before = *t.before;
	gfx::Constants &c = t.constants[d.constants];
	int32 old = gLinked ? AS_IT_IS : AS_IN_THE_TICK, oldBones = -1;
	float shift[3] = { 0.0f, 0.0f, 0.0f };
	if(!t.cut && a < 1.0f){
		const int32 link = t.meshLinks[n];
		old = AS_IT_IS;
		if(link >= 0 || p.from >= 0){
			const sMeshDraw &o = p.from >= 0 ? d : before.meshes[link];
			const CVuVector &now = t.views[p.view].offset, &then = p.from >= 0 ? now : before.views[before.meshPlaces[o.place].view].offset;
			shift[0] = now.x - then.x; shift[1] = now.y - then.y; shift[2] = now.z - then.z;	// the origin of the coordinates may have changed
			if(d.bones >= 0){
				const float *to = &t.bones[d.bones], *from = &before.bones[o.bones];
				const float first[3] = { from[12] + shift[0], from[13] + shift[1], from[14] + shift[2] };
				if((p.from >= 0 || before.constants[o.constants].numBones == c.numBones) && DistanceSqr(first, to + 12) < JUMP * JUMP)
					oldBones = o.bones;
			}else
				old = p.from >= 0 ? (int32)AS_A_MOVER : (int32)o.place;
		}
	}
	const float *toScreen = GetModelMatrix(t, views, d.place, old, shift, a);
	float centre[3], half[3];
	if(thin && d.bones < 0 && gfx::GetBox(d.mesh, d.part, centre, half)){
		for(int32 k = 0; k < 3; k++){
			centre[k] = centre[k] * c.positionScale[k] + c.positionOffset[k];
			half[k] *= fabsf(c.positionScale[k]);
		}
		if(IsSpeck(toScreen, centre, half)) return;
	}
	if(d.bones >= 0)
		SetBones(&c, t, d.bones, oldBones, shift, a);
	gfx::DrawKeptMesh(&d.state, &d.known, d.stages, c, toScreen, gModelMatrixSerial, d.mesh, d.part);
}

static void
ReplayWorld(const sTick &t, const sPictureViews &views, uint32 n, float a)
{
	const sWorldDraw &d = t.worlds[n];
	const sTick &before = *t.before;
	static std::vector<cVertex3D> moved;
	const cVertex3D *points = &t.points[d.first];
	gfx::Constants c = d.constants;
	if(!t.cut && a < 1.0f){
		const int32 link = t.worldLinks[n];
		cVuMatrix world = d.world;
		if(d.before >= 0){
			const cVertex3D *from = &t.points[d.before];
			moved.assign(points, points + d.num);
			for(uint32 i = 0; i < d.num; i++){
				moved[i].x = Mix(from[i].x, points[i].x, a);
				moved[i].y = Mix(from[i].y, points[i].y, a);
				moved[i].z = Mix(from[i].z, points[i].z, a);
			}
			points = &moved[0];
		}else if(link >= 0){
			const sWorldDraw &old = before.worlds[link];
			if(!d.moves && memcmp((void*)&old.world, (void*)&d.world, sizeof(d.world)) != 0 && DistanceSqr(&old.world.pos.x, &d.world.pos.x) < JUMP * JUMP){
				MixRotation(&world, old.world, d.world, a);
				world.pos.x = Mix(old.world.pos.x, d.world.pos.x, a);
				world.pos.y = Mix(old.world.pos.y, d.world.pos.y, a);
				world.pos.z = Mix(old.world.pos.z, d.world.pos.z, a);
			}
			moved.assign(points, points + d.num);
			if(d.moves){
				const float x = (old.position[0] - d.position[0]) * (1.0f - a), y = (old.position[1] - d.position[1]) * (1.0f - a), z = (old.position[2] - d.position[2]) * (1.0f - a);
				for(uint32 i = 0; i < d.num; i++){ moved[i].x += x; moved[i].y += y; moved[i].z += z; }
			}else{
				const cVertex3D *from = &before.points[old.first];
				for(uint32 i = 0; i < d.num; i++){
					if(DistanceSqr(&from[i].x, &points[i].x) > JUMP * JUMP)
						continue;
					moved[i].x = Mix(from[i].x, points[i].x, a);
					moved[i].y = Mix(from[i].y, points[i].y, a);
					moved[i].z = Mix(from[i].z, points[i].z, a);
				}
			}
			points = &moved[0];
		}
		MultiplyScreen(c.toScreen, views.matrices[d.view], world);
	}else if(gLinked)
		MultiplyScreen(c.toScreen, views.matrices[d.view], d.world);
	DrawWorldNow(d.state, c, d.primitive, points, d.num, nil, 0);
}

// A sprite was made for the place of its point on the screen: goes with it and gets larger or smaller with the distance
static void
MoveSprite(gfx::ScreenVertex *v, uint32 num, const sSprite &s, const sSprite *before, const cVuMatrix &toScreen, float limit, float factor, float a)	// before: in the last tick, nil
{
	float p[3] = { s.world[0], s.world[1], s.world[2] };
	if(before && DistanceSqr(before->world, p) < JUMP * JUMP)
		for(int32 i = 0; i < 3; i++) p[i] = Mix(before->world[i], p[i], a);
	const float w = toScreen.right.w * p[0] + toScreen.up.w * p[1] + toScreen.at.w * p[2] + toScreen.pos.w;
	if(w < 0.2f || s.w < 0.2f)
		return;
	const float x = (toScreen.right.x * p[0] + toScreen.up.x * p[1] + toScreen.at.x * p[2] + toScreen.pos.x) / w;
	const float y = (toScreen.right.y * p[0] + toScreen.up.y * p[1] + toScreen.at.y * p[2] + toScreen.pos.y) / w, size = s.flare == 1.0f ? s.w / w : 1.0f;
	const float centreX = FAKERSL_PICTURE_WIDTH * 0.5f, centreY = FAKERSL_PICTURE_HEIGHT * 0.5f;
	const float oldX = centreX + (s.x - centreX) * s.flare, oldY = centreY + (s.y - centreY) * s.flare;
	const float newX = centreX + (x - centreX) * s.flare, newY = centreY + (y - centreY) * s.flare;
	float from = -1.0f, to = -1.0f;	// all corners have the same depth
	const bool lies = num > 2 && (v[0].z != v[1].z || v[1].z != v[2].z);	// on the ground: that does not come closer with its light
	for(uint32 i = 0; i < num; i++){
		v[i].x = newX + (v[i].x - oldX) * size;
		v[i].y = newY + (v[i].y - oldY) * size;
		if(lies) continue;
		if(v[i].z != from){
			from = to = v[i].z;
			const float inverse = (from * 16.0f - limit) / factor;	// 1 / distance that the depth was made from: not always that of the point
			if(inverse > 1e-6f && inverse < 10.0f){
				const float distance = Max(1.0f / inverse + w - s.w, 0.1f);
				to = Clamp((limit + factor / distance) * (1.0f / 16.0f), 0.0f, 16777215.0f);
			}
		}
		v[i].z = to;
	}
}

static bool
WantsReport()	// see Report
{
	static const bool wanted = getenv(GAME_ENV "RATE") != nil;
	return wanted;
}
static double gSpriteLayers;	// how often the sprites have covered the whole picture, summed over the last pictures of all ticks. For Report

// The sky and its horizon are rectangles without a place in the world: they go up and down with the horizon. What covers the picture up to its edge still has to
const uintptr KEY_HORIZON = 0x5C0, KEY_HORIZON_END = 0x5C4;	// Clouds.cpp
static float gHorizonMoves;

static float
HorizonY(const cVuMatrix &toScreen, const sPose &camera)	// as CSprite::CalcHorizonCoors
{
	const CVuVector &at = camera.axes.at;
	const float size = 3000.0f / Max(sqrtf(at.x * at.x + at.y * at.y), 1e-3f), x = camera.position[0] + at.x * size, y = camera.position[1] + at.y * size;
	const float w = toScreen.right.w * x + toScreen.up.w * y + toScreen.pos.w;
	return w > 0.2f ? (toScreen.right.y * x + toScreen.up.y * y + toScreen.pos.y) / w : 0.0f;
}

static void
MoveHorizon(gfx::ScreenVertex *v, uint32 num)
{
	for(uint32 i = 0; i < num; i++){
		const float y = v[i].y + gHorizonMoves;
		v[i].y = v[i].y <= 0.0f ? Min(y, 0.0f) : v[i].y >= FAKERSL_PICTURE_HEIGHT ? Max(y, FAKERSL_PICTURE_HEIGHT * 1.0f) : y;
	}
}

// Where a point of the map lies on the screen, as CRadar::TransformRealWorldPointToRadarSpace
static void
GetPlaceOnRadar(float *out, const float *world, const sRadar &from, const sRadar &to, float a)
{
	const float turn = to.angle - from.angle, angle = to.angle - atan2f(sinf(turn), cosf(turn)) * (1.0f - a);
	const float s = sinf(angle), c = cosf(angle), scale = 1.0f / Mix(from.range, to.range, a);
	const float x = (world[0] - Mix(from.origin[0], to.origin[0], a)) * scale, y = (world[1] - Mix(from.origin[1], to.origin[1], a)) * scale;
	out[0] = to.centre[0] + (c * x + s * y) * to.half[0];
	out[1] = to.centre[1] - (-s * x + c * y) * to.half[1];
}

static void
ReplayRadarTile(const sTick &t, const sScreenDraw &d, float a)
{
	gfx::ScreenVertex vertices[4];
	for(int32 i = 0; i < 4; i++){
		float now[2], then[2];
		GetPlaceOnRadar(now, t.tiles[d.tile].world[i], t.before->radar, t.radar, a);
		GetPlaceOnRadar(then, t.tiles[d.tile].world[i], t.before->radar, t.radar, 1.0f);
		vertices[i] = t.vertices[d.first + i];
		vertices[i].x += now[0] - then[0];
		vertices[i].y += now[1] - then[1];
	}
	gfx::DrawScreen(d.state, d.primitive, vertices, 4, nil, 0);
}

static void
ReplayScreen(const sTick &t, uint32 n, float a, const cVuMatrix &toScreen, float limit, float factor)
{
	const sScreenDraw &d = t.screens[n];
	const sTick &before = *t.before;
	int32 link = !t.cut && a < 1.0f ? t.screenLinks[n] : -1;
	if(d.tile >= 0 && !t.cut && t.radarMoves && a < 1.0f){
		ReplayRadarTile(t, d, a);
		return;
	}
	if(link >= 0 && IsBlip(d.key)){
		const gfx::ScreenVertex &from = before.vertices[before.screens[link].first], &to = t.vertices[d.first];
		if(!t.radarMoves || fabsf(from.x - to.x) > 0.5f * t.radar.half[0] || fabsf(from.y - to.y) > 0.5f * t.radar.half[1])	// it has got another target
			link = -1;
	}
	const bool horizon = gHorizonMoves != 0.0f && d.key >= KEY_HORIZON && d.key < KEY_HORIZON_END;
	static std::vector<gfx::ScreenVertex> moved;
	const gfx::ScreenVertex *vertices = &t.vertices[d.first];
	const bool clouds = d.sprites >= 0 && IsCloud(t.sprites[d.sprites].key);
	const bool moves = d.sprites >= 0 ? gLinked && !t.cut : link >= 0;
	if(moves || clouds || horizon)
		moved.assign(vertices, vertices + d.num);
	if(moves){
		if(d.sprites >= 0){
			for(uint32 i = 0; i < d.num / d.perSprite; i++){
				const sSprite &s = t.sprites[d.sprites + i];
				const int32 old = t.spriteLinks[d.sprites + i];
				if(s.w > 0.0f)
					MoveSprite(&moved[i * d.perSprite], d.perSprite, s, old >= 0 && before.sprites[old].w > 0.0f ? &before.sprites[old] : nil, toScreen, limit, factor, a);
				else if(s.w < 0.0f && old >= 0 && before.sprites[old].w < 0.0f){
					const float x = before.sprites[old].x - s.x, y = before.sprites[old].y - s.y;
					if(x * x + y * y < GLASS_JUMP * GLASS_JUMP)
						for(uint32 k = 0; k < d.perSprite; k++){
							moved[i * d.perSprite + k].x += x * (1.0f - a);
							moved[i * d.perSprite + k].y += y * (1.0f - a);
						}
				}
			}
		}else if(before.screens[link].num == d.num){
			const gfx::ScreenVertex *from = &before.vertices[before.screens[link].first];
			for(uint32 i = 0; i < d.num; i++){
				moved[i].x = Mix(from[i].x, vertices[i].x, a);
				moved[i].y = Mix(from[i].y, vertices[i].y, a);
				moved[i].z = Mix(from[i].z, vertices[i].z, a);
				for(int32 k = 0; k < 4; k++)
					moved[i].colour[k] = (gfx::Byte)(Mix(from[i].colour[k], vertices[i].colour[k], a) + 0.5f);
			}
		}
	}
	if(clouds)
		for(uint32 i = 0; i < d.num / d.perSprite; i++){
			const sSprite &s = t.sprites[d.sprites + i];
			float visible = s.visible;
			if(moves){
				const int32 old = t.spriteLinks[d.sprites + i];
				visible = Min(CloudVisible(&moved[i * d.perSprite], d.perSprite), Mix(old >= 0 ? before.sprites[old].visible : 0.0f, s.visible, a));
			}
			FadeCloud(&moved[i * d.perSprite], d.perSprite, s.key, visible);
		}
	if(horizon) MoveHorizon(&moved[0], d.num);
	if(moves || clouds || horizon)
		vertices = &moved[0];
	if(d.sprites >= 0 && a >= 1.0f && WantsReport())
		for(uint32 i = 0; i + d.perSprite <= d.num; i += d.perSprite){
			float left = vertices[i].x, right = left, top = vertices[i].y, bottom = top;
			for(uint32 k = 1; k < d.perSprite; k++){
				left = Min(left, vertices[i + k].x); right = Max(right, vertices[i + k].x);
				top = Min(top, vertices[i + k].y); bottom = Max(bottom, vertices[i + k].y);
			}
			const float width = Min(right, FAKERSL_PICTURE_WIDTH * 1.0f) - Max(left, 0.0f), height = Min(bottom, FAKERSL_PICTURE_HEIGHT * 1.0f) - Max(top, 0.0f);
			if(width > 0.0f && height > 0.0f)
				gSpriteLayers += width * height / (FAKERSL_PICTURE_WIDTH * FAKERSL_PICTURE_HEIGHT * 1.0f);
		}
	gfx::DrawScreen(d.state, d.primitive, vertices, d.num, d.indexed ? &t.indices[d.firstIndex] : nil, d.numIndices);
}

// The game leaves out whole models. Of those that remain many parts do not lie in the picture: the box of each one is compared with the edges of the picture and with the near plane
struct sEdges { float plane[5][4], size[5][3]; };	// inside: plane * (x, y, z, 1) >= 0. size: its absolute values

static void
GetEdges(sEdges *e, const float *m, float width, float height, float roomX = 2.0f, float roomY = 2.0f)	// two pixels of room
{
	for(int32 i = 0; i < 4; i++){
		const float x = m[i * 4], y = m[i * 4 + 1], w = m[i * 4 + 3];
		e->plane[0][i] = x + roomX * w;
		e->plane[1][i] = (width + roomX) * w - x;
		e->plane[2][i] = y + roomY * w;
		e->plane[3][i] = (height + roomY) * w - y;
		e->plane[4][i] = w;
	}
	for(int32 k = 0; k < 5; k++)
		for(int32 i = 0; i < 3; i++)
			e->size[k][i] = fabsf(e->plane[k][i]);
}

static bool
IsOutside(const sEdges &e, const float *centre, const float *half)
{
	for(int32 k = 0; k < 5; k++){
		const float *p = e.plane[k], *s = e.size[k];
		if(p[0] * centre[0] + p[1] * centre[1] + p[2] * centre[2] + p[3] + s[0] * half[0] + s[1] * half[1] + s[2] * half[2] < 0.0f)
			return true;
	}
	return false;
}

static void
GetBoxes(sTick &t)	// once for all pictures of the tick
{
	REVCS_PHASE(CityBoxes);
	const bool pages = !t.pages.empty();
	for(uint32 i = 0; i < t.city.size(); i++){
		sCityDraw &d = t.city[i];
		if(pages && d.at.page >= 0) continue; // joining uses the box in page space
		const float (*rows)[4] = t.cityConstants[d.constants].rows;	// scale, offset
		for(int32 k = 0; k < 3; k++){
			d.centre[k] = (d.range.low[k] + d.range.high[k]) * 0.5f * rows[0][k] + rows[1][k];
			d.half[k] = (d.range.high[k] - d.range.low[k]) * 0.5f * fabsf(rows[0][k]);
		}
	}
}

// The city: the order counts only for what is mixed with the picture and for layers. All others with one look become one draw, where the first of them was. Once for all pictures of the tick
struct sItem { const uint16 *indices; uint32 num, base; int32 joined; bool speck; };
static std::vector<sItem> gItems;

static bool
IsSameCamera(const sView &a, const sView &b)
{
	return memcmp((const void*)&a.viewport, (const void*)&b.viewport, sizeof(a.viewport)) == 0 && memcmp((const void*)a.axes, (const void*)b.axes, sizeof(a.axes)) == 0 &&
		memcmp(&a.width, &b.width, 4 * sizeof(float)) == 0 && fabsf(a.position.x - a.offset.x - b.position.x + b.offset.x) < 0.01f &&
		fabsf(a.position.y - a.offset.y - b.position.y + b.offset.y) < 0.01f && fabsf(a.position.z - a.offset.z - b.position.z + b.offset.z) < 0.01f;
}

static void
GetPageMatrices(float *out, const sPictureViews &views, const sTick &t)	// 16 for each page of each view
{
	const uint32 numPages = t.pages.size(), numViews = t.views.size();
	for(uint32 v = 0; v < numViews; v++){
		if(t.sameView[v] != (int32)v)
			continue;
		const CVuVector &offset = t.views[v].offset;
		for(uint32 k = 0; k < numPages; k++){
			const float *origin = t.pages[k].origin;
			cVuMatrix page;
			page.right = CVuVector(1.0f, 0.0f, 0.0f, 0.0f); page.up = CVuVector(0.0f, 1.0f, 0.0f, 0.0f); page.at = CVuVector(0.0f, 0.0f, 1.0f, 0.0f);
			page.pos = CVuVector(origin[0] + offset.x, origin[1] + offset.y, origin[2] + offset.z, 1.0f);
			MultiplyScreen(&out[(v * numPages + k) * 16], views.matrices[v], page);
		}
	}
}

enum { NUM_SLOTS = 4096 };
static struct sSlot { uint64 key; uint32 turn; int32 joined; } gSlots[NUM_SLOTS];	// look, page, camera, constants -> sTick::joined
static uint32 gSlotTurn;
static int32 gInsertAt;	// where the joined ones come in: with the first of them after a clearing

static sSlot*
FindSlot(uint64 key)
{
	uint32 at = (key * 0x9E3779B97F4A7C15ull) >> 52;
	for(uint32 i = 0; i < 32; i++, at = (at + 1) % NUM_SLOTS)
		if(gSlots[at].turn != gSlotTurn || gSlots[at].key == key)
			return &gSlots[at];
	return nil;	// full: this one is drawn alone
}

static void
AddItem(sTick &t, int32 look, int32 place, int32 constants, int32 view, int32 page, bool free, const sItem &from)
{
	int32 number = -1;
	sSlot *slot = nil;
	if(free){
		const uint64 key = (uint64)look << 32 | (uint64)(constants & 0xFFF) << 16 | (view & 0xFF) << 8 | page;
		slot = FindSlot(key);
		if(slot && slot->turn == gSlotTurn)
			number = slot->joined;
		else if(slot){
			slot->key = key; slot->turn = gSlotTurn; slot->joined = t.joined.size();
		}
	}else if(!t.drawn.empty() && t.drawn.back().kind == DRAW_JOINED){
		const sJoined &j = t.joined[t.drawn.back().index];
		if(j.first == 0 && j.look == look && j.page == page && j.constants == constants && t.sameView[t.places[j.place].view] == view)
			number = t.drawn.back().index;	// first is 1 for those that are free, until all are known
	}
	if(number < 0){
		number = t.joined.size();
		const sJoined j = { look, place, constants, page, free ? 1u : 0u, 0, 0, 0 };
		t.joined.push_back(j);
		const sCommand joined = { DRAW_JOINED, (uint32)number };
		if(free){
			if(gInsertAt < 0)
				gInsertAt = t.drawn.size();
			t.drawn.insert(t.drawn.begin() + gInsertAt++, joined);
		}else
			t.drawn.push_back(joined);
	}
	t.joined[number].num += from.num;
	if(!from.speck) t.joined[number].mirror += from.num;
	gItems.push_back(from);
	gItems.back().joined = number;
}

static struct { uint32 command, item, num, numOfPicture; int32 numTimes; bool thin; uint16 *indices; std::vector<sEdges> edges; std::vector<float> pages; } gJoining;	// how far it is, see CompleteStep

static bool
StartJoin(sTick &t)		// false: nothing is joined
{
	REVCS_PHASE(CityJoin);
	const uint32 numPages = t.pages.size(), numViews = t.views.size();
	t.drawn.clear(); t.joined.clear(); t.sameView.clear(); gItems.clear();
	t.joinedIndices = nil;
	gJoining.command = gJoining.item = gJoining.num = 0;
	gJoining.indices = nil;
	if(numPages == 0){
		t.drawn = t.commands;
		return false;
	}
	for(uint32 i = 0; i < numViews; i++){
		uint32 k = 0;
		while(k < i && !(t.sameView[k] == (int32)k && IsSameCamera(t.views[k], t.views[i])))
			k++;
		t.sameView.push_back(k);
	}
	// What is outside of the picture at the start, in the middle and at the end of the way of the camera is left out for all pictures
	static std::vector<float> widths;	// and heights
	widths.assign(numViews * 2, 0.0f);
	for(uint32 i = 0; i < t.places.size(); i++){
		float *w = &widths[t.sameView[t.places[i].view] * 2];
		w[0] = Max(w[0], t.places[i].width); w[1] = Max(w[1], t.places[i].height);
	}
	static sPictureViews views;
	std::vector<sEdges> &edges = gJoining.edges;
	std::vector<float> &pages = gJoining.pages;
	pages.resize(numViews * numPages * 16);
	const int32 numTimes = gJoining.numTimes = t.cut ? 1 : 3;
	edges.resize(numViews * numPages * 3);
	float roomX = 0.0f, roomY = 0.0f;	// in halves of the picture: as far as the stick may still turn it
	if(t.look.epoch && !t.cut){
		const sView &v = t.views[t.camera];	// width, height: tangents
		roomX = t.look.room * (1.0f + v.width * v.width) / v.width;
		roomY = t.look.room * (1.0f + v.height * v.height) / v.height;
	}
	for(int32 i = numTimes - 1; i >= 0; i--){	// views: at the end those of the end
		MixViews(&views, t, 1.0f - i * 0.5f);
		GetPageMatrices(pages.data(), views, t);
		for(uint32 v = 0; v < numViews; v++)
			for(uint32 k = 0; k < numPages && t.sameView[v] == (int32)v; k++)
				GetEdges(&edges[(v * numPages + k) * 3 + i], &pages[(v * numPages + k) * 16], widths[v * 2], widths[v * 2 + 1], 2.0f + roomX * 0.5f * widths[v * 2], 2.0f + roomY * 0.5f * widths[v * 2 + 1]);
	}
	gJoining.thin = t.before->needs.squeezed && ThinMirror();	// most likely it is wanted again
	gInsertAt = -1;
	gSlotTurn++;
	return true;
}

static sLeafDraw*
FindLeaves(sTick &t, bool kept, uint32 index, uint32 draw)
{
	for(uint32 i = 0; i < t.leaves.size(); i++)
		if(t.leaves[i].kept == kept && t.leaves[i].index == index && t.leaves[i].draw == draw)
			return &t.leaves[i];
	return nil;
}

static void
PlaceLeaves(sTick &t)	// right before what they belong to: then the order stays what it was. Soft edges come after all of the same look, as its second pass does
{
	for(uint32 i = 0; i < t.leaves.size(); i++)
		for(uint32 k = 0; k < t.drawn.size() && t.leaves[i].joined >= 0; k++)
			if(t.drawn[k].kind == DRAW_JOINED && t.drawn[k].index == (uint32)t.leaves[i].joined){
				const sCommand edges = { DRAW_LEAF_EDGES, i }, c = { DRAW_LEAVES, i };
				if(t.leaves[i].cut && gfx::NumPasses(t.leaves[i].look) > 1) t.drawn.insert(t.drawn.begin() + k + 1, edges);
				t.drawn.insert(t.drawn.begin() + k, c);
				break;
			}
}

static bool
JoinCommands(sTick &t, uint32 most)	// false: that was the last one
{
	REVCS_PHASE(CityJoin);
	const uint32 numPages = t.pages.size(), end = Min((uint32)t.commands.size(), gJoining.command + most);
	const std::vector<sEdges> &edges = gJoining.edges;
	const std::vector<float> &pages = gJoining.pages;
	const int32 numTimes = gJoining.numTimes;
	const bool thin = gJoining.thin;
	for(uint32 i = gJoining.command; i < end; i++){
		const sCommand &c = t.commands[i];
		if(c.kind == CLEAR){
			gInsertAt = -1;
			gSlotTurn++;
		}
		if(c.kind == DRAW_KEPT){
			const sKeptUse &use = t.kept[c.index];
			const sKeptModel &m = *use.model;
			if(c.index + 4 < t.kept.size()){	// each of them lies somewhere else
				__builtin_prefetch(&t.kept[c.index + 4].model->page);
				const sKeptDraw *later = t.kept[c.index + 2].model->draws.data();
				__builtin_prefetch(later); __builtin_prefetch((const char*)later + 32);
			}
			for(uint32 k = 0; k < m.draws.size(); k++){
				const sKeptDraw &d = m.draws[k];
				const int32 view = t.sameView[t.places[use.place[d.decal]].view];
				const sEdges *e = &edges[(view * numPages + m.page) * 3];
				int32 time = 0;
				while(time < numTimes && IsOutside(e[time], d.centre, d.half))
					time++;
				if(time == numTimes)
					continue;
				sLeafDraw *leaves = d.leaves ? FindLeaves(t, true, c.index, k) : nil;
				const sItem item = { d.indices, leaves && leaves->cut ? 0 : d.num, m.first, 0, thin && IsSpeck(&pages[(view * numPages + m.page) * 16], d.centre, d.half) };
				AddItem(t, d.look, use.place[d.decal], use.constants[d.decal], view, m.page, d.free, item);
				if(leaves) leaves->joined = gItems.back().joined;
			}
		}else if(c.kind == DRAW_CITY && t.city[c.index].at.page >= 0){
			const sCityDraw &d = t.city[c.index];
			const sPlace &place = t.places[d.place];
			const int32 view = t.sameView[place.view];
			const sEdges *e = &edges[(view * numPages + d.at.page) * 3];
			float centre[3], half[3];
			GetPageBox(centre, half, d.range, place.world, t.views[place.view].offset, t.pages[d.at.page].origin);
			int32 time = 0;
			while(time < numTimes && IsOutside(e[time], centre, half))
				time++;
			if(time == numTimes)
				continue;
			sLeafDraw *leaves = d.leaves ? FindLeaves(t, false, c.index, 0) : nil;
			const sItem item = { d.at.indices + d.range.firstIndex, leaves && leaves->cut ? 0 : d.range.numIndices, d.at.first, 0, thin && IsSpeck(&pages[(view * numPages + d.at.page) * 16], centre, half) };
			AddItem(t, d.look, d.place, d.constants, view, d.at.page, d.range.solid && !d.range.layer, item);
			if(leaves) leaves->joined = gItems.back().joined;
		}else
			t.drawn.push_back(c);
	}
	gJoining.command = end;
	return end < t.commands.size();
}

static void
CountJoined(sTick &t)
{
	REVCS_PHASE(CityJoin);
	uint32 num = 0;
	for(uint32 i = 0; i < t.joined.size(); i++){
		sJoined &j = t.joined[i];
		j.first = num;
		num += j.num;
	}
	// Surfaces that lie in each other show the last one: what is a speck must not change the order in the picture, or they blink when the camera moves
	gJoining.numOfPicture = num;
	for(uint32 i = 0; i < t.joined.size(); i++){
		sJoined &j = t.joined[i];
		const bool own = j.mirror && j.mirror < j.num;
		j.firstOfMirror = own ? num : j.first;
		if(own) num += j.mirror;
		j.num = j.mirror = 0;
	}
	gJoining.num = num;
	if(num)
		gJoining.indices = gfx::RoomForWorldIndices(num);
}

static bool
JoinIndices(sTick &t, uint32 most)	// false: those were the last ones
{
	REVCS_PHASE(CityIndices);
	uint16 *indices = gJoining.indices;
	const uint32 numOfPicture = gJoining.numOfPicture, end = Min((uint32)gItems.size(), gJoining.item + most);
	for(uint32 i = gJoining.item; i < end; i++){
#ifdef __vita__
		if(i + 2 < gItems.size()){	// the next source range often lives on a different model
			__builtin_prefetch(gItems[i + 2].indices);
			__builtin_prefetch((const char*)gItems[i + 2].indices + 32);
		}
#endif
		sJoined &j = t.joined[gItems[i].joined];
		const bool own = j.firstOfMirror >= numOfPicture;
		RebaseCityIndices(&indices[j.first + j.num], gItems[i].indices, gItems[i].num, gItems[i].base);
		j.num += gItems[i].num;
		if(!own && !gItems[i].speck) j.mirror = j.num;
		if(!own || gItems[i].speck) continue;
		RebaseCityIndices(&indices[j.firstOfMirror + j.mirror], gItems[i].indices, gItems[i].num, gItems[i].base);
		j.mirror += gItems[i].num;
	}
	gJoining.item = end;
	return end < gItems.size();
}

uint16*
RebaseCityIndices(uint16 *to, const uint16 *from, uint32 num, uint32 base)
{
	uint32 i = 0;
#if defined(__vita__) && defined(REVCS_TRACE)
	// Both Replay and direct draws append to fresh, halfword-aligned storage.
	const uint16x8_t offset = vdupq_n_u16(base);
	for(; i + 16 <= num; i += 16){	// a line of the cache
		__builtin_prefetch(from + i + 48);
		vst1q_u16(to + i, vaddq_u16(vld1q_u16(from + i), offset));
		vst1q_u16(to + i + 8, vaddq_u16(vld1q_u16(from + i + 8), offset));
	}
	for(; i + 8 <= num; i += 8)
		vst1q_u16(to + i, vaddq_u16(vld1q_u16(from + i), offset));
	if(i + 4 <= num){
		vst1_u16(to + i, vadd_u16(vld1_u16(from + i), vget_low_u16(offset)));
		i += 4;
	}
#else
	const uint64 all = (uint64)base * 0x0001000100010001ull;
	for(; i + 4 <= num; i += 4){
		uint64 four;
		memcpy(&four, from + i, 8);
		four += all;
		memcpy(to + i, &four, 8);
	}
#endif
	for(; i < num; i++)
		to[i] = from[i] + base;
	return to + num;
}

#ifdef REVCS_TRACE
bool IsRecording() { return gRecording; }

bool SkipCityReplaySetup()
{
	if(gRecording || !revcs::trace::enabled(revcs::trace::SkipReplaySetup))
		return false;
	revcs::trace::hit(revcs::trace::SkipReplaySetup);
	return true;
}

bool DirectCityPassEnabled()
{
	return !gRecording && revcs::trace::enabled(revcs::trace::CityMerge) && CityBatching() && gfx::IsSimple();
}

#endif

#if defined(__vita__) && defined(REVCS_TRACE)
static void
StartKeeping(uint32 command)
{
	gfx::FlushMesh();
	if(!gfx::StartKept()) return;
	gKeeping = true;
	gTape.beside = false;
	const uint32 fills = gTape.fills.size();
	const sKeptCommands k = { command, command, fills, fills, -1 };
	gKeeps = k;
	gLastMatrix.picture = gLastBones.picture = 0;	// what it refers to is all its own
}

static void
StopKeeping()	// it goes up to the last unit that was good
{
	if(!gKeeping) return;
	gKeeping = false;
	gKeeps.part = gfx::EndKept();
	if(gKeeps.part >= 0) gTape.parts.push_back(gKeeps);
}

static void
EndUnit(uint32 end)
{
	if(gfx::EndKeptUnit() && !gTape.beside){
		gKeeps.end = end; gKeeps.endFills = gTape.fills.size();
	}else
		StopKeeping();
}

static struct { const sTick *tick; const sPictureViews *views; float a; uint32 next, end; } gFilling;

static void
MakeFills(gfx::Word needs)	// of the part that is sent, up to that number of the tick
{
	const sTick &t = *gFilling.tick;
	const float a = gFilling.a;
	const uint32 end = Min((uint32)needs, gFilling.end);
	for(; gFilling.next < end; gFilling.next++){
		const sFill *f = &gTape.fills[gFilling.next];
		if(gFilling.next + 3 < end && f[3].place >= 0){
			__builtin_prefetch(&t.meshPlaces[f[3].place].world); __builtin_prefetch(&t.meshPlaces[f[3].place].world.at);
			if(f[3].old >= 0){ const cVuMatrix &old = t.before->meshPlaces[f[3].old].world; __builtin_prefetch(&old); __builtin_prefetch(&old.at); }
			__builtin_prefetch(gMemory->at + f[3].at); __builtin_prefetch(gMemory->at + f[3].at + 8);	// where it goes
		}
		float *to = gMemory->at + f->at;
		if(f->place < 0){
			if(a < 1.0f) MixBones(to, &t.before->bones[f->old], &t.bones[f->to], f->num, f->shift, a);
			else memcpy(to, &t.bones[f->to], f->num * 64);
			continue;
		}
		const sMeshPlace &place = t.meshPlaces[f->place];
		if(gLinked) PutModelMatrix(to, t, *gFilling.views, place, a < 1.0f ? f->old : (int32)AS_IT_IS, f->shift, a);
		else memcpy(to, place.toScreen, 64);
	}
}
#endif

enum { ALONE, FIRST_OF_TICK, NEXT_OF_TICK };	// ALONE: by the game's thread, there is no other picture

static void
Replay(sTick &t, float a, int32 which = ALONE)
{
	REVCS_PHASE(ReplayDraw);
	REVCS_TIME(Replay);
	static sPictureViews views;
	cVuMatrix toScreen;
	float limit = 0.0f, factor = 1.0f;
	gPicture++;
	const sLookTurn turn = LookOn(t, a);
	gLinked = !t.cut && (a < 1.0f || turn.Any());
	gHorizonMoves = 0.0f;
	if(turn.alpha != 0.0f && gLinked){
		MixViews(&views, t, a);
		sPose pose;
		GetPose(&pose, views.views[t.camera]);
		GetPointMatrix(&toScreen, &limit, &factor, views.views[t.camera], t.pointViewport);
		gHorizonMoves = -HorizonY(toScreen, pose);
	}
	MixViews(&views, t, a, &turn);
#if defined(REVCS_TRACE) && !defined(REVCS_RELEASE)
	if(t.camera >= 0){
		sPose pose;
		GetPose(&pose, views.views[t.camera]);
		revcs::trace::Look look = { t.surfaces.number, a, { pose.position[0], pose.position[1], pose.position[2] }, { pose.axes.at.x, pose.axes.at.y, pose.axes.at.z }, {} };
		for(int32 i = 0; i < 3; i++)
			look.player[i] = t.cut ? t.player[i] : Mix(t.before->player[i], t.player[i], a);
		revcs::trace::looks(look);
	}
#endif
	if(t.camera >= 0)
		GetPointMatrix(&toScreen, &limit, &factor, views.views[t.camera], t.pointViewport);
	if(gHorizonMoves != 0.0f){
		sPose pose;
		GetPose(&pose, views.views[t.camera]);
		gHorizonMoves += HorizonY(toScreen, pose);
	}
	const bool linked = gLinked;
	const uint32 numPages = t.pages.size();
	StartPictureMemory(t);
	float *pages = RoomInPicture(t.views.size() * numPages * 16);
	// Only non-page city draws still need per-model transforms. Material
	// passes for a model are adjacent. Each has a matrix at another
	// address: DrawLook knows by it what the shader has already.
	float *matrix = nil;
	int32 lastPlace = -1;
	sEdges edges;
	if(!t.joined.empty())
		GetPageMatrices(pages, views, t);
	if(t.joinedIndices)
		gfx::SetWorldIndices(t.joinedIndices);
	gfx::StartPictures();
	const std::vector<sCommand> &commands = t.drawn;
	bool thin = false;	// what is drawn now is the reflection, without what nobody sees there
#if defined(__vita__) && defined(REVCS_TRACE)
	const bool refers = which != ALONE && revcs::trace::enabled(revcs::trace::KeptPackets);
	gfx::KeepPicture(refers ? gMemory->at : nil, refers ? gMemory->size * sizeof(float) : 0, which != NEXT_OF_TICK, refers && !t.single);
	bool sends = false;
	uint32 part = 0;	// the next one that comes
	if(which == NEXT_OF_TICK){
		sends = refers && (gTape.linked || !linked) && gTape.used <= gMemory->size;
		gMemory->used = Max(gMemory->used, gTape.used);
		gFilling.tick = &t; gFilling.views = &views; gFilling.a = a;
	}else{
		gTape.parts.clear(); gTape.fills.clear();
		gTape.linked = linked;
		gfx::KeptNeeds(0);
	}
#endif
	const auto draw = [&](uint32 first, uint32 end, bool keeps){	// keeps: the next pictures can have it as well
#ifdef REVCS_TRACE
		uint32 kindBefore = ~0u;
#endif
#if defined(__vita__) && defined(REVCS_TRACE)
		bool begins = true;	// a unit, see gfx::KeepPicture
#endif
		for(uint32 i = first; i < end; i++){
			const uint32 n = commands[i].index, kind = commands[i].kind;
#if defined(__vita__) && defined(REVCS_TRACE)
			if(sends && part < gTape.parts.size() && gTape.parts[part].from == i){
				const sKeptCommands &k = gTape.parts[part++];
				gfx::FlushMesh();
				REVCS_PHASE_SET(MeshReplay);
				kindBefore = ~0u;
				gFilling.next = k.fills; gFilling.end = k.endFills;
				if(gfx::SendKept(k.part, MakeFills)){
					revcs::trace::hit(revcs::trace::KeptPackets, k.end - i);
					i = k.end - 1;
					continue;
				}
			}
#endif
#ifdef REVCS_TRACE
			// Publish one phase per run of similar draws. Replay's outer scope
			// restores the caller, and nested GPU submissions restore this run.
			if(kind != kindBefore){
				kindBefore = kind;
				switch(kind){
				case DRAW_MESH:   REVCS_PHASE_SET(MeshReplay); break;
				case DRAW_WORLD:  REVCS_PHASE_SET(WorldReplay); break;
				case DRAW_SCREEN: REVCS_PHASE_SET(ScreenReplay); break;
				default:          REVCS_PHASE_SET(ReplayDraw); break;
				}
			}
#endif
#if defined(__vita__) && defined(REVCS_TRACE)
			if(keeps){
				if(!(kind == DRAW_JOINED ? gfx::CanKeep(t.joined[n].look) : kind == DRAW_MESH && gfx::CanKeep(t.meshes[n].state))) StopKeeping();
				else if(!gKeeping && begins) StartKeeping(i);
			}
#endif
			switch(kind){
			case DRAW_JOINED: {
				const sJoined &j = t.joined[n];
				const uint32 num = thin ? j.mirror : j.num;
				if(num == 0) break;
#if defined(__vita__) && defined(REVCS_TRACE)
				if(n + 2 < t.joined.size()) gfx::ReadAhead((&j)[2].look);
#endif
				gfx::DrawLookOfPage(j.look, &pages[(t.sameView[t.places[j.place].view] * numPages + j.page) * 16], t.cityConstants[j.constants].rows, t.pages[j.page].mesh, thin ? j.firstOfMirror : j.first, num);
				break;
			}
			case DRAW_CITY: {
				const sCityDraw &d = t.city[n];
				if(d.place != lastPlace){
					lastPlace = d.place;
					const sPlace &p = t.places[d.place];
					matrix = RoomInPicture(16);
					if(linked) MultiplyScreen(matrix, views.matrices[p.view], p.world);
					else memcpy(matrix, p.toScreen, 64);
					GetEdges(&edges, matrix, p.width, p.height);
				}
				if(IsOutside(edges, d.centre, d.half) || (thin && IsSpeck(matrix, d.centre, d.half))) break;
				if(d.leaves && (d.cut || !thin)){
					float *lifted = RoomInPicture(16);
					gfx::LiftCores(lifted, matrix);
					if(d.cut){
						gfx::DrawCutLeaves(d.look, lifted, t.cityConstants[d.constants].rows, d.leaves, -1);
						break;
					}
					gfx::DrawLeafCores(d.look, lifted, t.cityConstants[d.constants].rows, d.leaves);
				}
				gfx::DrawLook(d.look, matrix, t.cityConstants[d.constants].rows, d.mesh, d.range);
				break;
			}
			case DRAW_LEAVES: case DRAW_LEAF_EDGES: {
				if(thin && !t.leaves[n].cut) break;
				const sLeafDraw &l = t.leaves[n];
				float *at = RoomInPicture(16), *lifted = RoomInPicture(16);
				MultiplyScreen(at, views.matrices[l.view], l.world);
				gfx::LiftCores(lifted, at);
				if(l.cut) gfx::DrawCutLeaves(l.look, lifted, t.cityConstants[l.constants].rows, l.mesh, kind == DRAW_LEAF_EDGES);
				else gfx::DrawLeafCores(l.look, lifted, t.cityConstants[l.constants].rows, l.mesh);
				break;
			}
			case DRAW_MESH: ReplayMesh(t, views, n, a, thin); break;
			case DRAW_WORLD: ReplayWorld(t, views, n, a); break;
			case DRAW_SCREEN: ReplayScreen(t, n, a, toScreen, limit, factor); break;
			case CLEAR: Clear(t.clears[n]); break;
			}
#if defined(__vita__) && defined(REVCS_TRACE)
			if(keeps){
				begins = kind != DRAW_MESH || i + 1 == end || commands[i + 1].kind != DRAW_MESH || t.meshes[commands[i + 1].index].mesh != t.meshes[n].mesh;
				if(gKeeping && begins) EndUnit(i + 1);
			}
#endif
		}
#if defined(__vita__) && defined(REVCS_TRACE)
		StopKeeping();
#endif
	};
#if defined(__vita__) && defined(REVCS_TRACE)
	const bool keeps = which == FIRST_OF_TICK && refers && !t.single;
#else
	const bool keeps = false;
#endif
	uint32 left = commands.size(), next = left;		// what the reflection has had already
	if(gfx::DrawsReflectionAside()){
		left = t.needs.at[0]; next = t.needs.at[1];
		gfx::BeginReflection();
		thin = ThinMirror();
		draw(0, left, false);
		thin = false;
		gfx::EndReflection();
		draw(left + 1, next, false);
		gfx::FlushMesh();
		lastPlace = -1;
	}
	draw(0, left, keeps);
	draw(next, commands.size(), keeps);
	gfx::FlushMesh();
#if defined(__vita__) && defined(REVCS_TRACE)
	if(which != NEXT_OF_TICK) gTape.used = gMemory->used;
	gfx::KeepPicture(nil, 0, false, false);
#endif
}

static void
DestroyOld(std::vector<gfx::Mesh*> &meshes, std::vector<gfx::Texture*> &textures, std::vector<gfx::Surface*> &surfaces)
{
	for(uint32 i = 0; i < meshes.size(); i++) gfx::DestroyMesh(meshes[i]);
	for(uint32 i = 0; i < textures.size(); i++) gfx::DestroyTexture(textures[i]);
	for(uint32 i = 0; i < surfaces.size(); i++) gfx::DestroySurface(surfaces[i]);
	meshes.clear(); textures.clear(); surfaces.clear();
}

static void
ForgetOld()	// the next tick has nothing to do with what was destroyed in this one
{
	static std::vector<gfx::Mesh*> cores;
	CityForgetModels(gOldMeshes.data(), gOldMeshes.size(), [](gfx::Mesh *m){ cores.push_back(m); });
	gOldMeshes.insert(gOldMeshes.end(), cores.begin(), cores.end());
	cores.clear();
	gfx::ForgetLooks(gOldTextures.data(), gOldTextures.size());
	if(!gOldSurfaces.empty()) gfx::ForgetLooks();
}

static int32
TestParts()	// LCS_REPLAY=n with the virtual clock: n pictures for each tick, at 1/n, 2/n ... 1. 1: the same pictures as without this file
{
	static int32 parts = -1;
	if(parts < 0){
		const char *s = getenv(GAME_ENV "REPLAY");
		parts = s ? atoi(s) : 0;
	}
	return parts;
}

bool
ReplaySingle()	// at 30 pictures a second, too, a tick is recorded, and drawn on the other core. Without that one it is drawn as it is worked out
{
#ifdef REVCS_TRACE
	return !SettingHighRate() && revcs::trace::enabled(revcs::trace::SteadyThirty) && (gRealTime ? revcs::draw::active() : TestParts() > 0);
#else
	return false;
#endif
}

void
BeginRecording()
{
	ForgetOld();
	DestroyOld(gOldMeshes, gOldTextures, gOldSurfaces);
	SetTurn(0.0f);
	std::swap(gNew, gOld);
#ifdef REVCS_TRACE
	if(revcs::draw::lent) std::swap(gNew, gSpare);
#endif
	gNew->Clear();
	gNew->look.epoch = 0;
	gNew->look.asked = gNew->look.moves = false;
	gNew->before = gOld;
	gRecording = SettingHighRate() && (gRealTime || TestParts() > 0);
	gSingle = !gRecording && ReplaySingle();
	gRecording |= gSingle;
#ifdef REVCS_TRACE
	gNew->single = gSingle;
#endif
	gfx::StartTick(gRecording);
	if(!gRecording)		// the draws of this tick are done at once
		gfx::StartPictures();
#ifdef REVCS_TRACE
	DirectCityStartTick();
#endif
	CityStartTick();
	gRun.any = gRun.decals = gCutTold = false;
	EndKeptRun();
	DropOldKept();
	gKey = gThing = 0;
	gFrom = -1;
	gMoves = gRadarNext = gTileNext = false;
	gNumWaiting = 0;
	gFlare = 0.0f;
	memset(gProjected, 0, sizeof(gProjected));
	gReplaying = gRecording && (gRealTime || TestParts() > 1);
}

static void
FindNeeds(sTick &t)
{
	gfx::TickNeeds needs;
	for(uint32 i = 0; i < t.drawn.size(); i++){
		const uint32 n = t.drawn[i].index;
		switch(t.drawn[i].kind){
		case DRAW_JOINED: needs.DrawLook(t.joined[n].look); break;
		case DRAW_CITY: needs.DrawLook(t.city[n].look); break;
		case DRAW_MESH: needs.Draw(t.meshes[n].state); break;
		case DRAW_WORLD: {
			const sWorldDraw &d = t.worlds[n];
			uint32 k = 0;
			if(d.state.frame >> 32 == 0xFFFFFF) while(k < d.num && t.points[d.first + k].a == 0) k++;	// the inside of a boat
			needs.Draw(d.state, nil, 0, nil, d.num && k == d.num);
			break;
		}
		case DRAW_SCREEN: {
			const sScreenDraw &d = t.screens[n];
			needs.Draw(d.state, &t.vertices[d.first], d.num, d.indexed ? &t.indices[d.firstIndex] : nil);
			break;
		}
		case CLEAR: needs.Clear(t.clears[n].surface, t.clears[n].depth); break;
		}
	}
	t.needs = needs;
}

enum eStep { LINK, START_JOIN, JOIN_COMMANDS, COUNT_JOINED, JOIN_INDICES, LAST_STEP };	// of CompleteStep

// A bush that one stands in: four layers of leaves over the whole picture, and the card works out each of them. Those that are large on the screen get their solid middles drawn first, see
// leafcores.h. What moves in the wind has its own matrix in each tick and is drawn alone. The rest lies in the pages, its middles have a mesh of their own there, too
enum { LARGE_LEAF = FAKERSL_PICTURE_WIDTH * FAKERSL_PICTURE_HEIGHT / 25 };	// pixels

static bool
IsLargeLeaf(const float *m, const float *centre, const float *half, const sPlace &p, float *least)
{
	sEdges edges;
	GetEdges(&edges, m, p.width, p.height);
	if(IsOutside(edges, centre, half) || !IsLarge(m, centre, half, LARGE_LEAF)) return false;
	// The palms of a whole street are one model with a box of a hundred metres. What counts is the area of their leaves: from the front, as near as the box comes
	const float close = m[3] * centre[0] + m[7] * centre[1] + m[11] * centre[2] + m[15] - fabsf(m[3]) * half[0] - fabsf(m[7]) * half[1] - fabsf(m[11]) * half[2];
	const float ahead = m[3] * m[3] + m[7] * m[7] + m[11] * m[11], x = m[0] * m[3] + m[4] * m[7] + m[8] * m[11], y = m[1] * m[3] + m[5] * m[7] + m[9] * m[11];
	const float width = m[0] * m[0] + m[4] * m[4] + m[8] * m[8] - x * x / ahead, height = m[1] * m[1] + m[5] * m[5] + m[9] * m[9] - y * y / ahead;	// of one unit, at one unit of distance; squares
	*least = close > 0.0f ? LARGE_LEAF * close * close / sqrtf(width * height) : 0.0f;
	return true;
}

static void
AskForLeafCores(sTick &t)
{
	bool searched = false;	// one texture and one plant in a tick, the others have time until the next one
	for(uint32 i = 0; i < t.city.size(); i++){
		sCityDraw &d = t.city[i];
		d.leaves = nil;
		if(!gfx::HasLeafParts(d.look)) continue;
		const float (*rows)[4] = t.cityConstants[d.constants].rows;	// scale, offset
		const sPlace &p = t.places[d.place];
		float centre[3], half[3], least, toScreen[16];	// in units of the game: the models are stored from -1 to 1
		memcpy(toScreen, p.toScreen, sizeof(toScreen));
		for(int32 k = 0; k < 3; k++){
			const float *axis = &p.world.right.x + k * 4, size = Max(sqrtf(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]), 1e-6f);
			centre[k] = ((d.range.low[k] + d.range.high[k]) * 0.5f * rows[0][k] + rows[1][k]) * size;
			half[k] = (d.range.high[k] - d.range.low[k]) * 0.5f * fabsf(rows[0][k]) * size;
			for(int32 j = 0; j < 4; j++) toScreen[k * 4 + j] /= size;
		}
		if(!IsLargeLeaf(toScreen, centre, half, p, &least)) continue;
		d.leaves = CityLeaves(d.mesh, p.world, d.range.firstIndex, d.range.numIndices, d.look, least, &searched, &d.cut);
		if(d.leaves == nil || d.at.page < 0) continue;
		const sLeafDraw leaf = { false, d.cut, i, 0, d.look, d.constants, p.view, -1, d.leaves, p.world };
		t.leaves.push_back(leaf);
	}
	for(uint32 i = 0; i < t.keptLeaves.size(); i++){
		const uint32 index = t.keptLeaves[i];
		const sKeptUse &use = t.kept[index];
		const sKeptModel &m = *use.model;
		for(uint32 k = 0; k < m.draws.size(); k++){
			const sKeptDraw &d = m.draws[k];
			if(!d.leaves) continue;
			const sPlace &p = t.places[use.place[d.decal]];
			const CVuVector &offset = t.views[p.view].offset;
			const float *origin = t.pages[m.page].origin;
			cVuMatrix view, world;
			float toScreen[16];
			GetScreenMatrix(&view, t.views[p.view]);
			world.right = CVuVector(1.0f, 0.0f, 0.0f, 0.0f); world.up = CVuVector(0.0f, 1.0f, 0.0f, 0.0f); world.at = CVuVector(0.0f, 0.0f, 1.0f, 0.0f);
			world.pos = CVuVector(origin[0] + offset.x, origin[1] + offset.y, origin[2] + offset.z, 1.0f);
			MultiplyScreen(toScreen, view, world);
			float least;
			bool cut;
			if(!IsLargeLeaf(toScreen, d.centre, d.half, p, &least)) continue;
			gfx::Mesh *mesh = CityLeaves(m.mesh, m.world, d.indices - m.indices, d.num, d.look, least, &searched, &cut);
			if(mesh == nil) continue;
			sLeafDraw leaf = { true, cut, index, k, d.look, use.constants[d.decal], p.view, -1, mesh, m.world };
			leaf.world.pos.x += offset.x - m.offset.x; leaf.world.pos.y += offset.y - m.offset.y; leaf.world.pos.z += offset.z - m.offset.z;
			t.leaves.push_back(leaf);
		}
	}
}

static void
AskGame(sTick &t)	// what all pictures of the tick have to know and only the game's thread can tell
{
	t.cut = gCutTold || t.camera < 0 || t.before->camera < 0 || IsCut(t.before->views[t.before->camera], t.views[t.camera]);
	t.complete = false;
	t.joinStep = LINK;
	t.pages.resize(CityNumPages());
	for(uint32 i = 0; i < t.pages.size(); i++)
		t.pages[i].mesh = CityPage(i, t.pages[i].origin);
	GetPointViewport(&t.pointViewport);
	GetPictureSurfaces(&t.surfaces);
	AskForLeafCores(t);
}

// The rest of it. The thread that draws does this, too, then the game is with the next tick already. Beside the two ticks it reads what kept models draw (sKeptModel::draws, page, first: see
// WaitForJoin) and the indices of the models of the city (they stay for two ticks when a model goes, see CityPages.cpp), nothing else of the game.
// It is done in steps. While the other thread still draws the tick before, the game's thread has nothing to do but to wait for it, and takes as many of them as it can until then (HandOver)
static bool
CompleteStep(sTick &t, uint32 most)	// a part of a millisecond. most: commands or parts in one. false: only the last one is left, which the thread that draws has to do itself
{
	switch(t.joinStep){
	case LINK: {
		REVCS_PHASE(ReplayLink);
		Link(t);
		t.joinStep = START_JOIN;
		break;
	}
	case START_JOIN:
		GetBoxes(t);
		t.joinStep = StartJoin(t) ? JOIN_COMMANDS : LAST_STEP;
		break;
	case JOIN_COMMANDS:
		if(!JoinCommands(t, most)) t.joinStep = COUNT_JOINED;
		break;
	case COUNT_JOINED:
		CountJoined(t);
		PlaceLeaves(t);
		t.joinStep = gJoining.num ? JOIN_INDICES : LAST_STEP;
		break;
	case JOIN_INDICES:
		if(!JoinIndices(t, most)) t.joinStep = LAST_STEP;
		break;
	default:
		return false;
	}
	return t.joinStep != LAST_STEP;
}

static void
CompleteTick(sTick &t)
{
	while(CompleteStep(t, 0x1000000)) {}
	if(gJoining.num){
		REVCS_PHASE(CityIndices);
		t.joinedIndices = gfx::MakeWorldIndices(gJoining.indices, gJoining.num);
	}
	FindNeeds(t);
	t.complete = true;
}

void
ReplayOnce()
{
	if(gRecording){
		AskGame(*gNew);
		gNew->cut = true;
		CompleteTick(*gNew);
		gfx::StartPicture(true, &gNew->needs);
		Replay(*gNew, 1.0f);
	}
}

static sReplayClock gReplayClock;

// LCS_RATE=1: a line in the log every ten seconds, and one for every stop
static uint32 gNumStops;
static void
Report(double game, double draw, double show, uint32 pictures, double gameWork, double drawWork)	// ...Work: ms without waiting
{
	static double games, draws, shows, longest, start, gameWorks, drawWorks;
	static uint32 numPictures, ticks, drawsBefore, copiesBefore, marksBefore;
	if(!WantsReport())
		return;
	static sStops stopsBefore;
	static double layersBefore;
	const sStops &now1 = gStops, &old = stopsBefore;
	const uint32 draws1 = (gfx::gCounters.draws - drawsBefore) / Max(pictures, (uint32)1);
	const uint32 copies1 = (gfx::gCounters.copies - copiesBefore) / Max(pictures, (uint32)1), marks1 = (gfx::gCounters.marks - marksBefore) / Max(pictures, (uint32)1);
	static float pipelines;
	const float pipelines1 = gfx::PipelineTime();
	const double ms = CYCLES_PER_MS;
	if(gNumStops < 400 && (game > 45.0 * ms || draw / pictures > 35.0 * ms) && start != 0.0){
		gNumStops++;
		PlatformLog("stop: picture %u game %.0f ms: %u reads, waited %.1f (longest read %.1f), sound %.1f, %u models %.1f, %u textures %.1f; %u pictures: drawing %.0f (worked %.0f), %u draws, %.1f layers of sprites, pipelines %.1f, showing %.0f\n", gNumPictures, game / ms, now1.numReads - old.numReads, (now1.disc - old.disc) / 1000.0, now1.longestRead / 1000.0,
			(now1.sound - old.sound) / 1000.0, now1.numModels - old.numModels, (now1.models - old.models) / 1000.0, now1.numTextures - old.numTextures, (now1.textures - old.textures) / 1000.0, pictures, draw / ms, drawWork, draws1, gSpriteLayers - layersBefore, pipelines1 - pipelines, show / ms);
	}
	pipelines = pipelines1;
	layersBefore = gSpriteLayers;
	stopsBefore = gStops;
	gStops.longestRead = 0;
	drawsBefore = gfx::gCounters.draws; copiesBefore = gfx::gCounters.copies; marksBefore = gfx::gCounters.marks;
	const double now = (double)WindowClock(), second = 1000.0 * (double)CYCLES_PER_MS;
	gameWorks += gameWork; drawWorks += drawWork;
	if(ticks % 32 == 0) DeviceLook();
	games += game; draws += draw; shows += show; numPictures += pictures; ticks++;
	longest = Max(longest, game);
	if(start == 0.0 || now - start > 20.0 * second){ start = now; games = draws = shows = longest = gameWorks = drawWorks = 0.0; numPictures = ticks = 0; }
	else if(now - start > 10.0 * second){
		const double seconds = (now - start) / second;
		PlatformLog("rate: %.1f ticks and %.1f pictures a second; ms: game %.2f a tick (longest %.1f), drawing %.2f and showing %.2f a picture, %u draws, %u copies, %u marks in the last\n", ticks / seconds, numPictures / seconds,
			games / ticks / CYCLES_PER_MS, longest / CYCLES_PER_MS, draws / numPictures / CYCLES_PER_MS, shows / numPictures / CYCLES_PER_MS, draws1, copies1, marks1);
		float place[3];
		int hour, weather;
		GamePlace(place, &hour, &weather);
		PlatformLog("work: game %.2f a tick, pictures %.2f each; at %.0f %.0f %.0f, %d o'clock, weather %d; %s\n", gameWorks / ticks, drawWorks / numPictures, place[0], place[1], place[2], hour, weather, DeviceState());
		start = now; games = draws = shows = longest = gameWorks = drawWorks = 0.0; numPictures = ticks = 0;
	}
}

// The player may want fewer pictures than the screen can show (menu, "FRAME RATE")
static void
WaitForWantedRate(double *now)
{
	REVCS_PHASE(Limiter);
	static double due;
	const int rate = GetSetting(SETTING_FRAMERATE);
	const float screen = gfx::GetScreenRate();
	if(rate <= 0 || (screen > 0.0f && rate >= screen - 1.0f))
		return;
	const double period = 1000.0 * (double)CYCLES_PER_MS / rate;
	due += period;
	if(due < *now - period || due > *now + 2.0 * period)	// a stop, or another rate before
		due = *now;
	while(due - *now >= (double)CYCLES_PER_MS){
		WindowSleep((uint64)(due - *now));
		*now = (double)WindowClock();
	}
}

#ifdef REVCS_TRACE
// ----- a thread for the pictures (vita/platform/draw_thread.h): the game goes on with the next tick while this one is shown
static sTickClock gTickClock;
static volatile uint32 gPicturePeriod;	// cycles, measured by the thread
static sShowClock gShown;	// that thread's, as it was when a tick was drawn. Between released() and hand() it belongs to the game's

static double gGameTime;		// cycles, of all ticks that were given away; for the trace

static uint32 Microseconds(double cycles) { return (uint32)(uint64)(cycles * (1000.0 / CYCLES_PER_MS)); }

static bool
FollowScreen(sScreenClock *screen)
{
	unsigned refresh;
	unsigned long long began;
	if(!revcs::draw::refresh(&refresh, &began))
		return false;
	screen->See(began * (CYCLES_PER_MS / 1000.0), refresh);
	return true;
}

static void
ReleaseTick(bool only)	// the game may begin the tick after the next one. only: it had no picture before this one
{
	// It writes over the tick before this one then. The packets of the last picture of that one may refer to it; the card's thread has done them, if this is not the first picture since
#ifdef __vita__
	if(only) gfx::AwaitPictures();
#endif
	revcs::draw::release();
}

// A line for every ten seconds in which the stick turned the camera for one of them
static void
WatchLook(uint32 epoch, double turned, float lag, uint32 refresh, double now)
{
	static sLookWatch watch;
	static double start;
	watch.See(epoch, turned, lag, refresh);
	if(now - start < 10000.0 * (double)CYCLES_PER_MS) return;
	if(watch.turning >= 60)
		PlatformLog("camera: the stick turned it in %u pictures, by %.1f degrees a refresh at most, %u jumps (worst %.1f), held back %.1f at most\n",
			watch.turning, watch.most, watch.jumps, watch.worst, watch.held);
	watch.Begin();
	start = now;
}

// Each picture is made for a certain refresh of the screen (replayclock.h)
static void
ShowInTime(sTick &t)
{
	enum { NUM_LAST = 8 };
	static sShowClock clock;
	static struct { uint32 picture, time, kind, look; double turned; float lag; } begun[NUM_LAST];	// microseconds. look: the epoch of its camera, which the stick had turned so far
	static double showing;	// how long the end of a picture takes
	FollowScreen(&clock.screen);
	clock.single = t.single;
	// The first picture of a tick takes this thread more than a refresh, the others half of one. So it has to begin while the card still has
	// the last two: it waited for the card with the first of them until 0.33, 12 to 18 ms, and was late for the next tick
	clock.deep = !t.single && revcs::trace::enabled(revcs::trace::DrawAhead);
	if(clock.deep) revcs::trace::hit(revcs::trace::DrawAhead);
	revcs::draw::ahead = clock.deep ? 2 : 1;
	clock.nimble = revcs::trace::enabled(revcs::trace::NimbleClock);
	if(clock.nimble) revcs::trace::hit(revcs::trace::NimbleClock);
	clock.roomy = clock.deep && revcs::trace::enabled(revcs::trace::RoomyTicks);
	const uint32 rooms = clock.numRooms;
	double now = (double)WindowClock();
	clock.Tick(now, t.length, t.lost);
	if(clock.numRooms != rooms) revcs::trace::hit(revcs::trace::RoomyTicks);
	bool last;
	do{
		revcs::draw::Seen seen;
		uint32 number = revcs::draw::aim(0) - 1;	// of the last one
		while(revcs::draw::seen(&seen)){
			const uint32 of = seen.picture % NUM_LAST;
			if(begun[of].picture != seen.picture)
				continue;
			WatchLook(begun[of].look, begun[of].turned, begun[of].lag, seen.refresh, now);
			clock.Took((seen.ready - begun[of].time) * (CYCLES_PER_MS / 1000.0), begun[of].kind, seen.waited, seen.refresh, number - seen.picture);
		}
		const uint32 kind = t.numPictures == 0 ? sShowClock::FIRST : sShowClock::OTHER;
		const double from = clock.Picture(now, kind);
		while(now < from){
			REVCS_PHASE(Limiter);
			WindowSleep((uint64)(from - now));
			now = (double)WindowClock();
		}
		number = revcs::draw::aim(clock.refresh);
		begun[number % NUM_LAST].picture = number;
		begun[number % NUM_LAST].time = Microseconds(from);
		begun[number % NUM_LAST].kind = kind;
		revcs::trace::shows(Microseconds(t.from + clock.fraction * t.step), Microseconds(t.begun), Microseconds(clock.lead));
		gfx::StartPicture(t.numPictures == 0, &t.needs);
		Replay(t, clock.fraction, t.numPictures == 0 ? FIRST_OF_TICK : NEXT_OF_TICK);
		begun[number % NUM_LAST].look = gLooking.epoch;
		begun[number % NUM_LAST].turned = gLooking.state.beta - gLooking.lag.beta;
		begun[number % NUM_LAST].lag = gLooking.lag.beta;
		const double drawn = (double)WindowClock();
		last = clock.IsLast(drawn + showing);
		if(last){
			gShown = clock;
			TellLook();
			ReleaseTick(t.numPictures == 0);
		}
		ShowPicture(t.surfaces);
		now = (double)WindowClock();
		const double took = now - drawn - revcs::draw::waited * (CYCLES_PER_MS / 1000.0);
		showing += (took - showing) / 16.0;
		clock.Drew(drawn - from + took, kind);
		t.drawing += drawn - from;
		t.showing += now - drawn;
		t.numPictures++;
	}while(!last);
	clock.Ticked(t.numPictures);
}

static void
EndTick(sTick &t)
{
	DestroyOld(t.oldMeshes, t.oldTextures, t.oldSurfaces);
#ifdef __vita__
	gfx::KeepPicture(nil, 0, true, false);
#endif
}

static void
DrawTick(void *data)	// on that thread
{
	sTick &t = *(sTick*)data;
	if(!t.complete){
		revcs::trace::hit(revcs::trace::LateJoin);
		CompleteTick(t);
	}
	revcs::draw::prepare();		// the kept models may change
	t.numPictures = 0;
	t.drawing = t.showing = 0.0;
	if(!gRealTime){
		const int32 parts = t.single ? 1 : TestParts();
		for(int32 i = 1; i <= parts; i++){
			gfx::StartPicture(i == 1, &t.needs);
			Replay(t, (float)i / parts, i == 1 ? FIRST_OF_TICK : NEXT_OF_TICK);
			if(i == parts){
				TellLook();
				ReleaseTick(parts == 1);
			}
			ShowPicture(t.surfaces, i < parts ? i : -1);
		}
		EndTick(t);
		return;
	}
	if(t.timed){
		ShowInTime(t);
		EndTick(t);
		return;
	}
	static sPictureClock clock;	// until 0.24
	revcs::draw::ahead = 1;
	double now = (double)WindowClock();
	clock.Begin(now, t.start, t.length);
	bool more;
	do{
		const double from = now;
		const float fraction = t.single ? 1.0f : clock.Fraction();
		revcs::trace::shows(Microseconds(t.from + fraction * t.step), Microseconds(t.begun));
		gfx::StartPicture(t.numPictures == 0, &t.needs);
		Replay(t, fraction, t.numPictures == 0 ? FIRST_OF_TICK : NEXT_OF_TICK);
		const bool last = t.single || clock.IsLast();
		if(last){
			TellLook();
			ReleaseTick(t.numPictures == 0);
		}
		const double drawn = (double)WindowClock();
		ShowPicture(t.surfaces);
		now = (double)WindowClock();
		t.drawing += drawn - from;
		t.showing += now - drawn;
		t.numPictures++;
		const uint64 sleep = clock.SleepCycles(now);
		if(sleep){
			REVCS_PHASE(Limiter);
			WindowSleep(sleep);
			now = (double)WindowClock();
		}
		WaitForWantedRate(&now);
		more = clock.Picture(now) && !last;
		gPicturePeriod = (uint32)clock.period;
	}while(more);
	EndTick(t);
}

static bool
IsTimed(bool single)	// does each picture have its refresh? Not when the player wants fewer than there are, other than one for each tick
{
	const int rate = GetSetting(SETTING_FRAMERATE);
	unsigned refresh;
	unsigned long long began;
	return revcs::trace::enabled(revcs::trace::Pacing) && (single || rate <= 0 || rate >= 59) && revcs::draw::refresh(&refresh, &began);
}

static void
ShareJoin(sTick &t)	// until the other thread is through with the tick before there is time to put this one together. Called before it gets it
{
	if(t.complete || !revcs::trace::enabled(revcs::trace::SharedJoin))
		return;
	while(!revcs::draw::prepared(1000))	// it does the same for the one before, with the same lists
		PlatformSpend(0);
	while(!revcs::draw::released(0)){
		revcs::trace::hit(revcs::trace::SharedJoin);
		const bool more = CompleteStep(t, 64);
		PlatformSpend(0);	// sound, disc and vertical blank go on
		if(!more)
			break;
	}
}

static void
HandOver()
{
	sTick &t = *gNew;
	ForgetOld();
	t.oldMeshes.swap(gOldMeshes);
	t.oldTextures.swap(gOldTextures);
	t.oldSurfaces.swap(gOldSurfaces);
	if(!gRealTime){
		do
			WaitForVBlank();
		while((uint32)gDisplayList.m_vblanks < 2);
		ShareJoin(t);
		while(!revcs::draw::released(10000)) {}
		revcs::draw::hand(DrawTick, &t);
		return;
	}
#if defined(REVCS_TRACE) && !defined(REVCS_RELEASE)
	int hour, weather;
	GamePlace(t.player, &hour, &weather);
#endif
	static double begun;
	static sShowClock shown;
	static bool timed;	// the last one was
	const double ready = (double)WindowClock();
	t.timed = IsTimed(t.single);
	if(t.timed != timed)
		gTickClock.Stop();
	timed = t.timed;
	const bool running = gTickClock.running;
	if(t.timed){
		revcs::trace::hit(revcs::trace::Pacing);
		gTickClock.Done(ready);
		t.length = gTickClock.length;
	}else
		gTickClock.Ready(ready, &t.start, &t.length);
	t.begun = running ? begun : ready;
	t.from = gGameTime;
	t.step = gTickClock.step;
	gGameTime += t.step;
	double handing = (double)WindowClock() - ready;	// all but the waiting
	ShareJoin(t);
	double now = (double)WindowClock();
	{
		REVCS_PHASE(Limiter);
		PlatformSpend(0);	// sound, disc and vertical blank go on
		handing += (double)WindowClock() - now;
		while(!revcs::draw::released(2000))
			PlatformSpend(0);
	}
	now = (double)WindowClock();
	gLookTaken = gLookShown;	// the thread waits
	const double work = (ready - begun) / CYCLES_PER_MS;
	if(running && gSpare->numPictures)	// that one is finished: the thread has begun another one since
		Report(ready - begun, gSpare->drawing, gSpare->showing, gSpare->numPictures, work, gSpare->drawing / CYCLES_PER_MS);
	if(t.timed){
		FollowScreen(&gShown.screen);
		shown = gShown;
		gTickClock.Give((double)WindowClock(), shown);
		t.lost = gTickClock.lost;
	}
	revcs::draw::hand(DrawTick, &t);
	begun = (double)WindowClock();
	if(t.timed && revcs::trace::enabled(revcs::trace::RoomyTicks)) gTickClock.Handed(handing + begun - now);
	else gTickClock.handing = 0.0;
	const double begin = t.timed ? gTickClock.BeginLate() : gTickClock.Begin();
	if(begun < begin){
		REVCS_PHASE(Limiter);
		do{
			WindowSleep((uint64)Min(begin - begun, 2.0 * CYCLES_PER_MS));
			PlatformSpend(0);
			begun = (double)WindowClock();
		}while(begun < begin);
	}
	if(t.timed) gTickClock.Next(begun, shown);
	else gTickClock.Next(begun, gPicturePeriod);
}
#endif

bool
ReplayTick()
{
	REVCS_PHASE(ReplayLink);
	extern double gCityMark[3];
	gCityMark[0] = ThreadTime();
	if(!gRecording || gNew->camera < 0){
		gReplayClock.Stop();
#ifdef REVCS_TRACE
		gTickClock.Stop();
		revcs::draw::own();
#endif
		return false;
	}
	{
		REVCS_TIME(Link);
		AskGame(*gNew);
#ifdef REVCS_TRACE
		if(!(revcs::draw::active() && revcs::trace::enabled(revcs::trace::LateJoin)))
#endif
		CompleteTick(*gNew);
	}
	{
		REVCS_PHASE(SectorPrep);
		PrepareNextSector();
	}
	gCityMark[1] = ThreadTime();
#ifdef REVCS_TRACE
	if(revcs::draw::active()){
		gReplayClock.Stop();
		HandOver();
		gCityMark[2] = ThreadTime();
		return true;
	}
	gTickClock.Stop();
	revcs::draw::own();
#endif
	if(!gRealTime){
		do
			WaitForVBlank();
		while((uint32)gDisplayList.m_vblanks < 2);
		const int32 parts = gSingle ? 1 : TestParts();
		for(int32 i = 1; i <= parts; i++){
			gfx::StartPicture(i == 1, &gNew->needs);
			Replay(*gNew, (float)i / parts);
			ShowPicture(gNew->surfaces, i < parts ? i : -1);
		}
		gCityMark[2] = ThreadTime();
		return true;
	}
	double now = (double)WindowClock();
	static double lastEnd;
	const double game = now - lastEnd;
	static double lastWork;
	const double work = ThreadTime(), gameWork = work - lastWork;
	double draw = 0.0, show = 0.0;
	uint32 pictures = 0;
	gReplayClock.Begin(now, CTimer::IsFrameRateFixEnabled());
	bool more;
	do{
		const double from = (double)WindowClock();
#ifdef REVCS_TRACE
		revcs::trace::shows(Microseconds(gGameTime + gReplayClock.Fraction() * gReplayClock.length), Microseconds(lastEnd));
#endif
		gfx::StartPicture(pictures == 0, &gNew->needs);
		Replay(*gNew, gReplayClock.Fraction());
		const double drawn = (double)WindowClock();
		ShowPicture(gNew->surfaces);
		now = (double)WindowClock();
		draw += drawn - from;
		show += now - drawn;
		pictures++;
		const uint64 sleep = gReplayClock.SleepCycles(now);
		if(sleep){
			REVCS_PHASE(Limiter);
			WindowSleep(sleep);
			now = (double)WindowClock();
		}
		WaitForWantedRate(&now);
		more = gReplayClock.Picture(now);
		PlatformSpend(0);	// sound, disc and vertical blank go on
	}while(more);
#ifdef REVCS_TRACE
	gGameTime += gReplayClock.length;
#endif
	TellLook();
	gLookTaken = gLookShown;
	lastEnd = (double)WindowClock();
	gCityMark[2] = ThreadTime();
	lastWork = ThreadTime();
	Report(game, draw, show, pictures, gameWork, lastWork - work);
	return true;
}

void
ReplayFrameTime(uint32 *cycles)	// CTimer::Update: a tick counts as long as its pictures are shown, not as long as it happened to take
{
	gReplayClock.FrameTime(cycles);
#ifdef REVCS_TRACE
	gTickClock.FrameTime(cycles);
#endif
}
