// CityPages.cpp : the city in one system of coordinates. The game draws it in small pieces, each model with its own matrix, many of them with less than sixteen triangles: a slow
// processor spends its time with the number of draws. So the vertices of a model at its place are worked out once and lie in a page with those of its neighbours, and Replay.cpp can
// draw all pieces that look the same at once: it only writes their indices one after the other. 16 bits are enough for the indices, a page is a buffer that never moves.
#include "vumath.h"
#include "rsl.h"
#include "replay.h"
#include "worldbuild.h"
#include "../rw/leafcores.h"
#include "skel.h"
#include "../skel/phase.h"
int32 CitySector();	// WorldModels.cpp
#include <vector>
#include <algorithm>
#include <unordered_map>
#include <stdlib.h>
#include <string.h>
#include <math.h>

enum { PAGE_VERTICES = 0xFFFF, MAX_PAGES = 6, VERTICES_PER_TICK = 6000, WAIT = 8, UNUSED = 15 };	// WAIT: ticks until the card has drawn the last picture with them

struct sLeaves { uint32 first, num, texture; gfx::Mesh *mesh; float area; bool known, dense, bushy, cut; gfx::LeafCut *making; };	// texture: hash of what is known of it. known: with this texture the mesh was made, or there is none
struct sCityModel { std::vector<gfx::PlainVertex> vertices; std::vector<uint16> indices; bool layersKnown, hasLayers; std::vector<sLeaves> leaves; };
struct sHole { uint32 first, num, tick; };	// free from this tick on
struct sPage { gfx::Mesh *mesh; float origin[3]; std::vector<sHole> holes; };
struct sAtPlace { gfx::Mesh *mesh; cVuMatrix world; float offset[3]; int32 page; uint32 first, num, tick, seen, slot, prepared;
#ifdef REVCS_TRACE
	uint32 requested;
#endif
};	// page -1: not yet, slot only with a page

static std::unordered_map<gfx::Mesh*, sCityModel> gModels;
static std::unordered_map<uint64, sAtPlace> gAtPlaces;
static std::vector<sPage> gPages;
static std::vector<uint32> gSlots, gFreeSlots;	// a number for each model in a page, another one when it has left: Replay.cpp keeps what it worked out from it
static uint32 gVersion;	// how many have left
static uint32 gPrepared = 2;	// what was made ready for this sector and for the one before stays, though nobody has drawn it yet
static double gStartMs, gRoomMs;	// LCS_CITY=1
uint32 gCityKept;
double gCityMark[3];
double gCityKeptMs;
#ifdef REVCS_TRACE
static bool gDirectPositions;
static std::vector<uint64> gDirectRequests;
static sAtPlace *gDirectLastPlace;
static void PrepareDirectCity();
#endif
static uint32 gTick, gLeft;	// gLeft: vertices that may still be worked out in this tick

void
CityKeepModel(gfx::Mesh *mesh, sBuiltModel *built)	// takes its vertices and indices
{
	sCityModel &m = gModels[mesh];
	m.vertices.swap(built->vertices);
	m.indices.swap(built->indices);
	m.layersKnown = !built->layers.empty();
	m.hasLayers = built->hasLayers;
#ifdef REVCS_TRACE
	m.hasLayers |= built->hasDecal;
#endif
	for(uint32 i = 1; i < built->layers.size(); i++)
		mesh->inst[i].program = built->layers[i];	// see gfx::Range
}

static void
Leave(sAtPlace *p, uint32 wait)
{
#ifdef REVCS_TRACE
	if(gDirectLastPlace == p) gDirectLastPlace = nil;
#endif
	if(p->page >= 0){
		gVersion++;
		sHole hole = { p->first, p->num, gTick + wait };
		gPages[p->page].holes.push_back(hole);
		gSlots[p->slot]++;
		gFreeSlots.push_back(p->slot);
	}
	p->page = -1;
}

// The indices of models that have gone, for two ticks: the thread that draws may not have joined the last one yet (CompleteTick in Replay.cpp)
static std::vector<std::vector<uint16> > gGoneIndices[2];

