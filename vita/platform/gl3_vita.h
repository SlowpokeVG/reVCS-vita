// What gfx.cpp and the platform files of the Vita know of gl3_vita.cpp beside librw's own interface
#pragma once
namespace revcs { namespace gpu { struct Chunk; } }
namespace rw { struct Raster; namespace gl3 {
struct sVitaCounters {	// for the line in the log once in a while
	unsigned draws, indices, targets, pictures, shaders;
	unsigned textures, textureBytes, meshes, meshBytes;	// there now
	float swapMs, shaderMs;
	unsigned direct;
	unsigned targetNow;	// the FBO that is bound; ~0: not known
	unsigned screenDraws;
};
extern sVitaCounters gVita;
void VitaMemoryPools(unsigned (&capacity)[3], unsigned (&free)[3]);
void VitaRunKept(revcs::gpu::Chunk *first);	// what the game thread has made while another one was drawing
#ifdef REVCS_TRACE
void VitaSetBones(int id, const float *bones, unsigned count, unsigned serial = 0); // serial not 0: the same number, the same bones
void VitaSetRows(int id, const float *toScreen, unsigned serial, const float *others, unsigned numOthers, bool decal); // u_vertex of the next draws: four rows, then the others. Not copied. The same serial (0: none) and address mean the same numbers
void VitaFragmentVariants(bool on);
struct InstanceDataHeader;
unsigned short *VitaReserveCityIndices(unsigned count, InstanceDataHeader *&buffer, unsigned &first);
#endif
struct InstanceDataHeader;
void VitaFillVertices(InstanceDataHeader *header, unsigned offset, unsigned size, const void *data);	// into a part of the buffer that no draw of the last eight ticks has read
unsigned short *VitaStageIndices(unsigned size);	// memory for the indices of a buffer that VitaGiveIndices hands over without a copy. nil: too few to be worth it, or nobody to hand it to
void VitaGiveIndices(InstanceDataHeader *header, unsigned short *staged, unsigned size);
struct Shader;
void VitaDrawFPS(Shader *copyShader);
Raster *VitaNextOfScreen(unsigned width, unsigned height);	// the buffer of the display that the next swap shows, as a picture. nil: not of that size, or not wanted
bool VitaIsOfScreen(Raster *raster);
void VitaScissor(int x, int y, int w, int h);	// in pixels of the target from its upper left corner; w 0: none
struct sVitaScissor { int x, y, w, h; bool on; };
// The memory of a picture whose matrices and bones stay where they are until the card's thread is done with it. The packets refer to them then. nil: they do not
void VitaPictureMemory(const void *from, unsigned size);
bool VitaRefers();
// Draws of the first picture of a tick for its next ones, see revcs::gpu::reserveKept. A part of the tape: it begins with VitaTapeOpen
struct sVitaTape {
	unsigned strip, endStrip, wholeStrips, moreBytes, change, endChange;
	sVitaScissor scissor, endScissor;
	unsigned draws, direct, indices, fromDraws, fromDirect, fromIndices;
	bool toScreen;
};
void VitaTapePicture(bool first, bool keeps);
void VitaTapeNeeds(unsigned num);
void VitaAwaitPictures();
bool VitaTapeOpen(sVitaTape *part);
bool VitaTapeUnit(sVitaTape *part);
bool VitaTapeClose(sVitaTape *part, unsigned least);	// false: there are not even so many draws in it
bool VitaTapeSend(const sVitaTape &part, void (*ready)(unsigned needs));	// ready: before each piece, how much of what the draws refer to has to be there
void VitaSubtract(bool on);	// picture - source
Shader *VitaCopyShader(bool solid);	// from one picture to another without tests, solid: with an alpha of 1. nil: there is none
Shader *VitaShortPicture(int kind);	// lean::Short: the same as the next one, only for an alpha that is the one of the texture times something, and a q above 0
Shader *VitaPictureShader(bool inSpace);	// colour * texture, no fog, no test. inSpace: with a q that is not the same everywhere. nil: there is none
void VitaOpenPictures(Shader *flat, Shader *inSpace, Shader *plain);
void VitaShortWorld(Shader *known, const char *defines, const char *vertex, bool starting);	// a program with less work, used in the place of this one from now on
Shader *VitaLeaves(Shader *known, int kind);	// the same for a texture with a test of the alpha. 1: what has at least that much stays, 2: what has at most that much
bool VitaTakesSoftGlow();	// the glow in two passes: a small copy with VitaPictureLess, then VitaSoftGlow to the sides and to the corners. false: four with drawPS2Bloom
Shader *VitaPictureLess(float limit, Raster *rain = 0, bool mixed = false);	// as VitaPictureShader(false), less a colour (0 to 1). rain: this picture is added first. mixed: as for VitaAddRain
void VitaSoftGlow(Raster *source, bool corners, float brightness);	// two rounds of the blur at once, over the whole target; both are 256 x 256
bool VitaTakesGlow();		// can drawPS2Final add the blurred copy too?
void VitaAddGlow(Raster *glow, float factor, float x, float y);	// for the next drawPS2Final; x, y: so far it reads beside its place
bool VitaTakesRain();		// can VitaSheets, VitaPictureLess and drawPS2Final do the rain in a small picture?
bool VitaTakeDepth(Raster *scene, bool mixed = false);	// its depth goes into the depth buffer of the target, for the depth test of the sheets. false: VitaSheets does without
Shader *VitaSheets(Raster *scene);	// for its sheets, into a small picture without depth: what covers them is in the depth buffer of the scene
void VitaAddRain(Raster *rain, bool mixed = false);	// for the next drawPS2Final, only together with VitaAddGlow. mixed: its alpha says how much of the scene shows through
bool VitaTakesSoft(bool mixed);	// can other sprites go there too? mixed: also those that are not only added
enum { ALPHA_AS_IT_IS, ALPHA_STAYS, ALPHA_SHOWS };	// SHOWS: times 1 - that of the source
void VitaSmallAlpha(int way);	// what the blending does with the alpha of the target
void VitaAddPicture(Raster *picture);	// over the whole target, with the blending that is set
void VitaNoDepth(Raster *picture, bool unused = true);	// what lies in its depth buffer is not used once another picture was drawn to
void VitaKeepDepth(bool needed, bool again);	// for the next target alone: is what lies in its depth buffer used, and will it be when another picture was drawn to?
void VitaPass(unsigned pass);	// what the next change of the target is for, see pass_timers.h. Without it: what the size tells
void VitaGivePixels(Raster *raster, unsigned char *pixels);	// of a new texture; memory of malloc that the upload frees
} }
