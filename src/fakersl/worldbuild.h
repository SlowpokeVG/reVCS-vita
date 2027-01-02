// worldbuild.h : a model of the world worked out from its data on the disc, up to the point where the card gets it. Nothing here belongs to a thread: WorldModels.cpp does it when
// something is drawn that was not ready, and has it done in the background while the sector waits in its buffer
#pragma once
#include "worldstream.h"
#include "../rw/mesh.h"
#include <vector>

struct sBuiltModel {
	gfx::MeshData disc;			// one that stays as it is on the disc: vertices and indices
	std::vector<gfx::PlainVertex> vertices;	// the others
	std::vector<uint16> indices;
	std::vector<gfx::Part> parts;		// one for each strip
	std::vector<gfx::PartBounds> bounds;
	std::vector<uint8> layers;		// see FindLayers, empty: not asked for
	bool plain, hasDecal, hasLayers;
	int32 badStrip;				// -1: none
};
// What the work needs in between. It keeps its memory; every thread has its own
struct sBuildSpace {
	std::vector<gfx::MeshData> strips;
	std::vector<uint32> firstVertex, group, order;
	std::vector<gfx::PlainVertex> vertices, joined;
	std::vector<uint16> indices, left, to;
	std::vector<int32> table;
	std::vector<int16> boxes;		// FindLayers
	std::vector<const int16*> corners;
	std::vector<float> normals;
	std::vector<uint16> lists;
};
// plain: a vertex has the texture coordinates of the picture, equal ones are one, and strips that look the same lie together. layers: also look for them
void BuildModel(sBuiltModel *out, const sModelData *model, bool plain, bool layers, sBuildSpace *space);
gfx::Mesh *MakeBuiltMesh(const sBuiltModel &built);	// for the card; nil: nothing in it

// Which parts lie on one that is drawn before them, at the same depth (lines on a road)? With the same depth the later one wins, so these cannot be drawn in another order.
// layers gets 1 for each of them, 0 for the others. false: there are none
bool FindLayers(std::vector<uint8> *layers, const gfx::Part *parts, uint32 num, const gfx::PlainVertex *vertices, const uint16 *indices, uint32 numIndices, sBuildSpace *space);
sBuildSpace *GameBuildSpace();	// of the thread of the game