void
CityForgetModels(gfx::Mesh *const *meshes, uint32 num, void (*destroy)(gfx::Mesh*))
{
	static std::vector<gfx::Mesh*> gone;
	gone.clear();
	for(uint32 i = 0; i < num; i++){
		std::unordered_map<gfx::Mesh*, sCityModel>::iterator model = gModels.find(meshes[i]);
		if(model == gModels.end())
			continue;
		gGoneIndices[0].push_back(std::vector<uint16>());
		gGoneIndices[0].back().swap(model->second.indices);
		for(uint32 k = 0; k < model->second.leaves.size(); k++){
			if(model->second.leaves[k].mesh) destroy(model->second.leaves[k].mesh);
			if(model->second.leaves[k].making) gfx::ForgetCutLeaves(model->second.leaves[k].making);
		}
		gModels.erase(model);
		gone.push_back(meshes[i]);
	}
	if(gone.empty())
		return;
	std::sort(gone.begin(), gone.end());
	for(std::unordered_map<uint64, sAtPlace>::iterator it = gAtPlaces.begin(); it != gAtPlaces.end(); )
		if(std::binary_search(gone.begin(), gone.end(), it->second.mesh)){
			Leave(&it->second, WAIT);
			it = gAtPlaces.erase(it);
		}else
			++it;
}

// Dense: from one layer of leaves behind the other on. Bushes of the city have 1.2 to 2.2, palms 0.1 to 0.6. Flat things (signs, lines on the road) may lie on something: they stay as they are.
// Everything that grows has 0.54 to 0.64 there
static const float DENSE = 1.0f, FLAT = 0.75f;

gfx::Mesh *
CityLeaves(gfx::Mesh *mesh, const cVuMatrix &world, uint32 first, uint32 num, int32 look, float least, bool *searched, bool *cut)
{
	std::unordered_map<gfx::Mesh*, sCityModel>::iterator model = gModels.find(mesh);
	if(model == gModels.end())
		return nil;
	sCityModel &m = model->second;
	sLeaves *l = nil;
	for(uint32 i = 0; i < m.leaves.size() && l == nil; i++)
		if(m.leaves[i].first == first && m.leaves[i].num == num)
			l = &m.leaves[i];
	const float scale[3] = { world.right.x * world.right.x + world.right.y * world.right.y + world.right.z * world.right.z,
		world.up.x * world.up.x + world.up.y * world.up.y + world.up.z * world.up.z, world.at.x * world.at.x + world.at.y * world.at.y + world.at.z * world.at.z };
	if(l == nil){
		if(m.leaves.size() >= 16 || first + num > m.indices.size())	// more: its parts are joined in another way each time
			return nil;
		const gfx::LeafShape shape = gfx::MeasureLeaves(&m.vertices[0], &m.indices[first], num, scale);
		const sLeaves one = { first, num, 0, nil, shape.area, false, shape.layers >= DENSE, shape.flat < FLAT, false, nil };
		m.leaves.push_back(one);
		l = &m.leaves.back();
	}
	if(l->area < least)
		return nil;
	const bool dense = l->dense || !gfx::CutLeavesWanted();
	if(!dense && !l->bushy)
		return nil;
	gfx::LeafParts parts;
	if(!gfx::GetLeafParts(look, dense, searched, &parts))
		return nil;
	sLeaves *begun = nil;
	for(uint32 i = 0; i < m.leaves.size(); i++){	// the same with another texture
		sLeaves &k = m.leaves[i];
		if(k.first != first || k.num != num || k.texture != parts.hash || k.cut != !dense) continue;
		if(k.known){
			*cut = k.cut;
			return k.mesh;
		}
		if(k.making) begun = &k;
	}
	if(*searched)	// for a whole street of palms there are two milliseconds of this thread in a tick. It was all of a plant and its texture at once until 0.53, up to 19: the tick was late, and a picture stood twice
		return nil;
	if(begun) l = begun;
	else if(l->known || l->making){
		if(m.leaves.size() >= 16)
			return nil;
		sLeaves other = *l;
		other.known = false; other.making = nil; other.mesh = nil;
		m.leaves.push_back(other);
		l = &m.leaves.back();
	}
	*searched = true;
	l->texture = parts.hash; l->cut = !dense;
	if(dense) l->mesh = gfx::MakeLeafCores(*parts.cores, parts.repeatU, parts.repeatV, &m.vertices[0], &m.indices[first], num);
	else{
		if(l->making == nil) l->making = gfx::BeginCutLeaves(scale);
		if(!gfx::CutMoreLeaves(l->making, &l->mesh, parts, &m.vertices[0], &m.indices[first], num))
			return nil;
		gfx::ForgetCutLeaves(l->making);
		l->making = nil;
	}
	l->known = true;
	*cut = l->cut;
	return l->mesh;
}

