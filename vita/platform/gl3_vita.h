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
void VitaFragmentVariants(bool on);
struct InstanceDataHeader;
unsigned short *VitaReserveCityIndices(unsigned count, InstanceDataHeader *&buffer, unsigned &first);
#endif
struct Shader;
void VitaDrawFPS(Shader *copyShader);
void VitaScissor(int x, int y, int w, int h);	// in pixels of the target from its upper left corner; w 0: none
void VitaSubtract(bool on);	// picture - source
void VitaGivePixels(Raster *raster, unsigned char *pixels);	// of a new texture; memory of malloc that the upload frees
} }
