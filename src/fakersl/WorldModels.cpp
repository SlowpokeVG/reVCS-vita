// WorldModels.cpp : the models and textures of the level, native objects made from the resources of the sectors and areas. cWorldStream::RenderModel and RenderInstance
// (game/WorldStream.cpp, under LCS_LIBRW) call these instead of recording display lists; the choice of what is drawn, the passes and the order stay there.
// The original keeps the lists in a memory of their own (gLevelMemory), on which nothing else depends, and gives them up when it is full (unk_23CE30).
// So unlike LCS no block of the size of the original's list is taken here: an object lives until its resource leaves or the level changes, and a while longer (sKeptObject).
#include "rsllib.h"
#include "camera.h"
#include "worldstream.h"
#include "native.h"
#include "draw.h"
#include "worldbuild.h"
#include "replay.h"
#include "worldmodels.h"
#include "../skel/skel.h"
#ifdef REVCS_TRACE
#include "../skel/phase.h"
#include "render_threads.h"
#include <atomic>
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#endif
#include <vector>
#include <algorithm>
#include <unordered_map>

// Neighbouring sectors have many models and textures in common, and the game makes all of them again when the sector changes, in one tick. So the native
// objects are found by what they are made of, stay for a while when nobody uses them, and those of a sector that waits in its buffer are made before their time.
// Nothing here points to the data of the game
struct sKeptObject {
	uint64 hash;
	RslRaster *raster;	// one of the two
	gfx::Mesh *mesh;	// a part for each strip
	int32 refs;
	uint32 bytes, tick;	// tick: when it was made or let go
#ifdef REVCS_TRACE
	std::vector<sCityMaterial> materials;
#endif
};
static std::unordered_map<uint64, sKeptObject> gKeptObjects;	// the places of the elements do not change
static const uint32 MAX_UNUSED = 16 * 1024 * 1024;	// with 24 the memory of the Vita's card was full after some minutes of driving
static uint32 gUnused, gTick;	// gUnused: bytes of those without refs

static uint64
Hash(uint64 h, const void *data, uint32 size)
{
	const uint8 *p = (const uint8*)data;
	for(; size >= 8; size -= 8, p += 8){
		uint64 word;
		memcpy(&word, p, 8);
		h = (h ^ word) * 0x9E3779B97F4A7C15ull;
		h ^= h >> 32;
	}
	uint64 word = size;
	for(; size > 0; size--)
		word = word << 8 | *p++;
	h = (h ^ word) * 0x9E3779B97F4A7C15ull;
	return h ^ h >> 29;
}

#ifdef REVCS_TRACE
// cWorldStream::m_sectors that are ready: they may wait in their buffers for long, or come back. from: tick. lost: tick in which an object was dropped that may be one of theirs, 0: none
static struct { const sSector *sector; int32 x, y; uint32 from, lost; } gReady[3];
#endif

static void
DropUnused()
{
	if(gUnused <= MAX_UNUSED)
		return;
	static std::vector<sKeptObject*> unused;
	unused.clear();
	for(std::unordered_map<uint64, sKeptObject>::iterator it = gKeptObjects.begin(); it != gKeptObjects.end(); ++it)
		if(it->second.refs == 0 && gTick - it->second.tick > 4)	// not what a kept draw may still need
			unused.push_back(&it->second);
	std::stable_sort(unused.begin(), unused.end(), [](const sKeptObject *a, const sKeptObject *b){ return gTick - a->tick > gTick - b->tick; });
	for(uint32 i = 0; i < unused.size() && gUnused > MAX_UNUSED; i++){	// the oldest first
		sKeptObject *oldest = unused[i];
#ifdef REVCS_TRACE
		for(int32 k = 0; k < 3; k++)
			if(gReady[k].lost == 0 && (int32)(oldest->tick - gReady[k].from) >= 0)
				gReady[k].lost = gTick;
#endif
		if(oldest->raster)
			LaterDestroyTexture(oldest->raster);
		if(oldest->mesh)
			LaterDestroyMesh(oldest->mesh);
		gUnused -= oldest->bytes;
		gKeptObjects.erase(oldest->hash);
	}
}

struct sWorldObject { sKeptObject *object; };	// sResource::allocation

static sKeptObject *
KeepObject(uint64 hash, RslRaster *raster, gfx::Mesh *mesh, uint32 bytes)
{
	sKeptObject object = { hash, raster, mesh, 0, bytes, gTick };
	gUnused += bytes;
	return &(gKeptObjects[hash] = object);
}

static sKeptObject *
Use(sResource *resource, sKeptObject *object)
{
	sWorldObject *o = rwNewT(sWorldObject, 1, 0);
	o->object = object;
	resource->allocation = o;
	if(object->refs++ == 0)
		gUnused -= object->bytes;
	return object;
}

void
DestroyWorldResource(void *allocation)
{
	sWorldObject *o = (sWorldObject*)allocation;
	CityTexturesGone();
	if(--o->object->refs == 0){
		o->object->tick = gTick;
		gUnused += o->object->bytes;
	}
	rwFree(o);
}

