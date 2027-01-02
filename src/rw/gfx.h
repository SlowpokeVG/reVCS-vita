// gfx.h : what fakersl needs of the graphics card. Textures and meshes are objects of librw: a rw::Raster and the instance data of a rw::Geometry.
// The state is that of the Graphics Synthesizer: registers as the game writes them. gfx.cpp turns them into states of librw and constants of the shaders.
#pragma once
namespace rw { struct Raster; struct Material; namespace gl3 { struct InstanceDataHeader; } }
namespace gfx {
typedef unsigned char Byte;
typedef unsigned short Half;
typedef unsigned int Word;
typedef unsigned long long Long;

typedef rw::Raster Texture;	// RslTexture::raster; what the GS wants to know of it is in TextureInfo
struct Surface;		// a picture that can be drawn to and used as texture
typedef rw::gl3::InstanceDataHeader Mesh;	// RslGeometry::instData: vertices and indices that stay on the card, with one entry for each mesh of the geometry

// ----- where the time of a picture goes, for LCS_TIMES (Program.cpp writes it). In cycles of WindowClock
struct sWork { Long textures, models, show; Word numTextures, numModels; };
extern sWork gWork;
struct sWorkTime { Long &sum, start; sWorkTime(Long &s); ~sWorkTime(); };	// adds the time until the end of the block

// ----- textures (texture.cpp)
struct TextureData {
	const void *pixels;	// the levels one after the other, each a quarter of the one before
	const Byte *palette;	// RGBA, 16 or 256 colours; alpha 0x80 is 1.0
	Word logWidth, logHeight, depth;	// depth: 4 or 8
	Word numLevels;		// 1 to 7
	Word swizzled;		// bit i: level i is stored in the order of the GS memory
};
// one level as 0xAABBGGRR; out: (width >> level) * (height >> level). Alpha as in the palette, 0 to 255
void DecodeTexture(const TextureData &data, Word level, Word *out);
Texture *CreateTexture(const TextureData &data);
Texture *CreateTexture(Word width, Word height, Word numLevels, const Word *const *levels);	// decoded already
void DestroyTexture(Texture *texture);	// after ForgetLooks
#ifdef REVCS_TRACE
enum { SHAPES = 8 };
struct SpriteShape { Byte left, right, top, bottom, cut[4]; };	// trace_sprites.h, in texels; right 0: there is no use in it; cut: the corners left top, right top, left bottom, right bottom
#endif
enum { MAX_CORES = 24, CORE_GRID = 64 };
struct LeafCores { unsigned hash; unsigned char num, rects[MAX_CORES][4]; };	// left, top, right, bottom in 64ths of the texture, right and bottom not included. hash: of all of them	// leafcores.h
enum { SOME_LEAF, HALF_LEAF, SOLID_LEAF, LEAF_FIELDS };
struct LeafFields { unsigned hash; unsigned long long rows[LEAF_FIELDS][CORE_GRID]; };	// a bit for each field of the grid: there is at least so much alpha somewhere in it, see LEAF_FIELD_ALPHA
struct LeafFieldSearch;
struct TextureInfo {
	Byte logWidth, logHeight, depth, numLevels, wrapU, wrapV, minAlpha, soft;
	LeafCores cores;	// of leaves: what hides those behind them
	LeafFields *fields;	// of plants: where there is something. malloc, nil: nobody has looked yet
	struct LeafFieldSearch *search;	// new, for the fields: it is done in pieces
	Byte *leaves;		// malloc, the alpha: nobody has looked for the cores yet, see GetLeafCores. nil: that is done, or these are no leaves
#ifdef REVCS_TRACE
	SpriteShape seen[SHAPES], bright[SHAPES];	// around the texels with an alpha, with a colour of at least 1, 2, 3, 4, 6, 8, 12, 16
#endif
};	// as in C_Texture; wrap: 0 repeat, 1 clamp; soft: percent of the pixels that are neither solid nor empty. A plugin of rw::Raster
TextureInfo *GetTextureInfo(Texture *texture);
// The same in two steps: the first one may be done by any thread, the second one gives the result to the card and takes the memory of the pixels
struct PreparedTexture { Word width, height, numLevels; Word *pixels; TextureInfo info; };	// pixels: malloc, the large picture
bool PrepareTexture(const TextureData &data, PreparedTexture *out);	// false: no memory
Texture *CreateTexture(PreparedTexture *prepared);

// ----- pictures that are drawn to
// half: the game has it with 16 bits a pixel; it is kept with 32, but read as 5551.
// rasterWidth, rasterHeight: pixels that it really has, 0: as many as the game thinks. Coordinates, scissor and texture coordinates stay those of the game
Surface *CreateSurface(Word width, Word height, bool half = false, Word rasterWidth = 0, Word rasterHeight = 0);
void DestroySurface(Surface *surface);	// after ForgetLooks()
void GetSurfaceSize(const Surface *surface, Word *width, Word *height);
void GetRasterSize(const Surface *surface, Word *width, Word *height);
void GetSurfaceScale(const Surface *surface, float *x, float *y);	// pixels for one of the game
bool ReadSurface(Surface *surface, Word *pixels);	// GetRasterSize pixels, 0xAABBGGRR, upper line first; waits for the card
void ClearSurface(Surface *surface, Word colour, bool depth);	// depth: to 0, the farthest
void ClearDepth(Surface *surface);
bool ShowSurface(Surface *drawn, Surface *shown);	// shown gets what is in drawn, without a copy; false: not possible

// ----- state
struct State {		// registers of one context of the GS, and the two that exist once
	Long test, alpha, zbuf, frame, clamp, tex0, tex1, scissor;
	Long fogColour;
	Word prim;			// bits TME 0x10, FGE 0x20, ABE 0x40 count, and PRIM_SHEETS
	Texture *texture;		// what tex0 means; both nil: white
	Surface *textureSurface;
	Surface *target;
};

enum { PRIM_SHEETS = 0x1000000 };	// not of the GS: the sheets of the rain, colours that are added to all that lies behind them. The order does not matter to them

// ----- drawing
enum Primitive { LINES, LINE_STRIP, TRIANGLES, TRIANGLE_STRIP, TRIANGLE_FAN,
	FANS,	// many fans of four vertices, one after the other: the particles. The same as if each of them were given alone, but the state is looked at once. No indices
	BLUR };	// one round of the bloom in one draw: the whole target becomes the sum of seven layers of state.textureSurface. Four vertices, one for each move: s, t: the move in pixels; colour[0]: brightness of a layer; z: what is taken off the source first (0 to 255)
struct ScreenVertex { float x, y, z, fog; float s, t, q; Byte colour[4]; };	// x, y in pixels of the target, z of the GS: 0 far, 0xFFFFFF near; fog 255: none
void DrawScreen(const State &state, Primitive primitive, const ScreenVertex *vertices, Word numVertices, const Half *indices, Word numIndices);
bool SortsLight();	// draws that only add to the picture are put together by their state, whatever comes between them
struct Constants; struct WorldVertex;
bool DrawInSpace(const State &state, const Constants &constants, Primitive primitive, const WorldVertex *vertices, Word num);	// triangles that the game makes for one draw. false: nothing was drawn, the caller has to bring them to the screen

// Vertices of models as they are on the disc (mesh.h decodes them)
struct MeshVertex { short position[4]; Byte uv[4]; Byte colour[4]; signed char normal[4]; };			// the 4th of position: not used
struct SkinVertex { MeshVertex v; float weights[4]; Byte bones[4]; };
struct WaterVertex { float position[3], uv[2], normal[3]; };	// normal: 1.0 is 1.0
struct PlainVertex { MeshVertex v; float uv[2]; };	// the real s, t: v.uv and the matrix of the constants are not used. For IsSimple
struct WorldVertex { float position[3], uv[2]; Byte colour[4]; };	// of the city, all in one system of coordinates (CityPages.cpp)
struct Part { Word firstIndex, numIndices; rw::Material *material; Word group; };	// triangles; the material is only kept, not counted. group: 0 or parts that lie one after the other and look the same
Mesh *CreateMesh(const MeshVertex *vertices, Word numVertices, const Half *indices, Word numIndices, const Part *parts, Word numParts);
Mesh *CreateMesh(const SkinVertex *vertices, Word numVertices, const Half *indices, Word numIndices, const Part *parts, Word numParts);
struct PartBounds { Word alpha; short low[3], high[3]; };	// of the vertices of a part: the smallest alpha, and where they lie
void FindBounds(PartBounds *out, const PlainVertex *vertices, const Half *indices, const Part *parts, Word numParts);	// any thread
Mesh *CreateMesh(const PlainVertex *vertices, Word numVertices, const Half *indices, Word numIndices, const Part *parts, Word numParts, const PartBounds *bounds = 0);
Mesh *CreateMesh(const WaterVertex *vertices, Word numVertices, const Half *indices, Word numIndices, const Part *parts, Word numParts);
Mesh *CreateWaterStrips(const WaterVertex *vertices, Word numVertices, Word stripSize);
#if defined(__vita__) && defined(REVCS_TRACE)
Mesh *TryStreamWater(const WaterVertex *vertices, Word numVertices, Word stripSize);
void FlushWaterMesh(Mesh *mesh);
#endif
void DestroyMesh(Mesh *mesh);	// also when it was drawn in this picture
bool GetBox(const Mesh *mesh, Word part, float *centre, float *half);	// around the positions as they are stored. false: not known (water)

enum Stage {	// parts of the vertex program, as in the lists of stages of the original
	STAGE_COLOUR = 1,	// 0x2074C0: colour of the vertex * ambient + diffuse
	STAGE_LIGHTS = 2,	// 0x272838, 0x272D28: normals and four lights
	STAGE_REFLECTION = 4,	// 0x2E2C38: texture coordinates from the normal
	STAGE_FADE = 8,		// 0x2D9BC0: one colour, alpha by the distance
	STAGE_SKIN = 0x10	// 0x1532E8
};
enum { MAX_BONES = 64 };
struct Constants {	// matrices: four columns with x, y, z, w
	float toScreen[16];		// position -> x, y in pixels of the target and z of the GS, all times w
	float positionScale[4], positionOffset[4];
	float uv[3][4];			// rows of the texture matrix: u, v, 1 -> s, t
	float fogScale, fogOffset;	// F = w * scale + offset, 0 to 255
	float nearZ, farZ;		// w of the planes at which the original cuts
	float colour[4];		// SetMaterialColour, 0 to 255: used where no stage makes a colour
	float ambient[4], diffuse[4], maximum[4];	// STAGE_COLOUR
	float lightDirs[3][4];		// STAGE_LIGHTS: x, y, z of the normal (128 is 1.0) -> brightness of the four lights
	float lightColours[4][4], lightAmbient[4], lightMaximum[4];	// already times the colour of the material
	float reflection[3][4];		// STAGE_REFLECTION: normal -> x, y; 0.5 is added
	float fadeColour[4], fade[4];	// STAGE_FADE: slope, offset, smallest, largest
	const float *bones;		// STAGE_SKIN: numBones matrices
	Word numBones;
	Word boneSerial;		// not 0: the same number again means the same bones, nobody has to look at them
};
void DrawMesh(const State &state, Word stages, const Constants &constants, Mesh *mesh, Word part);
// The same for a part that is kept and drawn in several pictures (Replay.cpp). Nothing is copied: state, constants and matrix have to stay as they are until FlushMesh.
// known: false at the first time, then what is not needed is switched off in the state. toScreen: in place of that of the constants; the same serial means the same matrix
#if defined(__vita__) && defined(REVCS_TRACE)
// Asks the memory for what a draw will read, while others before it are worked on
void ReadAhead(const State &state, const Mesh *mesh);
void ReadAhead(int look);
#endif
struct MeshKnown { Word opaque, pass, version; };	// what was found out when a draw that stays was drawn the first time; 0 at the start
void DrawKeptMesh(State *state, MeshKnown *known, Word stages, const Constants &constants, const float *toScreen, Word serial, Mesh *mesh, Word part);
void FlushMesh();
#if defined(__vita__) && defined(REVCS_TRACE)
// Most draws of models and of the city are the same in all pictures of a tick, but for the matrices and bones that they refer to. Those are not copied, they lie in the memory of the
// picture: at the same place for the same draw, and until the picture after the next one begins. memory nil: everything is copied.
// So the first picture (first, keeps) can keep draws for the next ones, in parts of consecutive ones, each made up of units that nothing may come between
void KeepPicture(const void *memory, Word size, bool first, bool keeps);
bool CanKeep(const State &state);	// is it a draw for that, here? For each one before it is drawn
bool CanKeep(int look);
bool StartKept();		// a part begins, true: it does
bool EndKeptUnit();		// after each unit. false: something in it was not for keeping, or there is no more room: call EndKept
int EndKept();			// the number of the part, up to the last good unit. -1: too few draws
bool SendKept(int part, void (*ready)(Word needs));	// in another picture, where it came in the first one. false: it is another situation, draw them. ready: called before each piece of it goes, with KeptNeeds as it was
void AwaitPictures();		// until the card's thread has done all of them
void KeptNeeds(Word num);	// what comes from now on refers to that many things that differ from picture to picture, or fewer
#endif
// For lists that are drawn several times (Replay.cpp), with the short shaders: several parts of a mesh as one draw
struct Range { Word firstIndex, numIndices, group; bool solid, full, layer; short low[3], high[3]; };	// low, high: box around the vertices, as they are stored
// layer: lies on another part of its mesh, at the same depth, so it has to come after that one
// solid: hides what is behind it, so the order with others does not matter; full: no alpha from the vertices
Range GetRange(State *state, Word stages, const Constants &constants, Mesh *mesh, Word part);	// state: what is not needed is switched off
// Plants that are large in the picture, see leafcores.h. A dense one gets its solid middles drawn first. Another one is drawn with triangles that are cut to what there is to see
struct LeafParts { Word hash; const LeafCores *cores; const LeafFields *fields; Word numPasses; Byte test[2]; bool repeatU, repeatV; };	// cores of a dense one, fields of the others; test: which of the fields
bool HasLeafParts(int look);	// it may, whether they are wanted now or not
bool CutLeavesWanted();
bool GetLeafParts(int look, bool dense, bool *searched, LeafParts *out);	// false: nothing, or not now. The search takes some ticks. Two milliseconds of it in each, only if nobody has *searched, and sets it
Mesh *MakeLeafCores(const LeafCores &cores, bool repeatU, bool repeatV, const PlainVertex *vertices, const Half *triangles, Word num);	// nil: nothing
struct LeafCut;	// one that is not finished
LeafCut *BeginCutLeaves(const float *scale);	// squares for the axes
bool CutMoreLeaves(LeafCut *cut, Mesh **out, const LeafParts &parts, const PlainVertex *vertices, const Half *triangles, Word num);	// true: done, with a part for each pass. nil: not worth it. Two milliseconds
void ForgetCutLeaves(LeafCut *cut);
bool JoinRange(Range *range, const Range &next);	// false: not possible
// The state of a draw of the city, worked out once and kept until its texture goes. -1: not possible, DrawMesh has to do it. The colour of the fog is not part of it
int MakeLook(const State &state, Word stages, const Constants &constants, const Mesh *mesh, bool full);
#ifdef REVCS_TRACE
bool IsSingleOpaqueCityLook(int look);
int CityCommand(const State &state, Word stages, const Constants &constants, Mesh *mesh, Word part, bool full);
void InvalidateCityUniforms(); // direct batches reuse matrix and constant storage between flushes
#endif
void StartTick(bool recorded);	// before the first MakeLook of a tick. recorded: its draws are kept until its end. A look that is forgotten during a tick can still be drawn in it and in the next one
void ForgetLooks(Texture *const *textures, Word num);	// they go
void ForgetLooks();		// all of them: a surface goes
// What a recorded tick needs of its pictures; goes through all of its draws in their order.
// Vita: a card that draws in tiles writes the depth of a picture to memory when it goes to another one, and reads it when it comes back, only if it is told to.
// The small picture that the cars reflect is made in the middle of the world, so for that the card goes away from it and comes back
struct TickNeeds {
	enum { FIRST, LATER, WAYS };	// the pictures that make the reflection, and those that leave it out
	enum { MAX_SURFACES = 4 };
	const Surface *surfaces[MAX_SURFACES], *reflection;
	int numSurfaces;
	bool depth[MAX_SURFACES][WAYS];	// is it looked at after the card was somewhere else?
	bool again[MAX_SURFACES];	// FIRST: also when the card has come back from the reflection and goes away once more?
	bool reflects;			// something is drawn with the reflection
	bool sheets;			// it rains, see PRIM_SHEETS
	// The reflection is nothing but the whole of one picture as far as it is drawn then, made small: so what is drawn until then may as well be drawn a second time,
	// into the small one, and the card need not go away from the large one. squeezed: that is so; at: of the draws, where it is made, and the first one after it
	bool squeezed;
	const Surface *world;
	int num, at[2];
	TickNeeds();
	// for each command
	void Clear(const Surface *surface, bool depth);
	void Draw(const State &state, const ScreenVertex *vertices = 0, Word numVertices = 0, const Half *indices = 0, bool noAlpha = false);	// noAlpha: its vertices, which are not given, have alpha 0
	void DrawLook(int look);
	bool HasDepth(const Surface *surface, int way, bool *again) const;
private:
	// where the card is; its depth was cleared since it came there; one draw has set the alpha of all pixels: the test of the destination alpha need not look at them
	const Surface *now[WAYS], *follows[WAYS];	// follows: its stencil has the alpha, see HullsToStencil
	bool intact[WAYS], sameAlpha[WAYS];
	int returns;		// how often it left a surface since the reflection was made. FIRST only
	int reflections;	// how often the game makes it: only the first time counts, see IsReflection
	bool elsewhere;		// something was drawn to another surface before it
	const Surface *mesh; Word how;	// the command before was a mesh without a picture as its texture, with this part of the state: another one like it changes nothing. nil: something else
	bool ComeTo(const Surface *surface, int way);
};
// In those pictures that make it, for TickNeeds::squeezed. Between the two calls everything that goes to needs->world lands in the reflection
bool DrawsReflectionAside();
void BeginReflection();
void EndReflection();
void StartPictures();		// before DrawLook: matrices and constants at the same address as before are others now
void StartPicture(bool first, const TickNeeds *needs);	// of those that a recorded tick gets: small pictures of its own (reflections) are only made again for the first one. needs: nil if nobody has looked
// The parts of a mesh remember their look, as reVC prepares its models when they are loaded. base: number of what the parts of a model have in common, all but the texture; -1: not possible
int FindBase(const State &state, Word stages, const Constants &constants);
bool FindPart(Mesh *mesh, Word part, int base, Texture *texture, int *look, Range *range);
void KeepPart(Mesh *mesh, Word part, int base, Texture *texture, int look, const Range &range);
bool MakePart(Mesh *mesh, Word part, int base, Texture *texture, int *look, Range *range);	// what was drawn with another base; false: it was not
bool IsSteadyBase(int base);	// it was there in the last tick, too
enum { LOOK_ROWS = 10, CITY_ROWS = LOOK_ROWS + 1 };	// the last one: colour of the fog
void GetLookConstants(float (*rows)[4], const State &state, const Constants &constants);	// CITY_ROWS: what of the constants counts there, without toScreen
void DrawLook(int look, const float *toScreen, const float (*rows)[4], Mesh *mesh, const Range &range);
void DrawLeafCores(int look, const float *toScreen, const float (*rows)[4], Mesh *cores);	// toScreen: LiftCores
void DrawCutLeaves(int look, const float *toScreen, const float (*rows)[4], Mesh *cut, int pass);	// pass -1: all. toScreen: LiftCores
Word NumPasses(int look);
void LiftCores(float *out, const float *toScreen);	// a hair nearer, so that the leaves are not drawn over their own middles
// Vertices of many meshes in one buffer, and their indices written new for each picture: DrawLook for all parts with one look
Mesh *CreateWorldPage(Word numVertices);
void SetWorldVertices(Mesh *page, Word first, const WorldVertex *vertices, Word num);
Half *RoomForWorldIndices(Word num);	// where to write those of the next call
Mesh *MakeWorldIndices(Half *indices, Word num);	// from there. Those of the four calls before stay whole
void SetWorldIndices(Mesh *indices);	// for the draws after it, until the next call
#ifdef REVCS_TRACE
// Append-only until present. Fill the returned range before drawing the page.
Half *ReserveDirectWorldIndices(Word num); // nil: use the original mesh draws
#endif
Word LooksVersion();	// another one: some looks or bases are gone
Word LookSerial(int look);	// another one: that look is gone, the number belongs to something else. 0: nothing yet
void DrawLookOfPage(int look, const float *toScreen, const float (*rows)[4], Mesh *page, Word first, Word num);

// ----- the device (gfx.cpp)
enum Effect { EFFECT_BLOOM = 1, EFFECT_LAYERS = 2, EFFECT_TRAILS = 4 };	// drawn and switched by librw: PS2FX_... in rwgl3.h
bool HasEffect(Effect which);
void SetEffects(Word effects);	// from the next draw on
struct InitParams { const char *title; Word width, height; void (*registerPlugins)(); bool simple; Word effects; };	// registerPlugins: plugins of the objects of librw, or nil; simple: short shaders for slow cards; effects: Effect, what the player wants of the effects over the whole picture
bool Init(const InitParams &params);
bool IsSimple();	// InitParams::simple
void Shutdown();
// How the finished picture gets into the window; without a call it fills the window. The softening and the 16 bit are those of librw (PS2 mode, only its output)
struct Output {
	Word shownWidth, shownHeight;	// the part of the window that it fills, in the middle; 0: all of it
	Word width, height;		// of the picture
	bool sharp;			// scaled without smoothing
	bool softening;			// neighbouring lines are blended as by the video output of the PS2
	bool colours16;			// dithered 16 bit
};
void SetOutput(const Output &output);	// from the next EndFrame on
float GetScreenRate();	// pictures a second that the screen shows, 0: not known
void EndFrame(Surface *picture, bool vsync = false);	// shows it. vsync: waits for the screen
void GetWindowSize(Word *width, Word *height);	// in pixels
void SetFullscreen(bool on);
bool IsFullscreen();
struct Counters { Word draws, uploads, notSupported, copies, marks, targets, complete; };	// copies: whole pictures; marks: MarkAlpha; targets: changes of the target; complete: draws that the short shaders could not do
float PipelineTime();	// ms since Init
extern Counters gCounters;		// since Init
}
