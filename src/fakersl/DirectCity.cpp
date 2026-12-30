#ifdef REVCS_TRACE
// The normal-rate renderer submits meshes directly. Gather only opaque strips of
// still instances in a single world-stream pass. Original mesh arguments remain
// available for every singleton, including when no page was prepared.
#include "vumath.h"
#include "rsl.h"
#include "replay.h"
#include "../skel/phase.h"
#include <math.h>
#include <string.h>
#include <vector>

bool gDirectCityModel;
struct sDirectConstants { float rows[gfx::CITY_ROWS][4]; };
struct sCityRect { float low[2], high[2]; };
struct sDirectPart {
	gfx::State state;
	gfx::Constants constants;
	gfx::Mesh *mesh;
	uint32 stages, part;
	gfx::Range range;
	const uint16 *indices;
	uint32 base;
	int32 next = -1;

	sDirectPart(const gfx::State &s, const gfx::Constants &c, gfx::Mesh *m, uint32 bits, uint32 strip)
		: state(s), constants(c), mesh(m), stages(bits), part(strip), range{}, indices(nil), base(0) {}
};
struct sDirectGroup {
	int32 look, page, first, last;
	sDirectConstants uniforms;
	sCityRect rect;
	uint32 folds, firstIndex, count;
	bool boundsReady;
};
static std::vector<sDirectPart> gDirectParts;
static std::vector<sDirectGroup> gDirectGroups;
static sView gDirectView;
static unsigned gDirectUploads;
enum { MAX_DIRECT_PARTS = 256, MAX_DIRECT_UPLOADS = 8 };

void DirectCityStartTick() { gDirectUploads = 0; }

void SetDirectCityModel(bool enabled)
{
	if(gDirectCityModel && !enabled) FlushDirectCity();
	gDirectCityModel = enabled;
}

// Project an interval that encloses the entire strip. Crossing the camera plane
// gives an unbounded box, so nothing can move across that strip.
static sCityRect
CityScreenBounds(const gfx::Range &r, const gfx::Constants &c)
{
	sCityRect rect = { { -HUGE_VALF, -HUGE_VALF }, { HUGE_VALF, HUGE_VALF } };
	float centre[3], half[3];
	for(int i = 0; i < 3; i++){
		centre[i] = (r.low[i] + r.high[i]) * 0.5f * c.positionScale[i] + c.positionOffset[i];
		half[i] = (r.high[i] - r.low[i]) * 0.5f * fabsf(c.positionScale[i]);
	}
	const float *m = c.toScreen;
	float low[4], high[4];
	for(int i = 0; i < 4; i++){
		const float mid = m[i]*centre[0] + m[4+i]*centre[1] + m[8+i]*centre[2] + m[12+i];
		const float span = fabsf(m[i])*half[0] + fabsf(m[4+i])*half[1] + fabsf(m[8+i])*half[2];
		low[i] = mid - span; high[i] = mid + span;
	}
	if(low[3] <= 0.001f) return rect;
	for(int i = 0; i < 2; i++){
		rect.low[i] = low[i] / (low[i] < 0 ? low[3] : high[3]) - 2.0f;
		rect.high[i] = high[i] / (high[i] > 0 ? low[3] : high[3]) + 2.0f;
	}
	return rect;
}

static bool
CityRectsDisjoint(const sCityRect &a, const sCityRect &b)
{
	for(int i = 0; i < 2; i++)
		if(a.high[i] < b.low[i] || b.high[i] < a.low[i]) return true;
	return false;
}

static const sCityRect &
GroupBounds(sDirectGroup &group)
{
	if(group.boundsReady) return group.rect;
	const sDirectPart &first = gDirectParts[group.first];
	group.rect = CityScreenBounds(first.range, first.constants);
	for(int32 i = first.next; i >= 0; i = gDirectParts[i].next){
		const sDirectPart &p = gDirectParts[i];
		const sCityRect rect = CityScreenBounds(p.range, p.constants);
		for(int j = 0; j < 2; j++){
			group.rect.low[j] = Min(group.rect.low[j], rect.low[j]);
			group.rect.high[j] = Max(group.rect.high[j], rect.high[j]);
		}
	}
	group.boundsReady = true;
	return group.rect;
}

