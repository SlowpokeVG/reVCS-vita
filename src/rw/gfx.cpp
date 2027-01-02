// gfx.cpp : the state of the Graphics Synthesizer on librw (Vulkan). The only file with the shader programs, the tests and the blending
#include <rw.h>
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <math.h>
#include <vector>
#include <algorithm>
#include <unordered_map>
#include "gfx.h"
#include "leafcores.h"
#include "shaders.h"
#include "pipelines.inc"	// pipeShaders, pipeDefaults
#ifdef __vita__
#include <arm_neon.h>
#include "../skel/window.h"
#include "gl3_vita.h"
#include "sprite_skip.h"
#endif
#ifdef REVCS_TRACE
#include "trace_marks.h"
#include "trace_sprites.h"
#include "pass_timers.h"
#define NAME_PASS(name) gl3::VitaPass(revcs::passes::name)	// before the target changes
#else
#define NAME_PASS(name)
#endif
using namespace rw;

unsigned long long WindowClock();	// SdlWindow.cpp
namespace gfx {
struct Surface {
	Word width, height;		// for the game
	Word rasterWidth, rasterHeight;
	float scaleX, scaleY;		// raster / game
	bool half;
	Raster *raster, *depth;
	Raster *spare;			// the picture before the effects, see DrawEffect
	Camera *camera;
	Surface *copy;			// when it is drawn to and used as texture at the same time
	Word alphaVersion, stencilVersion;	// the stencil holds alpha >= 0x80 of this version
	Word sameVersion; bool allOne;		// in this version all pixels have alpha >= 0x80, or none has
	bool stencilNone, onlyStencil;		// the stencil holds alpha < 0x80 instead; what was drawn to the alpha alone is there and not in the picture: see HullsToStencil
	Word madeWidth, madeHeight; float madeX, madeY;	// the size of the raster and its scale for the thread of the game: those above are others for a moment while another thread draws, see BeginReflection
	Raster *under;			// its own one, while raster belongs to the screen, see ScreenPicture
};

Counters gCounters;
static Word gPicture;		// number of EndFrame, for LCS_DRAWLIST
static Word gTick;		// number of StartTick
static bool gRecorded;		// the draws of this tick are kept, and those of the last one are drawn (Replay.cpp)
static bool gFirstPicture = true;	// of its tick, see StartPicture
static const TickNeeds *gNeeds;
static int gWay;
static bool gReadsOldReflection;	// something shows it before it is made
static void DrawWaiting();	// see DrawMesh
static bool gHold;	// nothing that waits is drawn now
#ifdef REVCS_TRACE
static inline void Own() { revcs::draw::own(); }	// before everything that draws: another thread may do that at the moment, with a tick that Replay.cpp gave it
#else
static inline void Own() {}
#endif
static SDL_Window *gWindow;
static Camera *gWindowCamera;
static Surface *gTarget;		// between beginUpdate and endUpdate
static gl3::Shader *gScreenShader, *gExactShader, *gCopyShader, *gMeshShaders[256];
static bool gSimple;			// InitParams::simple
enum { SIMPLE_TEXTURED = 1, SIMPLE_TEST = 2, SIMPLE_DIRECT = 4, NUM_SIMPLE = 8, SIMPLE_SHINE = 8, NUM_SIMPLE_MESH = 16 };
static gl3::Shader *gFlatShader, *gSimpleScreenShaders[NUM_SIMPLE], *gSimpleMeshShaders[256][NUM_SIMPLE_MESH];
static int32 gTextureInfoOffset;
TextureInfo *GetTextureInfo(Texture *t) { return PLUGINOFFSET(TextureInfo, t, gTextureInfoOffset); }
static int32 u_pixel, u_target, u_vertex, u_bones, u_copy, u_simple, u_place, u_shine;

static void
NotSupported(const char *what, Word value)
{
	static const char *told[32];	// a fixed place for each: two threads may come here
	gCounters.notSupported++;
	size_t i = 0;
	for(; i < sizeof(told) / sizeof(told[0]) && told[i]; i++)
		if(told[i] == what) return;
	if(i == sizeof(told) / sizeof(told[0])) return;
	told[i] = what;
	fprintf(stderr, "gfx: not supported: %s (%x)\n", what, value);
}

// ----- textures
enum { LEAF_SOFT = 25 };	// percent: leaves and fences have hardly anything but solid and empty pixels. See MakeLook

static inline bool
LeafCoresWanted()
{
#ifdef REVCS_TRACE
	return revcs::trace::enabled(revcs::trace::LeafCores);
#else
	static const bool wanted = !getenv(GAME_ENV "LEAFCORES") || atoi(getenv(GAME_ENV "LEAFCORES"));
	return wanted;
#endif
}

static Word
LeastAlpha(const Word *pixels, Word num, Word least, Word *soft)	// least: so far. soft: how many are neither solid nor empty, nil
{
	Word k = 0, count = 0;
#ifdef __vita__
	uint8x16_t low = vdupq_n_u8(255);
	while(num - k >= 16){
		uint8x16_t some = vdupq_n_u8(0);	// counts to 255
		for(Word rounds = 0; rounds < 255 && num - k >= 16; rounds++, k += 16){
			const uint8x16_t alpha = vld4q_u8((const Byte*)(pixels + k)).val[3];
			low = vminq_u8(low, alpha);
			some = vsubq_u8(some, vcltq_u8(vsubq_u8(alpha, vdupq_n_u8(8)), vdupq_n_u8(0x70)));
		}
		const uint64x2_t sum = vpaddlq_u32(vpaddlq_u16(vpaddlq_u8(some)));
		count += (Word)vgetq_lane_u64(sum, 0) + (Word)vgetq_lane_u64(sum, 1);
	}
	uint8x8_t half = vpmin_u8(vget_low_u8(low), vget_high_u8(low));
	half = vpmin_u8(half, half); half = vpmin_u8(half, half); half = vpmin_u8(half, half);
	if(vget_lane_u8(half, 0) < least) least = vget_lane_u8(half, 0);
#endif
	for(; k < num; k++){
		const Word alpha = pixels[k] >> 24;
		if(alpha < least) least = alpha;
		count += alpha >= 8 && alpha < 0x78;
	}
	if(soft) *soft = count;
	return least;
}

bool
CutLeavesWanted()
{
#ifdef REVCS_TRACE
	return revcs::trace::enabled(revcs::trace::CutLeaves);
#else
	static const bool wanted = !getenv(GAME_ENV "CUTLEAVES") || atoi(getenv(GAME_ENV "CUTLEAVES"));
	return wanted;
#endif
}

enum { PLANT_SOFT = 60 };	// percent: palms have more soft edges than bushes
static inline bool IsPlant(const TextureInfo &info) { return info.minAlpha < 8 && info.soft <= (CutLeavesWanted() ? PLANT_SOFT : LEAF_SOFT); }
enum { LEAF_LEAST = 68 };	// the test lets pass what has 63.75 and more

static void
MeasureTexture(TextureInfo *info, Word width, Word height, Word numLevels, Word full, const Word *const *levels)	// full: number of levels down to 1 x 1
{
	memset(info, 0, sizeof(*info));
	while(1u << info->logWidth < width) info->logWidth++;
	while(1u << info->logHeight < height) info->logHeight++;
	info->numLevels = numLevels;
	// Opacity depends on all supplied levels. Sprite bounds and softness only
	// depend on the base image.
	const Word *base = levels[0];
	Word soft;
	info->minAlpha = LeastAlpha(base, width * height, 255, &soft);
	info->soft = soft * 100 / (width * height);
	for(Word i = 1; i < full && i < numLevels && info->minAlpha; i++){
		const Word w = width >> i ? width >> i : 1, h = height >> i ? height >> i : 1;
		info->minAlpha = LeastAlpha(levels[i], w * h, info->minAlpha, nil);
	}
#ifdef REVCS_TRACE
	if(revcs::trace::enabled(revcs::trace::TrimSprites))
		measureSprite(*info, width, height, base);
#endif
}

Texture *
CreateTexture(Word width, Word height, Word numLevels, const Word *const *levels)
{
	Raster *r = Raster::create(width, height, 32, Raster::TEXTURE | Raster::C8888 | (numLevels > 1 ? Raster::MIPMAP : 0));
	const Word full = numLevels > 1 ? r->getNumLevels() : 1;
	MeasureTexture(GetTextureInfo(r), width, height, numLevels, full, levels);
	// Few leaves ever come near. So here only the alpha is kept, and GetLeafCores looks for their solid middles when they are wanted
	if(IsPlant(*GetTextureInfo(r)) && LeafCoresWanted()) GetTextureInfo(r)->leaves = LeafAlpha(levels[0], width, height);
#ifdef __vita__
	const Word *base = levels[0];
	// rasterUnlock uploads only level zero and asks vitaGL to build the chain.
	uint8 *to = r->lock(0, Raster::LOCKWRITE | Raster::LOCKNOFETCH);
	memcpy(to, base, width * height * 4);
	r->unlock(0);
#else
	std::vector<Word> small;	// the level that was made last
	for(Word i = 0; i < full; i++){		// librw always has all levels down to 1 x 1; those that the game does not have are never used
		Word w = width >> i ? width >> i : 1, h = height >> i ? height >> i : 1;
		uint8 *to = r->lock(i, Raster::LOCKWRITE | Raster::LOCKNOFETCH);
		if(i < numLevels){
			small.assign(levels[i], levels[i] + w * h);
		}else{	// not there in the game: the level before, half as large (the card may take it, see gSimpleFragmentSource)
			Word fromW = width >> (i - 1) ? width >> (i - 1) : 1, stepX = fromW > 1, stepY = (height >> (i - 1)) > 1 ? fromW : 0;
			std::vector<Word> large;
			large.swap(small);
			small.resize(w * h);
			for(Word y = 0; y < h; y++)
				for(Word x = 0; x < w; x++){
					const Word *p = &large[(stepY ? 2 * y : y) * fromW + (stepX ? 2 * x : x)];
					const Word q[4] = { p[0], p[stepX], p[stepY], p[stepX + stepY] }, two = 0xFF00FF;	// two bytes at a time
					const Word even = (q[0] & two) + (q[1] & two) + (q[2] & two) + (q[3] & two) + 0x20002;
					const Word odd = (q[0] >> 8 & two) + (q[1] >> 8 & two) + (q[2] >> 8 & two) + (q[3] >> 8 & two) + 0x20002;
					small[y * w + x] = (even >> 2 & two) | (odd >> 2 & two) << 8;
				}
		}
		memcpy(to, small.data(), w * h * 4);
		r->unlock(i);
	}
#endif
	gCounters.uploads++;
	return r;
}

#ifdef __vita__
bool
PrepareTexture(const TextureData &d, PreparedTexture *out)
{
	Word *levels[8], numPixels = 0;
	const Word num = d.numLevels < 1 ? 1 : d.numLevels > 7 ? 7 : d.numLevels;
	for(Word i = 1; i < num; i++)
		numPixels += 1 << ((d.logWidth > i ? d.logWidth - i : 0) + (d.logHeight > i ? d.logHeight - i : 0));
	levels[0] = (Word*)malloc(4u << (d.logWidth + d.logHeight));	// the card gets this one
	levels[1] = numPixels ? (Word*)malloc(numPixels * 4) : nil;	// the smaller ones are only looked at
	if(levels[0] == nil || (numPixels && levels[1] == nil)){
		free(levels[0]);
		free(numPixels ? levels[1] : nil);
		return false;
	}
	for(Word i = 0; i < num; i++){
		if(i > 1) levels[i] = levels[i - 1] + (1 << ((d.logWidth > i - 1 ? d.logWidth - i + 1 : 0) + (d.logHeight > i - 1 ? d.logHeight - i + 1 : 0)));
		DecodeTexture(d, i, levels[i]);
	}
	out->width = 1 << d.logWidth; out->height = 1 << d.logHeight; out->numLevels = num;
	out->pixels = levels[0];
	MeasureTexture(&out->info, out->width, out->height, num, num > 1 ? Raster::calculateNumLevels(out->width, out->height) : 1, levels);
	if(IsPlant(out->info) && LeafCoresWanted()){	// nobody waits for this thread
		uint8 *alpha = LeafAlpha(levels[0], out->width, out->height);
		if(alpha && CutLeavesWanted() && (out->info.fields = (LeafFields*)malloc(sizeof(LeafFields))))
			FindLeafFields(out->info.fields, alpha, out->width, out->height);
		if(alpha && out->info.soft <= LEAF_SOFT) FindLeafCores(&out->info.cores, alpha, out->width, out->height, LEAF_LEAST);
		free(alpha);
	}
	if(numPixels) free(levels[1]);
	return true;
}

Texture *
CreateTexture(PreparedTexture *p)
{
	Raster *r = Raster::create(p->width, p->height, 32, Raster::TEXTURE | Raster::C8888 | (p->numLevels > 1 ? Raster::MIPMAP : 0));
	*GetTextureInfo(r) = p->info;
	gl3::VitaGivePixels(r, (uint8*)p->pixels);
	p->pixels = nil;
	gCounters.uploads++;
	return r;
}
#endif

#ifdef __vita__
static void DrawSoftNow();
#endif

void
DestroyTexture(Texture *t)
{
	Own();
	DrawWaiting();
#ifdef __vita__
	DrawSoftNow();
#endif
	if(t){
		free(GetTextureInfo(t)->leaves);
		free(GetTextureInfo(t)->fields);
		delete GetTextureInfo(t)->search;
		t->destroy();
	}
}

// ----- pictures
static rw::Texture *gBeforeName;	// only names for rasters that belong to others, see Shutdown
static Surface *gStale, *gStaleFrom;	// the first one should hold what is in the second, see ShowSurface
static Surface *gFresh;		// its depth was cleared and nothing is drawn yet, see IsSky
static void Restore(Surface *s);
static Surface *gSwapped;	// for ScreenPicture: drawn to in the picture before, and that one was shown without a copy: it will be so again
static Surface *gOnScreen;	// the one that has one of the buffers
static bool IsOfScreen(Raster *r);
static void ForgetAlpha(Surface *s);

static const Surface *gComeTo;	// where the card was sent last
#ifndef __vita__
static bool gClearsDepth;	// the scene begins with that
#endif
static bool gReflected;		// the reflection was made in this picture
static const Raster *gAsideDepth;	// the small picture, while it is drawn apart and its depth is looked at after the card was somewhere else

// A scene of the card begins: does one after it need the depth that it leaves? again is what TickNeeds knows of pictures that go away to make the reflection and come back. Those that make it
// before everything else (DrawsReflectionAside) have drawn nothing of the large one yet
static inline bool StoresDepth(bool keep, bool again) { return keep && (again || !gReflected || gWay == TickNeeds::LATER); }

#ifdef __vita__
// The sheets of the rain (PRIM_SHEETS) lie over the whole picture several times. They wait until the scene is done and go to a small picture then, which the programs for the
// glow and for the effects add: see sheetsVertex in lean_shaders.h. Where that is not possible they are drawn as the game has it
enum { NO_SHEETS, SHEETS_WAIT, SHEETS_DRAWN };	// DRAWN: into the small picture, which nobody has added yet
static struct {
	int now;
	State state; std::vector<ScreenVertex> vertices;
	Surface *scene, *small;
	bool stored;	// the depth of what is drawn to now will be in the memory
	bool depth;	// the small picture has the depth of the scene: the card itself tests the sheets
	bool over;	// in this picture nothing asks for the depth of the scene any more
	Word effects;	// number of the last picture whose effects could add it
	bool mixed;	// there is something in the small picture that the scene does not shine through: its alpha says how much does
} gSheets;
// Big soft sprites, flames and smoke close to the camera, and the drops on the glass go there as well (softKind in trace_sprites.h), after the sheets
struct SoftState { State state; SoftSprite kind; bool fits; };
struct SoftOne { Half state, num; Word first; };	// corners of a fan
static struct {
	std::vector<SoftState> states;
	std::vector<SoftOne> sprites; std::vector<ScreenVertex> vertices;
	float area;	// all that could have gone there in this picture, in pictures
	bool expected;	// there was so much of it in the picture before that the depth of the scene is worth keeping, even if it does not rain
} gSoft;
const float MUCH_SOFT = 0.7f, LITTLE_SOFT = 0.35f;	// keeping and reading the depth costs as much as about half a picture
static bool TakesSheets() { return gPicture - gSheets.effects <= 1 && gl3::VitaTakesRain(); }	// the picture before had these effects: this one will
static void DrawSheetsHere();
static void AddSheets();
static void ForgetSoft() { gSoft.states.clear(); gSoft.sprites.clear(); gSoft.vertices.clear(); }
static void DrawSoftNow() { if(gSheets.now == SHEETS_WAIT && gSoft.sprites.size()) DrawSheetsHere(); }	// one of their textures goes
#endif

#ifndef __vita__
// VCS_LEANDEPTH=1: the PC has the depth and the stencil as the card of the Vita has them. That one works in scenes: a scene takes them from the memory or begins without, and leaves them
// in the memory or not (KeepDepth in gl3_vita.cpp). What was not kept is not simply gone: a later scene finds what an older one has left there
static void
ConsoleDepth(Surface *s, bool read, bool store)
{
	read &= !gClearsDepth;
	if(s->raster->width < 512 && s->raster != gAsideDepth) read = store = false;	// VitaNoDepth
	struct Scene { Camera *camera; Raster *memory, *other; bool stored; };
	static std::vector<Scene> scenes;
	Scene *now = nil;
	for(Scene &old : scenes) if(old.camera == s->camera) now = &old;
	if(now == nil){
		scenes.push_back({ s->camera, s->camera->zBuffer, nil, true });
		now = &scenes.back();
	}
	if(read && !now->stored) printf("LEANDEPTH picture %u: a scene of %d x %d reads a depth that the one before did not keep\n", gPicture, s->raster->width, s->raster->height);
	if(read && !store) store = true;	// it would have to be copied
	if(!store && now->other == nil) now->other = Raster::create(now->memory->width, now->memory->height, 0, Raster::ZBUFFER);
	s->camera->zBuffer = store ? now->memory : now->other;
	now->stored = store;
	RGBA c = makeRGBA(0, 0, 0, 0);
	if(!read) s->camera->clear(&c, Camera::CLEARZ | Camera::CLEARSTENCIL);
}
#endif

static void
ComeTo(Surface *s)	// before that
{
#ifdef __vita__
	bool again = true;
	const bool keep = gNeeds == nil || gNeeds->HasDepth(s, gWay, &again);
	if(!keep && s != gComeTo && revcs::trace::enabled(revcs::trace::LeanDepth)) s->stencilVersion = 0;	// a part of the depth
	const bool sheets = gNeeds && (gNeeds->sheets || gSoft.expected) && !gSheets.over && s->width >= 512 && TakesSheets(), store = sheets || StoresDepth(keep, again);
	gl3::VitaKeepDepth(keep, store);
	if(s->width >= 512) gSheets.stored = store;
	gReflected |= s->width == 128;
#else
	static const bool lean = getenv(GAME_ENV "LEANDEPTH") != nil;
	if(lean && s != gComeTo){
		bool again = true;
		const bool keep = gNeeds == nil || gNeeds->HasDepth(s, gWay, &again);
		if(!keep) s->stencilVersion = 0;
		ConsoleDepth(s, keep, StoresDepth(keep, again));
		gReflected |= s->width == 128;
	}
#endif
	gComeTo = s;
}

static void
Clear(Surface *s, RGBA *colour, uint32 mode)
{
#ifdef __vita__
	if(gSheets.now == SHEETS_WAIT && s == gSheets.scene && mode & Camera::CLEARZ) DrawSheetsHere();
#endif
#ifndef __vita__
	gClearsDepth = mode & Camera::CLEARZ;
	ComeTo(s);
	gClearsDepth = false;
#else
	ComeTo(s);
#endif
	s->camera->clear(colour, mode);
}

static void
SetTarget(Surface *s)
{
	DrawWaiting();
	if(s && gStale && (s == gStale || s == gStaleFrom)) Restore(gStale);
	if(s == gTarget) return;
#ifdef __vita__
	if(gSheets.now == SHEETS_WAIT) DrawSheetsHere();
#endif
	if(gTarget) gTarget->camera->endUpdate();
	gTarget = s;
	gCounters.targets++;
	if(s){
		ComeTo(s);
		s->camera->beginUpdate();
	}
}

// As librw does it, but for Frame::syncDirty: the list that it goes through is also in the hands of the game, which copies its nodes
// (Rsl_NodeDuplicateAndLinkDuplicates) while another thread may be drawing. The cameras here never move.
static void
BeginCamera(Camera *c)
{
	rw::engine->currentWorld = c->world;
	rw::engine->currentCamera = c;
	rw::engine->device.beginUpdate(c);
}

static Camera *
CreateCamera(Raster *picture, Raster *depth)
{
	Camera *c = Camera::create();
	c->setFrame(Frame::create());
	Frame::syncDirty();
	c->beginUpdateCB = BeginCamera;
	c->frameBuffer = picture;
	c->zBuffer = depth;
	return c;
}

static void
DestroyCamera(Camera *c)
{
	if(c->frameBuffer) c->frameBuffer->destroy();
	if(c->zBuffer) c->zBuffer->destroy();
	c->frameBuffer = c->zBuffer = nil;
	Frame *f = c->getFrame();
	c->setFrame(nil);
	f->destroy();
	c->destroy();
}

Surface *
CreateSurface(Word width, Word height, bool half, Word rasterWidth, Word rasterHeight)
{
	Own();
	Surface *s = new Surface;
	s->half = half;
	s->width = width; s->height = height;
	s->rasterWidth = rasterWidth ? rasterWidth : width; s->rasterHeight = rasterHeight ? rasterHeight : height;
	s->scaleX = (float)s->rasterWidth / width; s->scaleY = (float)s->rasterHeight / height;
	s->madeWidth = s->rasterWidth; s->madeHeight = s->rasterHeight; s->madeX = s->scaleX; s->madeY = s->scaleY;
	s->raster = Raster::create(s->rasterWidth, s->rasterHeight, 32, Raster::CAMERATEXTURE | Raster::C8888);
	s->depth = Raster::create(s->rasterWidth, s->rasterHeight, 0, Raster::ZBUFFER);
	s->camera = CreateCamera(s->raster, s->depth);
#ifdef __vita__
	if(width < 512) gl3::VitaNoDepth(s->raster);	// the reflections, the glow: drawn in one go, without tests
#endif
	s->copy = nil; s->spare = s->under = nil;
	s->alphaVersion = 1; s->stencilVersion = s->sameVersion = 0; s->allOne = false;
	ClearSurface(s, 0, true);
	return s;
}

void
DestroySurface(Surface *s)
{
	Own();
	DrawWaiting();
	if(s == nil) return;
	if(gStaleFrom == s) Restore(gStale);
	if(gStale == s) gStale = nil;
	if(gFresh == s) gFresh = nil;
#ifdef __vita__
	if(gSheets.scene == s){ ForgetSoft(); gSheets.now = NO_SHEETS; gSheets.scene = nil; }
#endif
	ForgetAlpha(s);
	if(gTarget == s) SetTarget(nil);
	if(gSwapped == s) gSwapped = nil;
	if(gOnScreen == s) gOnScreen = nil;
	DestroySurface(s->copy);
	if(s->spare) s->spare->destroy();
	if(s->under || IsOfScreen(s->raster)){
		s->raster = s->camera->frameBuffer = s->under;	// nil: the camera has none to destroy
		s->under = nil;
	}
	DestroyCamera(s->camera);
	delete s;
}

void GetSurfaceSize(const Surface *s, Word *width, Word *height) { *width = s->width; *height = s->height; }
void GetRasterSize(const Surface *s, Word *width, Word *height) { *width = s->madeWidth; *height = s->madeHeight; }
void GetSurfaceScale(const Surface *s, float *x, float *y) { *x = s ? s->madeX : 1.0f; *y = s ? s->madeY : 1.0f; }
static bool IsScaled(const Surface *s) { return s->rasterWidth != s->width || s->rasterHeight != s->height; }

static Word AlphaToCard(Word a) { return a >= 0x80 ? 255 : a * 255 / 128; }

// Vita: the card may begin with an empty depth buffer instead of reading the old one and clearing it. The stencil is a part of it and empty too
static void
ForgetStencil(Surface *s)
{
#ifdef REVCS_TRACE
	if(revcs::trace::enabled(revcs::trace::LeanDepth)) s->stencilVersion = 0;
#endif
}

void
ClearSurface(Surface *s, Word colour, bool depth)
{
	Own();
	DrawWaiting();
	RGBA c = makeRGBA(colour & 0xFF, colour >> 8 & 0xFF, colour >> 16 & 0xFF, AlphaToCard(colour >> 24));
	if(s == gStaleFrom) Restore(gStale);
	if(s == gStale) gStale = nil;
	SetTarget(nil);
	Clear(s, &c, Camera::CLEARIMAGE | (depth ? Camera::CLEARZ : 0));
	if(depth) gFresh = s;
	s->alphaVersion++; s->onlyStencil = false;
}

void
ClearDepth(Surface *s)
{
	Own();
	DrawWaiting();
	SetTarget(nil);
	RGBA c = makeRGBA(0, 0, 0, 0);
	Clear(s, &c, Camera::CLEARZ | (s == gStale ? Camera::CLEARIMAGE : 0));
	ForgetStencil(s);
	gFresh = s;
}

// ----- the last pass where it is shown
// The effects cover the whole picture and everything after them lies on top, so they may as well be drawn into the buffer that the screen shows next: the copy at the end of each picture
// (1.1 ms of the card at 960x544) is not needed then. These buffers are pictures like all others here and can be read until the screen has gone on by two; what is drawn first in a
// picture must never come into one of them, as the player may still see it
static float gShownPart[2];	// see EndFrame

#ifdef __vita__
static bool IsOfScreen(Raster *r) { return gl3::VitaIsOfScreen(r); }
static Raster *NextOfScreen(Word width, Word height) { return gl3::VitaNextOfScreen(width, height); }
#else
// LCS_SCREENPASS=1, to test it: three pictures instead of the buffers of the screen. The one that comes next has lost what was in it
static Raster *gOfScreen[3];
static Word gScreenTurn;
static bool IsOfScreen(Raster *r) { return r && (r == gOfScreen[0] || r == gOfScreen[1] || r == gOfScreen[2]); }
static Raster *
NextOfScreen(Word width, Word height)
{
	static const bool on = getenv(GAME_ENV "SCREENPASS") != nil;
	if(!on) return nil;
	Raster *&r = gOfScreen[gScreenTurn % 3];
	if(r && ((Word)r->width != width || (Word)r->height != height)) return nil;
	if(r == nil) r = Raster::create(width, height, 32, Raster::CAMERATEXTURE | Raster::C8888);
	return r;
}
#endif

static Raster *
ScreenPicture(const Surface *s)	// nil: not this time
{
	return s == gSwapped && gSimple && s->under == nil && gShownPart[0] == 1.0f && gShownPart[1] == 1.0f ? NextOfScreen(s->rasterWidth, s->rasterHeight) : nil;
}

static Raster *CreatePicture(const Surface *s) { return Raster::create(s->rasterWidth, s->rasterHeight, 32, Raster::CAMERATEXTURE | Raster::C8888); }

static void
TakeOwn(Surface *s)	// after ShowSurface: the next picture begins in one of its own
{
	Raster *own = s->under;
	s->under = nil;
	if(IsOfScreen(s->raster)){
		if(own == nil){ own = s->spare; s->spare = nil; }
		s->raster = s->camera->frameBuffer = own ? own : CreatePicture(s);
	}else if(own && s->spare == nil) s->spare = own;
	else if(own) own->destroy();
}

static void ResetState();
static void SetBlend(bool on, uint32 source, uint32 dest);
static gl3::Shader *GetCopyShader(bool solid);
static void DrawCopy(Raster *source, float mode, int filter, float x = 1.0f, float y = 1.0f, gl3::Shader *shader = nil);
static void
CopyToOwn(Surface *s)	// what it has from the screen would be drawn over
{
	if(gStaleFrom == s) Restore(gStale);	// as long as it is there
	Raster *old = s->raster, *own = s->under ? s->under : CreatePicture(s);
	Surface *before = gTarget;
	s->under = nil;
	SetTarget(nil);
	s->raster = s->camera->frameBuffer = own;
	SetTarget(s);
	ResetState();
	SetRenderStatePtr(TEXTURERASTER, old);
	SetBlend(false, 0, 0);
	DrawCopy(old, 0, rw::Texture::NEAREST, 1.0f, 1.0f, GetCopyShader(false));
	SetTarget(before);
}

// The two pictures change places and nothing is copied. The game expects its old picture in the one that it draws, but always covers it: only when that
// does not happen (Restore) is it copied
bool
ShowSurface(Surface *drawn, Surface *shown)
{
	Own();
	if(!gSimple || drawn->rasterWidth != shown->rasterWidth || drawn->rasterHeight != shown->rasterHeight || drawn->half != shown->half){
		if(IsOfScreen(drawn->raster)) CopyToOwn(drawn);
		return false;
	}
	DrawWaiting();
#ifdef __vita__
	AddSheets();
#endif
	Restore(drawn);
#ifdef __vita__
	if(IsOfScreen(drawn->raster)){	// here and not in EndFrame
		SetTarget(drawn);
		ResetState();
		SetBlend(false, 0, 0);
		const float copy[4] = { 2, 0, 0, 0 };
		gl3::setUniform(u_copy, copy);
		gl3::VitaDrawFPS(gCopyShader);
	}
#endif
	SetTarget(nil);
	Raster *r = drawn->raster;
	drawn->raster = drawn->camera->frameBuffer = shown->raster;
	shown->raster = shown->camera->frameBuffer = r;
	drawn->alphaVersion++; shown->alphaVersion++;
	gStale = drawn; gStaleFrom = shown;
	TakeOwn(drawn);
	gSwapped = drawn;
	gOnScreen = IsOfScreen(shown->raster) ? shown : nil;
	return true;
}

bool
ReadSurface(Surface *s, Word *pixels)
{
	Own();
	DrawWaiting();
#ifdef __vita__
	AddSheets();
#endif
	Restore(s);
	SetTarget(nil);
	uint8 *from = s->raster->lock(0, Raster::LOCKREAD);
	if(from == nil) return false;
	for(Word i = 0; i < s->rasterWidth * s->rasterHeight; i++)
		pixels[i] = from[i * 4] | from[i * 4 + 1] << 8 | from[i * 4 + 2] << 16 | (Word)((from[i * 4 + 3] * 128 + 127) / 255) << 24;
	s->raster->unlock(0);
	return true;
}

// ----- state
enum { LAST_MESH = -2 };
static int gLastLook = -1;		// what DrawLook has set and nobody changed since. LAST_MESH: DrawMeshNow, with one pass that it knows

static void
ResetState()	// for draws that do not come from the game
{
	gLastLook = -1;
	SetRenderState(ZTESTENABLE, 0);
	SetRenderState(ZWRITEENABLE, 0);
	SetRenderState(CULLMODE, CULLNONE);
	SetRenderState(STENCILENABLE, 0);
	SetRenderState(FOGENABLE, 0);
	gl3::setAlphaReplace(0);
#ifdef __vita__
	gl3::VitaScissor(0, 0, 0, 0);
	gl3::VitaSubtract(false);
#endif
}

static void
SetBlend(bool on, uint32 source, uint32 dest)	// after the texture: librw switches blending on and off with it
{
	if(on){
		SetRenderState(SRCBLEND, source);
		SetRenderState(DESTBLEND, dest);
	}
	gl3::setAlphaBlend(on);
}

static gl3::Shader *
GetCopyShader(bool solid)	// without a test; nil: the usual one, which looks at u_copy
{
#ifdef __vita__
	return gl3::VitaCopyShader(solid);
#else
	return nil;
#endif
}

struct CopyVertex { float x, y, u, v; };
static void
DrawCopyPart(Raster *source, float mode, int filter, CopyVertex *vertices, gl3::Shader *shader)
{
	static uint16 indices[6] = { 0, 1, 2, 2, 1, 3 };
	gl3::AttribDesc a = { 0, gl3::ATTRIBTYPE_FLOAT, 0, 4, sizeof(CopyVertex), 0 };
	float copy[4] = { mode, 0, 0, 0 };
	gl3::setUniform(u_copy, copy);
	SetRenderStatePtr(TEXTURERASTER, source);
	SetRenderState(TEXTUREFILTER, filter);
	SetRenderState(TEXTUREADDRESS, rw::Texture::CLAMP);
	gl3::im2dOverrideShader = shader ? shader : gCopyShader;
	gl3::im2DRenderIndexedPrimitiveCustom(PRIMTYPETRILIST, &a, 1, vertices, 4, indices, 6);
	gl3::im2dOverrideShader = nil;
}
static void
DrawCopy(Raster *source, float mode, int filter, float x, float y, gl3::Shader *shader)	// into the target that is set; x, y: the part of it, around the centre
{
	CopyVertex vertices[4] = { { -x, y, 0, 0 }, { x, y, 1, 0 }, { -x, -y, 0, 1 }, { x, -y, 1, 1 } };
	DrawCopyPart(source, mode, filter, vertices, shader);
}

// LCS_DRAWLIST=n: every draw of picture n in the log: what, shader (stages, short one), triangles, passes, and which part of the state is another one than before
#ifdef __vita__	// the part of the target that the game draws to: the card cuts off the rest, not the shader
static void
SetScissor(const State &st)
{
	const Surface *t = st.target;
	const int x0 = (int)(st.scissor & 0x7FF), x1 = (int)(st.scissor >> 16 & 0x7FF), y0 = (int)(st.scissor >> 32 & 0x7FF), y1 = (int)(st.scissor >> 48 & 0x7FF);
	if(x0 == 0 && y0 == 0 && x1 >= (int)t->width - 1 && y1 >= (int)t->height - 1){ gl3::VitaScissor(0, 0, 0, 0); return; }
	// From the first one whose middle lies in it, as with the vertices, to the last one that it touches. The scale is not exact here (the compiler divides two at once with an estimate,
	// 1.21428561 for 544 / 448): line 336 of 448 was at 407.99996 and not at 408, and one line of the radar's map stood above its mask
	const float little = 1.0f / 64.0f;
	const int left = (int)ceilf(x0 * t->scaleX - 0.5f - little), top = (int)ceilf(y0 * t->scaleY - 0.5f - little);
	const int right = (int)ceilf((x1 + 1) * t->scaleX - little), bottom = (int)ceilf((y1 + 1) * t->scaleY - little);
	gl3::VitaScissor(left, top, right > left ? right - left : 1, bottom > top ? bottom - top : 1);
}
#endif

static int gListedPicture = -2;	// -2: not asked yet, -1: none

static void
ListDrawNow(const char *what, const State &st, const void *mesh, Word stages, int how, Word numIndices, int pass)
{
	static State last;
	static const void *lastMesh;
	if(gListedPicture == -2){
		const char *wanted = getenv(GAME_ENV "DRAWLIST");
		gListedPicture = wanted ? atoi(wanted) : -1;
	}
	if(gPicture != (Word)gListedPicture) return;
	printf("DRAW %s stages %x how %d indices %u pass %d mesh %p texture %p%s%s%s%s%s%s%s%s\n", what, stages, how, numIndices, pass, mesh, (void*)st.texture, mesh != lastMesh ? " MESH" : "", st.texture != last.texture ? " TEXTURE" : "",
		st.alpha != last.alpha ? " ALPHA" : "", st.test != last.test ? " TEST" : "", st.tex1 != last.tex1 ? " TEX1" : "", st.clamp != last.clamp ? " CLAMP" : "", st.target != last.target ? " TARGET" : "", st.prim & 0x40 ? " mixed" : " opaque");
	if(st.prim & 0x40 || what[0] == 'm') printf("MIXED test %llx alpha %llx zbuf %llx\n", st.test, st.alpha, st.zbuf);
	last = st; lastMesh = mesh;
}

static inline void
ListDraw(const char *what, const State &st, const void *mesh, Word stages, int how, Word numIndices, int pass)
{
	if(gListedPicture != -1) ListDrawNow(what, st, mesh, stages, how, numIndices, pass);
}

#define BITS(r, at, n) ((Word)((r) >> (at)) & ((1u << (n)) - 1))

// The water asks for the alpha of the picture: the game sets all of it and takes it away inside of the boats, with draws that change nothing else. The card cannot look at it, so
// MarkAlpha copies the picture to have it in the stencil. That is one more pass over the whole picture, and the large one is written and read again in the middle: 17 ms of the card in place of
// 9 beside a yacht. But the card can note in the stencil at once where those draws are seen. Then the alpha itself is not written at all
static inline bool
HullsToStencil()
{
#ifdef REVCS_TRACE
	return gSimple && revcs::trace::enabled(revcs::trace::LeanDepth);
#else
	static const bool wanted = !getenv(GAME_ENV "HULLS") || atoi(getenv(GAME_ENV "HULLS"));
	return gSimple && wanted;
#endif
}

static bool
IsAlphaAlone(const State &st)	// writes nothing else, and for each pixel that is not hidden
{
	return st.frame >> 32 == 0xFFFFFF && BITS(st.zbuf, 32, 1) && !BITS(st.test, 14, 1) && (!BITS(st.test, 0, 1) || BITS(st.test, 1, 3) == 1) && !(st.prim & PRIM_SHEETS) &&
		!st.textureSurface && (!(st.prim & 0x10) || BITS(st.tex0, 35, 2) == 0);
}

template<class V> static bool
TakesAlphaAway(const State &st, const V *vertices, Word num)	// alpha 0 all over it, whatever the texture has
{
	if(num == 0 || !IsAlphaAlone(st)) return false;
	for(Word i = 0; i < num; i++) if(vertices[i].colour[3] != 0) return false;
	return true;
}

static bool KnowsAlpha(const Surface *s) { return s->sameVersion == s->alphaVersion || s->stencilVersion == s->alphaVersion; }

static bool gTakesAlpha;	// for Prepare: this draw does, and KnowsAlpha

static Raster *
CopyOf(Surface *s)	// a picture cannot be read while it is drawn to
{
	if(s->copy == nil){
		s->copy = CreateSurface(s->width, s->height, s->half, s->rasterWidth, s->rasterHeight);
#ifdef __vita__
		gl3::VitaNoDepth(s->copy->raster);
#endif
	}
	Surface *before = gTarget;
	gCounters.copies++;
	NAME_PASS(Copy);
	ClearSurface(s->copy, 0, true);	// nothing of the old one is read
	SetTarget(s->copy);
	ResetState();
	gl3::setAlphaBlend(0);
	SetRenderStatePtr(TEXTURERASTER, s->raster);
	SetBlend(false, 0, 0);
	DrawCopy(s->raster, 0, rw::Texture::NEAREST, 1.0f, 1.0f, GetCopyShader(false));
	SetTarget(before);
	return s->copy->raster;
}

static void
MarkAlpha(Surface *s)	// alpha >= 0x80 of the picture -> stencil 1, for the test of the destination alpha
{
	if(s->onlyStencil) NotSupported("TEST: destination alpha, after the stencil was lost", s->alphaVersion);	// boats would have water inside. Does not happen in the game
	Raster *copy = CopyOf(s);
	gCounters.marks++;
	SetTarget(nil);
	RGBA c = makeRGBA(0, 0, 0, 0);
	Clear(s, &c, Camera::CLEARSTENCIL);
	SetTarget(s);
	ResetState();
	SetRenderState(STENCILENABLE, 1);
	SetRenderState(STENCILFUNCTION, STENCILALWAYS);
	SetRenderState(STENCILFUNCTIONREF, 1);
	SetRenderState(STENCILFUNCTIONMASK, 0xFF);
	SetRenderState(STENCILFUNCTIONWRITEMASK, 0xFF);
	SetRenderState(STENCILPASS, STENCILREPLACE);
	SetRenderState(STENCILFAIL, STENCILKEEP);
	SetRenderState(STENCILZFAIL, STENCILKEEP);
	SetRenderStatePtr(TEXTURERASTER, copy);
	SetBlend(true, BLENDZERO, BLENDONE);
	DrawCopy(copy, 1, rw::Texture::NEAREST);
	SetRenderState(STENCILENABLE, 0);
	s->stencilVersion = s->alphaVersion;
	s->stencilNone = false;
}

static void
Restore(Surface *s)
{
	if(s == nil || s != gStale) return;
	gStale = nil;
	Surface *before = gTarget;
	gCounters.copies++;
	NAME_PASS(Copy);
	SetTarget(s);
	ResetState();
	SetRenderStatePtr(TEXTURERASTER, gStaleFrom->raster);
	SetBlend(false, 0, 0);
	DrawCopy(gStaleFrom->raster, 0, rw::Texture::NEAREST, 1.0f, 1.0f, GetCopyShader(false));
	SetTarget(before);
}

enum { MAX_PASSES = 4 };
struct Pass { float test, split; bool colour, depth, stencilZero, stencilOne; };	// test, split: see S_TEST in shaders.cpp
struct Prepared {
	float pixel[12][4];
	Pass passes[MAX_PASSES];
	int numPasses;
	bool blend, replaceAlpha, destAlpha;
	uint32 source, dest;
	bool subtract;		// Vita: the card subtracts, picture - source
	bool zTest, wantOne;	// wantOne: this is in the stencil where it may draw
	Byte toStencil;		// 1, 2: only writes 0, 1 there
	Raster *raster;		// of the texture
	bool linear;		// the card filters
	uint32 wrapU, wrapV;
	float place[4];		// u_target
	Raster *before;	// the target as it was, for the shader that blends by itself; nil: the card blends
};

static void
BindPrepared(const State &st, Raster *raster, const Prepared &p)
{
	SetTarget(st.target);
	gLastLook = -1;
	SetRenderStatePtr(TEXTURERASTER, raster);
#ifdef __vita__
	SetScissor(st);
#endif
	if(p.linear){
		SetRenderState(TEXTUREFILTER, rw::Texture::LINEARMIPLINEAR);
		SetRenderState(rw::TEXTUREADDRESSU, p.wrapU);
		SetRenderState(rw::TEXTUREADDRESSV, p.wrapV);
#ifdef __vita__
	}else if(p.pixel[0][2] != 0.0f){
		SetRenderState(TEXTUREFILTER, BITS(st.tex1, 5, 1) ? rw::Texture::LINEAR : rw::Texture::NEAREST);
		SetRenderState(rw::TEXTUREADDRESSU, p.pixel[1][2] == 0.0f ? rw::Texture::WRAP : rw::Texture::CLAMP);
		SetRenderState(rw::TEXTUREADDRESSV, p.pixel[1][3] == 0.0f ? rw::Texture::WRAP : rw::Texture::CLAMP);
#endif
	}else
		SetRenderState(TEXTUREFILTER, rw::Texture::NEAREST);
	SetRenderState(CULLMODE, CULLNONE);
	SetRenderState(ZTESTENABLE, p.zTest);
	gl3::setUniform(u_target, p.place);
}

// The registers -> constants of the shader and passes. False: nothing would be drawn
static bool
Prepare(const State &st, bool cut, float nearZ, float farZ, Prepared *p, bool exact = false, bool dry = false, bool ahead = false)	// dry: only p, nothing is set. ahead: by the thread of the game, for later
{
	memset(p, 0, sizeof(*p));
	const bool takesAlpha = !dry && gTakesAlpha;
	if(takesAlpha) gTakesAlpha = false;
	Surface *target = st.target;
	if(target == nil) return false;
	if(dry && (st.textureSurface == target || BITS(st.test, 14, 1))) return false;
	const float scaleX = ahead ? target->madeX : target->scaleX, scaleY = ahead ? target->madeY : target->scaleY;
	const bool scaled = scaleX != 1.0f || scaleY != 1.0f;
	if(!dry){ Restore(target); Restore(st.textureSurface); }
	Word mask = (Word)(st.frame >> 32);
	bool writeColour = (mask & 0xFFFFFF) != 0xFFFFFF, writeAlpha = mask >> 24 != 0xFF;
	if((mask & 0xFFFFFF) != 0 && writeColour) NotSupported("FRAME: a mask for single bits", mask);
	bool writeZ = !BITS(st.zbuf, 32, 1);

	// texture
	float (*f)[4] = p->pixel;
	bool textured = (st.prim & 0x10) != 0 && (st.texture || st.textureSurface);
	Raster *raster = nil;
	float width = 1, height = 1;
	f[11][0] = scaleX; f[11][1] = scaleY;
	if(textured){
		width = (float)(1 << BITS(st.tex0, 26, 4)); height = (float)(1 << BITS(st.tex0, 30, 4));
		if(st.textureSurface) raster = st.textureSurface == target ? CopyOf(target) : st.textureSurface->raster;
		else raster = st.texture;
	}
	f[0][0] = (float)BITS(st.tex0, 35, 2); f[0][1] = (float)BITS(st.tex0, 34, 1); f[0][2] = textured; f[0][3] = (st.prim & 0x20) != 0;
	f[1][0] = width; f[1][1] = height; f[1][2] = (float)BITS(st.clamp, 0, 2); f[1][3] = (float)BITS(st.clamp, 2, 2);
	f[2][0] = (float)BITS(st.clamp, 4, 10); f[2][1] = (float)BITS(st.clamp, 14, 10); f[2][2] = (float)BITS(st.clamp, 24, 10); f[2][3] = (float)BITS(st.clamp, 34, 10);
	if(textured && st.textureSurface && IsScaled(st.textureSurface)){	// a vertex at pixel x of the target means x + 0.5 of the texture: in both the middle of a pixel
		const Surface *s = st.textureSurface;
		f[1][0] = width * s->scaleX; f[1][1] = height * s->scaleY; f[1][2] = f[1][3] = 1.0f;	// the size is no power of 2: no repetition
		if(!cut){
			f[11][2] = 0.5f * s->scaleX * (1.0f - 1.0f / scaleX);
			f[11][3] = 0.5f * s->scaleY * (1.0f - 1.0f / scaleY);
		}
	}
	Word last = BITS(st.tex1, 2, 3);
	if(!st.texture) last = 0;
	else if(last > GetTextureInfo(st.texture)->numLevels - 1u) last = GetTextureInfo(st.texture)->numLevels - 1u;
	int k = (int)BITS(st.tex1, 32, 12); if(k & 0x800) k -= 0x1000;
	f[3][0] = (float)(1 << BITS(st.tex1, 19, 2)); f[3][1] = k / 16.0f; f[3][2] = (float)last; f[3][3] = (float)BITS(st.tex1, 0, 1);
	if(scaled && f[3][3] == 0.0f){	// the level for the pixels that are there
		static struct { float x, y, level; } known[2];	// a scale stays, and this comes once for each draw. Two: the thread of the game prepares ahead while another one draws
		auto &k = known[ahead];
		if(k.x != scaleX || k.y != scaleY) k = { scaleX, scaleY, log2f(sqrtf(scaleX * scaleY)) };
		f[3][1] -= k.level;
	}
	f[4][0] = (float)BITS(st.tex1, 5, 1); f[4][1] = (float)BITS(st.tex1, 6, 3); f[4][2] = !st.textureSurface ? 255.0f : st.textureSurface->half ? 0.0f : 128.0f; f[4][3] = cut;
	f[6][0] = (float)BITS(st.fogColour, 0, 8); f[6][1] = (float)BITS(st.fogColour, 8, 8); f[6][2] = (float)BITS(st.fogColour, 16, 8);
	f[8][0] = (float)BITS(st.scissor, 0, 11); f[8][1] = (float)BITS(st.scissor, 32, 11); f[8][2] = (float)BITS(st.scissor, 16, 11); f[8][3] = (float)BITS(st.scissor, 48, 11);
	f[9][0] = nearZ; f[9][1] = farZ;

	// blending: (A - B) * C + D
	if(!writeColour){
		p->blend = true; p->source = BLENDZERO; p->dest = BLENDONE;
	}else if(exact && (st.prim & 0x40)){
		for(int i = 0; i < 4; i++) f[10][i] = (float)BITS(st.alpha, i * 2, 2);
		f[7][3] = (float)BITS(st.alpha, 32, 8);
		p->before = CopyOf(target);
	}else if(st.prim & 0x40){
		Word a = BITS(st.alpha, 0, 2), b = BITS(st.alpha, 2, 2), c = BITS(st.alpha, 4, 2), d = BITS(st.alpha, 6, 2);
		if(a == 3) a = 2; if(b == 3) b = 2; if(c == 3) c = 2; if(d == 3) d = 2;
		Word fix = BITS(st.alpha, 32, 8);
		f[7][2] = c == 0; f[7][3] = (float)fix;
		float inAlpha = c == 0 ? 0.0f : 2.0f;	// the alpha of the source is there anyway
		if(c == 1){	// alpha of the picture
			if(a == 0 && b == 1 && d == 1){ p->blend = true; p->source = BLENDDESTALPHA; p->dest = BLENDINVDESTALPHA; }
			else if(a == 0 && b == 2 && d == 1){ p->blend = true; p->source = BLENDDESTALPHA; p->dest = BLENDONE; }
			else NotSupported("ALPHA with destination alpha", (Word)st.alpha & 0xFF);
		}else if(a == b){
			if(d == 1){ p->blend = true; p->source = BLENDZERO; p->dest = BLENDONE; }
			else if(d == 2){ p->blend = true; p->source = BLENDZERO; p->dest = BLENDZERO; }
		}else if(a == 0 && b == 1 && d == 1){ p->blend = true; p->source = BLENDSRCALPHA; p->dest = BLENDINVSRCALPHA; f[7][0] = inAlpha; }
		else if(a == 0 && b == 2 && d == 1){ p->blend = true; p->source = BLENDONE; p->dest = BLENDONE; f[7][0] = 1; }
		else if(a == 0 && b == 2 && d == 2) f[7][0] = 1;
		else if(a == 1 && b == 2 && d == 2){ p->blend = true; p->source = BLENDZERO; p->dest = BLENDSRCALPHA; f[7][0] = inAlpha; }
		else if(a == 1 && b == 2 && d == 0){ p->blend = true; p->source = BLENDONE; p->dest = BLENDSRCALPHA; f[7][0] = inAlpha; }
		else if(a == 1 && b == 0 && d == 0){ p->blend = true; p->source = BLENDINVSRCALPHA; p->dest = BLENDSRCALPHA; f[7][0] = inAlpha; }
		else if(a == 1 && b == 2 && d == 1){ p->blend = true; p->source = BLENDDESTCOLOR; p->dest = BLENDONE; f[7][0] = 3; }
#ifdef __vita__
		else if(a == 2 && b == 0 && d == 1){ p->blend = true; p->source = BLENDONE; p->dest = BLENDONE; f[7][0] = 1; p->subtract = true; }
#endif
		else if(a == 2 && b == 1 && d == 1){ p->blend = true; p->source = BLENDZERO; p->dest = BLENDINVSRCALPHA; f[7][0] = inAlpha; }
		else NotSupported("ALPHA", (Word)st.alpha & 0xFF);
	}

	// tests
	bool zte = BITS(st.test, 16, 1);
	Word ztst = zte ? BITS(st.test, 17, 2) : 1;
	if(ztst == 0) return false;
	if(ztst == 3) NotSupported("TEST: GREATER for the depth, GEQUAL is used", 3);
	p->zTest = ztst >= 2;
	Word atst = BITS(st.test, 0, 1) ? BITS(st.test, 1, 3) : 1, fail = BITS(st.test, 12, 2);
	f[5][0] = (float)atst; f[5][1] = (float)BITS(st.test, 4, 8);
	Pass whole = { 0, 0, writeColour || writeAlpha, writeZ, false, false };
	if(atst == 1){
		p->passes[p->numPasses++] = whole;
	}else{
		Pass good = whole, bad = whole;
		good.test = 1; bad.test = 2;
		switch(fail){
		case 0: bad.colour = bad.depth = false; break;
		case 1: bad.depth = false; break;
		case 2: bad.colour = false; break;
		case 3: bad.depth = false; if(writeAlpha) NotSupported("TEST: RGB_ONLY, alpha is written too", 3); break;
		}
		if(good.colour == bad.colour && good.depth == bad.depth)
			p->passes[p->numPasses++] = whole;
		else{
			if(atst != 0 && (good.colour || good.depth)) p->passes[p->numPasses++] = good;
			if(bad.colour || bad.depth) p->passes[p->numPasses++] = bad;
		}
	}
	int n = 0;
	for(int i = 0; i < p->numPasses; i++)
		if(p->passes[i].colour || p->passes[i].depth) p->passes[n++] = p->passes[i];
	p->numPasses = n;
	if(n == 0) return false;

	// alpha of the picture: the stencil has to follow what is written to it
	if(gSimple && BITS(st.test, 14, 1) && !writeAlpha && target->sameVersion == target->alphaVersion){	// the same for all pixels
		if(target->allOne != (BITS(st.test, 15, 1) != 0)) return false;
	}else if(BITS(st.test, 14, 1)){
		p->destAlpha = true;
		if(target->stencilVersion != target->alphaVersion) MarkAlpha(target);
		p->wantOne = (BITS(st.test, 15, 1) != 0) != target->stencilNone;
		if(writeAlpha){
			Prepared old = *p;
			p->numPasses = 0;
			for(int i = 0; i < old.numPasses; i++){
				Pass a = old.passes[i], b = a;
				if(!a.colour){ p->passes[p->numPasses++] = a; continue; }
				a.split = 1; b.split = 2;
				(target->stencilNone ? b : a).stencilOne = !p->wantOne; (target->stencilNone ? a : b).stencilZero = p->wantOne;
				p->passes[p->numPasses++] = a;
				p->passes[p->numPasses++] = b;
			}
		}
	}else if(takesAlpha && p->numPasses == 1){	// see HullsToStencil
		if(target->stencilVersion != target->alphaVersion){	// all pixels are the same
			if(!target->allOne) return false;
			RGBA c = makeRGBA(0, 0, 0, 0);
			SetTarget(target);
			Clear(target, &c, Camera::CLEARSTENCIL);
			target->stencilNone = true;
		}
		p->toStencil = target->stencilNone ? 2 : 1;
		p->passes[0].colour = false;
		target->onlyStencil = true;
		target->stencilVersion = ++target->alphaVersion;
#ifdef REVCS_TRACE
		revcs::trace::hit(revcs::trace::LeanDepth);
#endif
	}else if(writeAlpha && !dry)
		target->alphaVersion++;

	p->raster = raster;
	// More pixels than the game knows: nobody compares them with those of the GS. The card filters by itself, one read in place of eight, and finer
	Word mag = BITS(st.tex1, 5, 1), min = BITS(st.tex1, 6, 3);
	if(textured && (gSimple || scaled) && mag == 1 && (min == 1 || min >= 4) && f[1][2] < 2 && f[1][3] < 2 && f[4][2] != 0.0f){
		f[7][1] = 1;
		p->linear = true;
		p->wrapU = f[1][2] == 0 ? rw::Texture::WRAP : rw::Texture::CLAMP;
		p->wrapV = f[1][3] == 0 ? rw::Texture::WRAP : rw::Texture::CLAMP;
	}
	p->replaceAlpha = writeAlpha && f[7][0] != 2.0f;
	float t[4] = { 2.0f / target->width, 2.0f / target->height, scaled ? 0.5f / scaleX : 0.5f, scaled ? 0.5f / scaleY : 0.5f };
	if(scaled && t[2] == 0.5f && t[3] == 0.5f) t[2] = 0.50001f;
	memcpy(p->place, t, sizeof(t));
	if(!dry) BindPrepared(st, raster, *p);
	return true;
}

static void
SetPass(Prepared *p, int i)
{
	gLastLook = -1;
	Pass &pass = p->passes[i];
	p->pixel[5][2] = pass.test; p->pixel[5][3] = pass.split;
	if(!gSimple) gl3::setUniform(u_pixel, p->pixel);
	SetRenderState(ZWRITEENABLE, pass.depth);
	gl3::setAlphaReplace(pass.colour && p->replaceAlpha);
	if(pass.colour) SetBlend(p->blend, p->source, p->dest);
	else SetBlend(true, BLENDZERO, BLENDONE);
#ifdef __vita__
	gl3::VitaSubtract(pass.colour && p->subtract);
#endif
	SetRenderState(STENCILENABLE, p->destAlpha || p->toStencil);
	if(p->toStencil){
		SetRenderState(STENCILFUNCTION, STENCILALWAYS);
		SetRenderState(STENCILFUNCTIONREF, p->toStencil - 1);
		SetRenderState(STENCILFUNCTIONMASK, 0xFF);
		SetRenderState(STENCILFUNCTIONWRITEMASK, 0xFF);
		SetRenderState(STENCILFAIL, STENCILKEEP);
		SetRenderState(STENCILZFAIL, STENCILKEEP);
		SetRenderState(STENCILPASS, STENCILREPLACE);
	}
	if(p->destAlpha){
		SetRenderState(STENCILFUNCTION, STENCILEQUAL);
		SetRenderState(STENCILFUNCTIONREF, p->wantOne);
		SetRenderState(STENCILFUNCTIONMASK, 0xFF);
		SetRenderState(STENCILFUNCTIONWRITEMASK, 0xFF);
		SetRenderState(STENCILFAIL, STENCILKEEP);
		SetRenderState(STENCILZFAIL, STENCILKEEP);
		SetRenderState(STENCILPASS, pass.stencilZero ? STENCILZERO : pass.stencilOne ? STENCILINCSAT : STENCILKEEP);
	}
	gCounters.draws++;
}

static float gSimpleNow[4][4];	// the constants that SimplePass has set last

// The usual cases with the short shader, when the program wants that: hardware filter, modulation, no part of the target cut off, no test of the alpha of the picture.
// Gives which of the shaders (SIMPLE_...) after setting its constants, or -1: the complete one has to do it
static int
SimplePass(const State &st, const Prepared &p, int i, float (*out)[4] = nil, float *outPlace = nil)	// out, outPlace: for the constants (u_simple, u_place), instead of setting them. Then it changes nothing else
{
	const float (*f)[4] = p.pixel;
	const Surface *target = st.target;
	const Pass &pass = p.passes[i];
	int how = 0;
	if(!gSimple || p.before || pass.split != 0.0f || f[7][0] == 3.0f) return -1;
#ifndef __vita__	// there the card cuts off
	if(f[8][0] > 0.0f || f[8][1] > 0.0f || f[8][2] < target->width - 1 || f[8][3] < target->height - 1) return -1;
#endif
	float s[4][4];
	memset(s, 0, sizeof(s));
	const float fixed = f[7][3] / 128.0f;
	const bool isAlpha = f[7][2] != 0.0f;
	s[0][0] = f[7][0] != 1.0f ? 1.0f : isAlpha ? 0.0f : fixed; s[0][1] = f[7][0] == 1.0f && isAlpha;
	s[0][2] = f[7][0] == 2.0f && !isAlpha ? fixed : 0.0f; s[0][3] = f[7][0] != 2.0f || isAlpha;
	if(f[0][2] != 0.0f && (pass.colour || pass.test != 0.0f)){
		float place[4] = { 1.0f, 1.0f, 0.0f, 0.0f };	// s, t of the game -> of the raster: factor, offset
		if(f[0][0] != 0.0f && !(f[0][0] == 1.0f && f[0][1] == 0.0f && f[4][3] != 0.0f)) return -1;	// not modulated. Reflections on cars have the colour of the texture: DrawMeshNow tells the vertex program
		if(st.textureSurface){	// a picture may be smaller than its texture in the game, and have more pixels
			const Raster *raster = p.raster;
			if(f[4][2] == 0.0f && f[0][1] != 0.0f) return -1;	// alpha of 16 bits
			if(f[7][1] == 0.0f && (f[4][0] != 0.0f || (f[4][1] != 0.0f && f[4][1] != 1.0f))) return -1;
			place[0] = f[1][0] / raster->width; place[1] = f[1][1] / raster->height;
			if(f[1][2] == 0.0f && place[0] != 1.0f || f[1][3] == 0.0f && place[1] != 1.0f) return -1;	// repeated
			place[2] = -f[11][2] / raster->width; place[3] = -f[11][3] / raster->height;
			SetRenderState(rw::TEXTUREADDRESSU, f[1][2] == 0 ? rw::Texture::WRAP : rw::Texture::CLAMP);
			SetRenderState(rw::TEXTUREADDRESSV, f[1][3] == 0 ? rw::Texture::WRAP : rw::Texture::CLAMP);
		}else if(f[7][1] == 0.0f || (int)f[1][0] != st.texture->width || (int)f[1][1] != st.texture->height) return -1;	// not filtered by the card
		if(out == nil) gl3::setUniform(u_place, place);
		else if(outPlace) memcpy(outPlace, place, sizeof(place));
		how |= SIMPLE_TEXTURED;
		s[1][0] = f[0][1] == 0.0f; s[1][1] = f[0][1] != 0.0f ? f[4][2] / 128.0f : 0.0f;
		if(f[4][1] >= 4.0f && f[4][3] == 0.0f){	// levels; not for models, there the card finds them
			s[2][0] = f[3][1]; s[2][1] = f[3][3] == 0.0f ? f[3][0] : 0.0f; s[2][2] = f[3][2];
		}
	}
	s[1][2] = f[0][3] == 0.0f;
	if(pass.test != 0.0f){
		if(f[5][0] != 5.0f && f[5][0] != 6.0f) return -1;	// GEQUAL, GREATER
		how |= SIMPLE_TEST;
		s[1][3] = (f[5][1] + (f[5][0] == 6.0f) - 0.25f) / 128.0f;	// whole numbers there
		s[2][3] = pass.test == 1.0f ? 1.0f : -1.0f;
	}
	s[3][0] = f[6][0] / 255.0f; s[3][1] = f[6][1] / 255.0f; s[3][2] = f[6][2] / 255.0f;
	if(s[0][0] == 1.0f && s[0][1] == 0.0f && s[0][2] == 0.0f && s[0][3] == 1.0f) how |= SIMPLE_DIRECT;
	if(out) memcpy(out, s, sizeof(s));
	else{
		memcpy(gSimpleNow, s, sizeof(s));
		gl3::setUniform(u_simple, s);
	}
	return how;
}

// ----- drawing
// The card rounds after the multiplication of the blending, the GS cuts off. That is half a step for each layer, but where a picture is drawn into the next one
// (trails, glow) it adds up from picture to picture. These few draws blend in the shader, with a copy of the target. Their triangles do not lie over each other
// The bloom of VCS (PictureEffects.cpp) subtracts a colour from the picture, (0 - source) * FIX + picture; the card has no blending for it, so that is done here too
static bool Subtracts(const State &state) { return (state.prim & 0x40) && (state.alpha & 0x3) == 2 && (state.alpha >> 2 & 0x3) == 0; }
#ifdef __vita__
static bool ExactBlending(const State &state) { return false; }
static void
SetCompletePlace(const Prepared &p)	// SimplePass gave up: u_place for the complete shader, whose vertex program is the short one
{
	float place[4] = { 1.0f, 1.0f, 0.0f, 0.0f };
	if(p.raster){
		place[0] = p.pixel[1][0] / p.raster->width; place[1] = p.pixel[1][1] / p.raster->height;
		place[2] = -p.pixel[11][2] / p.raster->width; place[3] = -p.pixel[11][3] / p.raster->height;
	}
	gl3::setUniform(u_place, place);
}
#else
static bool ExactBlending(const State &state) { return ((!gSimple && state.textureSurface != nil) || Subtracts(state)) && (state.frame >> 32 & 0xFFFFFF) == 0; }
#endif

static gl3::Shader *GetSimpleScreenShader(int how);
static gl3::Shader *GetFlatShader();

static bool
IsSameState(const State &a, const State &b)
{
	const Long level = 3ull << 19 | 0xFFFull << 32;
	Long tex1 = a.tex1 ^ b.tex1;
	if(BITS(a.tex1, 6, 3) >= 4 && BITS(b.tex1, 6, 3) >= 4) tex1 &= ~level;
	return tex1 == 0 && a.texture == b.texture && a.test == b.test && a.alpha == b.alpha && a.zbuf == b.zbuf && a.frame == b.frame && a.clamp == b.clamp && a.tex0 == b.tex0 &&
		a.scissor == b.scissor && a.fogColour == b.fogColour && a.prim == b.prim && a.textureSurface == b.textureSurface && a.target == b.target;
}

static bool
IsAllOne(const ScreenVertex *vertices, Word numVertices)
{
	for(Word i = 0; i < numVertices; i++)
		if((*(const Word*)vertices[i].colour ^ 0x80808080) != 0) return false;
	return true;
}

// Nothing but colour * texture, without perspective, fog or smaller levels: after SimplePass. The clouds are drawn like that, many over each other,
// and were a third of the time of the card in the park
static bool
IsFlat(int how, const ScreenVertex *vertices, Word numVertices)
{
	const float (*s)[4] = gSimpleNow;
	if(how != (SIMPLE_TEXTURED | SIMPLE_DIRECT) || s[1][2] == 0.0f || (s[2][0] > 0.0f && s[2][2] > 0.0f)) return false;
	for(Word i = 0; i < numVertices; i++)
		if(vertices[i].q != 1.0f) return false;
	return true;
}

#ifdef __vita__
static float gTakeOff;		// what the next picture is to be made darker by, 0 to 1: see DrawSoftGlow. 0 again when that was done
#endif
static gl3::Shader *
GetPictureShader(int how, const ScreenVertex *vertices, Word numVertices)
{
	const bool flat = IsFlat(how, vertices, numVertices);
#ifdef __vita__
	if(how == SIMPLE_DIRECT && gSimpleNow[1][2] != 0.0f)
		if(gl3::Shader *s = gl3::VitaShortPicture(2)) return s;
	if(how == (SIMPLE_TEXTURED | SIMPLE_DIRECT) && gSimpleNow[1][2] != 0.0f && gSimpleNow[1][0] == 0.0f && gTakeOff == 0.0f){	// no fog, the alpha is a multiple of the one of the texture
		Word other = 0, i = 0;
		for(; i < numVertices; i++){	// the numbers of the floats: an explosion has thousands of corners
			Word q;
			memcpy(&q, &vertices[i].q, 4);
			if((int)q < 0x00800000) break;	// not above 0
			other |= q ^ 0x3F800000;
		}
		if(i == numVertices)
			if(gl3::Shader *s = gl3::VitaShortPicture(other ? 1 : 0)) return s;
	}
	if(flat && gTakeOff > 0.0f){
		gl3::Shader *s = gl3::VitaPictureLess(gTakeOff, gSheets.now == SHEETS_DRAWN ? gSheets.small->raster : nil, gSheets.mixed);
		gTakeOff = 0.0f;
		return s;
	}
	if(flat || (how == (SIMPLE_TEXTURED | SIMPLE_DIRECT) && gSimpleNow[1][2] != 0.0f))
		if(gl3::Shader *s = gl3::VitaPictureShader(!flat)) return s;
#endif
	return flat ? GetFlatShader() : GetSimpleScreenShader(how);
}

static bool IsTestOff(Long test) { return !BITS(test, 14, 1) && (!BITS(test, 0, 1) || BITS(test, 1, 3) == 1) && (!BITS(test, 16, 1) || BITS(test, 17, 2) == 1); }

// A picture over the whole target that nothing of the old one shows through: without this the card reads the old one first
static bool CoversTarget(const State &st, const ScreenVertex *v, Word numVertices, const Half *indices);
static bool
IsWholeTarget(const State &st, const ScreenVertex *v, Word numVertices, const Half *indices)
{
	const Surface *t = st.target;
	return t != gTarget && t != st.textureSurface && st.textureSurface && !(st.prim & 0x40) && st.frame >> 32 == 0 && CoversTarget(st, v, numVertices, indices);
}

static bool
IsMixed(const State &st)	// is what was there before still to be seen? The sky is drawn with the blending switched on, but with colour * 1 + 0
{
	const Word a = (Word)st.alpha;
	if(!(st.prim & 0x40)) return false;
	return BITS(a, 4, 2) == 1 || BITS(a, 6, 2) == 1 || (BITS(a, 0, 2) != BITS(a, 2, 2) && (BITS(a, 0, 2) == 1 || BITS(a, 2, 2) == 1));
}

static bool
CanCoverTarget(const State &st)	// something with that state, wherever its corners are
{
	const Surface *t = st.target;
	return t && IsTestOff(st.test) && !BITS(st.scissor, 0, 11) && !BITS(st.scissor, 32, 11) && BITS(st.scissor, 16, 11) >= t->width - 1 && BITS(st.scissor, 48, 11) >= t->height - 1;
}

static bool
CoversTarget(const State &st, const ScreenVertex *v, Word numVertices, const Half *indices)
{
	const Surface *t = st.target;
	if(numVertices != 4 || indices || !CanCoverTarget(st)) return false;
	int corners = 0;
	for(int i = 0; i < 4; i++){
		const bool left = v[i].x <= 0.0f, up = v[i].y <= 0.0f;
		if((!left && v[i].x < t->width) || (!up && v[i].y < t->height)) return false;
		corners |= 1 << (left + 2 * up);
	}
	return corners == 15;
}

// The alpha of all pixels that IsWithoutColour only noted. Where the game now changes the alpha of some pixels alone (the inside of boats, where no water is
// drawn), the others need it too: without it there was no water in front of the sky as soon as a boat was near
static struct { Surface *target; State state; Primitive primitive; ScreenVertex vertices[4]; } gUnwritten;
static void DrawScreenNow(const State &given, Primitive primitive, const ScreenVertex *vertices, Word numVertices, const Half *indices, Word numIndices);

static void ForgetAlpha(Surface *s) { if(gUnwritten.target == s) gUnwritten.target = nil; }

static void
WriteAlpha(const State &st)	// before a draw
{
	Surface *target = st.target;
	if(target == nil || gUnwritten.target != target || st.frame >> 56 == 0xFF || (st.frame >> 32 & 0xFFFFFF) != 0xFFFFFF) return;
	gUnwritten.target = nil;	// first: drawing comes back here
	if(target->sameVersion != target->alphaVersion) return;
	DrawScreenNow(gUnwritten.state, gUnwritten.primitive, gUnwritten.vertices, 4, nil, 0);
}

static void
DrawScreenNow(const State &given, Primitive primitive, const ScreenVertex *vertices, Word numVertices, const Half *indices, Word numIndices)
{
	const bool takesAlpha = HullsToStencil() && TakesAlphaAway(given, vertices, numVertices) && given.target && KnowsAlpha(given.target);
	if(!takesAlpha) WriteAlpha(given);
	static const PrimitiveType types[] = { PRIMTYPELINELIST, PRIMTYPEPOLYLINE, PRIMTYPETRILIST, PRIMTYPETRISTRIP, PRIMTYPETRIFAN };
	Prepared p;
	State state = given;
	if(state.target == gStale && gStale && !IsMixed(state) && state.frame >> 32 == 0 && CoversTarget(state, vertices, numVertices, indices)) gStale = nil;
	if(gSimple && BITS(state.tex0, 35, 2) == 1 && IsAllOne(vertices, numVertices)) state.tex0 &= ~(3ull << 35);	// the texture alone is the texture times 1
	if(gSimple && IsWholeTarget(state, vertices, numVertices, indices)){
		RGBA c = makeRGBA(0, 0, 0, 0);
		SetTarget(nil);
		Clear(state.target, &c, Camera::CLEARIMAGE);
	}
	gTakesAlpha = takesAlpha;
	if(numVertices == 0 || !Prepare(state, false, 0, 0, &p, ExactBlending(state))) return;
	const bool hasIndices = indices != nil;
	static std::vector<uint16> count;
	if(indices == nil){
		// Immediate-mode draws consume the indices before returning.
		if(count.size() < numVertices){
			const Word first = count.size();
			count.resize(numVertices);
			for(Word i = first; i < numVertices; i++) count[i] = i;
		}
		indices = count.data(); numIndices = numVertices;
	}
	gl3::AttribDesc a[3] = {
		{ 0, gl3::ATTRIBTYPE_FLOAT, 0, 4, sizeof(ScreenVertex), 0 },
		{ 1, gl3::ATTRIBTYPE_FLOAT, 0, 3, sizeof(ScreenVertex), offsetof(ScreenVertex, s) },
		{ 2, gl3::ATTRIBTYPE_UBYTE, 0, 4, sizeof(ScreenVertex), offsetof(ScreenVertex, colour) } };
	if(p.before){
		if(gBeforeName == nil) gBeforeName = rw::Texture::create(nil);
		gBeforeName->raster = p.before;
		gBeforeName->filterAddressing = rw::Texture::NEAREST | rw::Texture::CLAMP << 8 | rw::Texture::CLAMP << 12;
		gl3::setTexture(1, gBeforeName);
	}
	gl3::im2dOverrideShader = p.before ? gExactShader : gScreenShader;
	for(int i = 0; i < p.numPasses; i++){
		SetPass(&p, i);
		if(gSimple){
			int how = SimplePass(state, p, i);
#ifdef REVCS_TRACE
			if(how >= 0 && (how & SIMPLE_TEST) && revcs::trace::enabled(revcs::trace::SoftAlpha) &&
			   p.numPasses == 1 && softAlpha(state)){
				how &= ~SIMPLE_TEST;
				revcs::trace::hit(revcs::trace::SoftAlpha);
			}
#endif
			gCounters.complete += how < 0;
			if(how < 0) gl3::setUniform(u_pixel, p.pixel);
#ifdef __vita__
			if(how < 0) SetCompletePlace(p);
#endif
			gl3::im2dOverrideShader = how < 0 ? (p.before ? gExactShader : gScreenShader) : GetPictureShader(how, vertices, numVertices);
#ifdef __vita__
			if(gSheets.now == SHEETS_DRAWN && state.target == gSheets.small){
				const float place[4] = { p.place[0], p.place[1], 0.5f / gSheets.scene->scaleX, 0.5f / gSheets.scene->scaleY };	// where they are in the scene, and not half of a large pixel beside
				gl3::setUniform(u_target, place);
				if(!gSheets.depth) gl3::im2dOverrideShader = gl3::VitaSheets(gSheets.scene->raster);
			}
#endif
			ListDraw("screen", state, nil, 0, how, numIndices, i);
			static const char *drawlist = getenv(GAME_ENV "DRAWLIST");
			if(drawlist && gPicture == (Word)atoi(drawlist) && primitive >= TRIANGLES){
				float area = 0.0f;
				const int step = primitive == TRIANGLES ? 3 : 1;
				for(Word k = 0; k + 2 < numIndices; k += step){
					const ScreenVertex &a = vertices[indices[primitive == TRIANGLE_FAN ? 0 : k]], &b = vertices[indices[k + 1]], &c = vertices[indices[k + 2]];
					area += fabsf((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y)) * 0.5f;
				}
				printf("AREA %.1f%% of %ux%u test %llx alpha %llx blend %d ztest %d zwrite %d colour %u %u %u %u z %.0f surface %p\n", area * 100.0f / (state.target->width * state.target->height), state.target->width, state.target->height, state.test, state.alpha, p.blend, p.zTest, p.passes[i].depth,
					vertices[0].colour[0], vertices[0].colour[1], vertices[0].colour[2], vertices[0].colour[3], vertices[0].z, (void*)state.textureSurface);
			}
		}
		gl3::im2DRenderIndexedPrimitiveCustom(types[primitive], a, 3, (void*)vertices, numVertices, (void*)indices, numIndices);
	}
	if(gSimple && (state.frame >> 56 & 0xFF) == 0 && !p.destAlpha && !(state.prim & 0x10) && !hasIndices && CoversTarget(state, vertices, numVertices, nil)){	// one alpha everywhere (the game does this before the waves)
		bool one = true, none = true;
		for(Word i = 0; i < numVertices; i++) if(vertices[i].colour[3] >= 0x80) none = false; else one = false;
		if(one || none){ state.target->sameVersion = state.target->alphaVersion; state.target->allOne = one; }
	}
	gl3::im2dOverrideShader = nil;
	if(p.before) gl3::setTexture(1, nil);
}

// The blur and the colour filter of the original lay one picture over the target four times, each time a part of a pixel further: mixed with a fixed factor, at the end added.
// All of that is target * b + picture * a, so with the short shaders it is one draw, at the mean of the places
static Primitive gLayerPrimitive;
struct sLayers { bool any; int num; State state; ScreenVertex vertices[4]; float x[4], y[4], s[4], t[4], weight, a[3], b; };
static sLayers gLayers;

static bool
IsLayer(const State &st, Primitive primitive, const ScreenVertex *v, Word numVertices, const Half *indices)
{
	if(!gSimple || numVertices != 4 || indices || (primitive != TRIANGLE_STRIP && primitive != TRIANGLE_FAN) || !st.textureSurface || st.textureSurface == st.target) return false;
	const Word how = (Word)st.alpha & 0xFF;		// (picture - target) * FIX + target; picture * FIX + target
	if((st.prim & 0x70) != 0x50 || (how != 0x64 && how != 0x68) || BITS(st.tex0, 34, 3) != 0 || st.frame >> 32 != 0 || !IsTestOff(st.test)) return false;
	for(int i = 1; i < 4; i++)
		if(memcmp(v[i].colour, v[0].colour, 4) != 0) return false;
	return true;
}

static bool
IsOnLayers(const State &st, const ScreenVertex *v)
{
	State same = st;
	same.alpha = gLayers.state.alpha;
	if(!gLayers.any || !IsSameState(same, gLayers.state)) return false;
	for(int i = 0; i < 4; i++){
		const ScreenVertex &w = gLayers.vertices[i];
		if(fabsf(v[i].x - w.x) > 0.5f || fabsf(v[i].y - w.y) > 0.5f || fabsf(v[i].s - w.s) * 512.0f > 0.5f || fabsf(v[i].t - w.t) * 512.0f > 0.5f || v[i].q != w.q) return false;
	}
	return true;
}

static void
AddLayer(const State &st, const ScreenVertex *v)
{
	const float factor = BITS(st.alpha, 32, 8) / 128.0f, left = ((Word)st.alpha & 0xFF) == 0x64 ? 1.0f - factor : 1.0f;
	if(!gLayers.any){
		memset((void*)&gLayers, 0, sizeof(gLayers));
		gLayers.any = true; gLayers.state = st; gLayers.b = 1.0f;
		memcpy(gLayers.vertices, v, sizeof(gLayers.vertices));
	}
	gLayers.num++;
	gLayers.b *= left;
	for(int k = 0; k < 3; k++) gLayers.a[k] = gLayers.a[k] * left + factor * v[0].colour[k] / 128.0f;
	gLayers.weight = gLayers.weight * left + factor;
	for(int i = 0; i < 4; i++){
		gLayers.x[i] = gLayers.x[i] * left + factor * v[i].x;
		gLayers.y[i] = gLayers.y[i] * left + factor * v[i].y;
		gLayers.s[i] = gLayers.s[i] * left + factor * v[i].s;
		gLayers.t[i] = gLayers.t[i] * left + factor * v[i].t;
	}
}

static void
DrawLayers(Primitive primitive)
{
	gLayers.any = false;
	if(gLayers.num > 1 && gLayers.weight > 0.0f && gLayers.b >= 0.0f){
		gLayers.state.alpha = 1 | 2 << 2 | 2 << 4 | 0 << 6 | (Long)(gLayers.b * 128.0f + 0.5f) << 32;	// target * FIX + picture
		for(int i = 0; i < 4; i++){
			ScreenVertex &v = gLayers.vertices[i];
			v.x = gLayers.x[i] / gLayers.weight; v.y = gLayers.y[i] / gLayers.weight;
			v.s = gLayers.s[i] / gLayers.weight; v.t = gLayers.t[i] / gLayers.weight;
			for(int k = 0; k < 3; k++){
				float c = gLayers.a[k] * 128.0f + 0.5f;
				v.colour[k] = c > 255.0f ? 255 : (Byte)c;
			}
		}
	}
	DrawScreenNow(gLayers.state, primitive, gLayers.vertices, 4, nil, 0);
}

// The effects at the end of a picture. The original makes the picture smaller (512 x 512), lays that over it three times (softer, each time moved by
// two pixels to another side), then the picture before (trails), and clears the depth. Each of them fills the whole screen and reads it again, more work for a small
// card than the city itself. When all of it comes one after the other it is one draw from the picture into another raster, and the rasters change places. The small
// picture is not made then. The shader cuts off after each layer like the GS: a card that rounds makes the picture brighter
enum { MAX_EFFECT_LAYERS = 3 };
static struct {
	bool shrunk, trail, clearDepth, added;
	State shrink, trailState;
	ScreenVertex shrinkVertices[4], trailVertices[4];
	Primitive primitive;
	int numLayers;
	struct { float x, y, factor; } layers[MAX_EFFECT_LAYERS];	// moved by, in pixels
	Byte colour[4], addedColour[4];	// of all the layers; of the one that is added after them
	bool hasGlow;			// the picture still has to get that, see TakeGlow
	sLayers glow;
	Primitive glowPrimitive;
	float glowX, glowY;		// it is read so far beside the place of the picture
} gEffect;

static bool TakeGlow(const Surface *picture);
static void
DrawGlow()	// over the picture, as the game has it
{
	gEffect.hasGlow = false;
	gLayers = gEffect.glow;
	DrawLayers(gEffect.glowPrimitive);
}

static bool
ReadsWholePicture(const State &st, const ScreenVertex *v, float width, float height, float move = 1.0f)	// width, height: what of the texture holds the picture; move: so far it may lie beside its place
{
	const float w = (float)(1 << BITS(st.tex0, 26, 4)), h = (float)(1 << BITS(st.tex0, 30, 4));
	const Surface *t = st.target;
	int corners = 0;
	for(int i = 0; i < 4; i++){
		const bool left = v[i].x < move + 1.0f, up = v[i].y < move + 1.0f;
		if(v[i].q != 1.0f || fabsf(v[i].x - (left ? 0.0f : t->width)) > move || fabsf(v[i].y - (up ? 0.0f : t->height)) > move ||
		   fabsf(v[i].s * w - (left ? 0.0f : width)) > 1.0f || fabsf(v[i].t * h - (up ? 0.0f : height)) > 1.0f) return false;
		corners |= 1 << (left + 2 * up);
	}
	return corners == 15;
}

static bool
AddToEffect(const State &st, Primitive primitive, const ScreenVertex *v, Word numVertices, const Half *indices)
{
	if(!gSimple || numVertices != 4 || indices || (primitive != TRIANGLE_STRIP && primitive != TRIANGLE_FAN) || st.target == nil) return false;
	if(!gEffect.shrunk){
		if(st.target->width != 512 || !IsWholeTarget(st, v, numVertices, indices) || !ReadsWholePicture(st, v, (float)st.textureSurface->width, (float)st.textureSurface->height)) return false;
		gEffect.hasGlow = TakeGlow(st.textureSurface);
		if(!gEffect.hasGlow) DrawWaiting();
		gEffect.shrunk = true; gEffect.trail = gEffect.clearDepth = gEffect.added = false; gEffect.numLayers = 0;
		gEffect.shrink = st; gEffect.primitive = primitive;
		memcpy(gEffect.shrinkVertices, v, sizeof(gEffect.shrinkVertices));
		return true;
	}
	if(st.target != gEffect.shrink.textureSurface || gEffect.clearDepth) return false;
	if(IsLayer(st, primitive, v, numVertices, indices)){
		const bool added = ((Word)st.alpha & 0xFF) == 0x68;
		if(gEffect.trail) return false;
		if(st.textureSurface == gEffect.shrink.target){
			if(!ReadsWholePicture(st, v, 512.0f, 512.0f, 4.0f)) return false;
			if(added){	// in VCS always black, which does nothing; in LCS the colour of the hour
				if((v[0].colour[0] | v[0].colour[1] | v[0].colour[2]) == 0) return true;
				if(!gEffect.numLayers || gEffect.added || BITS(st.alpha, 32, 8) != 0x80) return false;
				gEffect.added = true;
				memcpy(gEffect.addedColour, v[0].colour, 4);
				return true;
			}
			if(gEffect.added || gEffect.numLayers == MAX_EFFECT_LAYERS || (gEffect.numLayers && memcmp(gEffect.colour, v[0].colour, 3) != 0)) return false;
			auto &l = gEffect.layers[gEffect.numLayers++];
			l.x = v[0].x; l.y = v[0].y;
			for(int i = 1; i < 4; i++){ l.x = fminf(l.x, v[i].x); l.y = fminf(l.y, v[i].y); }
			l.factor = (float)BITS(st.alpha, 32, 8);
			memcpy(gEffect.colour, v[0].colour, 4);
			return true;
		}
		if(!gEffect.numLayers || added || !ReadsWholePicture(st, v, (float)st.textureSurface->width, (float)st.textureSurface->height)) return false;
		gEffect.trail = true; gEffect.trailState = st;
		memcpy(gEffect.trailVertices, v, sizeof(gEffect.trailVertices));
		return true;
	}
	if(gEffect.numLayers && st.frame >> 32 == 0xFFFFFFFF && !BITS(st.zbuf, 32, 1) && CoversTarget(st, v, numVertices, indices) && v[0].z == 0.0f && v[1].z == 0.0f && v[2].z == 0.0f && v[3].z == 0.0f){
		gEffect.clearDepth = true;
		return true;
	}
	return false;
}

static void
DrawEffect()	// what AddToEffect has taken
{
	gEffect.shrunk = false;		// first: drawing comes back here
#ifdef __vita__
	const bool rain = gSheets.now == SHEETS_DRAWN && gEffect.shrink.textureSurface == gSheets.scene && gEffect.hasGlow && gEffect.numLayers;
	if(!rain) AddSheets();
	else gSheets.now = NO_SHEETS;	// here
	if(gEffect.hasGlow && gEffect.numLayers) gSheets.effects = gPicture;
#endif
	if(gEffect.hasGlow && gEffect.numLayers == 0) DrawGlow();
	auto e = gEffect;
	gEffect.hasGlow = false;
	if(e.numLayers == 0){
		DrawScreenNow(e.shrink, e.primitive, e.shrinkVertices, 4, nil, 0);
		return;
	}
	Surface *s = e.shrink.textureSurface;
	Raster *from = s->raster;
	SetTarget(nil);
	if(Raster *screen = ScreenPicture(s)){
		s->under = from; s->raster = screen;
	}else if(s->under){	// for the second time in this picture
		s->raster = s->under; s->under = nil;
	}else{
		s->raster = s->spare ? s->spare : CreatePicture(s);
		s->spare = from;
	}
	s->camera->frameBuffer = s->raster;
	if(s->under) NAME_PASS(Final);
	else NAME_PASS(Effects);
	RGBA c = makeRGBA(0, 0, 0, 0);
	Clear(s, &c, Camera::CLEARIMAGE | (e.clearDepth ? Camera::CLEARZ : 0));
	SetTarget(s);
	ResetState();
	gl3::PS2Final f;
	memset(&f, 0, sizeof(f));
	f.numLayers = e.numLayers;
	for(int i = 0; i < e.numLayers; i++){
		f.layers[i].x = e.layers[i].x / s->width; f.layers[i].y = e.layers[i].y / s->height;
		f.layers[i].factor = e.layers[i].factor / 128.0f;
	}
	for(int k = 0; k < 3; k++){
		f.colour[k] = e.colour[k] / 128.0f;
		if(e.added) f.addedColour[k] = e.addedColour[k] / 128.0f;
		if(e.trail) f.trailColour[k] = e.trailVertices[0].colour[k] / 128.0f;
	}
	if(e.trail) f.trailFactor = BITS(e.trailState.alpha, 32, 8) / 128.0f;
#ifdef __vita__
	if(e.hasGlow) gl3::VitaAddGlow(e.glow.state.textureSurface->raster, e.glow.a[0], e.glowX, e.glowY);
	if(rain) gl3::VitaAddRain(gSheets.small->raster, gSheets.mixed);
#endif
	gl3::drawPS2Final(from, e.trail ? e.trailState.textureSurface->raster : nil, &f);
	ListDraw("effects", e.shrink, nil, e.numLayers, e.trail | e.clearDepth << 1 | e.hasGlow << 2, 6, 0);
	s->alphaVersion++;
	s->sameVersion = s->alphaVersion; s->allOne = false;
}

static void
DrawBlur(const State &st, const ScreenVertex *v, int soft = 0)	// BLUR in gfx.h. soft: two rounds at once, 1: to the sides, 2: to the corners
{
	Surface *s = st.target, *from = st.textureSurface;
	if(s == nil || from == nil || s == from) return;
	if(s == gStale) gStale = nil;
	NAME_PASS(Blur);
	SetTarget(s);
	RGBA c = makeRGBA(0, 0, 0, 0);
	Clear(s, &c, Camera::CLEARIMAGE);
	ResetState();
	gl3::PS2Bloom b;
	for(int i = 0; i < 4; i++){ b.moves[i][0] = v[i].s; b.moves[i][1] = v[i].t; }
	b.brightness = v[0].colour[0] / 128.0f; b.limit = v[0].z; b.width = s->width;
#ifdef __vita__
	if(soft) gl3::VitaSoftGlow(from->raster, soft == 2, b.brightness);
	else
#endif
	gl3::drawPS2Bloom(from->raster, &b);
	ListDraw("blur", st, nil, 0, soft, 6, 0);
	s->alphaVersion++;
	s->sameVersion = s->alphaVersion; s->allOne = true;
}

#ifdef __vita__
// The glow of VCS is a small copy of the picture and four rounds of the blur: to the sides, to the corners, and both once more. With VitaSoftGlow the card does it in two
// passes instead of four, and takes the limit off when it makes the copy. So these five wait until all of them are there; when something else comes, they are drawn as they are
enum { GLOW_STEPS = 5 };
static struct { int num; State states[GLOW_STEPS]; ScreenVertex vertices[GLOW_STEPS][4]; } gSteps;

static bool
IsNextStep(const State &st, Primitive primitive, const ScreenVertex *v)
{
	static const signed char moves[2][4][2] = { { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } }, { { -1, -1 }, { 1, -1 }, { -1, 1 }, { 1, 1 } } };	// those that VitaSoftGlow knows
	const Surface *t = st.target, *from = st.textureSurface;
	if(t == nil || from == nil || t == from || t->rasterWidth != 256 || t->rasterHeight != 256) return false;
	if(gSteps.num == 0){
		for(int i = 0; i < 4; i++)	// not brighter than the picture: that would be cut off before the limit is taken off
			if(v[i].colour[0] > 0x80 || v[i].colour[1] > 0x80 || v[i].colour[2] > 0x80) return false;
		return primitive == TRIANGLE_STRIP && from->width >= 512 && IsWholeTarget(st, v, 4, nil);
	}
	const State &before = gSteps.states[gSteps.num - 1], &first = gSteps.states[1];
	if(primitive != BLUR || from != before.target || (gSteps.num > 1 && t != before.textureSurface)) return false;
	if(v[0].colour[0] != (gSteps.num > 1 ? gSteps.vertices[1][0].colour[0] : 0x13) || (gSteps.num > 1 && (v[0].z != 0.0f || st.scissor != first.scissor))) return false;
	for(int i = 0; i < 4; i++)
		if(v[i].s != moves[~gSteps.num & 1][i][0] || v[i].t != moves[~gSteps.num & 1][i][1]) return false;
	return true;
}

