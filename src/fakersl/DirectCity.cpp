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
struct sDirectRange { const uint16 *indices; uint32 num, base; };
struct sCityRect { float low[2], high[2]; };
struct sDirectPart {
	gfx::State state;
	gfx::Constants constants;
	gfx::Mesh *mesh;
	uint32 stages, part, firstIndex;
	sDirectRange item;
	int32 next;
};
struct sDirectGroup {
	int32 look, page, first, last;
	sDirectConstants uniforms;
	sCityRect rect;
	uint32 folds, firstIndex, count;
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

static int32
DirectCityGroup(int32 look, int32 page, const sDirectConstants &uniforms, const sCityRect &rect)
{
	// A later strip may cross only groups whose pixels it cannot touch. Compare
	// full uniform bytes. Position rows are identical for every accepted strip.
	const int32 last = (int32)gDirectGroups.size() - 1;
	for(int32 i = last; i >= 0 && last - i < 8; i--){
		const sDirectGroup &g = gDirectGroups[i];
		if(g.look < 0) break; // original mesh submission is a strict ordering barrier
		if(g.look == look && g.page == page && memcmp(&g.uniforms, &uniforms, sizeof(uniforms)) == 0)
			return i;
		if(!CityRectsDisjoint(g.rect, rect)) break;
	}
	return -1;
}

void FlushDirectCity()
{
	if(gDirectParts.empty()) return;
	REVCS_PHASE(DirectCityFlush);
	static std::vector<uint16> indices;
	indices.clear();
	for(size_t k = 0; k < gDirectGroups.size(); k++){
		sDirectGroup &g = gDirectGroups[k];
		if(!g.folds) continue;
		g.firstIndex = indices.size();
		indices.resize(indices.size() + g.count);
		uint16 *out = &indices[g.firstIndex];
		for(int32 i = g.first; i >= 0; i = gDirectParts[i].next){
			const sDirectRange &s = gDirectParts[i].item;
			out = RebaseCityIndices(out, s.indices, s.num, s.base);
		}
	}
	cVuMatrix camera;
	if(!indices.empty()){
		if(!gfx::SetDirectWorldIndices(&indices[0], indices.size())){
			// The bounded GPU index arena is full. Preserve the complete original
			// sequence and let DrawMesh do its usual adjacent-strip batching.
			for(const sDirectPart &p : gDirectParts)
				gfx::DrawMesh(p.state, p.stages, p.constants, p.mesh, p.part);
			gDirectUploads = MAX_DIRECT_UPLOADS;
			gDirectParts.clear(); gDirectGroups.clear();
			return;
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
	const int look = gfx::MakeLook(solid, stages, c, mesh, r.full);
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
	const sCityRect rect = CityScreenBounds(r, c);
	int32 group = DirectCityGroup(look, at.page, uniforms, rect);
	const int32 index = gDirectParts.size();
	sDirectPart p = {state, c, mesh, stages, part, r.firstIndex, {at.indices + r.firstIndex, r.numIndices, at.first}, -1};
	if(group < 0){
		sDirectGroup g = {look, at.page, index, index, uniforms, rect, 0, 0, r.numIndices};
		gDirectGroups.push_back(g);
	}else{
		sDirectGroup &g = gDirectGroups[group];
		sDirectPart &previous = gDirectParts[g.last];
		// Native DrawMesh already combines consecutive adjacent ranges on the
		// same model. Count only joins beyond what that submission can do.
		if(g.last != index - 1 || previous.mesh != mesh || previous.item.base != at.first ||
		   previous.firstIndex + previous.item.num != r.firstIndex) g.folds++;
		previous.next = index;
		g.last = index;
		g.count += r.numIndices;
		for(int i = 0; i < 2; i++){
			g.rect.low[i] = Min(g.rect.low[i], rect.low[i]);
			g.rect.high[i] = Max(g.rect.high[i], rect.high[i]);
		}
	}
	gDirectParts.push_back(p);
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
			sDirectPart p = {state, c, mesh, bits, part};
			p.next = -1;
			sDirectGroup barrier = {-1, -1, index, index};
			gDirectParts.push_back(p);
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