static bool IsBefore(const sHole &a, const sHole &b) { return a.first < b.first; }

void
CityStartTick()
{
#ifdef REVCS_TRACE
	gDirectLastPlace = nil;
#endif
	static const bool log = getenv(GAME_ENV "CITY") != nil;
	if(log){
		static uint32 version;
		uint32 numHoles = 0;
		for(uint32 i = 0; i < gPages.size(); i++) numHoles += gPages[i].holes.size();
		static double before;
		static sStops old;
		static uint32 draws;
		const double now = ThreadTime();
		PlatformLog("city: tick %u, %u left, start %.3f ms, room %.3f ms, %u kept again %.3f ms, %u places %u holes, all %.3f ms, %u vertices; draw calls worked out %.3f, linked %.3f, drawn %.3f, game %.3f; %u reads %.3f, sound %.3f, %u models %.3f, %u textures %.3f; %u draws, sector %d %d\n", gTick, gVersion - version, gStartMs, gRoomMs, gCityKept, gCityKeptMs, (uint32)gAtPlaces.size(), numHoles, now - before, VERTICES_PER_TICK - gLeft, gCityMark[0] - before, gCityMark[1] - gCityMark[0], gCityMark[2] - gCityMark[1], now - gCityMark[2],
			gStops.numReads - old.numReads, (gStops.disc - old.disc) / 1000.0, (gStops.sound - old.sound) / 1000.0, gStops.numModels - old.numModels, (gStops.models - old.models) / 1000.0, gStops.numTextures - old.numTextures, (gStops.textures - old.textures) / 1000.0, gfx::gCounters.draws - draws, CitySector() >> 8, CitySector() & 255);
		draws = gfx::gCounters.draws;
		old = gStops;
		before = now;
		version = gVersion; gRoomMs = gCityKeptMs = 0.0; gCityKept = 0;
	}
	const double from = log ? ThreadTime() : 0.0;
	gTick++;
	gGoneIndices[1].swap(gGoneIndices[0]);
	gGoneIndices[0].clear();
	gLeft = VERTICES_PER_TICK;
	if(gTick % 64 == 0)	// what moves leaves an entry for each of its matrices
		for(std::unordered_map<uint64, sAtPlace>::iterator it = gAtPlaces.begin(); it != gAtPlaces.end(); )
			if(it->second.page < 0 && gTick - it->second.tick > 2)
				it = gAtPlaces.erase(it);
			else
				++it;
	static uint32 version;
	static uint32 until;	// some of the holes are not free before that
	if(version != gVersion)
		until = gTick + WAIT + 1;
	version = gVersion;
	for(uint32 i = 0; i < gPages.size() && gTick <= until; i++){	// holes side by side become one
		std::vector<sHole> &h = gPages[i].holes;
		std::sort(h.begin(), h.end(), IsBefore);
		uint32 num = 0;
		for(uint32 k = 0; k < h.size(); k++)
			if(num && h[num - 1].tick <= gTick && h[k].tick <= gTick && h[num - 1].first + h[num - 1].num == h[k].first)
				h[num - 1].num += h[k].num;
			else
				h[num++] = h[k];
		h.resize(num, h.empty() ? sHole() : h[0]);
	}
	#ifdef REVCS_TRACE
	const bool direct = DirectCityPassEnabled();
	if(gDirectPositions != direct){
		gDirectPositions = direct;
		gDirectRequests.clear();
		// Pages live across a frame-rate change. Retire the old slots (including
		// retained replay models) and let already submitted GPU work finish.
		for(auto &entry : gAtPlaces) Leave(&entry.second, WAIT);
	}
	if(gDirectPositions) PrepareDirectCity();
#endif
	if(log) gStartMs = ThreadTime() - from;
}