static void
DrawSteps()	// as they are
{
	const int num = gSteps.num;
	gSteps.num = 0;		// first: drawing comes back here
	if(num == 0) return;
	DrawScreenNow(gSteps.states[0], TRIANGLE_STRIP, gSteps.vertices[0], 4, nil, 0);
	for(int i = 1; i < num; i++) DrawBlur(gSteps.states[i], gSteps.vertices[i]);
}

static void
DrawSoftGlow()	// all five
{
	const float limit = gSteps.vertices[1][0].z / 255.0f;
	gSteps.num = 0;
	gTakeOff = limit;
	DrawScreenNow(gSteps.states[0], TRIANGLE_STRIP, gSteps.vertices[0], 4, nil, 0);
	if(gTakeOff > 0.0f){	// not with that program: the limit is still to be taken off
		gTakeOff = 0.0f;
		for(int i = 1; i < GLOW_STEPS; i++) DrawBlur(gSteps.states[i], gSteps.vertices[i]);
		return;
	}
	DrawBlur(gSteps.states[1], gSteps.vertices[1], 1);
	DrawBlur(gSteps.states[2], gSteps.vertices[2], 2);
}

static bool
HoldSheets(const State &st, Primitive primitive, const ScreenVertex *vertices, Word numVertices, const Half *indices)
{
	Surface *t = st.target;
	if(!gSimple || primitive != TRIANGLES || indices || numVertices == 0 || t == nil || t->width < 512 || t->rasterWidth < 512 || gSheets.over || gEffect.shrunk || gSteps.num || !TakesSheets()) return false;
	if(gSheets.now != NO_SHEETS && (gSheets.now != SHEETS_WAIT || gSheets.scene != t || gSheets.vertices.size())) return false;
	Prepared p;
	float simple[4][4], place[4];
	if(!Prepare(st, false, 0, 0, &p, false, true) || p.numPasses != 1 || p.passes[0].depth || !p.zTest || !p.blend || p.source != BLENDONE || p.dest != BLENDONE || p.subtract || p.destAlpha) return false;
	if(SimplePass(st, p, 0, simple, place) != (SIMPLE_TEXTURED | SIMPLE_DIRECT)) return false;
	for(Word i = 0; i < numVertices; i++) if(vertices[i].q <= 0.0f) return false;
	SetTarget(t);	// what waits lies under them
	if(!gSheets.stored) return false;	// the switch was turned in this picture
	gFresh = nil;
	gSheets.now = SHEETS_WAIT; gSheets.state = st; gSheets.scene = t;
	gSheets.vertices.assign(vertices, vertices + numVertices);
	return true;
}

