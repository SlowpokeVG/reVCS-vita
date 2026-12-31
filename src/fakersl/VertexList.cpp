// VertexList.cpp : the water (WaterBlock.cpp): vertices that stay in the memory of the game and change there, drawn at several places.
// Only strips with positions, texture coordinates and perhaps normals, all as floats. The original makes chains for the DMA controller that name the
// streams; here a vertex list remembers them, and what is in them goes to the card when the first instance is drawn
#include "matrix.h"
#include "stages.h"
#include "vertexlist.h"
#include "draw.h"
#include "replay.h"
#include <vector>
#if defined(__vita__) && defined(REVCS_TRACE)
#include "trace_marks.h"
#endif

struct sPart { const CVuVector *positions, *normals, *uvs; uint32 numVertices; };	// cVertexList::m_buffer; there is one part

void *MainMemoryAllocate(uint32 size);

cVertexList::cVertexList(uint32 numParts, void *buffer)
{
	m_numParts = numParts;
	m_parts = nil;
	m_buffer = buffer;
}

uint32 cVertexList::GetNumParts() { return m_numParts; }
void *cVertexList::GetPart(uint32) { return m_buffer; }

cVertexList *
CreateVertexList(tVertexStreams *streams, uint32 numVertices, int32 format, cVertexFormat *)
{
	// the heap of the game stays as full as in the original, because the streaming works with what is left: its chains, the list and the table of the chains.
	// A chain has 94 or 106 vertices (what fits into the vector unit with and without normals) and repeats two
	const uint32 most = format & 2 ? 94 : 106, numChains = numVertices <= most ? 1 : (numVertices - 3) / (most - 2) + 1;
	const uint32 numTags = 9 + (format & 1) + (format >> 1 & 1) + (format >> 2 & 1);
	MainMemoryAllocate(numTags * numChains * 16);
	MainMemoryAllocate(12);
	MainMemoryAllocate(4 * numChains);

	sPart *part = new sPart;
	part->positions = (const CVuVector*)streams->positions;
	part->normals = format & 2 ? (const CVuVector*)streams->normals : nil;
	part->uvs = (const CVuVector*)streams->uvs;
	part->numVertices = numVertices;
	return new cVertexList(1, part);
}

void cMatrixState::Init() {}

void
cMatrixState::SetModelMatrix(CMatrix &matrix)
{
	for(uint32 i = 0; i < 16; i++)
		m_matrix[i] = ((float*)&matrix)[i];
}

static gfx::Mesh *gMesh;	// of the part that is set
static const sPart *gPendingPart;	// an offscreen grid needs no upload
static const sPart *gJoinedPart;	// or this one: drawn at all of its places at once, in world space (short shaders, without reflection)
static std::vector<gfx::WaterVertex> gJoinedVertices;	// as many as there ever were
static uint32 gNumJoined;

#if defined(__vita__) && defined(REVCS_TRACE)
static gfx::Mesh *gStreamed;
#endif

static void
FinishMesh(gfx::Mesh *mesh)
{
	if(!mesh) return;
#if defined(__vita__) && defined(REVCS_TRACE)
	if(mesh == gStreamed){
		if(!IsRecording()) gfx::FlushWaterMesh(mesh);	// else it is not drawn yet
		gStreamed = nil;
		return;
	}
#endif
	LaterDestroyMesh(mesh);
}

static gfx::Mesh *
UploadWater(const gfx::WaterVertex *vertices, uint32 count, uint32 stripSize)
{
#if defined(__vita__) && defined(REVCS_TRACE)
	// A recorded tick is drawn before the next one is recorded, so its mesh
	// is written again no sooner than in the direct mode.
	if(revcs::trace::enabled(revcs::trace::WaterMeshes)){
		gStreamed = gfx::TryStreamWater(vertices, count, stripSize);
		if(gStreamed) return gStreamed;
	}
#endif
	return gfx::CreateWaterStrips(vertices, count, stripSize);
}