static bool
FindHole(sAtPlace *p, uint32 num)
{
	for(uint32 i = 0; i < gPages.size(); i++){
		std::vector<sHole> &holes = gPages[i].holes;
		for(uint32 k = 0; k < holes.size(); k++){
			if(holes[k].tick > gTick || holes[k].num < num)
				continue;
			p->page = i; p->first = holes[k].first; p->num = num;
			holes[k].first += num;
			holes[k].num -= num;
			if(holes[k].num == 0){
				holes[k] = holes.back();
				holes.pop_back();
			}
			return true;
		}
	}
	return false;
}

static bool
MakeRoom(sAtPlace *p, uint32 num)
{
	if(FindHole(p, num))
		return true;
	static const uint32 most = getenv(GAME_ENV "PAGES") ? atoi(getenv(GAME_ENV "PAGES")) : MAX_PAGES;	// fewer, to test
	if(gPages.size() < most){
		sPage page;
		page.mesh = gfx::CreateWorldPage(PAGE_VERTICES);
		for(int32 i = 0; i < 3; i++)
			page.origin[i] = floorf((&p->world.pos.x)[i] - p->offset[i]);	// the first one is as good as any
		sHole all = { 0, PAGE_VERTICES, 0 };
		page.holes.push_back(all);
		gPages.push_back(page);
		return FindHole(p, num);
	}
	static uint32 tried;
	if(tried == gTick)	// once in a tick is enough
		return false;
	tried = gTick;
	const double from = ThreadTime();
	uint32 left = 0;	// free when nobody has drawn them for long
	for(std::unordered_map<uint64, sAtPlace>::iterator it = gAtPlaces.begin(); it != gAtPlaces.end(); )
		if(&it->second != p && gTick - it->second.tick > UNUSED && it->second.prepared + 1 < gPrepared){	// p itself: was here long ago, comes back now
			left += it->second.page >= 0;
			Leave(&it->second, 0);
			it = gAtPlaces.erase(it);
		}else
			++it;
	const bool found = FindHole(p, num);
	gRoomMs += ThreadTime() - from;
	if(left || !found)
		DebugPrintf("CITY PAGES FULL: %u models left, %s\n", left, found ? "room" : "no room");
	return found;
}

static void
WorkOut(const sAtPlace &p, const sCityModel &m)
{
	static std::vector<gfx::WorldVertex> all;
	all.resize(m.vertices.size());
	const sPage &page = gPages[p.page];
	const float *w = &p.world.right.x;
	float at[3];
	for(int32 i = 0; i < 3; i++)
		at[i] = w[12 + i] - p.offset[i] - page.origin[i];
	float scale = 1.0f / 32768.0f, offset = 0.0f;
#ifdef REVCS_TRACE
	// Direct strip batches must match the native vertex shader, including
	// SetPositionRange(1,1,1)'s half-step signed-short offset.
	if(gDirectPositions){
		scale = 2.0f / 65535.0f;
		offset = scale * 32768.0f - 1.0f;
	}
#endif
	for(uint32 i = 0; i < all.size(); i++){
		const gfx::PlainVertex &v = m.vertices[i];
		const float x = v.v.position[0] * scale + offset, y = v.v.position[1] * scale + offset, z = v.v.position[2] * scale + offset;
		for(int32 k = 0; k < 3; k++)
			all[i].position[k] = w[k] * x + w[4 + k] * y + w[8 + k] * z + at[k];
		all[i].uv[0] = v.uv[0]; all[i].uv[1] = v.uv[1];
		memcpy(all[i].colour, v.v.colour, 4);
	}
	gfx::SetWorldVertices(page.mesh, p.first, &all[0], all.size());
}

// Which parts of the model may not be drawn in another order? The parts of this tick do not know it yet
static void
FindModelLayers(gfx::Mesh *mesh, sCityModel *m)
{
	std::vector<gfx::Part> parts(mesh->numMeshes);
	for(uint32 i = 0; i < parts.size(); i++){
		parts[i].firstIndex = mesh->inst[i].offset / 2;
		parts[i].numIndices = mesh->inst[i].numIndex;
		parts[i].group = mesh->inst[i].minVert;
	}
	std::vector<uint8> layers;
	m->hasLayers |= FindLayers(&layers, parts.data(), parts.size(), m->vertices.data(), m->indices.data(), m->indices.size(), GameBuildSpace());
	for(uint32 i = 1; i < parts.size(); i++)
		mesh->inst[i].program = layers[i];	// see gfx::Range
	m->layersKnown = true;
}