static int32
DirectCityGroup(int32 look, int32 page, const sDirectConstants &uniforms, const gfx::Range &range, const gfx::Constants &c)
{
	// Project boxes only when a matching strip would cross another group.
	// Adjacent joins and unique looks never need screen-space division.
	const int32 last = (int32)gDirectGroups.size() - 1;
	for(int32 i = last; i >= 0 && last - i < 8; i--){
		const sDirectGroup &g = gDirectGroups[i];
		if(g.look < 0) break; // original mesh submission is a strict ordering barrier
		if(g.look != look || g.page != page || memcmp(&g.uniforms, &uniforms, sizeof(uniforms))) continue;
		if(i == last) return i;
		const sCityRect rect = CityScreenBounds(range, c);
		for(int32 j = last; j > i; j--)
			if(!CityRectsDisjoint(GroupBounds(gDirectGroups[j]), rect)) return -1;
		return i;
	}
	return -1;
}

void FlushDirectCity()
{
	if(gDirectParts.empty()) return;
	REVCS_PHASE(DirectCityFlush);
	uint32 count = 0;
	for(const sDirectGroup &g : gDirectGroups)
		if(g.folds) count += g.count;
	cVuMatrix camera;
	if(count){
		uint16 *indices = gfx::ReserveDirectWorldIndices(count);
		if(!indices){
			// The bounded GPU index arena is full. Preserve the complete original
			// sequence and let DrawMesh do its usual adjacent-strip batching.
			for(const sDirectPart &p : gDirectParts)
				gfx::DrawMesh(p.state, p.stages, p.constants, p.mesh, p.part);
			gDirectUploads = MAX_DIRECT_UPLOADS;
			gDirectParts.clear(); gDirectGroups.clear();
			return;
		}
		uint16 *out = indices;
		for(sDirectGroup &g : gDirectGroups){
			if(!g.folds) continue;
			g.firstIndex = out - indices;
			for(int32 i = g.first; i >= 0; i = gDirectParts[i].next){
				const sDirectPart &p = gDirectParts[i];
				out = RebaseCityIndices(out, p.indices, p.range.numIndices, p.base);
			}
		}
		gDirectUploads++;
		GetScreenMatrix(&camera, gDirectView);
	}
	for(size_t k = 0; k < gDirectGroups.size(); k++){
		const sDirectGroup &g = gDirectGroups[k];
		if(!g.folds){
			for(int32 i = g.first; i >= 0; i = gDirectParts[i].next){
				const sDirectPart &p = gDirectParts[i];
				gfx::DrawMesh(p.state, p.stages, p.constants, p.mesh, p.part);
			}
			continue;
		}
		float origin[3], matrix[16];
		gfx::Mesh *page = CityPage(g.page, origin);
		memcpy(matrix, &camera.right.x, sizeof(matrix));
		for(int i = 0; i < 4; i++)
			matrix[12+i] += matrix[i]*(origin[0]+gDirectView.offset.x) +
				matrix[4+i]*(origin[1]+gDirectView.offset.y) + matrix[8+i]*(origin[2]+gDirectView.offset.z);
		// matrix lives on the stack; pointer identity cannot cache this upload.
		gfx::InvalidateCityUniforms();
		gfx::DrawLookOfPage(g.look, matrix, g.uniforms.rows, page, g.firstIndex, g.count);
		revcs::trace::hits[revcs::trace::CityMerge] += g.folds;
	}
	gDirectParts.clear();
	gDirectGroups.clear();
}