// ----- big soft sprites
static SoftLimits LimitsOf(const Surface *t) { const SoftLimits l = { (float)t->width, (float)t->height, 2.0f / t->scaleX, 4.0f / t->scaleY }; return l; }	// the small picture of DrawSheets

static SoftSprite
TakesSoft(const State &st)	// sprites of this state may go to the small picture, if they are big and soft
{
	const Surface *t = st.target;
	if(!gSimple || t == nil || t->width < 512 || t->rasterWidth < 512 || gSheets.over || gEffect.shrunk || gSteps.num) return NOT_SOFT;
	if(gSheets.now != NO_SHEETS && (gSheets.now != SHEETS_WAIT || gSheets.scene != t)) return NOT_SOFT;
	const SoftSprite kind = softKind(st);
	return kind != NOT_SOFT && TakesSheets() && gl3::VitaTakesSoft(kind == SOFT_MIXES) ? kind : NOT_SOFT;
}

static int
SoftStateOf(const State &st, SoftSprite kind)	// -1: it is not for the small picture
{
	int i = gSoft.states.size();
	while(--i >= 0){
		if(IsSameState(gSoft.states[i].state, st)) break;
		if(kind != SOFT_ADDS || gSoft.states[i].kind != SOFT_ADDS || !SortsLight()){ i = -1; break; }	// only light adds up in any order
	}
	if(i < 0){
		enum { MOST = 32 };
		if(gSoft.states.size() == MOST) return -1;
		Prepared p;
		SoftState s = { st, kind, false };
		s.fits = Prepare(st, false, 0, 0, &p, false, true) && p.numPasses == 1 && p.passes[0].colour && !p.passes[0].depth && p.blend && !p.subtract && !p.destAlpha && !p.before;
		i = gSoft.states.size();
		gSoft.states.push_back(s);
	}
	return gSoft.states[i].fits ? i : -1;
}