static void
SetPlace(sAtPlace *p, gfx::Mesh *mesh, const cVuMatrix &world, const CVuVector &offset)
{
#ifdef REVCS_TRACE
	p->requested = gTick - 1;
#endif
	p->mesh = mesh; p->world = world;
	memcpy(p->offset, &offset.x, 12);
	p->page = -1; p->first = p->num = p->slot = p->prepared = 0; p->tick = gTick; p->seen = 0;
}

// Two sectors that lie side by side have the same houses, each with matrices around its own middle: they are the same place, or everything would be worked out again when the game
// changes to the other sector. nil: something else is there in this tick
static uint64
PlaceKey(gfx::Mesh *mesh, const cVuMatrix &world, const CVuVector &offset)
{
	const float *w = &world.right.x, *o = &offset.x;
	uint32 words[12];
	for(int32 i = 0; i < 3; i++){
		memcpy(words + i * 3, w + i * 4, 12);
		words[9 + i] = (int32)floorf((w[12 + i] - o[i]) * 64.0f);
	}
	uint64 key = (uintptr)mesh;
	for(int32 i = 0; i < 12; i += 2){
		key = (key ^ ((uint64)words[i] << 32 | words[i + 1])) * 0x9E3779B97F4A7C15ull;
		key ^= key >> 29;
	}
	return key;
}

static bool
IsThatPlace(const sAtPlace &p, gfx::Mesh *mesh, const cVuMatrix &world, const CVuVector &offset)
{
	const float *w = &world.right.x, *o = &offset.x, *v = &p.world.right.x;
	bool same = p.mesh == mesh;
	for(int32 i = 0; i < 3; i++)
		same = same && memcmp(v + i * 4, w + i * 4, 12) == 0 && fabsf((v[12 + i] - p.offset[i]) - (w[12 + i] - o[i])) < 0.001f;
	return same;
}

static sAtPlace *
FindPlace(gfx::Mesh *mesh, const cVuMatrix &world, const CVuVector &offset, uint64 *foundKey = nil)
{
	const uint64 key = PlaceKey(mesh, world, offset);
	if(foundKey) *foundKey = key;
	std::unordered_map<uint64, sAtPlace>::iterator it = gAtPlaces.find(key);
	if(it == gAtPlaces.end()){
		sAtPlace p;
		SetPlace(&p, mesh, world, offset);
		it = gAtPlaces.insert(std::make_pair(key, p)).first;
	}
	sAtPlace &p = it->second;
	if(!IsThatPlace(p, mesh, world, offset)){	// something that has moved a little
		if(p.tick == gTick)
			return nil;
		Leave(&p, WAIT);
		SetPlace(&p, mesh, world, offset);
	}
	return &p;
}

static bool
PutInPage(sAtPlace *p, const sCityModel &m)
{
	const uint32 num = m.vertices.size();
	if(!MakeRoom(p, num))
		return false;
	gLeft -= Min(gLeft, num);
	if(gFreeSlots.empty()){
		gFreeSlots.push_back(gSlots.size());
		gSlots.push_back(0);
	}
	p->slot = gFreeSlots.back();
	gFreeSlots.pop_back();
	WorkOut(*p, m);
	return true;
}

#ifdef REVCS_TRACE
// Upload before the first draw of the new frame. Updating a page after each
// draw would make vitaGL retire and copy its entire VBO repeatedly.
static void PrepareDirectCity()
{
	if(gDirectRequests.empty()) return;
	REVCS_PHASE(DirectCityPrep);
	for(uint64 key : gDirectRequests){
		auto place = gAtPlaces.find(key);
		if(place == gAtPlaces.end() || place->second.page >= 0) continue;
		sAtPlace &p = place->second;
		auto model = gModels.find(p.mesh);
		if(model == gModels.end()) continue;
		sCityModel &m = model->second;
		if(m.vertices.size() > gLeft && gLeft < VERTICES_PER_TICK) continue;
		if(!m.layersKnown)
			FindModelLayers(p.mesh, &m);
		if(m.hasLayers || !PutInPage(&p, m))
			gLeft -= Min(gLeft, (uint32)m.vertices.size());
		if(!gLeft) break;
	}
	gDirectRequests.clear();
}