// The raster as it is in VCS: 0 not used, 1 how it moves, 2 address of the pixels, 3 flags as in LCS
static bool IsMoving(const void *texture) { return texture && (((const uint32*)texture)[1] & 0x0F000000) != 0; }

static bool
HasMoving(const sModelData *model, const void *const *textures)
{
	bool moving = false;
	for(int32 i = 0; i < model->numStrips; i++)
		moving |= IsMoving(textures[i]);
	return moving;
}

static gfx::Mesh *
MakeModel(sBuiltModel *built)
{
	if(built->badStrip >= 0)
		DebugPrintf("BAD STRIP IN THE WORLD: %i of %i\n", built->badStrip, (int32)built->parts.size());
	gfx::Mesh *mesh = MakeBuiltMesh(*built);
	if(mesh && built->plain && CityBatching())
		CityKeepModel(mesh, built);
	return mesh;
}

static bool
UsesPages()	// or the models are drawn one by one
{
#ifdef REVCS_TRACE
	return CityBatching() && (IsRecording() || DirectCityPassEnabled());
#else
	return CityBatching();
#endif
}

// textures: the data of the one of each strip, nil: none
static gfx::Mesh *
MakeModel(const sModelData *model, const void *const *textures)
{
	static sBuiltModel built;
	BuildModel(&built, model, gfx::IsSimple() && !HasMoving(model, textures), false, GameBuildSpace());	// a texture that moves needs its matrix: such a model stays as it is on the disc
	return MakeModel(&built);
}

// The next sector is known before it is drawn: its data need not be read through a second time in the tick of the change, or for each house of the same model.
// quick: a few words of the data, in case something else lies there now
struct sKnownHash { uint64 hash, quick; uint32 list; };
static std::unordered_map<const void*, sKnownHash> gKnownHashes;
static bool gMakingReady;	// only then they are written
static uint32 gList, gListTick;	// of what has to be made ready, another number for each sector; and since when

static uint64
QuickHash(uint64 seed, const uint8 *bytes, uint32 size)
{
	const uint64 quick = Hash(seed, bytes, Min(size, (uint32)64));
	return size > 192 ? Hash(Hash(quick, bytes + (size / 2 & ~7), 64), bytes + (size - 64 & ~7), 64) : quick;
}

static uint64
FindHash(const void *key, uint64 seed, const void *data, uint32 size)
{
	const uint64 quick = QuickHash(seed, (const uint8*)data, size);
	std::unordered_map<const void*, sKnownHash>::iterator it = gKnownHashes.find(key);
	if(it != gKnownHashes.end() && it->second.quick == quick)
		return it->second.hash;
	const sKnownHash known = { Hash(seed, data, size), quick, gList };
	if(gMakingReady)
		gKnownHashes[key] = known;
	return known.hash;
}

#ifdef REVCS_TRACE
static void
PrepareMaterials(sKeptObject &object, const sModelData *model, const void *const *textures)
{
	using namespace revcs::trace;
	if(!enabled(PrecompiledMaterials) || !object.mesh || !object.materials.empty() ||
	   (gMakingReady && !enabled(SectorPrewarm))) return;
	// Resource flags can differ between two sectors using the same geometry.
	// The draw validates them against the currently installed texture.
	object.materials.resize(model->numStrips);
	const uint32 bytes = object.materials.size() * sizeof(sCityMaterial);
	object.bytes += bytes;
	if(!object.refs) gUnused += bytes;
	for(int32 i = 0; i < model->numStrips; ++i){
		const sModelStrip &strip = model->strips[i];
		if(!textures[i] || strip.decal) continue;
		const uint32 flags = ((const uint32*)textures[i])[3];
		const uint32 w = flags & 63, h = flags >> 6 & 63, depth = flags >> 12 & 63;
		if(w > 15 || h > 15 || (depth != 4 && depth != 8)) continue;
		sCityMaterial &m = object.materials[i];
		m.flags = flags;
		m.tex0 = (1u << 14) | (h << 10) | (w << 6) | (depth == 8 ? 0x13 : 0x14);
		const uint32 levels = flags >> 20 & 15;
		m.mip = ((levels > 7 ? 7 : levels ? levels : 1) - 1) << 2;
		m.clamp = (flags >> 18 & 1) | (flags >> 17 & 4);
		m.u = HalfToFloat(strip.uvScale[0]) * 2.0f;
		m.v = HalfToFloat(strip.uvScale[1]) * 2.0f;
		m.offsetU = m.clamp & 1 ? 0.0f : -floorf(m.u * 0.5f);
		m.offsetV = m.clamp & 4 ? 0.0f : -floorf(m.v * 0.5f);
		hit(CityPrepared);
		if(gMakingReady) hit(SectorPrewarm);
	}
}

const sCityMaterial *
GetCityMaterials(const sResource *resource)
{
	const sKeptObject *object = ((sWorldObject*)resource->allocation)->object;
	return object->materials.empty() ? nil : object->materials.data();
}
#endif

static sKeptObject *
FindObject(uint64 hash)
{
	std::unordered_map<uint64, sKeptObject>::iterator it = gKeptObjects.find(hash);
	if(it == gKeptObjects.end())
		return nil;
	if(gMakingReady && it->second.refs == 0)
		it->second.tick = gTick;	// will be needed soon
	return &it->second;
}