// v, n, form: as for spriteCorners
static bool
HoldSoft(const State &st, SoftSprite kind, const SpriteTrim &trim, const ScreenVertex *v, Word n, Primitive form)
{
	const ScreenVertex *corners[4];
	const float area = softArea(v, n, form, *GetTextureInfo(st.texture), LimitsOf(st.target), kind, corners);
	if(area <= 0.0f) return false;
	gSoft.area += area;
	if(!gNeeds || (!gNeeds->sheets && !gSoft.expected)) return false;	// the depth of this picture is not kept: if this goes on, that of the next one will be
	if(gTarget != st.target) SetTarget(st.target);
	if(gComeTo != st.target || !gSheets.stored) return false;
	const int state = SoftStateOf(st, kind);
	if(state < 0) return false;
	if(gSheets.now == NO_SHEETS){
		gSheets.now = SHEETS_WAIT; gSheets.scene = st.target;
		gSheets.vertices.clear();
	}
	ScreenVertex less[8];
	Word num = trim.shapes ? trimQuad(v, n, trim, form, less) : 0;
	if(num) revcs::trace::hit(revcs::trace::TrimSprites);
	else{
		static const int around[4] = { 0, 1, 3, 2 };
		for(num = 0; num < 4; num++) less[num] = *corners[around[num]];
	}
	const SoftOne one = { (Half)state, (Half)num, (Word)gSoft.vertices.size() };
	gSoft.sprites.push_back(one);
	gSoft.vertices.insert(gSoft.vertices.end(), less, less + num);
	gFresh = nil;
	revcs::trace::hit(revcs::trace::SoftSprites);
	return true;
}

// Lists of quads and single ones. Those that are left are in *vertices. True: none
static bool
HoldSoftQuads(const State &state, Primitive primitive, const ScreenVertex **vertices, Word *numVertices)
{
	const Word n = *numVertices, stride = primitive == TRIANGLES ? 6 : 4;
	if(primitive < TRIANGLES || primitive > TRIANGLE_FAN || n == 0 || n % stride || (stride == 4 && n != 4) || gFresh == state.target) return false;
	const SoftSprite kind = TakesSoft(state);
	if(kind == NOT_SOFT) return false;
	SpriteTrim trim = { nil, 0.0f, 0.0f, false };
	if(revcs::trace::enabled(revcs::trace::TrimSprites)) trim = spriteTrim(state, *GetTextureInfo(state.texture));
	static std::vector<ScreenVertex> rest;
	bool any = false;
	for(Word i = 0; i < n; i += stride){
		const ScreenVertex *v = *vertices + i;
		if(HoldSoft(state, kind, trim, v, stride, primitive)){
			if(!any) rest.assign(*vertices, v);
			any = true;
		}else if(any)
			rest.insert(rest.end(), v, v + stride);
	}
	if(!any) return false;
	*vertices = rest.data(); *numVertices = rest.size();
	return rest.empty();
}

static void
DrawSoft(Surface *small)	// nil: into the scene
{
	static std::vector<ScreenVertex> vertices; static std::vector<Half> indices;
	if(gSoft.sprites.empty()){ ForgetSoft(); return; }
	std::vector<SoftState> states; states.swap(gSoft.states);	// first: drawing comes back here
	std::vector<SoftOne> sprites; sprites.swap(gSoft.sprites);
	std::vector<ScreenVertex> corners; corners.swap(gSoft.vertices);
	for(Word i = 0; i < states.size(); i++){
		vertices.clear(); indices.clear();
		for(const SoftOne &s : sprites){
			if(s.state != i) continue;
			const Word first = vertices.size();
			if(first + s.num > 0xFFFF) break;
			vertices.insert(vertices.end(), corners.begin() + s.first, corners.begin() + s.first + s.num);
			for(Word k = 1; k + 1 < s.num; k++){ indices.push_back(first); indices.push_back(first + k); indices.push_back(first + k + 1); }
		}
		if(indices.empty()) continue;
		State st = states[i].state;
		if(small){
			st.target = small;
			st.frame &= ~(0xFFull << 56);	// the alpha of the small picture is for what is mixed
			gl3::VitaSmallAlpha(states[i].kind == SOFT_MIXES ? gl3::ALPHA_SHOWS : gl3::ALPHA_STAYS);
		}
		DrawScreenNow(st, TRIANGLES, vertices.data(), vertices.size(), indices.data(), indices.size());
	}
	corners.clear(); corners.swap(gSoft.vertices);	// the memory is for the next picture
}

static void
DrawSheetsHere()	// into the scene
{
	gSheets.now = NO_SHEETS;	// first: drawing comes back here
	gSheets.over = true;
	const bool before = gHold;
	gHold = true;
	if(gSheets.vertices.size()) DrawScreenNow(gSheets.state, TRIANGLES, gSheets.vertices.data(), gSheets.vertices.size(), nil, 0);
	DrawSoft(nil);
	gHold = before;
}

static void
DrawSheets()	// into the small picture: the scene is done
{
	Surface *s = gSheets.scene;
	const Word width = s->rasterWidth / 2, height = s->rasterHeight / 4;
	gSheets.now = SHEETS_DRAWN; gSheets.over = true;
	if(gSheets.small && (gSheets.small->rasterWidth != width || gSheets.small->rasterHeight != height)){ DestroySurface(gSheets.small); gSheets.small = nil; }
	if(gSheets.small == nil){
		gSheets.small = CreateSurface(s->width, s->height, false, width, height);
		gl3::VitaNoDepth(gSheets.small->raster);
	}
	gSheets.mixed = false;
	for(const SoftOne &one : gSoft.sprites) gSheets.mixed |= gSoft.states[one.state].kind == SOFT_MIXES;
	SetTarget(nil);
	NAME_PASS(Rain);
	ClearSurface(gSheets.small, gSheets.mixed ? 0x80000000 : 0, true);	// nothing of the old one is read
	gFresh = nil;
	SetTarget(gSheets.small);
	ResetState();
	gSheets.depth = gl3::VitaTakeDepth(s->raster, gSheets.mixed);
	if(gSheets.vertices.size()){
		State st = gSheets.state;
		st.target = gSheets.small;
		if(!gSheets.depth) st.test = (st.test & ~(7ull << 16)) | 1 << 16 | 1 << 17;	// their program looks at the depth
		if(gSheets.mixed) gl3::VitaSmallAlpha(gl3::ALPHA_STAYS);
		DrawScreenNow(st, TRIANGLES, gSheets.vertices.data(), gSheets.vertices.size(), nil, 0);
		revcs::trace::hit(revcs::trace::SmallRain);
	}
	DrawSoft(gSheets.small);
	gl3::VitaSmallAlpha(gl3::ALPHA_AS_IT_IS);
}

static void
AddSheets()	// the small picture onto the scene: the effects do not come
{
	if(gSheets.now != SHEETS_DRAWN) return;
	gSheets.now = NO_SHEETS;
	SetTarget(gSheets.scene);
	ResetState();
	SetBlend(true, BLENDONE, gSheets.mixed ? BLENDSRCALPHA : BLENDONE);
	if(gSheets.mixed) gl3::VitaSmallAlpha(gl3::ALPHA_STAYS);
	gl3::VitaAddPicture(gSheets.small->raster);
	gl3::VitaSmallAlpha(gl3::ALPHA_AS_IT_IS);
}

static bool
IsGlowStep(const State &st, Primitive primitive, const ScreenVertex *v, Word numVertices, const Half *indices)
{
	if(gSteps.num == 0 && primitive != TRIANGLE_STRIP) return false;
	if(numVertices != 4 || indices || !IsNextStep(st, primitive, v) || (gSteps.num == 0 && !gl3::VitaTakesSoftGlow())){
		DrawSteps();
		return false;
	}
	if(gSteps.num == 0){
		gFresh = nil;
		DrawWaiting();	// is in the copy
		if(gSheets.now == SHEETS_WAIT && st.textureSurface == gSheets.scene) DrawSheets();
		gSheets.over = true;
	}
	gSteps.states[gSteps.num] = st;
	memcpy(gSteps.vertices[gSteps.num], v, sizeof(gSteps.vertices[0]));
	if(++gSteps.num == GLOW_STEPS) DrawSoftGlow();
	return true;
}
static bool GlowWaits() { return gSteps.num != 0; }
#else
static bool GlowWaits() { return false; }
#endif

// Two draws over the whole target that show nothing: the game clears the depth with one, and sets the alpha of all pixels with the other
static bool
IsWithoutColour(const State &st, Primitive primitive, const ScreenVertex *v, Word numVertices, const Half *indices)
{
	if(((Word)(st.frame >> 32) & 0xFFFFFF) != 0xFFFFFF || !CoversTarget(st, v, numVertices, indices)) return false;
	const bool writeAlpha = st.frame >> 56 != 0xFF, writeZ = !BITS(st.zbuf, 32, 1);
	if(writeAlpha){
		if(writeZ || (st.prim & 0x10 && BITS(st.tex0, 34, 1))) return false;
		const bool one = v[0].colour[3] >= 0x80;
		for(int i = 1; i < 4; i++) if((v[i].colour[3] >= 0x80) != one) return false;
		st.target->onlyStencil = false;
		st.target->alphaVersion++;		// only the test of the destination alpha asks for it, see Prepare; the alpha itself is not written, unless WriteAlpha has to
		gUnwritten.target = st.target; gUnwritten.state = st; gUnwritten.primitive = primitive; memcpy(gUnwritten.vertices, v, sizeof(gUnwritten.vertices));
		st.target->sameVersion = st.target->alphaVersion; st.target->allOne = one;
		return true;
	}
	if(writeZ){
		for(int i = 0; i < 4; i++) if(v[i].z != 0.0f) return false;
		SetTarget(st.target);
		Clear(st.target, nil, Camera::CLEARZ);
		ForgetStencil(st.target);
	}
	return true;
}

// With the short shaders a part waits: the next one is mostly the next piece of the same model with the same state, and both are one draw.
// The game sets the level of the texture (K, L of TEX1) for each piece; there the card finds the level by itself, so it does not count
struct MeshDraw { const State *state; const Constants *constants; const float *toScreen; Word serial, stages; Mesh *mesh; MeshKnown *known; };	// serial 0: the matrix has none. known: nil for a draw that does not stay
static struct : MeshDraw { bool any, shines; const State *shine; gl3::InstanceData inst; State own[2]; Constants ownConstants; } gWaiting;	// shine: the reflection on it. own: of a draw that does not stay
#if defined(__vita__) && defined(REVCS_TRACE)
static Word gWaitingPart;
static bool DrawPrebuiltCity();
#endif

// The sky fills the screen several times (colours, clouds), and most of it is hidden by the city that comes next. So it waits for the solid things at the
// beginning of a picture, and is then drawn where the depth is still that of the cleared picture
struct SkyDraw { State state; Primitive primitive; bool indexed; std::vector<ScreenVertex> vertices; std::vector<Half> indices; };
static std::vector<SkyDraw> gSky;

static bool
IsSky(const State &st, const ScreenVertex *v, Word numVertices, const Half *indices)
{
	if(!gSimple || gFresh == nil || st.target != gFresh || st.textureSurface || BITS(st.test, 14, 1) || !BITS(st.zbuf, 32, 1) || (BITS(st.test, 16, 1) && BITS(st.test, 17, 2) != 1)) return false;
	if(st.frame >> 32 != 0) return false;
	return gSky.size() || (!IsMixed(st) && CoversTarget(st, v, numVertices, indices));
}

static bool IsDepthSolid(const State &st);
static bool IsSolid(const State &st) { return gSky.size() && st.target == gSky[0].state.target && IsDepthSolid(st); }

static void DrawWaitingMesh();
static void DrawSky();

#ifdef REVCS_TRACE
// Big sprites without the empty edges of their textures (trace_sprites.h). Never in the vertices that were given: those are drawn again for the next picture
static void
TrimSprites(const State &state, Primitive *primitive, const ScreenVertex **vertices, Word *numVertices)
{
	const Word n = *numVertices, stride = *primitive == TRIANGLES ? 6 : 4;
	if(!gSimple || *primitive < TRIANGLES || *primitive > TRIANGLE_FAN || n == 0 || n % stride || (stride == 4 && n != 4) || state.texture == nil || !revcs::trace::enabled(revcs::trace::TrimSprites)) return;
	const SpriteTrim trim = spriteTrim(state, *GetTextureInfo(state.texture));
	if(trim.shapes == nil) return;
	static std::vector<ScreenVertex> all;
	bool any = false;
	for(Word i = 0; i < n; i += stride){
		const ScreenVertex *v = *vertices + i;
		ScreenVertex less[8];
		const Word num = trimQuad(v, stride, trim, *primitive, less);
		if(num && !any){
			any = true;
			all.assign(*vertices, v);
		}
		if(num){
			revcs::trace::hit(revcs::trace::TrimSprites);
			for(Word k = 1; k + 1 < num; k++){ all.push_back(less[0]); all.push_back(less[k]); all.push_back(less[k + 1]); }
		}else if(any)
			all.insert(all.end(), v, v + stride);
	}
	if(!any) return;
	*primitive = TRIANGLES; *vertices = all.data(); *numVertices = all.size();
}
#endif

// Rain, shadows, letters, the map: many small draws one after the other with the same state. As the buffers of Vice City they wait here and become one
enum { MAX_JOINED = 16384 };	// vertices
template<class T> struct Room {	// a vector that does not fill what is written next
	T *data;
	Word num, size;
	T *Add(Word n)
	{
		if(num + n > size){
			size = num + n + num / 2 + 1024;
			data = rwResizeT(T, data, size, 0);
		}
		num += n;
		return data + num - n;
	}
};
struct Joined { bool lines; State state; Room<ScreenVertex> vertices; Room<Half> indices; };
enum { MOST_JOINED = 6 };
static Joined gAllJoined[MOST_JOINED], *gJoined = gAllJoined;	// gJoined: the one that is added to. More than one wait only if all of them add up, see AddsUp
static int gNumJoined;

// (colour - 0) * alpha or a constant + what was there, cut off at 255, and no depth: several of them give the same in any order. The sparks and the fire of a few burning cars have one of
// two textures in turn, and that were more than a hundred draws. So there is one draw for each texture, whatever comes between them
bool
SortsLight()
{
#ifdef REVCS_TRACE
	return revcs::trace::enabled(revcs::trace::SortedLight);
#else
	static const bool on = getenv(GAME_ENV "SORTEDLIGHT") != nil;
	return on;
#endif
}

static bool
AddsUp(const State &st)
{
	const Word a = (Word)st.alpha;
	return (st.prim & 0x40) && (a & 0xCF) == 0x48 && BITS(a, 4, 2) != 1 && BITS(st.zbuf, 32, 1);
}

static bool
CanJoinState(const State &st)
{
	if(!gSimple || st.target == nil || st.textureSurface || BITS(st.test, 14, 1)) return false;
	return !BITS(st.test, 0, 1) || BITS(st.test, 1, 3) == 1 || BITS(st.test, 12, 2) == 0 || BITS(st.zbuf, 32, 1);	// one pass: the order stays
}

static bool
CanJoin(const State &st, const ScreenVertex *v, Word numVertices, const Half *indices)
{
	return numVertices <= 4096 && CanJoinState(st) && !CoversTarget(st, v, numVertices, indices);
}

static void
JoinNext(const State &state, bool lines, Word numVertices)	// what comes now goes to what waits, or begins the next one
{
	auto fits = [&](const Joined &j){ return j.lines == lines && j.vertices.num + numVertices <= MAX_JOINED && IsSameState(j.state, state); };
	if(gNumJoined && fits(*gJoined)) return;
	bool another = false;	// beside those that wait
	if(gNumJoined && AddsUp(state) && AddsUp(gJoined->state) && state.target == gJoined->state.target && SortsLight()){	// then the others do so, too
		for(int i = gNumJoined; --i >= 0; )
			if(fits(gAllJoined[i])){
				gJoined = &gAllJoined[i];
#ifdef REVCS_TRACE
				revcs::trace::hit(revcs::trace::SortedLight);
#endif
				return;
			}
		another = gNumJoined < MOST_JOINED;
	}
	if(!another){
		DrawWaiting();
		gNumJoined = 0;
	}
	gJoined = &gAllJoined[gNumJoined++];
	gJoined->lines = lines; gJoined->state = state;
	gJoined->vertices.num = gJoined->indices.num = 0;
}

static void
Join(const State &given, Primitive primitive, const ScreenVertex *vertices, Word numVertices, const Half *indices, Word numIndices)
{
	State state = given;
	if(BITS(state.tex0, 35, 2) == 1 && IsAllOne(vertices, numVertices)) state.tex0 &= ~(3ull << 35);	// as DrawScreenNow
	JoinNext(state, primitive == LINES || primitive == LINE_STRIP, numVertices);
	const Word first = gJoined->vertices.num, n = indices ? numIndices : numVertices;
	memcpy(gJoined->vertices.Add(numVertices), vertices, numVertices * sizeof(ScreenVertex));
	Half *to = gJoined->indices.Add(3 * n), *const begin = to;	// not more than that
	auto add = [&](Word i){ *to++ = first + (indices ? indices[i] : i); };
	switch(primitive){
	case LINES: for(Word i = 0; i + 1 < n; i += 2){ add(i); add(i + 1); } break;
	case LINE_STRIP: for(Word i = 0; i + 1 < n; i++){ add(i); add(i + 1); } break;
	case TRIANGLES: for(Word i = 0; i + 2 < n; i += 3){ add(i); add(i + 1); add(i + 2); } break;
	case TRIANGLE_STRIP: for(Word i = 0; i + 2 < n; i++){ add(i); add(i + 1); add(i + 2); } break;
	case TRIANGLE_FAN: for(Word i = 1; i + 1 < n; i++){ add(0); add(i); add(i + 1); } break;
	}
	gJoined->indices.num -= 3 * n - (to - begin);
}

// VCS adds a blurred copy to the picture just before the effects: one more layer over the whole screen, for which a card reads and writes all of it again. The
// shader of the effects can add it too. False: what waits is something else, or no shader here does that
static bool
TakeGlow(const Surface *picture)
{
#ifdef __vita__
	const State &st = gLayers.state;
	const Surface *from = st.textureSurface, *t = st.target;
	if(!gLayers.any || gLayers.num != 1 || gNumJoined || gWaiting.any || gSky.size() || !gl3::VitaTakesGlow()) return false;
	if(t != picture || ((Word)st.alpha & 0xFF) != 0x68 || !CoversTarget(st, gLayers.vertices, 4, nil)) return false;
	if(from->rasterWidth != 1u << BITS(st.tex0, 26, 4) || from->rasterHeight != 1u << BITS(st.tex0, 30, 4)) return false;
	if(gLayers.a[0] != gLayers.a[1] || gLayers.a[0] != gLayers.a[2]) return false;
	float x = 0.0f, y = 0.0f;
	for(int i = 0; i < 4; i++){	// all of it, moved by a part of a pixel
		const ScreenVertex &v = gLayers.vertices[i];
		const float moveX = v.s - v.x / t->width, moveY = v.t - v.y / t->height;
		if(i == 0){ x = moveX; y = moveY; }
		if(v.q != 1.0f || fabsf(moveX - x) > 0.0001f || fabsf(moveY - y) > 0.0001f) return false;
	}
	gEffect.glow = gLayers; gEffect.glowPrimitive = gLayerPrimitive;
	gEffect.glowX = x - 0.5f / t->rasterWidth; gEffect.glowY = y - 0.5f / t->rasterHeight;	// a vertex at x is the middle of pixel x
	gLayers.any = false;
	return true;
#else
	return false;
#endif
}

static void
DrawJoined()
{
	const int num = gNumJoined;
	gNumJoined = 0;	// first: drawing comes back here
	for(int i = 0; i < num; i++){
		const Joined &j = gAllJoined[i];
		if(j.indices.num) DrawScreenNow(j.state, j.lines ? LINES : TRIANGLES, j.vertices.data, j.vertices.num, j.indices.data, j.indices.num);
	}
}

static void
DrawSky()
{
	std::vector<SkyDraw> sky;
	sky.swap(gSky);		// first: drawing comes back here
	Surface *target = sky[0].state.target;
	const bool same = target->sameVersion == target->alphaVersion, one = target->allOne;	// the game has set the alpha of all pixels while the sky was waiting
	const bool follows = target->stencilVersion == target->alphaVersion;
	for(SkyDraw &d : sky){
#ifdef REVCS_TRACE
		if(d.primitive >= TRIANGLES && revcs::trace::enabled(revcs::trace::LeanSprites) && AddsItsColour(d.state) && IsBlack(d.vertices.data(), d.vertices.size())){	// clouds at night
			revcs::trace::hit(revcs::trace::LeanSprites);
			continue;
		}
#endif
		d.state.test = (d.state.test & ~(7ull << 16)) | 1 << 16 | 2 << 17;
		for(ScreenVertex &v : d.vertices) v.z = 0.0f;
		const Half *indices = d.indexed ? d.indices.data() : nil;
		const ScreenVertex *vertices = d.vertices.data();
		Word num = d.vertices.size();
#ifdef REVCS_TRACE
		if(!indices) TrimSprites(d.state, &d.primitive, &vertices, &num);	// clouds
#endif
		if(CanJoin(d.state, vertices, num, indices))
			Join(d.state, d.primitive, vertices, num, indices, d.indices.size());
		else{
			DrawWaiting();
			DrawScreenNow(d.state, d.primitive, vertices, num, indices, d.indices.size());
		}
	}
	if(gNumJoined) DrawJoined();
	target->alphaVersion++;		// not one alpha everywhere. But for the game this was before all of them were set: otherwise the water, which is drawn only where the alpha is
	if(same){ target->sameVersion = target->alphaVersion; target->allOne = one; }	// still that one, had holes where the sky has another
	if(follows) target->stencilVersion = target->alphaVersion;
}