static gfx::Mesh *
MakeMesh(const sPart *part)
{
	static std::vector<gfx::WaterVertex> vertices;
	vertices.resize(part->numVertices);
	for(uint32 i = 0; i < part->numVertices; i++){
		gfx::WaterVertex &v = vertices[i];
		v.position[0] = part->positions[i].x; v.position[1] = part->positions[i].y; v.position[2] = part->positions[i].z;
		v.uv[0] = part->uvs[i].x; v.uv[1] = part->uvs[i].y;
		if(part->normals){
			v.normal[0] = part->normals[i].x; v.normal[1] = part->normals[i].y; v.normal[2] = part->normals[i].z;
		}else
			v.normal[0] = v.normal[1] = v.normal[2] = 0.0f;
	}
	return UploadWater(vertices.data(), part->numVertices, part->numVertices);
}

static void
DrawJoinedParts()
{
	if(gJoinedPart && gNumJoined){
		gfx::Mesh *mesh = UploadWater(gJoinedVertices.data(), gNumJoined, gJoinedPart->numVertices);
		cVuMatrix world;	// not CMatrix::SetUnity: that leaves the 4th number of each row as it was, and all 16 are used
		world.SetIdentity();
		SetWorldMatrix2((CMatrix&)world);
		DrawMeshPart(mesh, 0);
		FinishMesh(mesh);
		gNumJoined = 0;
	}
}

void BeginParts() {}

void
SetPart(void *part)
{
	DrawJoinedParts();
	FinishMesh(gMesh);
	gMesh = nil;
	gPendingPart = nil;
	gJoinedPart = nil;
	if(((sPart*)part)->numVertices <= 2)
		return;
	if(gfx::IsSimple() && ((sPart*)part)->normals == nil)
		gJoinedPart = (sPart*)part;
	else
		gPendingPart = (sPart*)part;
}

// Nearly always a tile is only moved. The sum of the four products is the same as one addition then, but for the sign of a zero: that comes out as in the sum if what is added is not a zero with a sign
static bool
OnlyMoves(const float *matrix)
{
	uint32 m[16];
	memcpy(m, matrix, sizeof(m));
	const uint32 one = 0x3F800000, minusZero = 0x80000000;
	return ((m[0] ^ one) | m[1] | m[2] | m[4] | (m[5] ^ one) | m[6] | m[8] | m[9] | (m[10] ^ one)) == 0 && m[12] != minusZero && m[13] != minusZero && m[14] != minusZero;
}

void
DrawPart(cMatrixState *matrix)
{
	if(gJoinedPart){
		const float *m = matrix->m_matrix;
		const uint32 num = gJoinedPart->numVertices;
		if(gNumJoined + num > 0xFFFF)
			DrawJoinedParts();
		if(gNumJoined + num > gJoinedVertices.size())
			gJoinedVertices.resize(2 * (gNumJoined + num));
		gfx::WaterVertex *v = &gJoinedVertices[gNumJoined];
		gNumJoined += num;
		const CVuVector *p = gJoinedPart->positions, *uv = gJoinedPart->uvs;
		if(OnlyMoves(m))
			for(uint32 i = 0; i < num; i++, v++, p++, uv++){
				v->position[0] = p->x + m[12]; v->position[1] = p->y + m[13]; v->position[2] = p->z + m[14];
				v->uv[0] = uv->x; v->uv[1] = uv->y;
				v->normal[0] = v->normal[1] = v->normal[2] = 0.0f;
			}
		else
			for(uint32 i = 0; i < num; i++, v++, p++, uv++){
				for(uint32 k = 0; k < 3; k++)
					v->position[k] = m[k] * p->x + m[4 + k] * p->y + m[8 + k] * p->z + m[12 + k];
				v->uv[0] = uv->x; v->uv[1] = uv->y;
				v->normal[0] = v->normal[1] = v->normal[2] = 0.0f;
			}
		return;
	}
	if(gPendingPart){
		gMesh = MakeMesh(gPendingPart);
		gPendingPart = nil;
	}
	if(gMesh == nil)
		return;
	SetWorldMatrix2(*(CMatrix*)matrix->m_matrix);
	DrawMeshPart(gMesh, 0);
}

void
EndParts()
{
	DrawJoinedParts();
	gJoinedPart = nil;
	gPendingPart = nil;
	FinishMesh(gMesh);
	gMesh = nil;
}