// The hash of a model is that of all behind its first two numbers, the one of a texture that of all levels and the palette
static uint32
GetModelSize(const sModelData *model)
{
	uint32 size = model->stripsSize;
	for(int32 i = 0; i < model->numStrips; i++)
		size += model->strips[i].size;
	return size;
}
static uint64 ModelSeed(const sModelData *model, bool moving) { return (uint64)moving << 63 | (uint64)model->numStrips << 32 | model->stripsSize; }

static uint32
GetTextureSize(uint32 flags)
{
	const uint32 depth = flags >> 12 & 63, first = (depth << ((flags & 63) + (flags >> 6 & 63))) >> 3;
	uint32 size = 0;
	for(uint32 i = 0; i < Max(flags >> 20 & 15, 1u); i++)
		size += first >> 2 * i;
	return size + (depth == 8 ? 1024 : 64);		// the palette
}
static uint32 NativeSize(uint32 flags) { return (4u << ((flags & 63) + (flags >> 6 & 63))) * 4 / 3; }

static sKeptObject *
GetModel(const sModelData *model, const void *const *textures)
{
	const uint32 size = GetModelSize(model);
	const bool moving = HasMoving(model, textures);
	const uint64 hash = FindHash(model, ModelSeed(model, moving), model->strips, size);
	sKeptObject *object = FindObject(hash);
	if(object == nil){
		const uint64 from = StopClock();
		gfx::sWorkTime time(gfx::gWork.models);
		gfx::gWork.numModels++;
		gfx::Mesh *mesh = MakeModel(model, textures);
		gStops.models += StopClock() - from;
		gStops.numModels++;
		object = KeepObject(hash, nil, mesh, size * 2);
	}
#ifdef REVCS_TRACE
	if(!moving && gfx::IsSimple()) PrepareMaterials(*object, model, textures);
#endif
	return object;
}

static sKeptObject *
GetTexture(const uint32 *texture)
{
	const uint8 *pixels = FromDisc(texture[2]);
	const uint32 flags = texture[3];
	const uint64 hash = FindHash(texture, ~(uint64)flags, pixels, GetTextureSize(flags));
	sKeptObject *object = FindObject(hash);
	return object ? object : KeepObject(hash, NativeRaster(pixels, flags), nil, NativeSize(flags));
}

gfx::Mesh *
GetWorldMesh(sResource *resource)
{
	if(resource->allocation)
		return ((sWorldObject*)resource->allocation)->object->mesh;
	const sModelData *model = (const sModelData*)resource->data;
	std::vector<const void*> textures(model->numStrips + 1);
	for(int32 i = 0; i < model->numStrips; i++)
		if(model->strips[i].texture != 0xFFFF)
			textures[i] = cWorldStream::Instance()->m_level->GetResource(model->strips[i].texture)->data;
	return Use(resource, GetModel(model, &textures[0]))->mesh;
}

RslRaster *
GetWorldTexture(sResource *resource)
{
	if(resource->allocation)
		return ((sWorldObject*)resource->allocation)->object->raster;
	return Use(resource, GetTexture((const uint32*)resource->data))->raster;
}

// The sector that comes next lies in its buffer for some seconds: its objects are made then, a few in each tick
struct sJob { const void *data; int32 model; };	// model: first of gJobTextures, -1: a texture
static std::vector<sJob> gJobs;		// the last one is next
static std::vector<const void*> gJobTextures;
struct sPlaceJob { const sModelData *model; int32 textures; const sInstance *instance; };	// textures: first of gJobTextures
static std::vector<sPlaceJob> gPlaceJobs;	// after the objects: the models at their places in the pages of CityPages.cpp, or they are drawn one by one after the change
CVector GetSectorPosition(float x, float y);	// WorldStream.cpp
struct sJobsFor {	// what the addresses in the jobs belong to: also the areas and the current sector, whose resources are entered in the level
	const sStreamedSector *place;
	const sSector *sector;
	int32 x, y, num, currentX, currentY;
	struct { const void *data; int32 x, y, active; } areas[3];
	bool operator==(const sJobsFor &o) const {
		for(int32 a = 0; a < 3; a++)
			if(areas[a].data != o.areas[a].data || areas[a].x != o.areas[a].x || areas[a].y != o.areas[a].y || areas[a].active != o.areas[a].active)
				return false;
		return place == o.place && sector == o.sector && x == o.x && y == o.y && num == o.num && currentX == o.currentX && currentY == o.currentY;
	}
};
static sJobsFor gJobsFor;

static sStreamedArea *
AreaOf(const sStreamedSector *sector)	// nil: not there, or being replaced
{
	cWorldStream *stream = cWorldStream::Instance();
	for(int32 a = 0; a < 3; a++)
		if((&stream->m_areas[a] != stream->m_streamArea || stream->IsStreamingComplete()) && stream->m_areas[a].Is(sector->x / WORLDSTREAM_AREA_SIZE, sector->y / WORLDSTREAM_AREA_SIZE))
			return &stream->m_areas[a];
	return nil;
}