// The small picture for the reflections on cars. The game makes it in the middle of a picture from what is there so far, and once more after the effects.
// Changing the target is dear on a small card (the whole picture is written and read again), so it is made once.
// LCS: from the finished scene before the effects, the cars show the picture before.
// VCS: the one in the middle. The finished scene has the car itself in it and the brighter colours of the end, and what a car reflects of itself adds up from picture to picture: green cars
static Surface *gReflection;
static Word gReflectionPicture;
enum Reflection { NO_REFLECTION, REFLECTION_LEFT_OUT, REFLECTION_NOW };	// now: before the effects that wait
static Reflection gHowReflection;

static Reflection
IsReflection(const State &st, const ScreenVertex *vertices, Word numVertices, const Half *indices)
{
	Reflection &how = gHowReflection;
	if(!gSimple || st.target == nil || st.target->width != 128) return how = NO_REFLECTION;
	if(st.textureSurface && st.textureSurface->width >= 512){
		const bool end = gEffect.shrunk && gEffect.numLayers && gEffect.shrink.textureSurface == st.textureSurface;
#ifdef REVCS_TRACE
		if(!end && !gFirstPicture && gReflection == st.target && revcs::trace::enabled(revcs::trace::TickMirror)){	// more pictures than ticks: that of the first one is new enough
			revcs::trace::hit(revcs::trace::TickMirror);
			gReflectionPicture = gPicture;
			return how = REFLECTION_LEFT_OUT;
		}
#ifdef GTA_VCS
		if(!end && gNeeds && gReflection == st.target && gReflectionPicture == gPicture && revcs::trace::enabled(revcs::trace::TickMirror)) return how = REFLECTION_LEFT_OUT;	// TickNeeds counts on it
#endif
#endif
#ifdef GTA_VCS
		how = !end ? NO_REFLECTION : gReflection == st.target && gReflectionPicture == gPicture ? REFLECTION_LEFT_OUT : REFLECTION_NOW;
		if(!end){ gReflection = st.target; gReflectionPicture = gPicture; }
#else
		how = end ? REFLECTION_NOW : gReflection == st.target && gPicture - gReflectionPicture <= 2 ? REFLECTION_LEFT_OUT : NO_REFLECTION;
		if(end){ gReflection = st.target; gReflectionPicture = gPicture; }
#endif
	}
	return how;
}

// FANS in gfx.h. An explosion or a car that rams another one makes hundreds of particles, and what DrawScreen has to ask for a draw was more work than the draw.
// Nearly always all that happens to them is Join: then the state is looked at once and only the vertices one by one. Whatever is not so goes there alone
static void
DrawFans(const State &state, const ScreenVertex *vertices, Word num)
{
	const Surface *target = state.target;
	const bool simple = CanJoinState(state) && target->width != 512 && target->width != 128;	// not for AddToEffect and IsReflection
	const bool canCover = CanCoverTarget(state), hasFunction = BITS(state.tex0, 35, 2) == 1;
#ifdef __vita__
	const bool canVanish = NothingWithoutAlpha(state);
#endif
#ifdef REVCS_TRACE
	const bool adds = revcs::trace::enabled(revcs::trace::LeanSprites) && AddsItsColour(state);
	SpriteTrim trim = { nil, 0.0f, 0.0f, false };
	if(simple && state.texture && revcs::trace::enabled(revcs::trace::TrimSprites)) trim = spriteTrim(state, *GetTextureInfo(state.texture));
#endif
	State states[2] = { state, state };	// the second one: the texture alone, as in Join
	states[1].tex0 &= ~(3ull << 35);
	for(Word i = 0; i < num; i++){
		if(simple && !gEffect.shrunk && gSky.empty() && gFresh != target){
			int waits = -1;		// which of the states
			IsReflection(state, nil, 4, nil);	// that it was none
#ifdef __vita__
			const SoftSprite soft = TakesSoft(state);
			if(soft != NOT_SOFT && gTarget != target) SetTarget(target);	// before something waits for it
#endif
			for(; i < num; i++){
				const ScreenVertex *v = &vertices[i * 4];
				Word corners = 4;
#ifdef REVCS_TRACE
				ScreenVertex trimmed[8];
#endif
#ifdef __vita__
				if(canVanish && IsWithoutAlpha(v)) continue;
#endif
#ifdef REVCS_TRACE
				if(adds && IsBlack(v, 4)){ revcs::trace::hit(revcs::trace::LeanSprites); continue; }
#endif
#ifdef __vita__
				if(soft != NOT_SOFT && !(canCover && CoversTarget(state, v, 4, nil)) && HoldSoft(state, soft, trim, v, 4, TRIANGLE_FAN)) continue;
#endif
#ifdef REVCS_TRACE
				if(trim.shapes){
					if(const Word less = trimQuad(v, 4, trim, TRIANGLE_FAN, trimmed)){
						revcs::trace::hit(revcs::trace::TrimSprites);
						v = trimmed;
						corners = less;
					}
				}
#endif
				if(canCover && CoversTarget(state, &vertices[i * 4], 4, nil)) break;
				const int which = hasFunction && IsAllOne(v, 4);
				if(waits != which || gJoined->vertices.num + corners > MAX_JOINED){
					if(waits < 0){
						gFresh = nil;
						if(gLayers.any || gWaiting.any) DrawWaiting();
					}
					JoinNext(states[which], false, corners);
					waits = which;
				}
				const Half first = gJoined->vertices.num;
				ScreenVertex *to = gJoined->vertices.Add(corners);
				Half *index = gJoined->indices.Add(3 * (corners - 2));
				if(corners == 4){
					for(int k = 0; k < 4; k++) to[k] = v[k];
					index[0] = first; index[1] = first + 1; index[2] = first + 2;
					index[3] = first; index[4] = first + 2; index[5] = first + 3;
				}else{
					memcpy(to, v, corners * sizeof(ScreenVertex));
					for(Word k = 1; k + 1 < corners; k++, index += 3){ index[0] = first; index[1] = first + k; index[2] = first + k + 1; }
				}
			}
			if(i == num) return;
		}
		DrawScreen(state, TRIANGLE_FAN, &vertices[i * 4], 4, nil, 0);
	}
}

void
DrawScreen(const State &state, Primitive primitive, const ScreenVertex *vertices, Word numVertices, const Half *indices, Word numIndices)
{
	Own();
#ifdef __vita__
	if(IsGlowStep(state, primitive, vertices, numVertices, indices)) return;
	if(state.prim & PRIM_SHEETS && HoldSheets(state, primitive, vertices, numVertices, indices)) return;
#endif
	if(primitive == FANS){
		DrawFans(state, vertices, numVertices / 4);
		return;
	}
	if(primitive == BLUR){
		DrawWaiting();
		DrawBlur(state, vertices);
		return;
	}
	if(AddToEffect(state, primitive, vertices, numVertices, indices)) return;
#ifdef __vita__
	if(gSheets.now == SHEETS_DRAWN && state.textureSurface == gSheets.scene){	// somebody else looks at it
		DrawWaiting();
		AddSheets();
	}
#endif
	if(const Reflection how = IsReflection(state, vertices, numVertices, indices)){
		if(how == REFLECTION_NOW && gEffect.shrunk){
			gHold = true;
			if(gEffect.hasGlow) DrawGlow();
			DrawScreenNow(state, primitive, vertices, numVertices, indices, numIndices);
			gHold = false;
		}
		return;
	}
	if(IsSky(state, vertices, numVertices, indices)){
		if(state.target == gStale) gStale = nil;
		SkyDraw d = { state, primitive, indices != nil };
		d.vertices.assign(vertices, vertices + numVertices);
		if(indices) d.indices.assign(indices, indices + numIndices);
		gSky.push_back(d);
		return;
	}
#ifdef __vita__
	if(primitive >= TRIANGLES && InvisibleQuad(state, vertices, numVertices)) return;
#endif
#ifdef REVCS_TRACE
	if(primitive >= TRIANGLES && revcs::trace::enabled(revcs::trace::LeanSprites) && AddsItsColour(state) && IsBlack(vertices, numVertices)){
		revcs::trace::hit(revcs::trace::LeanSprites);
		return;
	}
#ifdef __vita__
	if(!indices && gSky.empty() && HoldSoftQuads(state, primitive, &vertices, &numVertices)) return;
#endif
	if(!indices) TrimSprites(state, &primitive, &vertices, &numVertices);
#endif
	if(gSky.size() && state.target == gSky[0].state.target && state.frame >> 56 != 0xFF && BITS(state.zbuf, 32, 1)){	// only the alpha of all pixels: the sky can go on waiting
		DrawWaitingMesh();
		if(IsWithoutColour(state, primitive, vertices, numVertices, indices)) return;
	}
	gFresh = nil;
	if(gSky.size()) DrawWaiting();
	if(gEffect.shrunk) DrawWaiting();
	if(IsLayer(state, primitive, vertices, numVertices, indices)){
		if(gLayers.any && (primitive != gLayerPrimitive || !IsOnLayers(state, vertices))) DrawWaiting();
		if(!gLayers.any) DrawWaiting();
		AddLayer(state, vertices);
		gLayerPrimitive = primitive;
		return;
	}
	if(CanJoin(state, vertices, numVertices, indices)){
		if(gLayers.any || gWaiting.any) DrawWaiting();
		Join(state, primitive, vertices, numVertices, indices, numIndices);
		return;
	}
	DrawWaiting();
	if(gSimple && IsWithoutColour(state, primitive, vertices, numVertices, indices)) return;
	DrawScreenNow(state, primitive, vertices, numVertices, indices, numIndices);
}

struct Box {	// of each part of a mesh: where its vertices lie, and how it was drawn last (two: the game draws into two pictures in turn)
	short low[3], high[3];
	struct { int base, look; Word serial; const Texture *texture; bool solid, full; } kept[2];
};
static Box *Boxes(const Mesh *m) { return (Box*)(m->inst + m->numMeshes); }

bool
GetBox(const Mesh *mesh, Word part, float *centre, float *half)
{
	if(mesh->numAttribs == 3) return false;		// WaterVertex
	const Box &b = Boxes(mesh)[part];
	for(int k = 0; k < 3; k++){
		centre[k] = (b.low[k] + b.high[k]) * 0.5f;
		half[k] = (b.high[k] - b.low[k]) * 0.5f;
	}
	return true;
}

static Mesh *
MakeMesh(const void *vertices, gl3::AttribDesc *a, int numAttribs, Word numVertices, const Half *indices, Word numIndices, const Part *parts, Word numParts)
{
	Mesh *m = gl3::createInstanceData(PRIMTYPETRILIST, a, numAttribs, vertices, numVertices, indices, numIndices);
	m->inst = (gl3::InstanceData*)rwResize(m->inst, numParts * (sizeof(gl3::InstanceData) + sizeof(Box)), MEMDUR_EVENT | ID_GEOMETRY);	// the boxes lie behind them
	m->numMeshes = numParts;
	for(Word i = 0; i < numParts; i++){
		memset(&m->inst[i], 0, sizeof(m->inst[i]));
		m->inst[i].offset = parts[i].firstIndex * sizeof(Half);
		m->inst[i].numIndex = parts[i].numIndices;
		m->inst[i].numVertices = numVertices;
		m->inst[i].material = parts[i].material;
		m->inst[i].minVert = parts[i].group;	// not used by the card here
	}
	gCounters.uploads++;
	return m;
}

static void
FindBounds(PartBounds *out, const void *vertices, Word stride, const Half *indices, const Part *parts, Word numParts)
{
	for(Word i = 0; i < numParts; i++){
		PartBounds b = { 255, { 32767, 32767, 32767 }, { -32768, -32768, -32768 } };
		const Half *index = indices + parts[i].firstIndex, *const end = index + parts[i].numIndices;
#ifdef __vita__
		int16x4_t low = vdup_n_s16(32767), high = vdup_n_s16(-32768);	// the fourth is not used
		Word alpha = 255;
		for(; index < end; index++){
			const MeshVertex *v = (const MeshVertex*)((const Byte*)vertices + *index * stride);
			const int16x4_t position = vld1_s16(v->position);
			low = vmin_s16(low, position); high = vmax_s16(high, position);
			if(v->colour[3] < alpha) alpha = v->colour[3];
		}
		short sides[2][4];
		vst1_s16(sides[0], low); vst1_s16(sides[1], high);
		b.alpha = alpha; memcpy(b.low, sides[0], sizeof(b.low)); memcpy(b.high, sides[1], sizeof(b.high));
#else
		for(; index < end; index++){
			const MeshVertex *v = (const MeshVertex*)((const Byte*)vertices + *index * stride);
			if(v->colour[3] < b.alpha) b.alpha = v->colour[3];
			for(int j = 0; j < 3; j++){ if(v->position[j] < b.low[j]) b.low[j] = v->position[j]; if(v->position[j] > b.high[j]) b.high[j] = v->position[j]; }
		}
#endif
		out[i] = b;
	}
}
void FindBounds(PartBounds *out, const PlainVertex *vertices, const Half *indices, const Part *parts, Word numParts) { FindBounds(out, vertices, sizeof(*vertices), indices, parts, numParts); }

static Mesh *
MakeModel(const void *vertices, Word stride, bool skin, Word numVertices, const Half *indices, Word numIndices, const Part *parts, Word numParts, bool plain = false, const PartBounds *bounds = nil)
{
	gl3::AttribDesc a[6] = {
		{ 0, gl3::ATTRIBTYPE_SHORT, 0, 4, stride, offsetof(MeshVertex, position) },
		{ 1, gl3::ATTRIBTYPE_UBYTE, 0, 2, stride, offsetof(MeshVertex, uv) },
		{ 2, gl3::ATTRIBTYPE_UBYTE, 0, 4, stride, offsetof(MeshVertex, colour) },
		{ 3, gl3::ATTRIBTYPE_BYTE, 0, 4, stride, offsetof(MeshVertex, normal) },
		{ 4, gl3::ATTRIBTYPE_FLOAT, 0, 4, stride, offsetof(SkinVertex, weights) },
		{ 5, gl3::ATTRIBTYPE_UBYTE, 0, 4, stride, offsetof(SkinVertex, bones) } };
	if(plain){ a[1].type = gl3::ATTRIBTYPE_FLOAT; a[1].offset = offsetof(PlainVertex, uv); }
	Mesh *m = MakeMesh(vertices, a, skin ? 6 : 4, numVertices, indices, numIndices, parts, numParts);
	std::vector<PartBounds> found;
	if(!bounds){
		found.resize(numParts);
		FindBounds(found.data(), vertices, stride, indices, parts, numParts);
		bounds = found.data();
	}
	for(Word i = 0; i < numParts; i++){
		m->inst[i].vertexAlpha = bounds[i].alpha;	// here a number: the smallest one of the part
		Box &box = Boxes(m)[i];
		memset(&box, 0, sizeof(box));	// serial 0: nothing is kept
		memcpy(box.low, bounds[i].low, sizeof(box.low));
		memcpy(box.high, bounds[i].high, sizeof(box.high));
	}
	return m;
}
Mesh *CreateMesh(const MeshVertex *v, Word numVertices, const Half *indices, Word numIndices, const Part *parts, Word numParts) { return MakeModel(v, sizeof(*v), false, numVertices, indices, numIndices, parts, numParts); }
Mesh *CreateMesh(const SkinVertex *v, Word numVertices, const Half *indices, Word numIndices, const Part *parts, Word numParts) { return MakeModel(v, sizeof(*v), true, numVertices, indices, numIndices, parts, numParts); }
Mesh *CreateMesh(const PlainVertex *v, Word numVertices, const Half *indices, Word numIndices, const Part *parts, Word numParts, const PartBounds *bounds) { return MakeModel(v, sizeof(*v), false, numVertices, indices, numIndices, parts, numParts, true, bounds); }

Mesh *
CreateMesh(const WaterVertex *vertices, Word numVertices, const Half *indices, Word numIndices, const Part *parts, Word numParts)
{
	gl3::AttribDesc a[3] = {	// three attributes: this is how DrawMesh knows them
		{ 0, gl3::ATTRIBTYPE_FLOAT, 0, 3, sizeof(WaterVertex), offsetof(WaterVertex, position) },
		{ 1, gl3::ATTRIBTYPE_FLOAT, 0, 2, sizeof(WaterVertex), offsetof(WaterVertex, uv) },
		{ 3, gl3::ATTRIBTYPE_FLOAT, 0, 3, sizeof(WaterVertex), offsetof(WaterVertex, normal) } };
	return MakeMesh(vertices, a, 3, numVertices, indices, numIndices, parts, numParts);
}

void DestroyMesh(Mesh *m) { Own(); if(gWaiting.any && gWaiting.mesh == m) DrawWaitingMesh(); if(m) gl3::destroyInstanceData(m); }

Mesh *
CreateWaterStrips(const WaterVertex *vertices, Word count, Word stripSize)
{
	static std::vector<Half> indices;
	indices.clear();
	for(Word first = 0; first < count; first += stripSize)
		for(Word i = 2; i < stripSize; ++i)
			for(Word k = i - 2; k <= i; ++k)
				indices.push_back(first + k);
	const Part all = { 0, (Word)indices.size(), nil, 0 };
	return CreateMesh(vertices, count, indices.data(), indices.size(), &all, 1);
}

#if defined(__vita__) && defined(REVCS_TRACE)
// The four flat blocks consist of independent quads. The lit grid is a
// single strip, including the duplicated vertices between rows. Keep the
// topology on the GPU and rotate vertex stores past vitaGL's four swaps.
static constexpr Word WaterFrames = 5, FlatBlocks = 4;
static constexpr Word MaxFlatVertices = 24 * 1024 / sizeof(WaterVertex);
static constexpr Word WaveVertices = 2 * (16 * 17 + 15);
static Mesh *gWaterMeshes[WaterFrames][FlatBlocks + 1];	// each tick is shown at least once

Mesh *
TryStreamWater(const WaterVertex *vertices, Word count, Word stripSize)
{
	static Word lastTick, flatCount;
	static bool usedWaves;
	if(gTick != lastTick){
		lastTick = gTick;
		flatCount = 0;
		usedWaves = false;
	}
	Word slot, capacity;
	if(stripSize == 4){
		if(flatCount == FlatBlocks || !count || count % 4 || count > MaxFlatVertices) return nil;
		slot = flatCount++;
		capacity = MaxFlatVertices;
	}else{
		if(usedWaves || count != WaveVertices || stripSize != WaveVertices) return nil;
		usedWaves = true;
		slot = FlatBlocks;
		capacity = WaveVertices;
	}
	Mesh *&mesh = gWaterMeshes[gTick % WaterFrames][slot];
	if(!mesh){
		mesh = CreateWaterStrips(nil, capacity, stripSize);
		if(!mesh || !mesh->vbo || !mesh->ibo){
			DestroyMesh(mesh);
			mesh = nil;
			return nil;
		}
	}
	mesh->inst->numIndex = 3 * (stripSize - 2) * (count / stripSize);
	mesh->inst->numVertices = count;
	gl3::updateInstanceVertices(mesh, 0, count * sizeof(WaterVertex), vertices);
	revcs::trace::hit(revcs::trace::WaterMeshes);
	return mesh;
}

void FlushWaterMesh(Mesh *mesh)
{
	Own();
	if(gWaiting.any && gWaiting.mesh == mesh) DrawWaitingMesh();
}
#endif

static gl3::Shader *
MakeShader(const char *defines, const char *vertex, const char *fragment)
{
	const char *vs[] = { gl3::shaderDecl, gSimple ? "#define FARCUT\n" : "", defines, vertex, nil }, *fs[] = { gl3::shaderDecl, defines, fragment, nil };
	gl3::Shader *s = gl3::Shader::create(vs, fs);
	if(s == nil) fprintf(stderr, "gfx: a shader cannot be made: %s\n", defines);
	return s;
}

enum { STAGE_WATER = 0x20, STAGE_PLAIN = 0x40, STAGE_WORLD = 0x80 };	// vertices are WaterVertex, PlainVertex, WorldVertex
static const char *
SimpleDefines(int how)
{
	static char text[80];
	snprintf(text, sizeof(text), "%s%s%s%s", how & SIMPLE_TEXTURED ? "#define TEXTURED\n" : "", how & SIMPLE_TEST ? "#define TEST\n" : "", how & SIMPLE_DIRECT ? "#define DIRECT\n" : "", how & SIMPLE_SHINE ? "#define SHINE\n" : "");
	return text;
}

static gl3::Shader *
GetSimpleScreenShader(int how)
{
	if(gSimpleScreenShaders[how] == nil){
		char defines[200] = "#define SIMPLE\n#define SCREEN\n";
		strcat(defines, SimpleDefines(how));
		gSimpleScreenShaders[how] = MakeShader(defines, gScreenVertexSource, gSimpleFragmentSource);
	}
	return gSimpleScreenShaders[how];
}

static gl3::Shader *
GetFlatShader()
{
	if(gFlatShader == nil) gFlatShader = MakeShader("#define SIMPLE\n#define SCREEN\n#define FLAT\n", gScreenVertexSource, gFlatFragmentSource);
	return gFlatShader;
}

static bool gMakingShaders;
static const char *
GetShaderList()
{
	static char name[512];
	snprintf(name, sizeof(name), "%s/shaders.txt", gl3::vkCacheDir());
	return name;
}

static gl3::Shader *
GetMeshShader(Word stages, int how = -1)	// how: SimplePass
{
	stages &= 255;
	gl3::Shader *&shader = how < 0 ? gMeshShaders[stages] : gSimpleMeshShaders[stages][how];
	if(shader == nil) Own();	// that one may just be making it
	if(shader == nil){
		char defines[300] = "";
		if(gSimple) strcat(defines, "#define SAMEDEPTH\n");	// layers of one model lie at the same depth, whatever draws them
		if(how >= 0){ strcat(defines, "#define SIMPLE\n"); strcat(defines, SimpleDefines(how)); }
		if(stages & STAGE_COLOUR) strcat(defines, "#define COLOUR\n");
		if(stages & STAGE_LIGHTS) strcat(defines, "#define LIGHTS\n");
		if(stages & STAGE_REFLECTION) strcat(defines, "#define REFLECTION\n");
		if(stages & STAGE_FADE) strcat(defines, "#define FADE\n");
		if(stages & STAGE_SKIN) strcat(defines, "#define SKIN\n");
		if(stages & STAGE_WATER) strcat(defines, "#define WATER\n");
		if(stages & (STAGE_PLAIN | STAGE_WORLD)) strcat(defines, "#define PLAIN\n");
		if(stages & STAGE_WORLD) strcat(defines, "#define WORLD\n");
		shader = MakeShader(defines, gMeshVertexSource, how < 0 ? gFragmentSource : gSimpleFragmentSource);
#ifdef __vita__
		if(how >= 0) gl3::VitaShortWorld(shader, defines, gMeshVertexSource, gMakingShaders);
#endif
		if(gSimple && !gMakingShaders)
			if(FILE *f = fopen(GetShaderList(), "a")){
				fprintf(f, "%u %d\n", stages, how);
				fclose(f);
			}
	}
	return shader;
}

static void
MakeUsedShaders()	// a slow computer needs a second for a new one: those of the runs before are made at the start, with their pipelines
{
	gMakingShaders = true;
	for(int how = 0; how < NUM_SIMPLE; how++) GetSimpleScreenShader(how);
	GetFlatShader();
	if(getenv(GAME_ENV "NOPIPELINES") == nil)	// see pc/record_pipelines.sh
		for(auto &s : pipeShaders) GetMeshShader(s[0], s[1]);
	if(FILE *f = fopen(GetShaderList(), "r")){
		unsigned stages;
		int how;
		for(int n = 0; n < 72 && fscanf(f, "%u %d", &stages, &how) == 2; n++)
			if(stages < 256 && how >= -1 && how < NUM_SIMPLE_MESH) GetMeshShader(stages, how);
		fclose(f);
	}
	gMakingShaders = false;
}

static bool IsPlain(const Mesh *mesh) { return mesh->numAttribs == 4 && mesh->attribDesc[1].type == gl3::ATTRIBTYPE_FLOAT; }

// The reflection for a part that is drawn anyway, on the second texture. False: it is not one of the usual cases
struct Shine { State state; float nearZ, farZ, rows[3][4], scaleX, scaleY; Raster *raster; int32 width, height; bool half, linear, repeatU, repeatV; };
static Shine gShines[16];	// by the strength of the reflection, which is what differs from car to car. state.target nil: none

static bool
SetShine(const State &state, const Constants &c)
{
	Shine &known = gShines[BITS(state.alpha, 32, 8) * 0x9E3779B1u >> 28];
	// nothing in it may depend on what is drawn: no test of the alpha of the picture, no copy of the target
	const bool keeps = state.target && state.textureSurface != state.target && !BITS(state.test, 14, 1);
	const Surface *from = state.textureSurface;
	Raster *raster = from ? from->raster : state.texture;
	if(keeps && raster && known.state.target && known.nearZ == c.nearZ && known.farZ == c.farZ && IsSameState(known.state, state) && known.raster == raster && known.width == raster->width && known.height == raster->height &&
	   (from == nil || (known.scaleX == from->scaleX && known.scaleY == from->scaleY && known.half == from->half))){
		Restore(state.target); Restore(state.textureSurface);
		if(state.frame >> 56 != 0xFF) state.target->alphaVersion++;
	}else{
		Prepared p;
		float s[4][4], place[4];
		known.state.target = nil;
		if(!Prepare(state, true, c.nearZ, c.farZ, &p) || p.numPasses != 1 || p.destAlpha) return false;
		const int how = SimplePass(state, p, 0, s, place);
		if(how < 0 || (how & (SIMPLE_TEXTURED | SIMPLE_TEST)) != SIMPLE_TEXTURED) return false;
		const float rows[3][4] = { { place[0], place[1], place[2], place[3] }, { s[0][0], s[1][2], (float)(p.pixel[0][0] == 1.0f), 0.0f }, { s[1][0], s[1][1], 0.0f, 0.0f } };
		known.state = state; known.nearZ = c.nearZ; known.farZ = c.farZ; known.raster = p.raster; known.width = p.raster->width; known.height = p.raster->height;
		if(from){ known.scaleX = from->scaleX; known.scaleY = from->scaleY; known.half = from->half; }
		memcpy(known.rows, rows, sizeof(rows));
		known.linear = p.linear; known.repeatU = p.pixel[1][2] == 0.0f; known.repeatV = p.pixel[1][3] == 0.0f;
		if(!keeps) known.state.target = nil;
	}
	gl3::setUniform(u_shine, known.rows);
	static rw::Texture *texture = rw::Texture::create(nil);
	texture->raster = known.raster;
	texture->setFilter(known.linear ? rw::Texture::LINEARMIPLINEAR : rw::Texture::NEAREST);
	texture->setAddressU(known.repeatU ? rw::Texture::WRAP : rw::Texture::CLAMP);
	texture->setAddressV(known.repeatV ? rw::Texture::WRAP : rw::Texture::CLAMP);
	gl3::setTexture(1, texture);
	texture->raster = nil;
	return true;
}

#if defined(__vita__) && defined(REVCS_TRACE)
// The short model shaders sample ordinary textures in normalized coordinates.
// Once dimensions agree, their passes depend on GS modes, not the texture
// address or the mip bias. Target, clip rectangle and geometry are bound live.
// from: of a picture that is the texture (what cars reflect), 0: none.
struct MeshPassCacheEntry {
	struct Key {
		Word test, blend, writeMask, modes, floatMode;
		Word width, height, rasterWidth, rasterHeight;
		Word from[3];
		bool operator==(const Key &b) const
		{
			const Word *x = &test, *y = &b.test;
			Word other = 0;
			for(unsigned i = 0; i < sizeof(Key) / sizeof(Word); i++) other |= x[i] ^ y[i];
			return other == 0;
		}
	} key;
	Word fog, simpleSerial[2], placeSerial, version;
	Prepared prepared;
	int how[2];
	float simple[2][4][4], place[4];
};

// The game thread owns the registry. A screen pass or another material
// can change these uniforms between mesh draws, even on the same shader.
static inline void
SetStaticUniform(int32 id, void *values, Word &serial)
{
	if(id < 0) return;
	const gl3::Uniform &u = gl3::uniformRegistry.uniforms[id];
	if(serial && serial == u.serialNum){
		revcs::trace::hit(revcs::trace::StaticUniforms);
		return;
	}
	gl3::setUniform(id, values);
	serial = u.serialNum;
}

static MeshPassCacheEntry gMeshPasses[64];

// Only the RGB part of u_simple[3] depends on the current fog
// colour. Use exactly the divisions and FP mode of SimplePass.
static MeshPassCacheEntry *
UsePass(MeshPassCacheEntry &entry, Word fog)
{
	if(entry.fog != fog){
		entry.fog = fog;
		for(int k = 0; k < 3; ++k){
			const float component = BITS(fog, k * 8, 8);
			entry.prepared.pixel[6][k] = component;
			entry.simple[0][3][k] = component / 255.0f;
		}
		if(entry.prepared.numPasses == 2)
			memcpy(entry.simple[1][3], entry.simple[0][3], 3 * sizeof(float));
		entry.simpleSerial[0] = entry.simpleSerial[1] = 0;
	}
	revcs::trace::hit(revcs::trace::MeshPassCache);
	return &entry;
}

