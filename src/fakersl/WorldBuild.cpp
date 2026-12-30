// WorldBuild.cpp : see worldbuild.h. Only arithmetic: no object of the game or of librw is touched, and nothing is written outside of the arguments
#include "rsllib.h"
#include "worldbuild.h"
#include <algorithm>
#include <math.h>
#include <string.h>
#if defined(__vita__) && defined(REVCS_TRACE)
#include <arm_neon.h>
#define EIGHT_AT_A_TIME
#endif

sBuildSpace *GameBuildSpace() { static sBuildSpace space; return &space; }

// The strips repeat vertices, those of the same strip as well (a batch of the VU1 starts with the last two of the one before), and are tied together with triangles without area.
// The card would work out all of them. From space->vertices, space->indices to out
static void
JoinVertices(sBuiltModel *out, sBuildSpace *space)
{
	const std::vector<gfx::PlainVertex> &vertices = space->vertices;
	const std::vector<uint16> &indices = space->indices;
	std::vector<gfx::Part> &parts = out->parts;
	enum { WORDS = sizeof(gfx::PlainVertex) / 4 };
	const uint32 num = vertices.size();
	uint32 size = 1;
	while(size < num * 2)
		size *= 2;
	space->table.assign(size, -1);
	space->to.resize(num);
	space->joined.resize(num);
	space->left.resize(indices.size());
	int32 *const table = &space->table[0];
	uint16 *const to = &space->to[0], *const left = &space->left[0];
	gfx::PlainVertex *const all = &space->joined[0];
	uint32 numAll = 0, numLeft = 0;
	for(uint32 i = 0; i < num; i++){
		uint32 words[WORDS], h = 0;
		memcpy(words, &vertices[i], sizeof(words));
		for(uint32 k = 0; k < WORDS; k++)
			h = (h ^ words[k]) * 0x9E3779B1, h ^= h >> 15;
		uint32 at = h & (size - 1);
		for(; table[at] >= 0; at = (at + 1) & (size - 1)){
			uint32 other[WORDS], different = 0;
			memcpy(other, &all[table[at]], sizeof(other));
			for(uint32 k = 0; k < WORDS; k++)
				different |= other[k] ^ words[k];
			if(different == 0)
				break;
		}
		if(table[at] < 0){
			table[at] = numAll;
			all[numAll++] = vertices[i];
		}
		to[i] = table[at];
	}
	std::vector<uint32> &order = space->order;	// the parts do not lie in their own order
	order.resize(parts.size());
	for(uint32 i = 0; i < order.size(); i++)
		order[i] = i;
	std::sort(order.begin(), order.end(), [&](uint32 a, uint32 b){ return parts[a].firstIndex != parts[b].firstIndex ? parts[a].firstIndex < parts[b].firstIndex : a < b; });
	for(uint32 n = 0; n < order.size(); n++){
		gfx::Part &part = parts[order[n]];
		const uint32 first = numLeft;
		for(uint32 k = part.firstIndex; k < part.firstIndex + part.numIndices; k += 3){
			const uint16 a = to[indices[k]], b = to[indices[k + 1]], c = to[indices[k + 2]];
			const int16 *p = all[a].v.position, *q = all[b].v.position, *r = all[c].v.position;
			if(memcmp(p, q, 6) == 0 || memcmp(q, r, 6) == 0 || memcmp(p, r, 6) == 0)
				continue;
			left[numLeft++] = a; left[numLeft++] = b; left[numLeft++] = c;
		}
		part.firstIndex = first;
		part.numIndices = numLeft - first;
	}
	out->vertices.assign(all, all + numAll);
	out->indices.assign(left, left + numLeft);
}