// By number of the resource. Only what has the number of this list is true
struct sFound { const void *data; uint32 list, seen; int32 textures; };	// seen: the same number once there is a job. textures: of a model, see sJob; -1: none
static std::vector<sFound> gFound;

static void
FindJobs(const sStreamedSector *from)
{
	cWorldStream *stream = cWorldStream::Instance();
	const sFound none = { nil, 0, 0, -1 };
	const uint32 numResources = stream->m_level->numResources;
	if(gFound.size() != numResources)
		gFound.assign(numResources, none);
	auto enter = [&](const sResourceData *resources, int32 num){
		for(int32 k = 0; k < num; k++){
			sFound &found = gFound[(uint16)resources[k].id];	// in an area there is something else in the upper half
			found.data = resources[k].data;
			found.list = gList;
		}
	};
	if(sStreamedArea *area = AreaOf(from)){
		const sAreaData *d = area->GetData();
		enter(d->resources, d->numResources);
	}
	for(int32 i = 0; i < from->numSectors; i++)
		if(from->sectors[i])
			enter(from->sectors[i]->resources, from->sectors[i]->numResources);
	auto find = [&](int32 id) -> const void* { return gFound[id].list == gList ? gFound[id].data : stream->m_level->GetResource(id)->data; };
	const bool pages = UsesPages();
	const sInstance *end = from->sectors[0]->passes[WORLDSTREAM_NUM_PASSES];
	for(const sInstance *instance = from->sectors[0]->passes[0]; instance != end; instance++){
		const int32 id = instance->resource;
		if(id == 0)
			continue;
		const sModelData *model = (const sModelData*)find(id);
		if(gFound[id].seen != gList){
			gFound[id].seen = gList;
			gFound[id].textures = -1;
			if(model){
				const sJob job = { model, (int32)gJobTextures.size() };
				gJobs.push_back(job);
				gFound[id].textures = job.model;
				for(int32 i = 0; i < model->numStrips; i++){
					const int32 texture = model->strips[i].texture;
					gJobTextures.push_back(texture == 0xFFFF ? nil : find(texture));
					if(gJobTextures.back() == nil || gFound[texture].seen == gList)
						continue;
					gFound[texture].seen = gList;
					gFound[texture].textures = -1;
					const sJob another = { gJobTextures.back(), -1 };
					gJobs.push_back(another);
				}
				gJobTextures.push_back(nil);
			}
		}
		if(pages && gFound[id].textures >= 0 && !instance->matrix && instance->GetId() >= WORLDSTREAM_NUM_ANIMATED){	// not for what the game moves
			const sPlaceJob place = { model, gFound[id].textures, instance };
			gPlaceJobs.push_back(place);
		}
	}
}

static void
MakeReady(const sJob &job)
{
	if(job.model >= 0)
		GetModel((const sModelData*)job.data, &gJobTextures[job.model]);
	else
		GetTexture((const uint32*)job.data);
}

#ifdef REVCS_TRACE
// ----- the same by a thread of its own (revcs::background): it gets a copy of the data, so what the game does with its buffers meanwhile does not matter. It does not touch
// anything of the game or of the card; that is done here with the results, a few in each tick
enum { NUM_ORDERS = 64, ORDER_BYTES = 256 * 1024, VIRTUAL_ORDERS = 24, VIRTUAL_CHECKS = 256 };	// that many on the way, that much copied in a tick; with the virtual clock a fixed number in each tick
struct sOrder : revcs::background::Task {
	sJob job;
	uint32 list, flags, size, room;
	uint64 seed, hash, quick;
	uint8 *block;		// of malloc
	const uint8 *data;	// in it, as far from a multiple of 16 as the original
	bool plain, layers;
	const std::vector<uint64> *there;	// hashes of the objects there were when the list was made, sorted
	enum { SKIPPED, KNOWN, MADE } result;
	sBuiltModel model;
	gfx::PreparedTexture texture;
};
static sOrder gOrders[NUM_ORDERS];
static uint32 gNumOrdered, gNumTaken;
static std::atomic<uint32> gWantedList;		// nobody waits for the orders of older ones
static std::vector<uint64> gHashes[2];		// see sOrder::there. For this list and for the one before
static uint32 gHashTurn;

static void
CarryOut(revcs::background::Task &task)		// on the other thread
{
	sOrder &o = static_cast<sOrder&>(task);
	o.result = sOrder::SKIPPED;
	if(gRealTime && o.list != gWantedList.load(std::memory_order_relaxed))	// with the virtual clock all are made: how many there would be is a matter of real time
		return;
	const uint8 *data = o.job.model >= 0 ? o.data + offsetof(sModelData, strips) : o.data;
	o.hash = Hash(o.seed, data, o.size);
	o.quick = QuickHash(o.seed, data, o.size);
	if(std::binary_search(o.there->begin(), o.there->end(), o.hash)){
		o.result = sOrder::KNOWN;
		return;
	}
	if(o.job.model >= 0){
		static sBuildSpace space;
		BuildModel(&o.model, (const sModelData*)o.data, o.plain, o.layers, &space);
	}else{
		gfx::TextureData d;
		GetTextureData(&d, o.data, o.flags);
		if(!gfx::PrepareTexture(d, &o.texture))
			return;
	}
	o.result = sOrder::MADE;
}