static bool
QueueDirectCity(const gfx::State &state, uint32 stages, const gfx::Constants &c, gfx::Mesh *mesh, uint32 part)
{
	if(stages & ~(uint32)gfx::STAGE_COLOUR || state.target == nil || state.textureSurface ||
	   (state.test & (1u << 14)) || ((state.prim & 0x10) && ((state.tex0 >> 35) & 3))) return false;
	const float scale = 2.0f / 65535.0f, offset = scale * 32768.0f - 1.0f;
	for(int i = 0; i < 3; i++)
		if(c.positionScale[i] != scale || c.positionOffset[i] != offset) return false;
	gfx::State solid = state;
	const gfx::Range r = gfx::GetRange(&solid, stages, c, mesh, part);
	if(!r.numIndices) return true;
	if(!r.solid || r.layer || ((solid.test & 1) && ((solid.test >> 1) & 7) != 1)) return false;
	const int look = gfx::CityCommand(solid, stages, c, mesh, part, r.full);
	if(!gfx::IsSingleOpaqueCityLook(look)) return false;
	sView view;
	memset((void*)&view, 0, sizeof(view));
	GetView(&view);
	sCityPlace at;
	if(!CityFindDirectPlace(&at, mesh, GetWorldMatrix(), view.offset)) return false;
	if(!gDirectParts.empty() && (gDirectParts.front().state.target != state.target ||
	   memcmp((void*)&view, (void*)&gDirectView, sizeof(view)))) FlushDirectCity();
	if(gDirectUploads >= MAX_DIRECT_UPLOADS) return false;
	if(gDirectParts.empty()) gDirectView = view;
	sDirectConstants uniforms;
	gfx::GetLookConstants(uniforms.rows, state, c);
	int32 group = DirectCityGroup(look, at.page, uniforms, r, c);
	const int32 index = gDirectParts.size();
	if(group < 0){
		sDirectGroup g = {look, at.page, index, index, uniforms, {}, 0, 0, r.numIndices, false};
		gDirectGroups.push_back(g);
	}else{
		sDirectGroup &g = gDirectGroups[group];
		sDirectPart &previous = gDirectParts[g.last];
		// Native DrawMesh already combines consecutive adjacent ranges on the
		// same model. Count only joins beyond what that submission can do.
		if(g.last != index - 1 || previous.mesh != mesh || previous.base != at.first ||
		   previous.range.firstIndex + previous.range.numIndices != r.firstIndex) g.folds++;
		previous.next = index;
		g.last = index;
		g.count += r.numIndices;
		g.boundsReady = false;
	}
	gDirectParts.emplace_back(state, c, mesh, stages, part);
	sDirectPart &p = gDirectParts.back();
	p.range = r;
	p.indices = at.indices + r.firstIndex;
	p.base = at.first;
	return true;
}

void DrawDirectCityStrip(gfx::Mesh *mesh, uint32 part, bool allowMerge)
{
	if(gDirectParts.size() >= MAX_DIRECT_PARTS) FlushDirectCity();
	if(gDirectUploads >= MAX_DIRECT_UPLOADS){ DrawMeshPart(mesh, part); return; }
	const sShaderStages stages = GetShaderStages(GetCurrentShader());
	if(allowMerge && !stages.environment){
		gfx::Constants c;
		FillConstants(&c, stages);
		const gfx::State state = MakeGfxState(0, GetPrimitiveBits(0));
		const uint32 bits = stages.bits & ~(gfx::STAGE_REFLECTION | gfx::STAGE_FADE);
		if(QueueDirectCity(state, bits, c, mesh, part)) return;
		// Keep unsupported draws as barriers, so one upload covers the entire
		// packet. Skin data and reflection passes have caller-owned state.
		if(!(bits & gfx::STAGE_SKIN) && !gDirectParts.empty() && gDirectParts.front().state.target == state.target){
			const int32 index = gDirectParts.size();
			sDirectGroup barrier = {-1, -1, index, index};
			gDirectParts.emplace_back(state, c, mesh, bits, part);
			gDirectGroups.push_back(barrier);
		}else{
			FlushDirectCity();
			gfx::DrawMesh(state, bits, c, mesh, part);
		}
		return;
	}
	FlushDirectCity();
	DrawMeshPart(mesh, part);
}
#endif