void
BuildModel(sBuiltModel *out, const sModelData *model, bool plain, bool layers, sBuildSpace *space)
{
	const sModelStrip *strip = model->strips;
	const uint8 *data = (const uint8*)strip + model->stripsSize;
	const int32 num = model->numStrips;
	std::vector<gfx::Part> &parts = out->parts;
	std::vector<uint32> &firstVertex = space->firstVertex, &group = space->group, &order = space->order;
	out->plain = plain; out->hasDecal = out->hasLayers = false; out->badStrip = -1;
	out->disc.vertices.clear(); out->disc.indices.clear(); out->vertices.clear(); out->indices.clear(); out->bounds.clear(); out->layers.clear();
	parts.assign(num, gfx::Part());
	if((int32)space->strips.size() < num)
		space->strips.resize(num);
	firstVertex.assign(num, 0); group.assign(num, 0); order.resize(num);
	std::vector<gfx::MeshData> &strips = space->strips;
	uint32 numVertices = 0, numIndices = 0;
	for(int32 i = 0; i < num; data += strip[i].size, i++){
		order[i] = i;
		if(!gfx::DecodeStrip(data, strip[i].size, &strips[i]) || !strips[i].skinVertices.empty()){
			out->badStrip = i;
			strips[i].vertices.clear();
			strips[i].indices.clear();
		}
		uint32 least = 255;
		for(uint32 j = 0; j < strips[i].vertices.size(); j++)
			least = Min(least, (uint32)strips[i].vertices[j].colour[3]);
		group[i] = strip[i].texture == 0xFFFF ? 0 : strip[i].texture * 4 + 1 + strip[i].decal * 2 + (least >= 128);
		out->hasDecal |= strip[i].decal != 0;
		numVertices += strips[i].vertices.size();
		numIndices += strips[i].indices.size();
	}
	if(plain)	// strips that look the same lie together, so they can be one draw (Replay.cpp)
		std::sort(order.begin(), order.end(), [&](uint32 a, uint32 b){ return group[a] != group[b] ? group[a] < group[b] : a < b; });
	std::vector<uint16> &indices = plain ? space->indices : out->disc.indices;
	if(plain) space->vertices.resize(numVertices);
	else out->disc.vertices.resize(numVertices);
	indices.resize(numIndices);
	numVertices = numIndices = 0;
	for(int32 k = 0; k < num; k++){
		const int32 i = order[k];
		const std::vector<gfx::MeshVertex> &from = strips[i].vertices;
		gfx::Part &part = parts[i];
		part.firstIndex = numIndices;
		part.numIndices = 0;
		part.material = nil;
		part.group = plain ? group[i] : 0;
		const uint32 first = firstVertex[i] = numVertices;
		if(first + from.size() > 0xFFFF)
			continue;
		if(!plain)
			std::copy(from.begin(), from.end(), out->disc.vertices.begin() + first);
		else{	// each strip has its own scale of the texture coordinates: multiplied here, so the strips with one texture are one draw
			cTextureMatrix m;
			m.Set(HalfToFloat(strip[i].uvScale[0]) * 2.0f, 0.0f, HalfToFloat(strip[i].uvScale[1]) * 2.0f, 0.0f);
			const float *row = (const float*)m.m;
			for(uint32 j = 0; j < from.size(); j++){
				gfx::PlainVertex &v = space->vertices[first + j];
				const float s = from[j].uv[0] / 255.0f, t = from[j].uv[1] / 255.0f;
				v.v = from[j];
				v.uv[0] = row[0] * s + row[4] * t + row[8];
				v.uv[1] = row[1] * s + row[5] * t + row[9];
			}
		}
		numVertices += from.size();
		for(uint32 j = 0; j < strips[i].indices.size(); j++)
			indices[numIndices + j] = strips[i].indices[j] + first;
		numIndices += part.numIndices = strips[i].indices.size();
	}
	indices.resize(numIndices);
	if(plain) space->vertices.resize(numVertices);
	else out->disc.vertices.resize(numVertices);
	if(numIndices == 0 || !plain)
		return;
	JoinVertices(out, space);
	if(out->indices.empty())
		return;
	out->bounds.resize(num);
	gfx::FindBounds(&out->bounds[0], &out->vertices[0], &out->indices[0], &parts[0], num);
	if(layers)
		out->hasLayers = FindLayers(&out->layers, &parts[0], num, &out->vertices[0], &out->indices[0], out->indices.size(), space);
}

gfx::Mesh *
MakeBuiltMesh(const sBuiltModel &b)
{
	if(!b.plain)
		return b.disc.indices.empty() ? nil : gfx::CreateMesh(&b.disc.vertices[0], b.disc.vertices.size(), &b.disc.indices[0], b.disc.indices.size(), &b.parts[0], b.parts.size());
	return b.indices.empty() ? nil : gfx::CreateMesh(&b.vertices[0], b.vertices.size(), &b.indices[0], b.indices.size(), &b.parts[0], b.parts.size(), &b.bounds[0]);
}

// ----- parts that lie on others
struct sBounds { int32 low[3], high[3]; };
static const sBounds NOTHING = { { 32767, 32767, 32767 }, { -32768, -32768, -32768 } };
struct sBoxes { int16 *side[6]; };	// of triangles, one array for each side (low x, y, z, high x, y, z), so that eight are compared at a time