struct sSource { const uint8 *data; uint32 size, flags; uint64 seed; bool moving; };	// what the hash is of. flags: of a texture

static sSource
GetSource(const sJob &job)
{
	sSource s;
	if(job.model >= 0){
		const sModelData *model = (const sModelData*)job.data;
		s.moving = HasMoving(model, &gJobTextures[job.model]);
		s.data = (const uint8*)model->strips;
		s.size = GetModelSize(model);
		s.seed = ModelSeed(model, s.moving);
		s.flags = 0;
	}else{
		const uint32 *texture = (const uint32*)job.data;
		s.moving = false;
		s.data = FromDisc(texture[2]);
		s.flags = texture[3];
		s.size = GetTextureSize(s.flags);
		s.seed = ~(uint64)s.flags;
	}
	return s;
}

static bool
IsDone(const sJob &job, const sSource &source)	// for another list, or for this sector before something else in the level changed
{
	std::unordered_map<const void*, sKnownHash>::iterator it = gKnownHashes.find(job.data);
	if(it == gKnownHashes.end() || it->second.quick != QuickHash(source.seed, source.data, source.size))
		return false;
	sKeptObject *object = FindObject(it->second.hash);
	if(object == nil)
		return false;
	it->second.list = gList;
	if(job.model >= 0 && !source.moving)
		PrepareMaterials(*object, (const sModelData*)job.data, &gJobTextures[job.model]);
	return true;
}

static uint32
Order(const sJob &job, const sSource &source)	// returns the bytes that were copied, 0: no memory
{
	sOrder &o = gOrders[gNumOrdered % NUM_ORDERS];
	const uint32 before = job.model >= 0 ? offsetof(sModelData, strips) : 0;
	const uint8 *from = source.data - before;
	o.job = job;
	o.list = gList;
	o.there = &gHashes[gHashTurn];
	o.size = source.size;
	o.seed = source.seed;
	o.flags = source.flags;
	o.plain = job.model >= 0 && gfx::IsSimple() && !source.moving;
	o.layers = UsesPages();
	if(o.room < before + o.size + 16){
		free(o.block);
		o.room = (before + o.size + 16 + 4095) & ~4095;
		o.block = (uint8*)malloc(o.room);
		if(o.block == nil){
			o.room = 0;
			return 0;
		}
	}
	uint8 *to = o.block + (((uintptr)from - (uintptr)o.block) & 15);
	memcpy(to, from, before + o.size);
	o.data = to;
	o.run = CarryOut;
	gNumOrdered++;
	revcs::background::post(o);
	return before + o.size;
}

static void
TakeOrder(sOrder &o)
{
	gNumTaken++;
	const bool wanted = o.list == gList;
	sKeptObject *object = o.result == sOrder::SKIPPED ? nil : FindObject(o.hash);
	if(object){
		if(o.result == sOrder::MADE && o.job.model < 0)
			free(o.texture.pixels), free(o.texture.info.fields);
	}else if(o.result == sOrder::MADE){
		revcs::trace::hit(revcs::trace::BackgroundPrep);
		if(o.job.model >= 0)
			object = KeepObject(o.hash, nil, MakeModel(&o.model), o.size * 2);
		else
			object = KeepObject(o.hash, NativeRaster(&o.texture, o.flags), nil, NativeSize(o.flags));
	}else{		// has gone meanwhile, or there was no memory
		if(wanted)
			MakeReady(o.job);
		return;
	}
	if(!wanted)	// the addresses belong to something else by now
		return;
	const sKnownHash known = { o.hash, o.quick, gList };
	gKnownHashes[o.job.data] = known;
	if(o.plain)
		PrepareMaterials(*object, (const sModelData*)o.job.data, &gJobTextures[o.job.model]);
}

static bool
TakeOrders(uint64 from, bool wait)	// microseconds, see StopClock. false: no time left
{
	while(gNumTaken != gNumOrdered && (wait || StopClock() - from < 2000)){
		revcs::background::Task *task = revcs::background::collect(wait);
		if(task == nil)
			return true;
		TakeOrder(static_cast<sOrder&>(*task));
	}
	return wait || StopClock() - from < 2000;
}

static bool InBackground() { return revcs::trace::enabled(revcs::trace::BackgroundPrep) && revcs::background::active(); }
#endif

static void
StartList(bool empty)	// what was found before is not needed any more
{
	gList++;
	gListTick = gTick;
	gJobs.clear();
	gJobTextures.clear();
	gPlaceJobs.clear();
#ifdef REVCS_TRACE
	gWantedList.store(gList, std::memory_order_relaxed);
#endif
	if(empty)
		return;
	if(gKnownHashes.size() > 4096)	// those of the sector that is drawn now are still needed
		for(std::unordered_map<const void*, sKnownHash>::iterator it = gKnownHashes.begin(); it != gKnownHashes.end(); )
			if(gList - it->second.list > 4)
				it = gKnownHashes.erase(it);
			else
				++it;
#ifdef REVCS_TRACE
	std::vector<uint64> &there = gHashes[gHashTurn ^= 1];
	while(gNumTaken != gNumOrdered && gOrders[gNumTaken % NUM_ORDERS].there == &there)	// the thread may be looking at them
		TakeOrder(static_cast<sOrder&>(*revcs::background::collect(true)));
	there.clear();
	if(InBackground()){
		for(std::unordered_map<uint64, sKeptObject>::iterator it = gKeptObjects.begin(); it != gKeptObjects.end(); ++it)
			there.push_back(it->first);
		std::sort(there.begin(), there.end());
	}
#endif
}