static bool FitsRegisters(const Texture *texture, Long tex0) { return texture->width == 1 << BITS(tex0, 26, 4) && texture->height == 1 << BITS(tex0, 30, 4); }

static MeshPassCacheEntry *
FindMeshPassByKey(const State &st, const Constants &c, bool reuse)
{
	const Surface &t = *st.target;
	const Surface *from = nil;
	Word test = BITS(st.test, 0, 19), modes = BITS(st.prim, 5, 2) << 7 | BITS(st.zbuf, 32, 1) << 9;
	if(BITS(st.test, 14, 1)){	// the alpha of the picture is the same everywhere, and right: as without that test
		if(st.frame >> 56 != 0xFF || t.sameVersion != t.alphaVersion || t.allOne != (BITS(st.test, 15, 1) != 0)) return nil;
		test &= ~0xC000u;
	}
	const bool textured = (st.prim & 0x10) != 0 && (st.texture || st.textureSurface);
	if(textured){
		if(st.clamp & 0xa) return nil;
		const Word minFilter = BITS(st.tex1, 6, 3);
		if(!BITS(st.tex1, 5, 1) || (minFilter != 1 && minFilter < 4)) return nil;
		from = st.textureSurface;
		if(from == &t || (from && (from->half || from->scaleX != 1.0f || from->scaleY != 1.0f))) return nil;
		if(!from && !FitsRegisters(st.texture, st.tex0)) return nil;
		modes |= BITS(st.clamp, 0, 4) | BITS(st.tex0, 34, 3) << 4 | 1 << 10;
	}
	const Word fog = BITS(st.fogColour, 0, 24);
	const MeshPassCacheEntry::Key key = {
		test, BITS(st.alpha, 0, 8) | BITS(st.alpha, 32, 8) << 8,
		Word(st.frame >> 32), modes,
		FloatMode() & (FLOATS_NORMAL ^ FLOATS_PS2),
		t.width, t.height, t.rasterWidth, t.rasterHeight,
		{ from ? BITS(st.tex0, 26, 8) | 0x100u : 0u, from ? (Word)from->raster->width : 0u, from ? (Word)from->raster->height : 0u }
	};
	const Word hash = key.test * 31 + key.blend * 17 + key.modes + (key.writeMask >> 24) + key.from[0];
	MeshPassCacheEntry &entry = gMeshPasses[(hash * 2654435761u) >> 26];
	if(entry.prepared.numPasses && (reuse || entry.fog == fog) && entry.key == key)
		return UsePass(entry, fog);

	Prepared p;
	State own = st;
	own.test = test;
	if(!textured){ own.texture = nil; own.textureSurface = nil; }
	if(!Prepare(own, true, c.nearZ, c.farZ, &p, false, true) || (textured && !p.linear) || p.numPasses > 2) return nil;
	// Finish validation in scratch storage. A rejected second pass must
	// never overwrite a valid first pass belonging to another key.
	int how[2];
	float simple[2][4][4], place[4] = { 1.0f, 1.0f, 0.0f, 0.0f };
	for(int i = 0; i < p.numPasses; ++i){
		if(!p.passes[i].colour) return nil;
		how[i] = SimplePass(own, p, i, simple[i], place);
		if(how[i] < 0) return nil;
	}
	p.raster = nil;
	static Word versions;
	entry.version = ++versions;
	entry.key = key;
	entry.fog = fog;
	entry.simpleSerial[0] = entry.simpleSerial[1] = entry.placeSerial = 0;
	entry.prepared = p;
	memcpy(entry.place, place, sizeof(place));
	memcpy(entry.how, how, p.numPasses * sizeof(int));
	memcpy(entry.simple, simple, p.numPasses * sizeof(entry.simple[0]));
	return &entry;
}

// The large surface has the size of the small one while the reflection is drawn aside (BeginReflection): the same target, the same picture and the same draws, but half a pixel is 3 pixels there
static bool HasSizeOf(const MeshPassCacheEntry &entry, const Surface *t) { return entry.key.rasterWidth == t->rasterWidth && entry.key.rasterHeight == t->rasterHeight; }

// known: of a draw that comes again in the next picture of the tick, with the same state. And most draws have the state of one shortly before, but for the texture.
// Both only where nothing else decides: neither the alpha of the picture nor another picture as the texture
static MeshPassCacheEntry *
FindMeshPass(const State &st, const Constants &c, bool reuse, MeshKnown *known)
{
	if(!revcs::trace::enabled(revcs::trace::MeshPassCache) || !st.target) return nil;
	if(known && known->pass && reuse && gMeshPasses[known->pass - 1].version == known->version && HasSizeOf(gMeshPasses[known->pass - 1], st.target))
		return UsePass(gMeshPasses[known->pass - 1], BITS(st.fogColour, 0, 24));
	const bool alone = !BITS(st.test, 14, 1) && st.textureSurface == nil;
	static struct sBefore { Word parts[4], picture, floats; const Surface *target; MeshPassCacheEntry *entry; Word version; } last[8];
	const Word parts[4] = { (Word)st.test & 0x7FFFF, ((Word)st.alpha & 0xFF) | (Word)(st.alpha >> 32) << 8, (Word)(st.frame >> 32),
		(st.prim & 0x70) | ((Word)st.clamp & 0xF) | ((Word)st.tex1 & 0x1E0) << 4 | ((Word)(st.zbuf >> 32) & 1) << 13 | ((Word)(st.tex0 >> 34) & 7) << 14 | (Word)(st.texture != nil) << 17 };
	const Word floats = FloatMode() & (FLOATS_NORMAL ^ FLOATS_PS2);
	sBefore &before = last[((parts[0] ^ parts[1] * 31 ^ parts[3] * 17) * 2654435761u) >> 29];
	if(alone && reuse && before.entry && before.picture == gPicture && before.floats == floats && before.target == st.target && before.version == before.entry->version && HasSizeOf(*before.entry, st.target) && before.parts[0] == parts[0] &&
	   before.parts[1] == parts[1] && before.parts[2] == parts[2] && before.parts[3] == parts[3] && (!(st.prim & 0x10) || !st.texture || FitsRegisters(st.texture, st.tex0))){
		if(known){ known->pass = before.entry - gMeshPasses + 1; known->version = before.version; }
		return UsePass(*before.entry, BITS(st.fogColour, 0, 24));
	}
	MeshPassCacheEntry *found = FindMeshPassByKey(st, c, reuse);
	if(alone && found){
		memcpy(before.parts, parts, sizeof(parts));
		before.picture = gPicture; before.floats = floats; before.target = st.target; before.entry = found; before.version = found->version;
		if(known){ known->pass = found - gMeshPasses + 1; known->version = found->version; }
	}
	return found;
}

// What BindPrepared and SetPass do, when the card still has all that the first of the two has set: only what differs. Both draw in one pass and mix by the card
static void
ChangePrepared(const Prepared &from, Prepared &to, Raster *raster)
{
	const Pass &before = from.passes[0], &pass = to.passes[0];
	gLastLook = -1;
	SetRenderStatePtr(TEXTURERASTER, raster);
	if(from.wrapU != to.wrapU) SetRenderState(rw::TEXTUREADDRESSU, to.wrapU);
	if(from.wrapV != to.wrapV) SetRenderState(rw::TEXTUREADDRESSV, to.wrapV);
	if(from.zTest != to.zTest) SetRenderState(ZTESTENABLE, to.zTest);
	if(from.place[0] != to.place[0] || from.place[1] != to.place[1] || from.place[2] != to.place[2] || from.place[3] != to.place[3]) gl3::setUniform(u_target, to.place);
	to.pixel[5][2] = pass.test; to.pixel[5][3] = pass.split;
	if(before.depth != pass.depth) SetRenderState(ZWRITEENABLE, pass.depth);
	if(from.replaceAlpha != to.replaceAlpha) gl3::setAlphaReplace(to.replaceAlpha);
	if(from.blend != to.blend || (to.blend && (from.source != to.source || from.dest != to.dest))) SetBlend(to.blend, to.source, to.dest);
	if(from.subtract != to.subtract) gl3::VitaSubtract(to.subtract);
	gCounters.draws++;
}

static bool
CanChange(const Prepared &from, const Prepared &to)
{
	return from.numPasses == 1 && to.numPasses == 1 && from.linear && to.linear && !from.destAlpha && !to.destAlpha && from.passes[0].colour && to.passes[0].colour;
}
#endif

static bool
DrawMeshNow(const MeshDraw &draw, gl3::InstanceData *inst, const State *shine = nil)	// false: nothing was drawn
{
	const State &state = *draw.state;
	const Constants &c = *draw.constants;
	Mesh *mesh = draw.mesh;
	Word stages = draw.stages;
	WriteAlpha(state);
	Prepared local;
	if(shine && !SetShine(*shine, c)) return false;
	if(mesh->numAttribs < 6) stages &= ~STAGE_SKIN;
	if(mesh->numAttribs == 3) stages = stages & ~(STAGE_COLOUR | STAGE_LIGHTS) | STAGE_WATER;
	if(IsPlain(mesh)) stages |= STAGE_PLAIN;
	gl3::Shader *shader = gSimple ? nil : GetMeshShader(stages);
	if(shader == nil && !gSimple) return false;
#if defined(__vita__) && defined(REVCS_TRACE)
	const bool reuse = revcs::trace::enabled(revcs::trace::StaticUniforms);
	Restore(state.target); Restore(state.textureSurface);
	MeshPassCacheEntry *cached = gSimple ? FindMeshPass(state, c, reuse, draw.known) : nil;
	static struct { const MeshPassCacheEntry *entry; Word version; Long scissor; } last;	// what the mesh before has set, while gLastLook is LAST_MESH
	bool same = false, passSet = false;
	if(cached){
		const bool textured = cached->prepared.pixel[0][2] != 0.0f;
		Raster *raster = !textured ? nil : state.textureSurface ? state.textureSurface->raster : state.texture;
		if(state.frame >> 56 != 0xff) state.target->alphaVersion++;
		bool after = reuse && gLastLook == LAST_MESH && last.version == last.entry->version && last.scissor == state.scissor && gTarget == state.target;
		if(after){
			DrawWaiting();	// as SetTarget
			after = gLastLook == LAST_MESH && gTarget == state.target;
		}
		same = passSet = after && last.entry == cached;
		if(same){
			SetRenderStatePtr(TEXTURERASTER, raster);
			gCounters.draws++;
		}else{
			if(after && CanChange(last.entry->prepared, cached->prepared)){
				ChangePrepared(last.entry->prepared, cached->prepared, raster);
				passSet = true;
			}else
				BindPrepared(state, raster, cached->prepared);
			if(!textured);	// nobody reads it
			else if(reuse) SetStaticUniform(u_place, cached->place, cached->placeSerial);
			else gl3::setUniform(u_place, cached->place);
		}
	}
	Prepared &p = cached ? cached->prepared : local;
#else
	Prepared &p = local;
#endif
	if(&p == &local && !Prepare(state, true, c.nearZ, c.farZ, &local)) return false;
	if(shine && (p.numPasses != 1 || p.destAlpha)) return false;
	// Constants mirrors the shader rows except for the reflection flag.
	static_assert(offsetof(Constants, bones) == 28 * 16 && offsetof(Constants, farZ) == 39 * sizeof(float) && offsetof(Constants, positionScale) == 64);
	const bool decal = p.pixel[0][2] != 0.0f && p.pixel[0][0] == 1.0f;
	float nearFog = c.nearZ * c.fogScale + c.fogOffset;
	p.pixel[9][2] = nearFog < 0.0f ? 0.0f : nearFog > 255.0f ? 255.0f : nearFog;
#if defined(__vita__) && defined(REVCS_TRACE)
	if(draw.serial) gl3::VitaSetRows(u_vertex, draw.toScreen, draw.serial, c.positionScale, 24, decal);
	else
#endif
	{
		float v[28][4];
		memcpy(v, draw.toScreen, 64);
		memcpy(v[4], c.positionScale, sizeof(v) - 64);
		v[9][3] = decal;
		gl3::setUniform(u_vertex, v);
	}
	if(stages & STAGE_SKIN){
#if defined(__vita__) && defined(REVCS_TRACE)
		if(revcs::trace::enabled(revcs::trace::BoneUploads))
			gl3::VitaSetBones(u_bones, c.bones, c.numBones, c.boneSerial);
		else
#endif
		{
			static float bones[MAX_BONES][16];
			Word n = c.numBones < (Word)MAX_BONES ? c.numBones : (Word)MAX_BONES;
			memcpy(bones, c.bones, n * 64);
			gl3::setUniform(u_bones, bones);
		}
	}
	gl3::setupVertexInput(mesh);
	if(shader) shader->use();
	for(int i = 0; i < p.numPasses; i++){
#if defined(__vita__) && defined(REVCS_TRACE)
		if(!passSet)
#endif
		SetPass(&p, i);
		if(gSimple){
			int how;
#if defined(__vita__) && defined(REVCS_TRACE)
			if(cached){
				how = cached->how[i];
				if(reuse) SetStaticUniform(u_simple, cached->simple[i], cached->simpleSerial[i]);
				else gl3::setUniform(u_simple, cached->simple[i]);
			}else
#endif
				how = SimplePass(state, p, i);
			gCounters.complete += how < 0;
			if(shine){
				if((how & ~SIMPLE_TEXTURED) != SIMPLE_DIRECT) return false;
				how |= SIMPLE_SHINE;
			}
			if(how < 0) gl3::setUniform(u_pixel, p.pixel);
#ifdef __vita__
			if(how < 0) SetCompletePlace(p);
#endif
			if((shader = GetMeshShader(shine ? stages | STAGE_REFLECTION : stages, how)) == nil) return false;
			ListDraw("mesh", state, mesh, stages, how, inst->numIndex, i);
			shader->use();
		}
		gl3::drawInst_simple(mesh, inst);
	}
#if defined(__vita__) && defined(REVCS_TRACE)
	if(cached && p.numPasses == 1){
		gLastLook = LAST_MESH;
		last.entry = cached; last.version = cached->version; last.scissor = state.scissor;
	}
#endif
	return true;
}

// Shadows, marks of tyres: until 0.30 the processor brought them to the screen, corner by corner and again for each picture. The card has a program for the
// city whose vertices look the same (WORLD), and it cuts at both planes
static bool
CardTakesVertices()
{
#ifdef REVCS_TRACE
	return gSimple && revcs::trace::enabled(revcs::trace::CardVertices);
#else
	static const bool on = getenv(GAME_ENV "CARDVERTICES") != nil;
	return gSimple && on;
#endif
}

static const std::vector<Half>&
StripIndices(bool fan, Word num)	// of a strip or a fan with num corners, as triangles. The longer ones begin with the shorter ones
{
	static std::vector<Half> both[2];
	std::vector<Half> &indices = both[fan];
	for(Word i = indices.size() / 3; i + 2 < num; i++){
		indices.push_back(fan ? 0 : i); indices.push_back(i + 1); indices.push_back(i + 2);
	}
	return indices;
}

bool
DrawInSpace(const State &state, const Constants &c, Primitive primitive, const WorldVertex *vertices, Word num)
{
	static const float one[3][4] = { { 1.0f, 0.0f }, { 0.0f, 1.0f }, { 0.0f, 0.0f } };
	if(!CardTakesVertices() || num < 3 || num > 0xFFFF || state.prim & PRIM_SHEETS) return false;
	bool moved = false;	// the texture on them
	for(int i = 0; i < 3; i++)
		if(c.uv[i][0] != one[i][0] || c.uv[i][1] != one[i][1]) moved = true;
	if(state.target == nil || state.target == gFresh || gSky.size() || state.textureSurface || BITS(state.test, 14, 1) || BITS(state.tex0, 35, 2) == 1) return false;	// see IsSky; a copy of the target; the texture alone
	Own();
#ifdef __vita__
	if(gSheets.now == SHEETS_DRAWN || gSteps.num) return false;
#endif
#ifdef REVCS_TRACE
	if(revcs::trace::enabled(revcs::trace::LeanSprites) && AddsItsColour(state)){
		Word i = 0;
		while(i < num && !(vertices[i].colour[0] | vertices[i].colour[1] | vertices[i].colour[2])) i++;
		if(i == num){
			revcs::trace::hit(revcs::trace::LeanSprites);
			return true;
		}
	}
#endif
	DrawWaiting();
	const bool takesAlpha = HullsToStencil() && TakesAlphaAway(state, vertices, num) && KnowsAlpha(state.target);
	if(!takesAlpha) WriteAlpha(state);
	gTakesAlpha = takesAlpha;
	Prepared p;
	if(!Prepare(state, true, c.nearZ, c.farZ, &p)) return true;
	if(p.before) return false;
	float simple[4][4];
	for(int i = 0; i < p.numPasses; i++)
		if(SimplePass(state, p, i, simple) < 0) return false;
	float v[28][4];
	memset(v, 0, sizeof(v));
	memcpy(v, c.toScreen, 64);
	v[9][0] = c.fogScale; v[9][1] = c.fogOffset; v[9][2] = c.nearZ;
	for(int i = 0; i < 4; i++){ v[11][i] = 1.0f; v[13][i] = 255.0f; }	// the colour as it is
	gl3::setUniform(u_vertex, v);
	if(moved){	// the program for these vertices cannot do it, and they are few
		static std::vector<WorldVertex> places;
		if(places.size() < num) places.resize(num);
		const float (*const uv)[4] = c.uv;
		for(Word i = 0; i < num; i++){
			WorldVertex &to = places[i];
			to = vertices[i];
			const float s = vertices[i].uv[0], t = vertices[i].uv[1];
			to.uv[0] = uv[0][0] * s + uv[1][0] * t + uv[2][0];
			to.uv[1] = uv[0][1] * s + uv[1][1] * t + uv[2][1];
		}
		vertices = places.data();
	}
	static gl3::AttribDesc a[3] = {
		{ 0, gl3::ATTRIBTYPE_FLOAT, 0, 3, sizeof(WorldVertex), 0 },
		{ 1, gl3::ATTRIBTYPE_FLOAT, 0, 2, sizeof(WorldVertex), offsetof(WorldVertex, uv) },
		{ 2, gl3::ATTRIBTYPE_UBYTE, 0, 4, sizeof(WorldVertex), offsetof(WorldVertex, colour) } };
	static std::vector<Half> count;
	const Half *indices;
	Word numIndices;
	if(primitive == TRIANGLES){
		for(Word i = count.size(); i < num; i++) count.push_back(i);
		indices = count.data(); numIndices = num / 3 * 3;
	}else{
		indices = StripIndices(primitive == TRIANGLE_FAN, num).data(); numIndices = (num - 2) * 3;
	}
	for(int i = 0; i < p.numPasses; i++){
		SetPass(&p, i);
		const int how = SimplePass(state, p, i);
		gl3::Shader *shader = GetMeshShader(STAGE_COLOUR | STAGE_WORLD, how);
		if(shader == nil) return true;
		ListDraw("space", state, nil, STAGE_COLOUR | STAGE_WORLD, how, numIndices, i);
		gl3::im2dOverrideShader = shader;
		gl3::im2DRenderIndexedPrimitiveCustom(PRIMTYPETRILIST, a, 3, (void*)vertices, num, (void*)indices, numIndices);
	}
	gl3::im2dOverrideShader = nil;
#ifdef REVCS_TRACE
	revcs::trace::hit(revcs::trace::CardVertices);
#endif
	return true;
}

static void
DrawWaiting()
{
	if(gHold) return;
#ifdef __vita__
	DrawSteps();
#endif
	if(gEffect.shrunk) DrawEffect();
	if(gLayers.any) DrawLayers(gLayerPrimitive);
	if(gNumJoined) DrawJoined();
	DrawWaitingMesh();
	if(gSky.size()) DrawSky();
}

static void
DrawWaitingMesh()	// only this, the sky waits on
{
	if(!gWaiting.any) return;
	gWaiting.any = false;
	const bool before = gHold;
	gHold = true;
	if(!gWaiting.shines){
#if defined(__vita__) && defined(REVCS_TRACE)
		const bool submitted = revcs::trace::enabled(revcs::trace::PrebuiltCommands) && DrawPrebuiltCity();
		if(!submitted)
#endif
			DrawMeshNow(gWaiting, &gWaiting.inst);
	}else if(!DrawMeshNow(gWaiting, &gWaiting.inst, gWaiting.shine)){	// one after the other, as the game says
		DrawMeshNow(gWaiting, &gWaiting.inst);
		MeshDraw second = gWaiting;
		second.state = gWaiting.shine; second.stages |= STAGE_REFLECTION;
		DrawMeshNow(second, &gWaiting.inst);
	}
	gHold = before;
}


// The game draws everything mixed with what is there, also what covers it completely, and tests every alpha. A card that knows that nothing shines through
// leaves out the pixels behind; so where the smallest alpha of the texture and the vertices is enough, mixing and test are switched off. Same picture
static void
FindOpaque(State *st, Word stages, const Constants &c, const Mesh *mesh, const gl3::InstanceData *inst)
{
	if(stages & STAGE_FADE) return;
	float least = c.colour[3];
	if(stages & STAGE_COLOUR && mesh->numAttribs != 3){
		if(c.ambient[3] < 0.0f) return;
		least = inst->vertexAlpha * c.ambient[3] + c.diffuse[3];
		if(least > c.maximum[3]) least = c.maximum[3];
	}
	least = floorf(least);
	if(st->prim & 0x10 && BITS(st->tex0, 34, 1)){
		if(st->texture == nil) return;
		least = floorf(least * GetTextureInfo(st->texture)->minAlpha / 128.0f);
	}
	const Word how = BITS(st->test, 1, 3);
	if(BITS(st->test, 0, 1) && ((how == 5 && least >= BITS(st->test, 4, 8)) || (how == 6 && least > BITS(st->test, 4, 8)))) st->test &= ~0x300Full;	// all of them pass
	const Word mix = (Word)st->alpha & 0xFF, fix = BITS(st->alpha, 32, 8);
	if((mix == 0x44 && least >= 128.0f) || (mix == 0x64 && (fix == 0x7F || fix == 0x80))) st->prim &= ~0x40;
}

static bool
IsSameConstants(const MeshDraw &x, const MeshDraw &y)
{
	if(!(x.serial && x.serial == y.serial) && memcmp(x.toScreen, y.toScreen, 64) != 0) return false;
	const Constants &a = *x.constants, &b = *y.constants;
	return &a == &b || (memcmp(a.positionScale, b.positionScale, offsetof(Constants, uv) - offsetof(Constants, positionScale)) == 0 && (IsPlain(x.mesh) || memcmp(a.uv, b.uv, sizeof(a.uv)) == 0) &&
		memcmp(&a.fogScale, &b.fogScale, offsetof(Constants, bones) - offsetof(Constants, fogScale)) == 0);
}

static bool
IsDepthSolid(const State &st)	// covers what is behind it: neither mixed, nor without depth
{
	return !(st.prim & 0x40) && (st.frame >> 32 & 0xFFFFFF) == 0 && !BITS(st.zbuf, 32, 1) && BITS(st.test, 16, 1) && BITS(st.test, 17, 2) == 2 &&
		(!BITS(st.test, 14, 1) || st.target->sameVersion == st.target->alphaVersion) && (!BITS(st.test, 0, 1) || BITS(st.test, 1, 3) == 1 || BITS(st.test, 12, 2) == 0);
}

Range
GetRange(State *state, Word stages, const Constants &c, Mesh *mesh, Word part)
{
	const gl3::InstanceData *inst = &mesh->inst[part];
	if(inst->numIndex) FindOpaque(state, stages, c, mesh, inst);
	Range r = { (Word)(inst->offset / sizeof(Half)), (Word)inst->numIndex, (Word)inst->minVert, IsDepthSolid(*state), !(stages & STAGE_COLOUR) || inst->vertexAlpha * c.ambient[3] + c.diffuse[3] >= 128.0f, inst->program != 0 };
	const Box &box = Boxes(mesh)[part];
	memcpy(r.low, box.low, sizeof(r.low)); memcpy(r.high, box.high, sizeof(r.high));
	return r;
}

static bool
JoinIndices(Range *r, const Range &next)
{
	if(r->layer != next.layer) return false;
	if(r->solid && next.solid && r->group && r->group == next.group){	// what lies between them is not seen, or drawn as well
		const Word end = r->firstIndex + r->numIndices, nextEnd = next.firstIndex + next.numIndices;
		if(next.firstIndex < r->firstIndex) r->firstIndex = next.firstIndex;
		r->numIndices = (nextEnd > end ? nextEnd : end) - r->firstIndex;
		return true;
	}
	if(r->firstIndex + r->numIndices != next.firstIndex) return false;
	r->numIndices += next.numIndices;
	if(r->group != next.group) r->group = 0;
	r->solid = r->solid && next.solid; r->full = r->full && next.full;
	return true;
}

bool
JoinRange(Range *r, const Range &next)
{
	const Range old = *r;
	if(!JoinIndices(r, next)) return false;
	for(int i = 0; i < 3; i++){ r->low[i] = old.low[i] < next.low[i] ? old.low[i] : next.low[i]; r->high[i] = old.high[i] > next.high[i] ? old.high[i] : next.high[i]; }
	return true;
}


// ----- the city: most of the draws of a picture, all of the same kind
struct Look {
	State state;
	Raster *raster;
	uint32 wrapU, wrapV, source, dest;
	bool full, solid, writeAlpha, blend, subtract, replaceAlpha, zTest;
	float place[4];
	int numPasses;
	struct { gl3::Shader *shader, *world; bool depth; uint8_t leaf; float simple[4][4]; } passes[2];
	gl3::Shader *core;	// of leaves that are drawn once: for their solid middles, without the test. nil: none
	Byte cut[2];	// of a plant, for each pass: 1 + which LeafFields its test needs. 0: it may not be cut
	Word serial;	// 0: its texture is gone
	int base;	// that it was made with, -1: none
	Long key;
};
// They never move: the last tick may still be drawn with some while the next one adds others
enum { LOOKS_PER_BLOCK = 64, MAX_LOOK_BLOCKS = 256 };
static Look *gLookBlocks[MAX_LOOK_BLOCKS];
static int gNumLooks;
static inline Look &GetLook(int number) { return gLookBlocks[number / LOOKS_PER_BLOCK][number % LOOKS_PER_BLOCK]; }
static std::unordered_multimap<Long, int> gLookNumbers;

static std::vector<int> gFreeLooks, gLeftLooks, gLeavingLooks;	// a number that is given up can still be drawn in the last tick: it belongs to something else from the next one on
static Word gLookSerial, gLooksVersion;
Word LooksVersion() { return gLooksVersion; }
Word LookSerial(int look) { return GetLook(look).serial; }
static Mesh *gIndexBuffers[5];	// of the joined city: the card may still draw with those of the ticks before
static int gIndexBuffer;
static Mesh *gWorldIndices;
static Word gWorldFirstIndex;

// The state that the parts of a model share. A new one gets a number that never comes again, because the parts of the meshes remember it (KeepPart). A model that fades has
// another one in each tick: those that nobody has asked for lately are given up with their looks, and nothing else. Until 0.24 the 65th made all of them go, and all
// looks: then the whole district was worked out again in a single tick, every few seconds of a ride
struct Base { State state; float alphas[4]; Word stages, hash, tick, ticks; int number; };	// tick: the last one that asked for it; ticks: in how many before that one, without a gap
enum { FEW_BASES = 64, MOST_BASES = 1024, BASE_TICKS = 60 };
static std::vector<Base> gBases;
static int gLastBase, gNumBases;

void
ForgetLooks()
{
	for(int i = 0; i < gNumLooks; i++)
		if(GetLook(i).serial){
			GetLook(i).serial = 0;
			gLeavingLooks.push_back(i);
		}
	gLookNumbers.clear(); gBases.clear(); gLastBase = 0;
	gLooksVersion++;
}

static void
ForgetLook(int number)
{
	Look &l = GetLook(number);
	auto range = gLookNumbers.equal_range(l.key);
	for(auto it = range.first; it != range.second; ++it)
		if(it->second == number){ gLookNumbers.erase(it); break; }
	l.serial = 0;
	gLooksVersion++;
	gLeavingLooks.push_back(number);
}

void
ForgetLooks(Texture *const *textures, Word num)
{
	if(num == 0) return;
	static std::vector<const Texture*> gone;
	gone.assign(textures, textures + num);
	std::sort(gone.begin(), gone.end());
	for(int i = 0; i < gNumLooks; i++)
		if(GetLook(i).serial != 0 && std::binary_search(gone.begin(), gone.end(), GetLook(i).state.texture)) ForgetLook(i);
}

static void
ForgetOldBases()
{
	static std::vector<int> gone;	// their numbers rise
	gone.clear();
	size_t left = 0;
	for(size_t i = 0; i < gBases.size(); i++)
		if(gTick - gBases[i].tick > BASE_TICKS) gone.push_back(gBases[i].number);
		else gBases[left++] = gBases[i];
	gBases.resize(left);
	gLastBase = 0;
	for(int i = 0; i < gNumLooks && !gone.empty(); i++)
		if(GetLook(i).serial != 0 && std::binary_search(gone.begin(), gone.end(), GetLook(i).base)) ForgetLook(i);
}