static bool
IsApart(const sBounds &a, const sBounds &b)
{
	for(int32 i = 0; i < 3; i++)
		if(a.low[i] > b.high[i] + 1 || b.low[i] > a.high[i] + 1)
			return true;
	return false;
}

static void
AddBox(sBounds *b, const sBoxes &boxes, uint32 i)
{
	for(int32 k = 0; k < 3; k++){
		b->low[k] = Min(b->low[k], (int32)boxes.side[k][i]);
		b->high[k] = Max(b->high[k], (int32)boxes.side[3 + k][i]);
	}
}

// The numbers of those of the boxes first, first + 1 .. that are not apart from b. All arrays have room for seven more
static uint32
FindTouching(uint16 *out, const sBoxes &boxes, uint32 first, uint32 num, const sBounds &b)
{
	uint32 n = 0;
#ifdef EIGHT_AT_A_TIME
	const int16x8_t lowX = vdupq_n_s16(Max(b.low[0] - 1, -32768)), lowY = vdupq_n_s16(Max(b.low[1] - 1, -32768)), lowZ = vdupq_n_s16(Max(b.low[2] - 1, -32768));
	const int16x8_t highX = vdupq_n_s16(Min(b.high[0] + 1, 32767)), highY = vdupq_n_s16(Min(b.high[1] + 1, 32767)), highZ = vdupq_n_s16(Min(b.high[2] + 1, 32767));
	for(uint32 k = first; k < first + num; k += 8){
		uint16x8_t touching = vandq_u16(vcleq_s16(vld1q_s16(boxes.side[0] + k), highX), vcgeq_s16(vld1q_s16(boxes.side[3] + k), lowX));
		touching = vandq_u16(touching, vandq_u16(vcleq_s16(vld1q_s16(boxes.side[1] + k), highY), vcgeq_s16(vld1q_s16(boxes.side[4] + k), lowY)));
		touching = vandq_u16(touching, vandq_u16(vcleq_s16(vld1q_s16(boxes.side[2] + k), highZ), vcgeq_s16(vld1q_s16(boxes.side[5] + k), lowZ)));
		const uint32x2_t bytes = vreinterpret_u32_u8(vand_u8(vmovn_u16(touching), vdup_n_u8(1)));
		for(uint32 four = vget_lane_u32(bytes, 0); four; four &= four - 1)
			out[n++] = k + (__builtin_ctz(four) >> 3);
		for(uint32 four = vget_lane_u32(bytes, 1); four; four &= four - 1)
			out[n++] = k + 4 + (__builtin_ctz(four) >> 3);
	}
	while(n && out[n - 1] >= first + num)
		n--;
#else
	for(uint32 k = first; k < first + num; k++)
		if(boxes.side[0][k] <= b.high[0] + 1 && boxes.side[1][k] <= b.high[1] + 1 && boxes.side[2][k] <= b.high[2] + 1 &&
		   b.low[0] <= boxes.side[3][k] + 1 && b.low[1] <= boxes.side[4][k] + 1 && b.low[2] <= boxes.side[5][k] + 1)
			out[n++] = k;
#endif
	return n;
}

// Do two triangles lie in the same plane and cover each other, more than an edge? normal: of a, and its length; that is negative when it is not known yet
static bool
IsOnTriangle(const int16 *const *a, float *n, const int16 *const *b)
{
	if(n[3] < 0.0f){
		float e[2][3];
		for(int32 i = 0; i < 3; i++){ e[0][i] = a[1][i] - a[0][i]; e[1][i] = a[2][i] - a[0][i]; }
		for(int32 i = 0; i < 3; i++) n[i] = e[0][(i + 1) % 3] * e[1][(i + 2) % 3] - e[0][(i + 2) % 3] * e[1][(i + 1) % 3];
		n[3] = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
	}
	if(n[3] == 0.0f)
		return false;
	for(int32 k = 0; k < 3; k++)
		if(fabsf(n[0] * (b[k][0] - a[0][0]) + n[1] * (b[k][1] - a[0][1]) + n[2] * (b[k][2] - a[0][2])) > 3.0f * n[3])
			return false;
	const int32 drop = fabsf(n[0]) > fabsf(n[1]) ? (fabsf(n[0]) > fabsf(n[2]) ? 0 : 2) : fabsf(n[1]) > fabsf(n[2]) ? 1 : 2, x = (drop + 1) % 3, y = (drop + 2) % 3;
	for(int32 turn = 0; turn < 2; turn++){
		const int16 *const *p = turn ? b : a, *const *q = turn ? a : b;
		for(int32 k = 0; k < 3; k++){	// an edge with everything of the other one outside?
			const int16 *from = p[k], *to = p[(k + 1) % 3], *third = p[(k + 2) % 3];
			const float dx = to[x] - from[x], dy = to[y] - from[y], limit = 2.0f * sqrtf(dx * dx + dy * dy);
			const float inside = dx * (third[y] - from[y]) - dy * (third[x] - from[x]) < 0.0f ? -1.0f : 1.0f;
			int32 outside = 0;
			for(int32 m = 0; m < 3; m++)
				outside += (dx * (q[m][y] - from[y]) - dy * (q[m][x] - from[x])) * inside <= limit;
			if(outside == 3)
				return false;
		}
	}
	return true;
}