int32 CitySector() { const sStreamedSector *s = cWorldStream::Instance()->m_current; return s ? s->x << 8 | (s->y & 0xFF) : -1; }	// for VCS_CITY=1

static bool
HasData(const sStreamedSector *s)	// not drawn yet, and it can be made ready
{
	return s && s->x > 0 && s->loaded && !s->active && s->numSectors > 0 && s->sectors[0] &&
	       cWorldStream::Instance()->IsAreaAvailable(s->x / WORLDSTREAM_AREA_SIZE, s->y / WORLDSTREAM_AREA_SIZE);	// its area was given up after a jump: the level has the resources of another one
}

#ifdef REVCS_TRACE
static const sStreamedSector *gWanted;	// the game would like to change to this one

static bool
IsReady(const sStreamedSector *s)
{
	const int32 i = s - cWorldStream::Instance()->m_sectors;
	return gReady[i].sector == s->sectors[0] && gReady[i].x == s->x && gReady[i].y == s->y && (gReady[i].lost == 0 || gTick - gReady[i].lost < 64);	// not at once again: two may not fit
}

static float
GetDistance(const sStreamedSector *s)
{
	const CVector to = GetSectorPosition(s->x, s->y) - TheCamera.GetPosition();
	return to.Magnitude2D();
}

static const sStreamedSector *
FindSector()	// of the two that are not drawn. One of them may be the next, whichever the player gets nearer to
{
	cWorldStream *stream = cWorldStream::Instance();
	const sStreamedSector *a = stream->m_next, *b = stream->m_stream;
	if(!HasData(a) || IsReady(a))
		a = nil;
	if(!stream->IsStreamingComplete() || !HasData(b) || IsReady(b))
		b = nil;
	if(a == nil || b == nil)
		return a ? a : b;
	if(gWanted == a || gWanted == b)
		return gWanted;
	if(gJobsFor.sector && (gJobsFor.place == a || gJobsFor.place == b))	// first what was begun
		return gJobsFor.place;
	return GetDistance(b) < GetDistance(a) ? b : a;
}
#endif

static const sStreamedSector *
FindNextSector()	// nil: there is nothing to do
{
	cWorldStream *stream = cWorldStream::Instance();
	if(!gfx::IsSimple() || stream->m_level == nil)
		return nil;
#ifdef REVCS_TRACE
	if(InBackground())
		return FindSector();
#endif
	return stream->mFade == 0 && HasData(stream->m_next) ? stream->m_next : nil;
}

static sJobsFor
GetJobsFor(const sStreamedSector *next)
{
	cWorldStream *stream = cWorldStream::Instance();
	sJobsFor now = { next, next->sectors[0], next->x, next->y, next->numSectors, stream->m_current->x, stream->m_current->y };
	for(int32 a = 0; a < 3; a++){
		sStreamedArea &area = stream->m_areas[a];
		now.areas[a] = { area.GetData(), area.x, area.y, area.active };
	}
	return now;
}

static bool
IsListValid()	// or do the addresses in the jobs lead to something else by now? A buffer gets another sector from one tick to the next
{
	const cWorldStream *stream = cWorldStream::Instance();
	const sStreamedSector *s = gJobsFor.place;
	return gJobsFor.sector && stream->m_level && HasData(s) && (s != stream->m_stream || cWorldStream::Instance()->IsStreamingComplete()) && GetJobsFor(s) == gJobsFor;
}

static bool
IsAllReady()
{
#ifdef REVCS_TRACE
	if(gNumTaken != gNumOrdered)
		return false;
#endif
	return gJobs.empty();
}

