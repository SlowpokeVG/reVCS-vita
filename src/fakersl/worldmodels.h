// worldmodels.h : what cWorldStream (game/WorldStream.cpp) needs of WorldModels.cpp
#pragma once
#include "worldstream.h"
#include "draw.h"
#include "replay.h"
#ifdef REVCS_TRACE
#include "citymaterial.h"
const sCityMaterial *GetCityMaterials(const sResource *resource);
#endif
RslRaster *GetWorldTexture(sResource *resource);
gfx::Mesh *GetWorldMesh(sResource *resource);
void DestroyWorldResource(void *allocation);
bool MayChangeSector(const sStreamedSector *next, float distance);
#ifdef REVCS_TRACE
void SectorsAreUpdated();
#endif

struct sWorldStrips {		// the strips of a model that is being drawn
	gfx::Mesh *mesh;
	sCityStart start;
	int32 state;		// of start. 0: not known, 1: good, -1: not possible
	const sModelStrip *skipped;	// was drawn, but its texture is not set
	bool done;		// this strip is drawn
#ifdef REVCS_TRACE
	bool constantsReady;
	gfx::Constants constants;
	gfx::State cityState;
	uint32 stageBits;
	bool DrawNative(uint32 part);
#endif
	sWorldStrips(gfx::Mesh *m);
	bool DrawKept(const sModelStrip *strip, uint32 part, sResource *texture);	// true: nothing more to do for its state
	void Start(const sModelStrip *strip, uint32 part, sResource *texture);
	void Draw(uint32 part, bool allowMerge);
};
struct sWorldInstance {		// lives as long as the model is being drawn
	sInstance *instance;	// nil: has a matrix from outside
	gfx::Mesh *mesh;
	cVuMatrix world;
	bool mover, drawn, kept;	// kept: is drawn already
	sWorldInstance(sInstance *i, sResource *resource);
	~sWorldInstance();
};