#ifdef REVCS_TRACE
bool IsSingleOpaqueCityLook(int number)
{
	if(number < 0) return false;
	const Look &l = GetLook(number);
	return l.solid && l.numPasses == 1 && l.zTest && l.passes[0].depth && !l.blend;
}
void InvalidateCityUniforms() { gLastLook = -1; }
#endif

TickNeeds::TickNeeds() : reflection(nil), numSurfaces(0), reflects(false), sheets(false), squeezed(false), world(nil), num(0), returns(0), reflections(0), elsewhere(false), mesh(nil), how(0)
{
	at[0] = at[1] = -1;
	for(int way = 0; way < WAYS; way++){ now[way] = follows[way] = nil; intact[way] = sameAlpha[way] = false; }
}

bool
TickNeeds::ComeTo(const Surface *s, int way)	// false: the card does not go there
{
	if(s == nil || (s->width == 128 && (way == LATER || reflections > 1))) return false;
	if(s != now[way]){
		if(way == FIRST && reflection && s != reflection) returns++;
		now[way] = s; intact[way] = sameAlpha[way] = false;
	}
	return true;
}

void
TickNeeds::Clear(const Surface *s, bool depth)
{
	num++;
	mesh = nil;
	if(world == nil) world = s;
	elsewhere |= reflections == 0 && s != world;
	for(int way = 0; way < WAYS; way++) if(ComeTo(s, way)){ intact[way] |= depth; sameAlpha[way] = false; if(follows[way] == s) follows[way] = nil; }
}

void
TickNeeds::Draw(const State &st, const ScreenVertex *vertices, Word numVertices, const Half *indices, bool noAlpha)
{
	const Surface *s = st.target;
	const int number = num++;
	sheets |= (st.prim & PRIM_SHEETS) != 0;
	const Word kind = (Word)st.test >> 14 & 0x1F | (Word)(st.frame >> 56) << 8;	// its lowest bit: the alpha of the picture is looked at
	const bool hull = HullsToStencil() && (vertices ? TakesAlphaAway(st, vertices, numVertices) : noAlpha && IsAlphaAlone(st));
	if(!vertices && !hull && mesh == s && how == kind && s && !st.textureSurface) return;
	mesh = vertices || st.textureSurface || kind & 1 || hull ? nil : s;
	how = kind;
	if(world == nil) world = s;
	if(at[0] >= 0 && at[1] < 0 && s != reflection) at[1] = number;
	if(st.textureSurface && st.textureSurface->width == 128){
		if(reflection == nil) gReadsOldReflection = true;	// of the tick before
		reflects = true;
	}
	if(s == nil) return;
	if(s->width == 128){
		reflection = s;
		if(st.textureSurface && st.textureSurface->width >= 512 && ++reflections == 1){
			at[0] = number;
			squeezed = !elsewhere && st.textureSurface == world && !(st.prim & 0x40) && st.frame >> 32 == 0 && vertices && CoversTarget(st, vertices, numVertices, indices) &&
			           vertices[0].s == 0.0f && vertices[0].t == 0.0f && vertices[3].s * (1 << BITS(st.tex0, 26, 4)) == world->width && vertices[3].t * (1 << BITS(st.tex0, 30, 4)) == world->height &&
			           IsAllOne(vertices, numVertices);
		}
	}else elsewhere |= reflections == 0 && s != world;
	// see IsWithoutColour
	const bool writeAlpha = st.frame >> 56 != 0xFF, destAlpha = BITS(st.test, 14, 1), depthTest = BITS(st.test, 16, 1) && BITS(st.test, 17, 2) >= 2;
	const bool all = vertices && ((Word)(st.frame >> 32) & 0xFFFFFF) == 0xFFFFFF && CoversTarget(st, vertices, numVertices, indices);
	const bool writeZ = !BITS(st.zbuf, 32, 1);
	bool one = all && !writeZ && !(st.prim & 0x10 && BITS(st.tex0, 34, 1)), clears = all && writeZ && !writeAlpha;
	for(int i = 0; i < 4 && one; i++) one = (vertices[i].colour[3] >= 0x80) == (vertices[0].colour[3] >= 0x80);
	for(int i = 0; i < 4 && clears; i++) clears = vertices[i].z == 0.0f;
	for(int way = 0; way < WAYS; way++){
		if(!ComeTo(s, way)) continue;
		if(st.textureSurface == s || (destAlpha && follows[way] != s && (writeAlpha || !sameAlpha[way] || !gSimple))){	// may be copied first (CopyOf)
			intact[way] = false;
			if(way == FIRST && reflection) returns++;
		}
		if(hull && (sameAlpha[way] || follows[way] == s)) follows[way] = s;		// without a copy, see HullsToStencil
		else if(writeAlpha && !destAlpha && follows[way] == s) follows[way] = nil;
		if(writeAlpha) sameAlpha[way] = one;
		intact[way] |= clears;
		if(intact[way] || !(depthTest || (destAlpha && follows[way] == s)) || s->width < 512) continue;	// the depth of small ones is never kept. The stencil is a part of it
		int i = 0;
		while(i < numSurfaces && surfaces[i] != s) i++;
		if(i == MAX_SURFACES) continue;
		if(i == numSurfaces){ numSurfaces++; surfaces[i] = s; depth[i][FIRST] = depth[i][LATER] = again[i] = false; }
		depth[i][way] = true;
		again[i] |= way == FIRST && returns > 1;
	}
}

void TickNeeds::DrawLook(int look) { Draw(GetLook(look).state); }

bool
TickNeeds::HasDepth(const Surface *s, int way, bool *more) const
{
	*more = true;
	for(int i = 0; i < numSurfaces; i++) if(surfaces[i] == s){
		*more = again[i];
		return depth[i][way];
	}
	return numSurfaces == MAX_SURFACES;
}

void
StartTick(bool recorded)
{
	gTick++;
	if(gRecorded != recorded){
		Own();
		gRecorded = recorded;
		gFirstPicture = true;
		gNeeds = nil; gComeTo = nil;
	}
	if(gLookNumbers.size() > 4096 || gBases.size() > MOST_BASES) ForgetLooks();
	if(gBases.size() > FEW_BASES && gTick % 8 == 0) ForgetOldBases();
	gFreeLooks.insert(gFreeLooks.end(), gLeftLooks.begin(), gLeftLooks.end());
	gLeftLooks.swap(gLeavingLooks);
	gLeavingLooks.clear();
}

void StartPictures() { gLastLook = -1; }

void
StartPicture(bool first, const TickNeeds *needs)
{
	gFirstPicture = first;
	gNeeds = needs;
	gComeTo = nil; gReflected = false;
#ifdef REVCS_TRACE
	if(needs == nil) return;
	const bool canLeaveOut = gSimple && gReflection && gReflection == needs->reflection && revcs::trace::enabled(revcs::trace::TickMirror);
	if(canLeaveOut && !needs->reflects && !gReadsOldReflection && revcs::trace::enabled(revcs::trace::LeanEffects)) gFirstPicture = false;	// no car to be seen
	gWay = (canLeaveOut && !gFirstPicture) || DrawsReflectionAside() ? TickNeeds::LATER : TickNeeds::FIRST;
#else
	gWay = DrawsReflectionAside() ? TickNeeds::LATER : TickNeeds::FIRST;
#endif
}

bool
DrawsReflectionAside()
{
	if(!gSimple || !gNeeds || !gFirstPicture || !gNeeds->squeezed || gNeeds->at[1] <= 0) return false;
#ifdef REVCS_TRACE	// it saves the card the way away from the picture and back, which costs as much as the picture is large, and draws a hundred things or two once more
	return revcs::trace::enabled(revcs::trace::OwnMirror) && gNeeds->world->rasterWidth > 640;
#else
	static const bool on = getenv(GAME_ENV "OWNMIRROR") != nil;
	return on;
#endif
}

static struct { Raster *raster; Camera *camera; Word rasterWidth, rasterHeight, alphaVersion, stencilVersion, sameVersion; float scaleX, scaleY; bool allOne; Surface *copy, *stale, *staleFrom; } gAside;	// of the large one

void
BeginReflection()
{
	Surface *s = (Surface*)gNeeds->world, *to = (Surface*)gNeeds->reflection;
	DrawWaiting();
	SetTarget(nil);
	gAside = { s->raster, s->camera, s->rasterWidth, s->rasterHeight, s->alphaVersion, s->stencilVersion, s->sameVersion, s->scaleX, s->scaleY, s->allOne, s->copy, gStale, gStaleFrom };
	s->raster = to->raster; s->camera = to->camera; s->copy = to->copy;		// it has the size of what it is a copy of
	s->rasterWidth = to->rasterWidth; s->rasterHeight = to->rasterHeight;
	s->scaleX = (float)s->rasterWidth / s->width; s->scaleY = (float)s->rasterHeight / s->height;
	gStale = nil;
	gLastLook = -1; gComeTo = nil;
	bool again;
	if(gNeeds->HasDepth(s, TickNeeds::LATER, &again)){
		gAsideDepth = to->raster;
#ifdef __vita__
		gl3::VitaNoDepth(to->raster, false);
#endif
	}
	NAME_PASS(Mirror);
}

void
EndReflection()
{
	Surface *s = (Surface*)gNeeds->world, *to = (Surface*)gNeeds->reflection;
	DrawWaiting();
	SetTarget(nil);
	ForgetAlpha(s);
#ifdef __vita__
	if(gAsideDepth) gl3::VitaNoDepth(to->raster);
#endif
	gAsideDepth = nil;
	to->copy = s->copy;
	s->raster = gAside.raster; s->camera = gAside.camera; s->copy = gAside.copy;
	s->rasterWidth = gAside.rasterWidth; s->rasterHeight = gAside.rasterHeight;
	s->scaleX = gAside.scaleX; s->scaleY = gAside.scaleY;
	s->alphaVersion = gAside.alphaVersion + 1;	// what is known of the stencil and the alpha is that of the small one
	s->stencilVersion = s->sameVersion = 0; s->onlyStencil = false;
	gStale = gAside.stale; gStaleFrom = gAside.staleFrom;
	gFresh = nil;
	to->alphaVersion++;
	gLastLook = -1; gComeTo = nil;
	gReflection = to; gReflectionPicture = gPicture;
	gHowReflection = NO_REFLECTION;		// what the game still adds to it
}

int
FindBase(const State &st, Word stages, const Constants &c)
{
	if(!gSimple || stages & ~(Word)STAGE_COLOUR || st.textureSurface || BITS(st.tex1, 6, 3) < 4) return -1;	// from 4 on the card finds the level, the bias of the texture does not count
	Base b;
	memset((void*)&b, 0, sizeof(b));
	b.state = st;
	b.state.texture = nil; b.state.tex0 &= ~0x7FFFFFFFFull; b.state.clamp = 0; b.state.tex1 &= 0x1E0; b.state.fogColour = 0;
	b.alphas[0] = c.colour[3]; b.alphas[1] = c.ambient[3]; b.alphas[2] = c.diffuse[3]; b.alphas[3] = c.maximum[3];	// see FindOpaque
	b.stages = stages;
	Word parts[10] = { stages, (Word)b.state.test, (Word)b.state.alpha, (Word)b.state.zbuf, (Word)(b.state.zbuf >> 32), (Word)b.state.prim };
	memcpy(parts + 6, b.alphas, sizeof(b.alphas));
	for(Word p : parts) b.hash = (b.hash ^ p) * 0x9E3779B1u, b.hash ^= b.hash >> 15;
	auto same = [&](const Base &o){ return o.hash == b.hash && o.stages == b.stages && memcmp(o.alphas, b.alphas, sizeof(b.alphas)) == 0 && IsSameState(o.state, b.state); };
	if(gLastBase >= (int)gBases.size() || !same(gBases[gLastBase])){
		gLastBase = 0;
		while(gLastBase < (int)gBases.size() && !same(gBases[gLastBase])) gLastBase++;
		if(gLastBase == (int)gBases.size()){
			b.number = gNumBases++;
			gBases.push_back(b);
		}
	}
	Base &found = gBases[gLastBase];
	if(found.tick != gTick) found.ticks = found.tick + 1 == gTick ? found.ticks + 1 : 0;
	found.tick = gTick;
	return found.number;
}

static const Base *
GetBase(int number)
{
	if(gLastBase < (int)gBases.size() && gBases[gLastBase].number == number) return &gBases[gLastBase];
	for(const Base &b : gBases)
		if(b.number == number) return &b;
	return nil;
}

bool
IsSteadyBase(int number)	// was there in the last tick, too. Not so while something fades
{
	const Base *b = GetBase(number);
	return b && b->ticks > 0;
}

bool
FindPart(Mesh *mesh, Word part, int base, Texture *texture, int *look, Range *r)
{
	const Box &box = Boxes(mesh)[part];
	for(int i = 0; i < 2; i++){
		const auto &k = box.kept[i];
		if(k.serial == 0 || k.base != base || k.texture != texture || GetLook(k.look).serial != k.serial) continue;
		const gl3::InstanceData *inst = &mesh->inst[part];
		r->firstIndex = inst->offset / sizeof(Half); r->numIndices = inst->numIndex; r->group = inst->minVert;
		r->solid = k.solid; r->full = k.full; r->layer = inst->program != 0;
		memcpy(r->low, box.low, sizeof(r->low)); memcpy(r->high, box.high, sizeof(r->high));
		*look = k.look;
		return true;
	}
	return false;
}

void
KeepPart(Mesh *mesh, Word part, int base, Texture *texture, int look, const Range &r)
{
	Box &box = Boxes(mesh)[part];
	if(GetLook(look).base < 0) GetLook(look).base = base;
	box.kept[1] = box.kept[0];
	auto &k = box.kept[0];
	k.base = base; k.look = look; k.serial = GetLook(look).serial; k.texture = texture; k.solid = r.solid; k.full = r.full;
}

// The same for a base with which the part was not drawn yet: what fades has another one in each tick. The base has all of the state but the texture, and that is found with what was drawn last.
// false: nothing was, or it is gone
bool
MakePart(Mesh *mesh, Word part, int base, Texture *texture, int *look, Range *r)
{
	const Base *b = GetBase(base);
	if(b == nil) return false;
	const Box &box = Boxes(mesh)[part];
	for(const auto &k : box.kept){
		if(k.serial == 0 || k.texture != texture || GetLook(k.look).serial != k.serial) continue;
		const State &last = GetLook(k.look).state;
		State st = b->state;	// see FindBase
		st.texture = last.texture; st.clamp = last.clamp;
		st.tex0 |= last.tex0 & 0x7FFFFFFFFull; st.tex1 |= last.tex1 & ~(Long)0x1E0;
		Constants c;	// only what is asked for here
		c.colour[3] = b->alphas[0]; c.ambient[3] = b->alphas[1]; c.diffuse[3] = b->alphas[2]; c.maximum[3] = b->alphas[3];
		c.nearZ = c.farZ = 1.0f;
		*r = GetRange(&st, b->stages, c, mesh, part);
		*look = MakeLook(st, b->stages, c, mesh, r->full);
		if(*look < 0) return false;
		KeepPart(mesh, part, base, texture, *look, *r);
		return true;
	}
	return false;
}

int
MakeLook(const State &given, Word stages, const Constants &c, const Mesh *mesh, bool full)
{
	State st = given;
	st.fogColour = 0;	// comes with the constants
	if(!gSimple || !IsPlain(mesh) || stages & ~(Word)STAGE_COLOUR || st.textureSurface) return -1;
	Long key = st.test;
#if defined(__vita__) && defined(REVCS_TRACE)
	// The target transform in the look is rounded in the caller's FP mode.
	const Word mode = FloatMode() & (FLOATS_NORMAL ^ FLOATS_PS2);
	key |= Long(mode) << 32;
#endif
	const Long parts[] = { st.alpha, st.zbuf, st.frame, st.clamp, st.tex0, st.scissor, st.fogColour, st.prim, (Long)(size_t)st.texture, (Long)(size_t)st.target, stages | (Word)full << 8 };
	for(Long l : parts) key = (key ^ l) * 0x9E3779B97F4A7C15ull, key ^= key >> 29;
	auto range = gLookNumbers.equal_range(key);
	for(auto it = range.first; it != range.second; ++it)
		if(GetLook(it->second).full == full && IsSameState(GetLook(it->second).state, st)) return it->second;
	Prepared p;
	if(!Prepare(st, true, c.nearZ, c.farZ, &p, false, true, true) || p.before || p.numPasses > 2 || (p.raster && !p.linear)) return -1;
	Look l;
	memset((void*)&l, 0, sizeof(l));
	l.state = st; l.raster = p.raster; l.wrapU = p.wrapU; l.wrapV = p.wrapV; l.source = p.source; l.dest = p.dest;
	l.full = full; l.solid = IsDepthSolid(st); l.writeAlpha = st.frame >> 56 != 0xFF; l.blend = p.blend; l.subtract = p.subtract; l.replaceAlpha = p.replaceAlpha; l.zTest = p.zTest;
	memcpy(l.place, p.place, sizeof(l.place));
	l.numPasses = p.numPasses;
	int first = 0;
	for(int i = 0; i < p.numPasses; i++){
		p.pixel[5][2] = p.passes[i].test; p.pixel[5][3] = p.passes[i].split;
		const int how = SimplePass(st, p, i, l.passes[i].simple);
		if(how < 0 || !p.passes[i].colour) return -1;
		if(i == 0) first = how;
		l.passes[i].depth = p.passes[i].depth;
		if((l.passes[i].shader = GetMeshShader(stages | STAGE_PLAIN, how)) == nil || (l.passes[i].world = GetMeshShader(stages | STAGE_WORLD, how)) == nil) return -1;
#if defined(__vita__) && defined(REVCS_TRACE)
		l.passes[i].leaf = (how & SIMPLE_TEXTURED) && (how & SIMPLE_TEST) && l.passes[i].simple[1][0] == 0.0f ? l.passes[i].simple[2][3] > 0.0f ? 1 : 2 : 0;	// leaves, fences
#endif
	}
	// Leaves, fences: the game draws them twice, the solid pixels with depth and the edges without. If the texture has hardly anything but solid and empty pixels they
	// are drawn once: from half of the alpha on solid (mixed edges with depth would show the sky around the leaves). Glass stays as it is
	static const bool softEdges = getenv(GAME_ENV "SOFTEDGES") && atoi(getenv(GAME_ENV "SOFTEDGES"));	// 1: twice, as the game
	if(!softEdges && l.numPasses == 2 && full && st.texture && GetTextureInfo(st.texture)->soft <= LEAF_SOFT && ((Word)st.alpha & 0xFF) == 0x44 && l.passes[0].depth && !l.passes[1].depth && p.passes[0].test == 1.0f && p.passes[1].test == 2.0f){
		l.numPasses = 1;
		l.passes[0].simple[1][3] = 63.75f / 128.0f;
		l.blend = false;
		if((GetTextureInfo(st.texture)->cores.num || GetTextureInfo(st.texture)->leaves) && first & SIMPLE_TEST && !(first & SIMPLE_SHINE)) l.core = GetMeshShader(stages | STAGE_PLAIN, first & ~SIMPLE_TEST);
	}
	// The alpha of a pixel is that of the texture and nothing else
	const TextureInfo *info = full && st.texture ? GetTextureInfo(st.texture) : nil;
	if(info && (info->leaves || info->fields) && l.zTest && l.passes[0].depth && (l.numPasses == 1 || !l.passes[1].depth)){
		bool fits = true;
		for(int i = 0; i < l.numPasses; i++){
			const float (*f)[4] = l.passes[i].simple;	// see SimplePass
			fits = fits && f[1][0] == 0.0f && fabsf(f[1][1] * 128.0f - 255.0f) < 0.5f && f[2][3] == (i ? -1.0f : 1.0f);
			const float least = f[1][3] * 128.0f;
			l.cut[i] = 1 + (i ? SOME_LEAF : least >= LEAF_FIELD_ALPHA[SOLID_LEAF] + 0.5f ? SOLID_LEAF : least >= LEAF_FIELD_ALPHA[HALF_LEAF] + 0.5f ? HALF_LEAF : SOME_LEAF);
		}
		if(l.numPasses == 2 && l.passes[0].simple[1][3] != l.passes[1].simple[1][3]) fits = false;	// what the first one draws the second one leaves out
		if(!fits) l.cut[0] = l.cut[1] = 0;
	}
	l.key = key; l.serial = ++gLookSerial; l.base = -1;
	int number = gNumLooks;
	if(!gFreeLooks.empty()){
		number = gFreeLooks.back();
		gFreeLooks.pop_back();
	}else{
		if(gNumLooks == LOOKS_PER_BLOCK * MAX_LOOK_BLOCKS) return -1;
		if(gNumLooks % LOOKS_PER_BLOCK == 0) gLookBlocks[gNumLooks / LOOKS_PER_BLOCK] = new Look[LOOKS_PER_BLOCK];
		gNumLooks++;
	}
	GetLook(number) = l;
	gLookNumbers.insert({ key, number });
	return number;
}

#ifdef REVCS_TRACE
// The final depth/alpha decisions have already been made by FindOpaque.
// Reuse the two retained commands attached to each part (alternating
// targets). Negative base IDs keep them distinct from Replay entries.
int
CityCommand(const State &st, Word stages, const Constants &c, Mesh *mesh, Word part, bool full)
{
	if(!revcs::trace::enabled(revcs::trace::PrebuiltCommands))
		return MakeLook(st, stages, c, mesh, full);
	if(!IsPlain(mesh) || (stages & ~Word(STAGE_COLOUR))) return -1;
	int tag = -2 - int(stages);
#ifdef __vita__
	tag -= int(FloatMode() & (FLOATS_NORMAL ^ FLOATS_PS2));
#endif
	Box &box = Boxes(mesh)[part];
	State key = st;
	key.fogColour = 0;
	for(const auto &k : box.kept){
		if(!k.serial || k.base != tag || k.full != full || k.texture != st.texture) continue;
		const Look &l = GetLook(k.look);
		if(k.serial == l.serial && IsSameState(l.state, key)){
			revcs::trace::hit(revcs::trace::PrebuiltCommands);
			return k.look;
		}
	}
	revcs::trace::hit(revcs::trace::CityLookMiss);
	const int number = MakeLook(key, stages, c, mesh, full);
	if(IsSingleOpaqueCityLook(number)){
		box.kept[1] = box.kept[0];
		box.kept[0] = {tag, number, GetLook(number).serial, st.texture, true, full};
	}
	return number;
}
#endif

void
GetLookConstants(float (*v)[4], const State &st, const Constants &c)	// rows 4 to 13 of u_vertex, as in DrawMeshNow; without the texture matrix
{
	memset(v, 0, CITY_ROWS * 16);
	for(int i = 0; i < 3; i++) v[LOOK_ROWS][i] = (float)BITS(st.fogColour, i * 8, 8) / 255.0f;
	memcpy(v[0], c.positionScale, 16); memcpy(v[1], c.positionOffset, 16);
	v[5][0] = c.fogScale; v[5][1] = c.fogOffset; v[5][2] = c.nearZ;
	memcpy(v[6], c.colour, 16);
	memcpy(v[7], c.ambient, 16); memcpy(v[8], c.diffuse, 16); memcpy(v[9], c.maximum, 16);
}

bool HasLeafParts(int look) { return GetLook(look).core != nil || GetLook(look).cut[0]; }
Word NumPasses(int look) { return GetLook(look).numPasses; }

bool
GetLeafParts(int look, bool dense, bool *searched, LeafParts *out)
{
	const Look &l = GetLook(look);
	if(!LeafCoresWanted() || (dense ? l.core == nil : !l.cut[0] || !CutLeavesWanted())) return false;
	memset(out, 0, sizeof(*out));
	out->repeatU = l.wrapU == rw::Texture::WRAP; out->repeatV = l.wrapV == rw::Texture::WRAP;
	TextureInfo *info = GetTextureInfo(l.state.texture);
	const bool known = dense ? info->cores.num || info->leaves == nil : info->fields != nil;
	if(!known){
		if(*searched || info->leaves == nil) return false;
		*searched = true;
		const Word width = 1 << info->logWidth, height = 1 << info->logHeight;
		if(info->fields == nil){
			if(info->search == nil) (info->search = new LeafFieldSearch)->Begin(info->leaves, width, height);
			if(!info->search->Step(info->leaves, width, height, 96)) return false;
			info->fields = (LeafFields*)malloc(sizeof(LeafFields));
			if(info->fields == nil) return false;
			info->search->End(info->fields);
			delete info->search;
			info->search = nil;
			if(dense) return false;	// the rest in the next tick
		}
		if(dense){	// it needs the memory for the smaller levels
			FindLeafCores(&info->cores, info->leaves, width, height, LEAF_LEAST);
			free(info->leaves);
			info->leaves = nil;
		}
	}
	if(dense){
		out->cores = &info->cores;
		out->hash = info->cores.hash;
		return info->cores.num != 0;
	}
	out->fields = info->fields;
	out->numPasses = l.numPasses;
	for(int i = 0; i < l.numPasses; i++) out->test[i] = l.cut[i] - 1;
	out->hash = info->fields ? info->fields->hash + out->test[0] * 3 + out->numPasses : 0;
	return info->fields != nil;
}

Mesh *
MakeLeafCores(const LeafCores &cores, bool repeatU, bool repeatV, const PlainVertex *from, const Half *triangles, Word num)
{
	static std::vector<PlainVertex> vertices;	// of the game's thread
	static std::vector<Half> indices;
	vertices.clear(); indices.clear();
	if(!CutLeafCores(&vertices, &indices, from, triangles, num, cores, repeatU, repeatV) || indices.empty()) return nil;
	const Part all = { 0, (Word)indices.size(), nil, 0 };
	return CreateMesh(&vertices[0], vertices.size(), &indices[0], indices.size(), &all, 1);
}

struct LeafCut {
	std::vector<PlainVertex> vertices;
	std::vector<Half> indices;
	std::vector<int> places;
	Part parts[2];
	float scale[3], left[2];	// left: of what the card has to look at, for all passes: now and before
	Word pass, done;
};

LeafCut *
BeginCutLeaves(const float *scale)
{
	LeafCut *c = new LeafCut();
	memcpy(c->scale, scale, 12);
	return c;
}

void ForgetCutLeaves(LeafCut *cut) { delete cut; }

bool
CutMoreLeaves(LeafCut *c, Mesh **out, const LeafParts &p, const PlainVertex *from, const Half *triangles, Word num)
{
	enum { INDICES = 3 * 48 };
	*out = nil;
	if(c->places.empty()){
		Word most = 0;
		for(Word i = 0; i < num; i++) if(triangles[i] > most) most = triangles[i];
		c->places.assign(most + 1, -1);
	}
	for(Word left = INDICES; c->pass < p.numPasses; c->pass++, c->done = 0){
		Part &part = c->parts[c->pass];
		if(c->done == 0) part.firstIndex = c->indices.size();
		const Word now = num - c->done < left ? num - c->done : left;
		if(!CutToLeaves(&c->vertices, &c->indices, &c->places, c->left, from, triangles + c->done, now, c->scale, p.fields->rows[p.test[c->pass]], p.repeatU, p.repeatV)) return true;
		c->done += now;
		left -= now;
		if(c->done < num) return false;
		part.numIndices = c->indices.size() - part.firstIndex;
		if(part.numIndices == 0) return true;
	}
	if(c->left[0] > c->left[1] * 0.85f) return true;
	*out = CreateMesh(&c->vertices[0], c->vertices.size(), &c->indices[0], c->indices.size(), c->parts, p.numPasses);
	return true;
}

// By 1/2048 of the distance: a few millimetres. The corners of the middles do not lie on those of the leaves, so their depths differ a little where a leaf is seen from the side
void
LiftCores(float *out, const float *toScreen)
{
	memcpy(out, toScreen, 64);
	for(int i = 2; i < 16; i += 4) out[i] *= 1.0f + 1.0f / 2048.0f;
}

enum { NO_CUT = -2, ALL_PASSES = -1, TEST_NEARER = 2 };	// cut: a mesh of MakeCutLeaves, and which pass of it. TEST_NEARER: ZTESTENABLE of our libraries