void
PrepareNextSector()	// once a tick
{
	gTick++;
	uint64 from = 0;
	gMakingReady = true;
#ifdef REVCS_TRACE
	if(gNumTaken != gNumOrdered){
		if(!IsListValid()){
			StartList(true);
			gJobsFor.sector = nil;
		}
		TakeOrders(from = StopClock(), !gRealTime);
	}
#endif
	const sStreamedSector *next = FindNextSector();
	if(next == nil){
		if(gJobsFor.sector)
			StartList(true);
		gJobsFor.sector = nil;
		gMakingReady = false;
		DropUnused();
		return;
	}
	const sJobsFor now = GetJobsFor(next);
	if(!(gJobsFor == now)){
		gJobsFor = now;
		StartList(false);
		CityPrepare();
		FindJobs(next);
	}
#ifdef REVCS_TRACE
	if(InBackground()){
		if(from == 0)
			from = StopClock();
		for(uint32 checks = 0, orders = 0, bytes = 0; !gJobs.empty() && gNumOrdered - gNumTaken < NUM_ORDERS; checks++){
			if(gRealTime ? bytes >= ORDER_BYTES || (checks % 16 == 15 && StopClock() - from >= 2000) : orders >= VIRTUAL_ORDERS || checks >= VIRTUAL_CHECKS)
				break;
			const sJob job = gJobs.back();
			const sSource source = GetSource(job);
			gJobs.pop_back();
			if(IsDone(job, source))
				continue;
			const uint32 size = Order(job, source);
			if(size == 0)
				MakeReady(job);
			bytes += size;
			orders++;
		}
	}else
#endif
	for(int32 done = 0; !gJobs.empty() && (gRealTime ? done == 0 || from == 0 || StopClock() - from < 2000 : done < 6); done++){	// microseconds
		const sJob job = gJobs.back();
		gJobs.pop_back();
		MakeReady(job);
		if(done == 0)		// the first one may have to wait for the card
			from = StopClock();
	}
	if(IsAllReady() && !gPlaceJobs.empty()){
		const CVector at = GetSectorPosition(next->x, next->y);
		const CVuVector offset(-at.x, -at.y, -next->height, 0.0f);
		if(from == 0)
			from = StopClock();
		while(!gPlaceJobs.empty() && (!gRealTime || StopClock() - from < 2000)){
			const sPlaceJob &job = gPlaceJobs.back();
			gfx::Mesh *mesh = GetModel(job.model, &gJobTextures[job.textures])->mesh;
			cVuMatrix world;
			memcpy((void*)&world, job.instance->ownMatrix, 64);
			if(mesh && !CityPreparePlace(mesh, world, offset))
				break;
			gPlaceJobs.pop_back();
		}
	}
#ifdef REVCS_TRACE
	if(InBackground() && IsAllReady() && gPlaceJobs.empty()){
		const int32 i = next - cWorldStream::Instance()->m_sectors;
		gReady[i].sector = next->sectors[0];
		gReady[i].x = next->x;
		gReady[i].y = next->y;
		gReady[i].from = gListTick;
		gReady[i].lost = 0;
	}
#endif
	gMakingReady = false;
	DropUnused();
}

#ifdef REVCS_TRACE
static bool gIsUpdated;
void SectorsAreUpdated() { gIsUpdated = true; }

// The same for a tick that is drawn directly. Without a tick of the game (menus, loading) the sectors may be in any state
void
PrepareDirectly()
{
	if(!gIsUpdated)
		return;
	gIsUpdated = false;
	if(InBackground())
		PrepareNextSector();
	else{
		gTick++;
		DropUnused();
	}
}
#endif

// The next sector is nearer than the one that is drawn. If much of it is not ready yet, the change would take the time of several pictures: as with a slow disc the old one is drawn
// a little longer. distance: to the middle of the old one
bool
MayChangeSector(const sStreamedSector *next, float distance)
{
#ifdef REVCS_TRACE
	enum { MOST_TICKS = 45 };
	static const sSector *waitingFor;
	static uint32 lastTick, ticks;
	gWanted = nil;
	if(!InBackground() || !gfx::IsSimple() || !HasData(next) || distance > 130.0f || IsReady(next))
		return true;
	if(waitingFor != next->sectors[0] || gTick - lastTick > 1){
		waitingFor = next->sectors[0];
		ticks = 0;
	}
	lastTick = gTick;
	if(ticks++ >= MOST_TICKS)
		return true;
	gWanted = next;
	revcs::trace::hit(revcs::trace::SectorWaits);
	return false;
#else
	return true;
#endif
}

// ----- the strips of a model, for cWorldStream::RenderModel. With the short shaders those after the first one need no state of their own (Replay.cpp)
sWorldStrips::sWorldStrips(gfx::Mesh *m) : mesh(m), state(0), skipped(nil), done(false)
{
#ifdef REVCS_TRACE
	constantsReady = false;
#endif
}

#ifdef REVCS_TRACE
bool
sWorldStrips::DrawNative(uint32 part)
{
	// Plain city vertices already contain scaled UVs. Within one static model
	// the texture is the only per-strip input to the vertex constants. Any
	// exceptional strip invalidates reuse before we return to this path.
	if(!constantsReady){
		const sShaderStages stages = GetShaderStages(GetCurrentShader());
		if(stages.bits & ~gfx::STAGE_COLOUR || stages.environment || stages.lights || stages.skin || stages.fade)
			return false;
		FillConstants(&constants, stages);
		stageBits = stages.bits;
		cityState = MakeGfxState(0, GetPrimitiveBits(0));
		constantsReady = true;
	}else{
		// BindCityMaterial changed only this context's texture registers.
		// The object transform, target, shader and fog belong to this model.
		const sGsContext &gs = GetGsState().context[0];
		cityState.texture = gs.texture;
		cityState.tex0 = gs.tex0;
		cityState.tex1 = gs.tex1;
		cityState.clamp = gs.clamp;
	}
	gfx::DrawMesh(cityState, stageBits, constants, mesh, part);
	revcs::trace::hit(revcs::trace::NativeCity);
	return true;
}
#endif

static inline bool
KeepsDecals()	// also a model that has nothing else, or begins with one
{
#ifdef REVCS_TRACE
	return revcs::trace::enabled(revcs::trace::KeptGround);
#else
	return true;
#endif
}