bool CityFindDirectPlace(sCityPlace *out, gfx::Mesh *mesh, const cVuMatrix &world, const CVuVector &offset)
{
	auto model = gModels.find(mesh);
	// A coplanar overlay and its base must use the same transformation path.
	if(model == gModels.end() || model->second.hasLayers) return false;
	// Neighbouring strips of a static instance share the exact transform.
	// Skip the sector-independent hash and lookup only for a resident page.
	// unordered_map keeps element addresses stable across rehashes.
	sAtPlace *p = gDirectLastPlace;
	uint64 key;
	if(!p || p->page < 0 || p->mesh != mesh || memcmp(&p->world, &world, sizeof(world)) ||
	   memcmp(p->offset, &offset.x, sizeof(p->offset)))
		p = FindPlace(mesh, world, offset, &key);
	if(!p) return false;
	p->tick = gTick;
	if(p->page < 0){
		if(p->requested != gTick && gDirectRequests.size() < 128){
			gDirectRequests.push_back(key);
			p->requested = gTick;
		}
		return false;
	}
	gDirectLastPlace = p;
	out->page = p->page;
	out->first = p->first;
	out->indices = model->second.indices.data();
	return true;
}
#endif

// A model at its place. False: not in a page (yet). offset: of the view, the matrices of the game lie around it
bool
CityFindPlace(sCityPlace *out, gfx::Mesh *mesh, const cVuMatrix &world, const CVuVector &offset)
{
	sAtPlace *at = FindPlace(mesh, world, offset);
	if(at == nil)
		return false;
	sAtPlace &p = *at;
	if(p.tick != gTick){	// (models that Replay.cpp keeps set tick, not seen: they have their page)
		p.seen = p.tick + 1 == gTick ? p.seen + 1 : 0;
		p.tick = gTick;
	}
	std::unordered_map<gfx::Mesh*, sCityModel>::iterator model = gModels.find(mesh);
	if(model == gModels.end())
		return false;
	if(p.page < 0){
		const uint32 num = model->second.vertices.size();
		if(p.seen == 0 || (num > gLeft && gLeft < VERTICES_PER_TICK))	// a large one alone
			return false;
		if(!model->second.layersKnown){	// here and not when it is loaded: then there are many at once
			FindModelLayers(mesh, &model->second);
			gLeft -= Min(gLeft, num);
			return false;
		}
		if(!PutInPage(&p, model->second))	// what moves has another matrix each time and never gets here
			return false;
	}
	out->tick = &p.tick;
	out->slot = p.slot; out->version = gSlots[p.slot];
	out->page = p.page; out->first = p.first; out->indices = &model->second.indices[0];
	return true;
}

bool
CityPreparePlace(gfx::Mesh *mesh, const cVuMatrix &world, const CVuVector &offset)
{
	std::unordered_map<gfx::Mesh*, sCityModel>::iterator model = gModels.find(mesh);
	if(model == gModels.end())
		return true;
	const uint32 num = model->second.vertices.size();
	sAtPlace *p = FindPlace(mesh, world, offset);
	if(p == nil)
		return true;
	if(p->page < 0){
		if(num > gLeft && gLeft < VERTICES_PER_TICK)
			return false;
		if(!model->second.layersKnown)
			FindModelLayers(mesh, &model->second);
		if(!PutInPage(p, model->second))
			return true;
	}
	p->prepared = gPrepared;
	return true;
}

void CityPrepare() { gPrepared++; }

gfx::Mesh *CityPage(int32 page, float *origin) { memcpy(origin, gPages[page].origin, 12); return gPages[page].mesh; }
int32 CityNumPages() { return gPages.size(); }
bool CityIsThere(uint32 slot, uint32 version) { return gSlots[slot] == version; }
uint32 CityPagesVersion() { return gVersion; }

bool
CityFindSlot(uint32 *slot, gfx::Mesh *mesh, const cVuMatrix &world, const CVuVector &offset)	// false: not in a page
{
	const std::unordered_map<uint64, sAtPlace>::const_iterator it = gAtPlaces.find(PlaceKey(mesh, world, offset));
	if(it == gAtPlaces.end() || it->second.page < 0 || !IsThatPlace(it->second, mesh, world, offset))
		return false;
	*slot = it->second.slot;
	return true;
}
uint32 CityTick() { return gTick; }