static void
DrawLook(int number, const float *toScreen, const float (*rows)[4], Mesh *mesh, Word firstIndex, Word numIndices, bool page, bool fresh = false, bool core = false, int cut = NO_CUT)
{
	static bool lastPage, lastCore;
	static float vertex[28][4];
	static const float *lastToScreen, (*lastRows)[4];
	static float one[4] = { 1.0f, 1.0f, 0.0f, 0.0f };
	Look &l = GetLook(number);
	gFresh = nil;
	if(GlowWaits() || gLayers.any || gEffect.shrunk || gNumJoined || (gSky.size() && !(l.solid && l.state.target == gSky[0].state.target))) DrawWaiting();
	DrawWaitingMesh();
	if(l.writeAlpha) l.state.target->alphaVersion++;
	if(gTarget != l.state.target || gStale == l.state.target){
		const bool before = gHold;
		gHold = true;
		SetTarget(l.state.target);
		gHold = before;
		gLastLook = -1;
	}
	if(gLastLook != number){
		const Look *last = gLastLook < 0 ? nil : &GetLook(gLastLook);
		SetRenderStatePtr(TEXTURERASTER, l.raster);
		if(l.raster){
			SetRenderState(TEXTUREFILTER, rw::Texture::LINEARMIPLINEAR);
			SetRenderState(rw::TEXTUREADDRESSU, l.wrapU);
			SetRenderState(rw::TEXTUREADDRESSV, l.wrapV);
		}
		SetBlend(l.blend, l.source, l.dest);
#ifdef __vita__
		gl3::VitaSubtract(l.subtract);
		SetScissor(l.state);
#endif
		if(last == nil || last->zTest != l.zTest) SetRenderState(ZTESTENABLE, l.zTest);
		if(last == nil || last->replaceAlpha != l.replaceAlpha) gl3::setAlphaReplace(l.replaceAlpha);
		if(last == nil){
			SetRenderState(CULLMODE, CULLNONE);
			SetRenderState(STENCILENABLE, 0);
			gl3::setUniform(u_target, l.place);
			gl3::setUniform(u_place, one);
		}
	}
	const bool newRows = fresh || gLastLook < 0 || rows != lastRows || page != lastPage || core != lastCore;
	lastPage = page; lastCore = core;
	if(newRows || toScreen != lastToScreen){
#if defined(__vita__) && defined(REVCS_TRACE)
		if(gl3::VitaRefers()) gl3::VitaSetRows(u_vertex, toScreen, 0, rows[0], LOOK_ROWS, false);
		else
#endif
		{
			memcpy(vertex[0], toScreen, 64);
			memcpy(vertex[4], rows, LOOK_ROWS * 16);
			gl3::setUniform(u_vertex, vertex);
		}
		lastToScreen = toScreen; lastRows = rows;
	}
	gl3::InstanceData inst;
	inst.offset = firstIndex * sizeof(Half); inst.numIndex = numIndices;
	if(!page) gl3::setupVertexInput(mesh);
	for(int i = 0; i < l.numPasses; i++){
		if(cut != NO_CUT){
			if(cut != ALL_PASSES && cut != i) continue;
			inst.offset = mesh->inst[i].offset; inst.numIndex = numIndices = mesh->inst[i].numIndex;
			// The soft edges around what the first pass has drawn. Those pixels have the same depth now: the card leaves them out before it runs the program, which would do the same
			if(i) SetRenderState(ZTESTENABLE, TEST_NEARER);
		}
		if(gLastLook != number || l.numPasses > 1 || newRows){
			memcpy(l.passes[i].simple[3], rows[LOOK_ROWS], 16);
			SetRenderState(ZWRITEENABLE, l.passes[i].depth);
			gl3::setUniform(u_simple, l.passes[i].simple);
#if defined(__vita__) && defined(REVCS_TRACE)
			if(core) l.core->use();
			else if(l.passes[i].leaf) gl3::VitaLeaves(page ? l.passes[i].world : l.passes[i].shader, l.passes[i].leaf)->use();
			else
#endif
			(core ? l.core : page ? l.passes[i].world : l.passes[i].shader)->use();
		}
		ListDraw(l.solid ? "city" : "city-mixed", l.state, mesh, 1, 1, numIndices, i);
		if(page) gl3::drawInstIndexedBy(mesh, gWorldIndices, gWorldFirstIndex + firstIndex, numIndices);
		else gl3::drawInst_simple(mesh, &inst);
		gCounters.draws++;
		if(cut != NO_CUT && i) SetRenderState(ZTESTENABLE, l.zTest);
	}
	gLastLook = number;
}

#if defined(__vita__) && defined(REVCS_TRACE)
static bool
DrawPrebuiltCity()
{
	if(gRecorded) return false;	// the looks belong to the tick that is recorded now. Those parts of the city have theirs already
	const State &s = *gWaiting.state;
	const Word group = gWaiting.inst.minVert;
	// MakeModel's material groups reserve low bits 1 and 2 for ordinary
	// textured strips. Decals, alpha edges, reflections and render targets
	// keep the regular path. Preserve the original adjacent-strip joining.
	if(!IsPlain(gWaiting.mesh) || (group & 3) == 0 || (group & 3) == 3 ||
	   !s.target || !s.texture || s.textureSurface || !(s.prim & 0x10) ||
	   BITS(s.tex0, 35, 2) || BITS(s.test, 14, 1) ||
	   ((s.test & 1) && BITS(s.test, 1, 3) != 1) || !IsDepthSolid(s)) return false;
	// Reject unsupported samplers before doing a lookup and a dry Prepare.
	const Word minFilter = BITS(s.tex1, 6, 3);
	if((s.clamp & 0xa) || !BITS(s.tex1, 5, 1) || (minFilter != 1 && minFilter < 4)) return false;
	const Constants &c = *gWaiting.constants;
	const int number = CityCommand(s, gWaiting.stages, c, gWaiting.mesh, gWaitingPart, true);
	if(!IsSingleOpaqueCityLook(number)) return false;
	Restore(s.target);
	float rows[CITY_ROWS][4];
	GetLookConstants(rows, s, c);
	// Unlike recorded frames the stack address is reused for each submission.
	DrawLook(number, c.toScreen, rows, gWaiting.mesh, gWaiting.inst.offset / sizeof(Half),
	         gWaiting.inst.numIndex, false, true);
	return true;
}
#endif

void DrawLook(int look, const float *toScreen, const float (*rows)[4], Mesh *mesh, const Range &r) { DrawLook(look, toScreen, rows, mesh, r.firstIndex, r.numIndices, false); }
void
DrawLeafCores(int look, const float *toScreen, const float (*rows)[4], Mesh *cores)
{
#ifdef REVCS_TRACE
	revcs::trace::hit(revcs::trace::LeafCores);
#endif
	DrawLook(look, toScreen, rows, cores, 0, cores->inst[0].numIndex, false, false, true);
}
void
DrawCutLeaves(int look, const float *toScreen, const float (*rows)[4], Mesh *mesh, int pass)
{
#ifdef REVCS_TRACE
	revcs::trace::hit(revcs::trace::CutLeaves);
#endif
	DrawLook(look, toScreen, rows, mesh, 0, 0, false, false, false, pass);
}
void DrawLookOfPage(int look, const float *toScreen, const float (*rows)[4], Mesh *page, Word first, Word num) { DrawLook(look, toScreen, rows, page, first, num, true); }

Mesh *
CreateWorldPage(Word numVertices)
{
	const int32 stride = sizeof(WorldVertex);
	gl3::AttribDesc a[3] = {
		{ 0, gl3::ATTRIBTYPE_FLOAT, 0, 3, stride, offsetof(WorldVertex, position) },
		{ 1, gl3::ATTRIBTYPE_FLOAT, 0, 2, stride, offsetof(WorldVertex, uv) },
		{ 2, gl3::ATTRIBTYPE_UBYTE, 0, 4, stride, offsetof(WorldVertex, colour) } };
	return gl3::createInstanceData(PRIMTYPETRILIST, a, 3, nil, numVertices, nil, 0);
}
void
SetWorldVertices(Mesh *page, Word first, const WorldVertex *vertices, Word num)	// where nothing was, or nothing that is still drawn (CityPages.cpp)
{
#ifdef __vita__
	gl3::VitaFillVertices(page, first * sizeof(WorldVertex), num * sizeof(WorldVertex), vertices);
#else
	gl3::updateInstanceVertices(page, first * sizeof(WorldVertex), num * sizeof(WorldVertex), vertices);
#endif
}

static Half *gStagedIndices;	// memory that goes to the thread of the card as it is

Half *
RoomForWorldIndices(Word num)
{
#ifdef __vita__
	if((gStagedIndices = gl3::VitaStageIndices(num * sizeof(Half))) != nil)
		return gStagedIndices;
#endif
	static std::vector<Half> room;
	room.resize(num);
	return room.data();
}

Mesh *
MakeWorldIndices(Half *indices, Word num)
{
	gIndexBuffer = (gIndexBuffer + 1) % 5;
	Mesh *&m = gIndexBuffers[gIndexBuffer];
	if(m && m->totalNumIndex < num){ gl3::destroyInstanceData(m); m = nil; }
	if(m == nil){
		gl3::AttribDesc a = { 0, gl3::ATTRIBTYPE_FLOAT, 0, 3, 12, 0 };
		m = gl3::createInstanceData(PRIMTYPETRILIST, &a, 1, nil, 1, nil, (num + num / 4 + 0x7FFF) & ~0x7FFFu);
	}
#ifdef __vita__
	if(indices == gStagedIndices){
		gStagedIndices = nil;
		gl3::VitaGiveIndices(m, indices, num * sizeof(Half));
		return m;
	}
#endif
	gl3::updateInstanceIndices(m, 0, num * sizeof(Half), indices);
	return m;
}

void
SetWorldIndices(Mesh *indices)
{
	gWorldIndices = indices;
	gWorldFirstIndex = 0;
}

#ifdef REVCS_TRACE
Half *
ReserveDirectWorldIndices(Word num)
{
#ifdef __vita__
	return gl3::VitaReserveCityIndices(num, gWorldIndices, gWorldFirstIndex);
#else
	return nil;
#endif
}
#endif

// The game draws a part that reflects twice, the second time with what the car reflects added. Is that the second one of the part that waits?
// Not for glass: the alpha that stays in the picture is the one of the reflection. Where two faces lie at the same depth the reflection is added once, as in reVC
static bool
IsShineOfWaiting(const MeshDraw &draw, const gl3::InstanceData *inst)
{
	if(!gWaiting.any || gWaiting.shines || gWaiting.mesh != draw.mesh) return false;
	const State &base = *gWaiting.state, &state = *draw.state;
	const Long both = 1ull << 14 | 1;	// tests of alpha
	return !(gWaiting.stages & (STAGE_REFLECTION | STAGE_FADE)) && draw.stages == (gWaiting.stages | STAGE_REFLECTION) &&
		gWaiting.inst.offset == inst->offset && gWaiting.inst.numIndex == inst->numIndex &&
		state.prim & 0x40 && (state.alpha & 0xFF) == 0x68 && (BITS(state.zbuf, 32, 1) || !BITS(base.zbuf, 32, 1)) && !((state.test | base.test) & both) && BITS(state.test, 16, 3) == BITS(base.test, 16, 3) &&
		!(base.prim & 0x40) && state.frame == base.frame && state.target == base.target && state.scissor == base.scissor && state.fogColour == base.fogColour && IsSameConstants(gWaiting, draw);
}

static void
AddMesh(const MeshDraw &draw, gl3::InstanceData *inst, Word part, bool stays)	// stays: state and constants are where they are until FlushMesh
{
	gFresh = nil;
	if(gSimple && IsShineOfWaiting(draw, inst)){
		gWaiting.shines = true;
		gWaiting.shine = draw.state;
		if(!stays){ gWaiting.own[1] = *draw.state; gWaiting.shine = &gWaiting.own[1]; }
		return;
	}
	if(GlowWaits() || gLayers.any || gEffect.shrunk || gNumJoined || (gSky.size() && !IsSolid(*draw.state))) DrawWaiting();
	if(!gSimple || draw.stages & STAGE_SKIN){	// the bones belong to the caller
		DrawWaiting();
		DrawMeshNow(draw, inst);
		return;
	}
	if(gWaiting.any && !gWaiting.shines && gWaiting.mesh == draw.mesh && gWaiting.stages == draw.stages && gWaiting.inst.offset + gWaiting.inst.numIndex * sizeof(Half) == inst->offset && IsSameState(*gWaiting.state, *draw.state) &&
	   IsSameConstants(gWaiting, draw)){
		gWaiting.inst.numIndex += inst->numIndex;
		return;
	}
	DrawWaitingMesh();
	gWaiting.any = true; gWaiting.shines = false;
#if defined(__vita__) && defined(REVCS_TRACE)
	gWaitingPart = part;
#endif
	(MeshDraw&)gWaiting = draw;
	gWaiting.inst = *inst;
	if(!stays){
		gWaiting.own[0] = *draw.state; gWaiting.ownConstants = *draw.constants;
		gWaiting.state = &gWaiting.own[0]; gWaiting.constants = &gWaiting.ownConstants; gWaiting.toScreen = gWaiting.ownConstants.toScreen;
	}
}

void
DrawMesh(const State &given, Word stages, const Constants &c, Mesh *mesh, Word part)
{
	Own();
	gl3::InstanceData *inst = &mesh->inst[part];
	if(inst->numIndex == 0) return;
	State state = given;
	if(gSimple) FindOpaque(&state, stages, c, mesh, inst);
	const MeshDraw draw = { &state, &c, c.toScreen, 0, stages, mesh, nil };
	AddMesh(draw, inst, part, false);
}

#if defined(__vita__) && defined(REVCS_TRACE)
void
ReadAhead(const State &st, const Mesh *mesh)
{
	__builtin_prefetch(mesh);
	__builtin_prefetch((const char*)mesh + 32);
	if(st.texture == nil) return;
	__builtin_prefetch(st.texture);
	__builtin_prefetch((const char*)st.texture + gl3::nativeRasterOffset);
	__builtin_prefetch(GetTextureInfo(st.texture));
}

void
ReadAhead(int look)
{
	const char *l = (const char*)&GetLook(look);
	for(int i = 64; i < 224; i += 32) __builtin_prefetch(l + i);	// from State::target to the constants of the first pass
}
#endif

void
DrawKeptMesh(State *state, MeshKnown *known, Word stages, const Constants &c, const float *toScreen, Word serial, Mesh *mesh, Word part)
{
	gl3::InstanceData *inst = &mesh->inst[part];
	if(inst->numIndex == 0) return;
	if(!known->opaque){
		if(gSimple) FindOpaque(state, stages, c, mesh, inst);
		known->opaque = 1;
	}
	const MeshDraw draw = { state, &c, toScreen, serial, stages, mesh, known };
	AddMesh(draw, inst, part, true);
}

void FlushMesh() { DrawWaitingMesh(); }

#if defined(__vita__) && defined(REVCS_TRACE)
// ----- draws of the first picture of a tick that its next pictures send again. Their commands are on a tape (gl3_vita.cpp), here is what this file has to know of them. Nothing may be
// among them that depends on what was drawn before: what looks at the alpha of the picture, or has a picture as its texture, other than the finished reflection
struct KeptPart {
	Surface *target; const Surface *unwritten, *sky, *shown;	// as it was where the part begins. shown: the reflection
	Raster *raster;		// of that one
	Word alphas, draws, fromAlphas, fromDraws;	// how far Surface::alphaVersion and the counter of the draws go on
	gl3::sVitaTape tape;
};
static std::vector<KeptPart> gKeptParts;
static KeptPart gKeeps;	// the one that is made now
enum { FEWEST_KEPT = 8 };	// draws. Less is not worth it

void
KeepPicture(const void *memory, Word size, bool first, bool keeps)
{
	gl3::VitaPictureMemory(memory, size);
	gl3::VitaTapePicture(first, keeps);
	if(first) gKeptParts.clear();
}

void KeptNeeds(Word num) { gl3::VitaTapeNeeds(num); }
void AwaitPictures() { gl3::VitaAwaitPictures(); }

static bool NothingWaits() { return !gHold && !gWaiting.any && !GlowWaits() && !gLayers.any && !gEffect.shrunk && !gNumJoined; }	// but the sky may

static KeptPart
WhereKept()
{
	KeptPart k;
	memset((void*)&k, 0, sizeof(k));
	k.target = gTarget; k.unwritten = gUnwritten.target; k.sky = gSky.size() ? gSky[0].state.target : nil; k.shown = gReflection;
	k.raster = gReflection ? gReflection->raster : nil;
	return k;
}

static bool IsStale(const Surface *s) { return gStale && (s == gStale || s == gStaleFrom); }

bool
CanKeep(const State &st)
{
	return st.target && st.target == gTarget && st.target->width >= 512 && !BITS(st.test, 14, 1) && !IsStale(st.target) &&
		(st.textureSurface == nil || (st.textureSurface == gReflection && st.textureSurface->width == 128 && !IsStale(st.textureSurface)));
}
bool CanKeep(int look) { return CanKeep(GetLook(look).state); }

bool
StartKept()
{
	if(!NothingWaits() || gTarget == nil) return false;
	gKeeps = WhereKept();
	if(!gl3::VitaTapeOpen(&gKeeps.tape)) return false;
	gKeeps.fromAlphas = gTarget->alphaVersion; gKeeps.fromDraws = gCounters.draws;
	gLastLook = -1;
	return true;
}

bool
EndKeptUnit()
{
	DrawWaitingMesh();
	if(gTarget != gKeeps.target || gUnwritten.target != gKeeps.unwritten || !gl3::VitaTapeUnit(&gKeeps.tape)) return false;
	gKeeps.alphas = gTarget->alphaVersion - gKeeps.fromAlphas; gKeeps.draws = gCounters.draws - gKeeps.fromDraws;
	return true;
}

int
EndKept()
{
	if(!gl3::VitaTapeClose(&gKeeps.tape, FEWEST_KEPT)) return -1;
	gKeptParts.push_back(gKeeps);
	return gKeptParts.size() - 1;
}

bool
SendKept(int part, void (*ready)(Word))
{
	const KeptPart &k = gKeptParts[part], now = WhereKept();
	if(!NothingWaits() || now.target != k.target || now.unwritten != k.unwritten || now.sky != k.sky || now.shown != k.shown || now.raster != k.raster || IsStale(k.target) || IsStale(k.shown) ||
	   !gl3::VitaTapeSend(k.tape, ready)) return false;
	k.target->alphaVersion += k.alphas;
	gCounters.draws += k.draws;
	gFresh = nil;
	gLastLook = -1;
	return true;
}
#endif

// ----- device
bool IsSimple() { return gSimple; }

float PipelineTime() { return gl3::pipelineTime; }

static bool gWholeScreen;	// handhelds: no desktop, the program has the screen for itself, and only in a size that the screen knows

bool
Init(const InitParams &given)
{
	EngineOpenParams open;
	InitParams params = given;
	if(SDL_InitSubSystem(SDL_INIT_VIDEO) == 0){
		const char *driver = SDL_GetCurrentVideoDriver();
		SDL_DisplayMode mode;
		gWholeScreen = driver && strcmp(driver, "KMSDRM") == 0;
		if(gWholeScreen && SDL_GetCurrentDisplayMode(0, &mode) == 0 && mode.w > 0 && mode.h > 0){ params.width = mode.w; params.height = mode.h; }
	}
#ifdef _WIN32
	if(getenv("RW_VK_ASTC") == nil) _putenv("RW_VK_ASTC=0");
#else
	setenv("RW_VK_ASTC", "0", 0);	// textures stay exact
#endif
	memset(&open, 0, sizeof(open));
	open.window = &gWindow; open.width = params.width; open.height = params.height; open.windowtitle = params.title;
	if(!Engine::init()) return false;
	gTextureInfoOffset = Raster::registerPlugin(sizeof(TextureInfo), 0x4C4353, nil, nil, nil);
	if(params.registerPlugins) params.registerPlugins();
	if(params.simple && getenv(GAME_ENV "NOPIPELINES") == nil) gl3::setPipelineList(pipeDefaults, sizeof(pipeDefaults) / sizeof(pipeDefaults[0]));
	if(!Engine::open(&open) || !Engine::start()){ fprintf(stderr, "gfx: %s\n", SDL_GetError()); return false; }
	gWindowCamera = CreateCamera(Raster::create(params.width, params.height, 0, Raster::CAMERA), Raster::create(params.width, params.height, 0, Raster::ZBUFFER));
	u_pixel = gl3::registerUniform("u_pixel", gl3::UNIFORM_VEC4, 12);
	u_target = gl3::registerUniform("u_target", gl3::UNIFORM_VEC4, 1);
	u_vertex = gl3::registerUniform("u_vertex", gl3::UNIFORM_VEC4, 28);
	u_bones = gl3::registerUniform("u_bones", gl3::UNIFORM_MAT4, MAX_BONES);
	u_copy = gl3::registerUniform("u_copy", gl3::UNIFORM_VEC4, 1);
	u_simple = gl3::registerUniform("u_simple", gl3::UNIFORM_VEC4, 4);
	u_place = gl3::registerUniform("u_place", gl3::UNIFORM_VEC4, 1);
	u_shine = gl3::registerUniform("u_shine", gl3::UNIFORM_VEC4, 3);
	gSimple = params.simple;
	gScreenShader = MakeShader("", gScreenVertexSource, gFragmentSource);
#ifdef __vita__
	gExactShader = gScreenShader;	// not used
#else
	gExactShader = MakeShader("#define EXACT\n", gScreenVertexSource, gFragmentSource);
#endif
	gCopyShader = MakeShader("", gCopyVertexSource, gCopyFragmentSource);
	gl3::setPS2Effects(params.effects);
	if(!gl3::openPS2Effects()) return false;
	if(gSimple) MakeUsedShaders();
#ifdef __vita__
	if(gSimple) gl3::VitaOpenPictures(GetFlatShader(), GetSimpleScreenShader(SIMPLE_TEXTURED | SIMPLE_DIRECT), GetSimpleScreenShader(SIMPLE_DIRECT));
#endif
	return gScreenShader && gExactShader && gCopyShader;
}

void SetEffects(Word effects) { Own(); gl3::setPS2Effects(effects); }
bool HasEffect(Effect which) { return (gl3::getPS2Effects() & which) != 0; }

void
Shutdown()
{
	Own();
	if(getenv(GAME_ENV "RATE")) fprintf(stderr, "pipelines: %.1f ms while drawing\n", gl3::pipelineTime);	// what pipelines.inc and the cache did not prevent
	DrawWaiting();
#if defined(__vita__) && defined(REVCS_TRACE)
	for(auto &frame : gWaterMeshes)
		for(Mesh *&mesh : frame){
			DestroyMesh(mesh);
			mesh = nil;
		}
#endif
	SetTarget(nil);
	for(int i = 0; i < 256; i++)
		if(gMeshShaders[i]){ gMeshShaders[i]->destroy(); gMeshShaders[i] = nil; }
	for(int i = 0; i < 256 * NUM_SIMPLE_MESH; i++)
		if(gSimpleMeshShaders[i / NUM_SIMPLE_MESH][i % NUM_SIMPLE_MESH]) gSimpleMeshShaders[i / NUM_SIMPLE_MESH][i % NUM_SIMPLE_MESH]->destroy();
	for(int i = 0; i < NUM_SIMPLE; i++)
		if(gSimpleScreenShaders[i]) gSimpleScreenShaders[i]->destroy();
	gScreenShader->destroy(); gCopyShader->destroy();
	gl3::closePS2Effects();
	if(gFlatShader) gFlatShader->destroy();
	if(gBeforeName) gBeforeName->raster = nil;	// the engine destroys the textures, and with them their rasters, which are gone or have another owner
	DestroyCamera(gWindowCamera);
	Engine::stop(); Engine::close(); Engine::term();
}

sWork gWork;
sWorkTime::sWorkTime(Long &s) : sum(s), start(WindowClock()) {}
sWorkTime::~sWorkTime() { sum += WindowClock() - start; }

static Output gOutput;
static bool gOutputByLibrw;

void
SetOutput(const Output &o)
{
	static gl3::PS2Options plain;
	static bool first = true;
	if(memcmp(&o, &gOutput, sizeof(o)) == 0) return;
	Own();
	if(first) gl3::getPS2Options(&plain);
	first = false;
	gOutput = o;
	gOutputByLibrw = o.softening || o.colours16;
	gl3::PS2Options options = plain;
	if(gOutputByLibrw){
		options.enabled = 1;
		options.width = o.width; options.height = o.height;
		options.flicker = o.softening; options.dither16 = o.colours16; options.nearest = o.sharp;
		options.aspect = o.shownWidth && o.shownHeight ? (float)o.shownWidth / o.shownHeight : 0.0f;
	}
	gl3::setPS2OutputOnly(1);	// the shaders here do the sums of the GS
	gl3::setPS2Options(&options);
}

float
GetScreenRate()
{
	SDL_DisplayMode mode;
	int display = gWindow ? SDL_GetWindowDisplayIndex(gWindow) : -1;
	return display >= 0 && SDL_GetCurrentDisplayMode(display, &mode) == 0 ? mode.refresh_rate : 0;
}

void
EndFrame(Surface *picture, bool vsync)
{
	Own();
	sWorkTime time(gWork.show);
	DrawWaiting();
#ifdef __vita__
	AddSheets();
#endif
	SetTarget(nil);
#ifdef __vita__
	gSheets.over = false;
	gSoft.expected = gSoft.area >= (gSoft.expected ? LITTLE_SOFT : MUCH_SOFT);
	gSoft.area = 0.0f;
#endif
	float x = 1.0f, y = 1.0f;
	gSwapped = picture && picture == gStaleFrom ? gSwapped : nil;
	if(picture && gOutput.shownWidth && gOutput.shownHeight && !gOutputByLibrw){
		Word w, h;
		GetWindowSize(&w, &h);
		if(w && h){
			x = (float)gOutput.shownWidth / w; y = (float)gOutput.shownHeight / h;
			float most = x > y ? x : y;	// the window may just have changed
			x /= most; y /= most;
		}
	}
	gShownPart[0] = x; gShownPart[1] = y;
	RGBA black = makeRGBA(0, 0, 0, 255);
	if(gOnScreen){
		if(gOnScreen != picture || picture->raster != NextOfScreen(picture->rasterWidth, picture->rasterHeight)){	// an older one: the screen goes on with its buffers
			CopyToOwn(gOnScreen);
			gOnScreen = nil;
			SetTarget(nil);
		}
#ifdef __vita__
		else{	// there already
			gWindowCamera->showRaster(vsync ? Raster::FLIPWAITVSYNCH : 0);
			gPicture++;
			return;
		}
#else
		static Word count;
		if(gOnScreen && ++count % 256 == 1) printf("screen pass: %u of %u pictures\n", count, gPicture + 1);
#endif
	}
	gWindowCamera->clear(&black, Camera::CLEARIMAGE | Camera::CLEARZ);
	gWindowCamera->beginUpdate();
	if(picture){
		ResetState();
		SetRenderStatePtr(TEXTURERASTER, picture->raster);
		SetBlend(false, 0, 0);
		DrawCopy(picture->raster, 2, gOutput.sharp ? rw::Texture::NEAREST : rw::Texture::LINEAR, x, y, GetCopyShader(true));
#ifdef __vita__
		gl3::VitaDrawFPS(gCopyShader);
#endif
	}
	gWindowCamera->endUpdate();
	gWindowCamera->showRaster(vsync ? Raster::FLIPWAITVSYNCH : 0);
	gPicture++;
#ifndef __vita__
	if(Raster *next = gOfScreen[++gScreenTurn % 3]){	// the card draws there soon, or the screen has gone on
		RGBA lost = makeRGBA(255, 0, 255, 255);
		Raster *before = gWindowCamera->frameBuffer;
		gWindowCamera->frameBuffer = next;
		gWindowCamera->clear(&lost, Camera::CLEARIMAGE);
		gWindowCamera->frameBuffer = before;
	}
#endif
}

// ----- films (skel/film): pictures that the processor makes, straight to the window. place: where in it, part: of the picture; left, top, right, bottom from 0 to 1
static Raster *gFilm;
bool
ShowPixels(const Word *pixels, Word width, Word height, const float *place, const float *part)
{
	Own();
	if(gFilm == nil && (gFilm = Raster::create(width, height, 32, Raster::TEXTURE | Raster::C8888)) == nil) return false;
	uint8 *to = gFilm->lock(0, Raster::LOCKWRITE | Raster::LOCKNOFETCH);
	if(to == nil) return false;
	memcpy(to, pixels, width * height * 4);
	gFilm->unlock(0);
	RGBA black = makeRGBA(0, 0, 0, 255);
	CopyVertex vertices[4];
	for(int i = 0; i < 4; i++){
		const int x = i & 1 ? 2 : 0, y = i & 2 ? 3 : 1;
		vertices[i] = { place[x] * 2.0f - 1.0f, 1.0f - place[y] * 2.0f, part[x], part[y] };
	}
	gWindowCamera->clear(&black, Camera::CLEARIMAGE | Camera::CLEARZ);
	gWindowCamera->beginUpdate();
	ResetState();
	SetRenderStatePtr(TEXTURERASTER, gFilm);
	SetBlend(false, 0, 0);
	DrawCopyPart(gFilm, 2, rw::Texture::LINEAR, vertices, GetCopyShader(true));
	gWindowCamera->endUpdate();
	gWindowCamera->showRaster(Raster::FLIPWAITVSYNCH);
	gPicture++;
	return true;
}

void
ForgetPixels()	// the last one goes, the window is black
{
	if(gFilm == nil) return;
	EndFrame(nil, true);
	SetRenderStatePtr(TEXTURERASTER, nil);
	gFilm->destroy();
	gFilm = nil;
}

void
GetWindowSize(Word *width, Word *height)
{
	int w = 0, h = 0;
	if(gWindow) SDL_GetWindowSizeInPixels(gWindow, &w, &h);
	*width = w; *height = h;
}

void SetFullscreen(bool on) { if(gWindow && !gWholeScreen) SDL_SetWindowFullscreen(gWindow, on ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0); }
bool IsFullscreen() { return gWindow && (SDL_GetWindowFlags(gWindow) & SDL_WINDOW_FULLSCREEN) != 0; }
}