bool
sWorldStrips::DrawKept(const sModelStrip *strip, uint32 part, sResource *texture)
{
	done = false;
	if(state <= 0 || strip->decal || texture->allocation == nil || !SubmitKept(start, mesh, part, ((sWorldObject*)texture->allocation)->object->raster))
		return false;
	skipped = strip;
	return done = true;
}

void
sWorldStrips::Start(const sModelStrip *strip, uint32 part, sResource *texture)	// the state of this strip is set
{
	skipped = nil;
	if(state != 0 || mesh == nil || (strip->decal && !KeepsDecals()))
		return;
	state = -1;
	if(!SetUp(false))
		return;
	state = 1;
	if(!strip->decal)	// a decal has a state of its own, see Draw. One that comes first shows here what that of its model is
		done = SubmitKept(start, mesh, part, ((sWorldObject*)texture->allocation)->object->raster);
}

bool
sWorldStrips::SetUp(bool decal)
{
	const sShaderStages stages = GetShaderStages(GetCurrentShader());
	if(stages.environment)
		return false;
#ifdef REVCS_TRACE
	// The immediate draw below loads these constants itself. A recording still
	// needs them here, even when it only produces a single picture.
	if(SkipCityReplaySetup())
		return false;
#endif
	gfx::Constants constants;
	FillConstants(&constants, stages);
	if(decal)
		return StartCityDecal(MakeGfxState(0, GetPrimitiveBits(0)), stages.bits & ~(gfx::STAGE_REFLECTION | gfx::STAGE_FADE), constants);
	if(!StartCity(&start, MakeGfxState(0, GetPrimitiveBits(0)), stages.bits & ~gfx::STAGE_FADE, constants))
		return false;
	if(!IsSameCityState(true))
		CityStateChanges();
	return true;
}

void
sWorldStrips::Draw(uint32 part, bool allowMerge)
{
	if(mesh && !done){
#ifdef REVCS_TRACE
		if(gDirectCityModel)
			DrawDirectCityStrip(mesh, part, allowMerge);
		else
#endif
		{
			CityDecal(!allowMerge && state > 0);
			DrawMeshPart(mesh, part);
			CityDecal(false);
		}
	}
	done = false;
}

// ----- a whole model that does not move
bool
IsWorldTexture(uint32 resource, const gfx::Texture *texture)	// still that one? Also when the resource has other data now, of another sector
{
	sResource *r = cWorldStream::Instance()->m_level->GetResource(resource);
	return r->data && GetWorldTexture(r) == texture;
}

bool
IsWorldInstance(const void *instance, const gfx::Mesh *mesh, const cVuMatrix &world)	// is it still this model at this place?
{
	const sInstance *i = (const sInstance*)instance;
	const sResource *r = cWorldStream::Instance()->m_level->GetResource(i->resource);
	return i->matrix == nil && r->allocation && ((const sWorldObject*)r->allocation)->object->mesh == mesh && memcmp((const void*)&world, i->ownMatrix, 64) == 0;
}

sWorldInstance::sWorldInstance(sInstance *i, sResource *resource) : instance(nil), mover(false), drawn(false), kept(false)
{
	needs.part = needs.decal = -1;
#ifdef REVCS_TRACE
	// The native draw obtains the mesh and transform from the game object.
	// Copies here are only for replay's retained-model and mover lists.
	if(!IsRecording())
		return;
#endif
	if(i->matrix || resource->allocation == nil)
		return;
	mesh = ((sWorldObject*)resource->allocation)->object->mesh;
	if(mesh == nil)
		return;
	instance = i;
	memcpy((void*)&world, i->ownMatrix, 64);
	if(i->GetId() < WORLDSTREAM_NUM_ANIMATED){
		mover = true;
		ReplayMover(i, i->ownMatrix, nil, nil);
	}
	kept = DrawKeptModel(i, i->resource, mesh, world, mover, &needs);
}

bool sWorldInstance::DrawStarted() { return kept = DrawKeptStarted(instance, mover); }
bool sWorldInstance::WantsAll() const { return instance && IsKeepingModel(instance, true); }

sWorldInstance::~sWorldInstance()
{
	if(mover)
		ReplayMover(nil, nil, nil, nil);
	if(instance == nil || kept || !drawn || !IsKeepingModel(instance))
		return;
	cWorldStream *stream = cWorldStream::Instance();
	const sModelData *model = (const sModelData*)stream->m_level->GetResource(instance->resource)->data;
	static std::vector<sKeptPart> parts;
	parts.clear();
	for(int32 i = 0; i < model->numStrips; i++){
		const sModelStrip *strip = &model->strips[i];
		sResource *texture = strip->texture != 0xFFFF ? stream->m_level->GetResource(strip->texture) : nil;
		if(texture == nil || texture->data == nil || texture->allocation == nil)
			return;
		const sKeptPart part = { (uint32)i, ((sWorldObject*)texture->allocation)->object->raster, strip->texture, strip->decal != 0 };
		parts.push_back(part);
	}
	if(!parts.empty())
		KeepModel(instance, instance->resource, mesh, world, &parts[0], parts.size());
}