bool
FindLayers(std::vector<uint8> *layers, const gfx::Part *parts, uint32 num, const gfx::PlainVertex *vertices, const uint16 *indices, uint32 numIndices, sBuildSpace *space)
{
	const uint32 numTriangles = numIndices / 3, room = (numTriangles + 15) & ~7;
	layers->assign(num, 0);
	if(num < 2 || numTriangles < 2)
		return false;
	space->boxes.resize(room * 12);
	space->corners.resize(numTriangles * 3);
	space->normals.resize(numTriangles * 4);
	space->lists.resize(room * 3);
	sBoxes each, beside;	// all triangles, and those of a part that are near another one
	for(uint32 i = 0; i < 6; i++){ each.side[i] = &space->boxes[i * room]; beside.side[i] = &space->boxes[(6 + i) * room]; }
	uint16 *const upper = &space->lists[0], *const lower = upper + room, *const touching = lower + room;
	const int16 **const corners = &space->corners[0];
	float *const normals = &space->normals[0];
	std::vector<sBounds> all(num);
	for(uint32 i = 0; i < num; i++){
		all[i] = NOTHING;
		for(uint32 t = parts[i].firstIndex / 3; t < (parts[i].firstIndex + parts[i].numIndices) / 3; t++){
			const int16 **c = corners + t * 3;
			for(int32 k = 0; k < 3; k++)
				c[k] = vertices[indices[t * 3 + k]].v.position;
			for(int32 k = 0; k < 3; k++){
				each.side[k][t] = Min(Min(c[0][k], c[1][k]), c[2][k]);
				each.side[3 + k][t] = Max(Max(c[0][k], c[1][k]), c[2][k]);
			}
			normals[t * 4 + 3] = -1.0f;
			AddBox(&all[i], each, t);
		}
	}
	bool found = false;
	for(uint32 j = 1; j < num; j++){
		const gfx::Part &p = parts[j];
		bool layer = false;
		for(uint32 i = 0; i < j && !layer; i++){
			const gfx::Part &q = parts[i];
			if(q.numIndices == 0 || p.numIndices == 0 || (p.group && p.group == q.group) || IsApart(all[i], all[j]))
				continue;
			const uint32 numUpper = FindTouching(upper, each, p.firstIndex / 3, p.numIndices / 3, all[i]);	// of both parts only what is near the other one
			if(numUpper == 0)
				continue;
			sBounds b = NOTHING;
			for(uint32 t = 0; t < numUpper; t++)
				AddBox(&b, each, upper[t]);
			const uint32 numLower = FindTouching(lower, each, q.firstIndex / 3, q.numIndices / 3, b);
			const bool turned = numUpper > numLower;	// those of the shorter list one by one against the longer one
			const uint16 *const one = turned ? lower : upper, *const many = turned ? upper : lower;
			const uint32 numOne = turned ? numLower : numUpper, numMany = turned ? numUpper : numLower;
			if(numOne == 0)
				continue;
			for(int32 k = 0; k < 6; k++)
				for(uint32 u = 0; u < numMany; u++)
					beside.side[k][u] = each.side[k][many[u]];
			for(uint32 t = 0; t < numOne && !layer; t++){
				b = NOTHING;
				AddBox(&b, each, one[t]);
				const uint32 n = FindTouching(touching, beside, 0, numMany, b);
				for(uint32 u = 0; u < n && !layer; u++){
					const uint32 up = turned ? many[touching[u]] : one[t], down = turned ? one[t] : many[touching[u]];
					layer = IsOnTriangle(corners + down * 3, normals + down * 4, corners + up * 3);
				}
			}
		}
		(*layers)[j] = layer;
		found |= layer;
	}
	return found;
}
