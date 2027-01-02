// fakersl/DrawImmediate.cpp : vertices that the game makes itself, in two and three dimensions. The same functions as game/DrawImmediate.cpp,
// but the vertices go to DrawScreenVertices and DrawWorldVertices (fakersl.h) and not into packets for the GS
#include "vumath.h"
#include "display.h"
#include "rsl.h"
#include "render.h"
#include "lights.h"
#include "fakersl.h"
#include "gameside.h"
#include "../extras/settings.h"
#if defined(REVCS_TRACE) && defined(__ARM_NEON)
#include <arm_neon.h>
#endif

static inline uint16 GetIndex(const uint16 *indices, uint32 i) { return indices ? indices[i] : i; }
void InitDisplay();	// 0x29CF80
extern uint8 StagePosition, StageUV;	// 0x24BC70, 0x24CB50
extern uint8 Stage3D, Stage3DEnd;	// 0x11B820, 0x11B8B0

int32 gHalfColours2D = 1;	// 0x3D71C0: the colours for the GS go to 128; CClouds::RenderBackground switches it off
static cVertex3D *gVertices3D = nil;	// 0x3D71D0
static uint32 gNumVertices3D = 0;	// 0x3D71D4
static cStageList *gStages3D = nil;	// 0x3D71D8
static cShader *gShader3D = nil;	// 0x3D71DC
static void *gFunctions3D[2] = { &Stage3D, (void*)-1 };	// 0x3D71E0
int32 gClipping2D = false;		// set by CParticle::Render for the smoke types: the GS cannot draw far outside of the picture. No limit here
int32 gFans2D = false;			// 0x3D71F0, set by CParticle::Render: draw two triangles as a fan
bool gRain3D = false;			// set by CWeather::RenderRainStreaks: what Draw3DIndexedPrimitive gets now is the rain
static sLinePoint gLine[2];		// 0x43DEC0

static void Init3D();

void
InitDrawVertBuffers()
{
	InitDisplay();
	Init3D();
	GetDisplayState();
}

static void
Init3D()	// 0x2B0C70
{
	gStages3D = new cStageList;
	gStages3D->Add(&Stage3D, &Stage3DEnd, 0, gFunctions3D, nil, nil);
	gStages3D->SetLit(true);
	gShader3D = new cShader(gStages3D);
	gShader3D->Begin();
	gShader3D->AddStage(&StagePosition);
	gShader3D->AddStage(&Stage3D);
	gShader3D->AddStage(&StageUV);
	gShader3D->End();
}

// Vertices that are waiting for the draw. Grows and stays
static sScreenVertex *gScreenVertices;
static uint32 gMaxScreenVertices;

static sScreenVertex *
GetScreenVertices(uint32 num)
{
	if(num > gMaxScreenVertices){
		delete[] gScreenVertices;
		gMaxScreenVertices = Max(num, (uint32)1024);
		gScreenVertices = new sScreenVertex[gMaxScreenVertices];
	}
	return gScreenVertices;
}

// ----- the layout of the screen displays. The game has two, for 4:3 and for 16:9: the one that is nearer to the window is used (WIDE_LAYOUT in platform.h).
// What is left of the difference: each group gets narrower or lower, keeps its form and stays at its corner of the picture (HudPlace), as SCREEN_SCALE_FROM_RIGHT
// of reVC does it. What reaches from edge to edge (fades, bars, the scope) stays
static bool gHudLayout;
static int32 gPlaceX, gPlaceY;	// -1, 0, 1: left, centre, right; top, centre, bottom
static bool gHudScaled;		// the group has the size that the player wants, SETTING_HUDSIZE. What lies over the whole picture has not: sights, what scripts draw, marks at points of the world

bool WideLayoutFits() { return PictureAspect() > 1.54f; }	// between 4:3 and 16:9

static bool
GetLayout(float *x, float *y)	// how much narrower and lower
{
	const float shape = !IsWideWanted() ? 1.0f : PictureAspect() / (WideLayoutFits() ? 16.0f / 9.0f : 4.0f / 3.0f);
	const float scale = gHudScaled ? HudScale() : 1.0f;
	*x = shape > 1.0f ? scale / shape : scale;
	*y = shape < 1.0f ? scale * shape : scale;
	return gHudLayout && (Abs(*x - 1.0f) > 0.005f || Abs(*y - 1.0f) > 0.005f);
}

static void
SetPlace(int32 x, int32 y, bool scaled)
{
	if(x == gPlaceX && y == gPlaceY && scaled == gHudScaled)
		return;
	if(gHudLayout)
		FlushTexts();	// those that wait belong to the group before
	gPlaceX = x;
	gPlaceY = y;
	gHudScaled = scaled;
}

void
HudPlace(int32 x, int32 y)	// where the next group belongs
{
	SetPlace(x, y, x || y);
}

void HudCentre() { SetPlace(0, 0, true); }	// texts in the middle

void
HudLayout(bool on)
{
	HudPlace(0, 0);
	on = on && (IsWideWanted() || GetSetting(SETTING_HUDSIZE) != HUDSIZE_AS_IT_IS);
	if(on != gHudLayout)
		FlushTexts();
	gHudLayout = on;
}

static float FromEdge(int32 place, float size) { return (place + 1) * 0.5f * size; }

// Where a point of the HUD at that place (480 x 272) is in the picture, 0 to 1
void
HudToPicture(int32 placeX, int32 placeY, float *x, float *y)
{
	float narrower, lower;
	const bool on = gHudLayout, scaled = gHudScaled;
	gHudLayout = gHudScaled = true;
	GetLayout(&narrower, &lower);
	gHudLayout = on;
	gHudScaled = scaled;
	const float fixedX = FromEdge(placeX, 1.0f), fixedY = FromEdge(placeY, 1.0f);
	*x = fixedX + (*x / 480.0f - fixedX) * narrower;
	*y = fixedY + (*y / 272.0f - fixedY) * lower;
}

// Texts in the middle that become larger: the side of their rectangle that reaches x on the screen all the same
float
HudMiddle(float x)
{
	const float scale = HudScale();
	return scale > 1.0f ? 240.0f + (x - 240.0f) / scale : x;
}

// The clipping of the texts and of the panels goes with them; a side that reaches from edge to edge clips nothing and stays
void
HudClip(float *left, float *top, float *width, float *height)
{
	float x, y;
	if(!GetLayout(&x, &y))
		return;
	// to whole pixels inwards: the mask of the radar must cover all of its map
	if(x != 1.0f && *width < FAKERSL_PICTURE_WIDTH - 2.0f){
		const float fixed = FromEdge(gPlaceX, FAKERSL_PICTURE_WIDTH), right = fixed + (*left + *width - fixed) * x;
		*left = __builtin_ceilf(fixed + (*left - fixed) * x);
		*width = right - *left;
	}
	if(y != 1.0f && *height < FAKERSL_PICTURE_HEIGHT - 2.0f){
		const float fixed = FromEdge(gPlaceY, FAKERSL_PICTURE_HEIGHT), bottom = fixed + (*top + *height - fixed) * y;
		*top = __builtin_ceilf(fixed + (*top - fixed) * y);
		*height = bottom - *top;
	}
}

static void
FitLayout(int32 primitive, sScreenVertex *v, uint32 num)
{
	float x, y;
	if(!GetLayout(&x, &y))
		return;
	const float fixedX = FromEdge(gPlaceX, FAKERSL_PICTURE_WIDTH), fixedY = FromEdge(gPlaceY, FAKERSL_PICTURE_HEIGHT);
	const uint32 step = primitive == PRIMTYPE_TRIANGLE ? num % 6 == 0 ? 6 : 3 : num;
	for(uint32 i = 0; i + step <= num; i += step, v += step){
		float left = v[0].x, right = left, top = v[0].y, bottom = top;
		for(uint32 k = 1; k < step; k++){
			left = Min(left, v[k].x); right = Max(right, v[k].x);
			top = Min(top, v[k].y); bottom = Max(bottom, v[k].y);
		}
		if((left <= 1.0f && right >= FAKERSL_PICTURE_WIDTH - 2.0f) || (top <= 1.0f && bottom >= FAKERSL_PICTURE_HEIGHT - 2.0f))
			continue;
		for(uint32 k = 0; k < step; k++){
			v[k].x = fixedX + (v[k].x - fixedX) * x;
			v[k].y = fixedY + (v[k].y - fixedY) * y;
		}
	}
}

// inPixels: x and y with the origin of the GS (XYOFFSET) already added. Otherwise the vertex lies half a pixel left and above, as the original has it
static void
GetOrigin2D(float *x, float *y, int32 context, int32 inPixels)
{
	const uint64 offset = GetGsState().context[context].xyoffset;
	const float offsetX = (float)(uint32)(offset & 0xFFFF) * (1.0f / 16.0f);
	const float offsetY = (float)(uint32)(offset >> 32 & 0xFFFF) * (1.0f / 16.0f);
	float scaleX, scaleY;	// half a pixel of those that are there
	const uint64 frame = GetGsState().context[context].frame;
	gfx::GetSurfaceScale(GetSurface((uint32)(frame & 0x1FF) << 11, 0, 0, false), &scaleX, &scaleY);
	*x = inPixels ? -offsetX : 2048 - 320 - 0.5f / scaleX - offsetX;
	*y = inPixels ? -offsetY : 2048 - 224 - 0.5f / scaleY - offsetY;
}

static void
AddVertices2D(int32 primitive, uint32 num, const cVertex2D *vertices, const uint16 *indices, int32 context, int32 inPixels)
{
	const bool textured = gGSDevice.m_textures[context] != nil;
	float originX, originY;
	GetOrigin2D(&originX, &originY, context, inPixels);
	sScreenVertex *out = GetScreenVertices(num);
	for(uint32 i = 0; i != num; i++, out++){
		const cVertex2D *v = &vertices[GetIndex(indices, i)];
		out->x = v->x + v->partX * (1.0f / 16.0f) + originX;
		out->y = v->y + v->partY * (1.0f / 16.0f) + originY;
		out->z = v->z;
		out->s = textured ? v->u * (1.0f / 32768.0f) : 0.0f;
		out->t = textured ? v->v * (1.0f / 32768.0f) : 0.0f;
		out->q = 1.0f;
		out->r = gHalfColours2D ? v->r >> 1 : v->r;
		out->g = gHalfColours2D ? v->g >> 1 : v->g;
		out->b = gHalfColours2D ? v->b >> 1 : v->b;
		out->a = v->a >> 1;
		out->fog = 255;
	}
	if(gHudLayout && !inPixels)
		FitLayout(primitive, gScreenVertices, num);
	DrawScreenVertices(context, primitive | PRIM_IIP | (textured ? PRIM_TME : 0) | PRIM_ABE, gScreenVertices, num, nil, 0);
}

// Quads of six indices or vertices each, the first four of them are the corners. For the original every one is a draw, and the state that all of them have was asked for
// again each time: with 570 particles (a few cars that ram each other) that was a tenth of all the work for a picture, and as much again when it was drawn
#if defined(REVCS_TRACE) && defined(__ARM_NEON)
// The four corners of one at once, with the same bits: all of it is exact, however it is rounded, but the sum with the origin, and that is made as before
static inline void
AddFan2D(gfx::ScreenVertex *out, const cVertex2D *corners, float originX, float originY, uint32x4_t textured, int8x16_t half)
{
	const uint32x4x4_t v = vld4q_u32((const uint32_t*)corners);	// u and v, the colour, x and y, z with the sixteenths of x and y
	const int32x4_t place = vreinterpretq_s32_u32(v.val[2]), sixteen = vdupq_n_s32(15), parts = vreinterpretq_s32_u32(vshrq_n_u32(v.val[3], 24));
	const float32x4_t x = vcvtq_n_f32_s32(vorrq_s32(vshrq_n_s32(vshlq_n_s32(place, 16), 12), vandq_s32(parts, sixteen)), 4);
	const float32x4_t y = vcvtq_n_f32_s32(vorrq_s32(vbicq_s32(vshrq_n_s32(place, 12), sixteen), vshrq_n_s32(parts, 4)), 4);
	const float32x4x2_t deep = vzipq_f32(vcvtq_f32_u32(vandq_u32(v.val[3], vdupq_n_u32(0xFFFFFF))), vdupq_n_f32(255.0f));
	const float32x4x2_t texture = vzipq_f32(vcvtq_n_f32_u32(vandq_u32(vandq_u32(v.val[0], vdupq_n_u32(0xFFFF)), textured), 15), vcvtq_n_f32_u32(vandq_u32(vshrq_n_u32(v.val[0], 16), textured), 15));
	const float32x4x2_t colour = vzipq_f32(vdupq_n_f32(1.0f), vreinterpretq_f32_u8(vshlq_u8(vreinterpretq_u8_u32(v.val[1]), half)));
	out[0].x = vgetq_lane_f32(x, 0) + originX; out[1].x = vgetq_lane_f32(x, 1) + originX; out[2].x = vgetq_lane_f32(x, 2) + originX; out[3].x = vgetq_lane_f32(x, 3) + originX;
	out[0].y = vgetq_lane_f32(y, 0) + originY; out[1].y = vgetq_lane_f32(y, 1) + originY; out[2].y = vgetq_lane_f32(y, 2) + originY; out[3].y = vgetq_lane_f32(y, 3) + originY;
	for(uint32 k = 0; k < 2; k++){
		vst1_f32(&out[2 * k].z, vget_low_f32(deep.val[k])); vst1_f32(&out[2 * k + 1].z, vget_high_f32(deep.val[k]));
		vst1_f32(&out[2 * k].s, vget_low_f32(texture.val[k])); vst1_f32(&out[2 * k + 1].s, vget_high_f32(texture.val[k]));
		vst1_f32(&out[2 * k].q, vget_low_f32(colour.val[k])); vst1_f32(&out[2 * k + 1].q, vget_high_f32(colour.val[k]));
	}
}

static inline bool
OneAfterTheOther(const uint16 *indices)	// these four
{
	uint32 a, b;
	memcpy(&a, indices, 4); memcpy(&b, indices + 2, 4);
	return b - a == 0x00020002 && (a >> 16) - (a & 0xFFFF) == 1;
}
#endif

static void
AddFans2D(uint32 num, const cVertex2D *vertices, const uint16 *indices)
{
	const bool textured = gGSDevice.m_textures[0] != nil;
	const uint32 half = gHalfColours2D ? 1 : 0;
	const float texture = textured ? 1.0f / 32768.0f : 0.0f;
	float originX, originY;
	GetOrigin2D(&originX, &originY, 0, false);
	gfx::ScreenVertex *out = GetFanVertices(num * 4);
#if defined(REVCS_TRACE) && defined(__ARM_NEON)
	const uint32x4_t all = vdupq_n_u32(textured ? 0xFFFFFFFF : 0);
	const int8x16_t down = vreinterpretq_s8_u32(vdupq_n_u32(half ? 0xFFFFFFFF : 0xFF000000));	// shifts to the left: -1 or 0
	#define ADD_FAN if(!indices || OneAfterTheOther(&indices[i])){ AddFan2D(out, &vertices[indices ? indices[i] : i], originX, originY, all, down); out += 4; continue; }
#else
	#define ADD_FAN
#endif
	for(uint32 i = 0; i != num * 6; i += 6){
		ADD_FAN
		for(uint32 k = 0; k != 4; k++, out++){
			const cVertex2D &v = vertices[GetIndex(indices, i + k)];
			out->x = v.x + v.partX * (1.0f / 16.0f) + originX;
			out->y = v.y + v.partY * (1.0f / 16.0f) + originY;
			out->z = v.z;
			out->fog = 255.0f;
			out->s = v.u * texture;
			out->t = v.v * texture;
			out->q = 1.0f;
			out->colour[0] = v.r >> half;
			out->colour[1] = v.g >> half;
			out->colour[2] = v.b >> half;
			out->colour[3] = v.a >> 1;
		}
	}
	#undef ADD_FAN
	DrawFanVertices(0, PRIM_IIP | (textured ? PRIM_TME : 0) | PRIM_ABE, num * 4);
}

// flags: 1 not drawn at all, 2 with indices
void
DrawVertices2D(uint32 type, uint32 flags, uint32 numVertices, uint16 *indices, cVertex2D *vertices, int32 context, int32 inPixels)	// 0x2B16D0
{
	int32 num = numVertices;
	FlushGSRegisters();
	if((flags & ~2) == 1 || num <= 0)
		return;
	int32 primitive;
	cVertex2D *v = vertices;
	switch(type){
	case 2: primitive = PRIMTYPE_LINESTRIP; break;
	case 3: primitive = PRIMTYPE_TRIANGLE; break;
	case 4: primitive = PRIMTYPE_TRISTRIP; break;
	case 5: primitive = PRIMTYPE_TRIFAN; break;
	default: return;	// the original stops the program here
	}
	if(type == 3 && (uint32)num % 6 == 0 && gFans2D){
		uint32 numQuads = (uint32)num / 6;
		if(!gHudLayout){
			AddFans2D(numQuads, v, indices);
			return;
		}
		for(uint32 i = 0; i != numQuads; i++){	// each at its place
			AddVertices2D(PRIMTYPE_TRIFAN, 4, v, indices, 0, false);
			if(indices)
				indices += 6;
			else
				v += 6;
		}
		return;
	}
	AddVertices2D(primitive, num, vertices, indices, context, inPixels);
}

static void
DrawVertices2D(uint32 type, uint32 flags, uint32 num, uint16 *indices, cVertex2D *vertices)	// 0x2B19E8
{
	DrawVertices2D(type, flags, num, indices, vertices, 0, false);
}

bool
Draw2DLine(cVertex2D *vertices, int32 numVertices, int32 vertex1, int32 vertex2)
{
	cVertex2D v[2];
	v[0] = vertices[vertex1];
	v[1] = vertices[vertex2];
	DrawVertices2D(2, 0, 2, nil, v);
	return true;
}

bool
Draw2DPrimitive(uint32 type, cVertex2D *vertices, int32 numVertices)
{
	DrawVertices2D(type, 0, numVertices, nil, vertices);
	return true;
}

bool
Draw2DIndexedPrimitive(uint32 type, cVertex2D *vertices, int32 numVertices, uint16 *indices, int32 numIndices)
{
	DrawVertices2D(type, 2, numIndices, indices, vertices);
	return true;
}

bool
Draw3DBegin(cVertex3D *vertices, uint32 numVertices, RslMatrix *matrix, uint32 flags)
{
	cVuMatrix world;
	gVertices3D = vertices;
	gNumVertices3D = numVertices;
	if(matrix){
		world.right.x = matrix->right.x;
		world.right.y = matrix->right.y;
		world.right.z = matrix->right.z;
		*(int32*)&world.right.w = 0;
		world.up.x = matrix->up.x;
		world.up.y = matrix->up.y;
		world.up.z = matrix->up.z;
		*(int32*)&world.up.w = 0;
		world.at.x = matrix->at.x;
		world.at.y = matrix->at.y;
		world.at.z = matrix->at.z;
		*(int32*)&world.at.w = 0;
		world.pos.x = matrix->pos.x;
		world.pos.y = matrix->pos.y;
		world.pos.z = matrix->pos.z;
		world.pos.w = 1.0f;
	}else
		world.SetIdentity();
	world.pos.x += gCurrentViewOffs.x;
	world.pos.y += gCurrentViewOffs.y;
	world.pos.z += gCurrentViewOffs.z;
	SetWorldMatrix2((CMatrix&)world);
	SetShader(gShader3D);
	SetClipping(true);
	SetVertexFormat(0xD);
	SetBatchMode(1);
	return true;
}

bool
Draw3DLine(int32 vertex1, int32 vertex2)
{
	sLinePoint points[2];
	points[0].x = gVertices3D[vertex1].x;
	points[0].y = gVertices3D[vertex1].y;
	points[0].z = gVertices3D[vertex1].z;
	points[0].u = 0.0f;
	points[0].v = 0.0f;
	*(uint32*)points[0].colour = (gVertices3D[vertex1].a << 24) + (gVertices3D[vertex1].b << 16) + (gVertices3D[vertex1].g << 8) + gVertices3D[vertex1].r;
	points[1].x = gVertices3D[vertex2].x;
	points[1].y = gVertices3D[vertex2].y;
	points[1].z = gVertices3D[vertex2].z;
	points[1].u = 1.0f;
	points[1].v = 1.0f;
	*(uint32*)points[1].colour = (gVertices3D[vertex2].a << 24) + (gVertices3D[vertex2].b << 16) + (gVertices3D[vertex2].g << 8) + gVertices3D[vertex2].r;
	BeginLines();
	DrawLine(0, PRIM_IIP, &points[0], &points[1]);
	EndLines();
	return true;
}

bool
Draw3DEnd()
{
	SetBatchMode(0);
	return true;
}

#define MAX_FLOAT 3.40282347e38f

// nil: the vertices one after the other. The original has texture coordinates in steps of 1 / 255
static void
DrawVertices3D(uint32 primitive, const uint16 *indices, uint32 num)
{
	static cVertex3D *vertices;
	static uint32 maxVertices;
	if(num == 0)
		return;
	if(num > maxVertices){
		delete[] vertices;
		maxVertices = Max(num, (uint32)1024);
		vertices = new cVertex3D[maxVertices];
	}
	for(uint32 i = 0; i < num; i++){
		vertices[i] = gVertices3D[GetIndex(indices, i)];
		vertices[i].u = (int32)(vertices[i].u * 255.0f) * (1.0f / 255.0f);
		vertices[i].v = (int32)(vertices[i].v * 255.0f) * (1.0f / 255.0f);
	}
	DrawWorldVertices((GetGsState().prim & ~7) | primitive | (gRain3D ? gfx::PRIM_SHEETS : 0), vertices, num, nil, 0);
}

// The box around the vertices of a draw; written out in both functions below in the original
static void
GetBox3D(RslV4 *box, const uint16 *indices, uint32 num)
{
	CVuVector &low = *(CVuVector*)&box[0], &high = *(CVuVector*)&box[1];
	low = CVuVector(MAX_FLOAT, MAX_FLOAT, MAX_FLOAT, 0.0f);
	high = CVuVector(-MAX_FLOAT, -MAX_FLOAT, -MAX_FLOAT, 0.0f);
#if defined(REVCS_TRACE) && defined(__ARM_NEON)	// a call of Min and one of Max for every vertex were 2% of a busy tick
	float32x4_t least = vld1q_f32(&low.x), most = vld1q_f32(&high.x);
	for(uint32 i = 0; i < num; i++){
		const float32x4_t pos = vld1q_f32(&gVertices3D[GetIndex(indices, i)].x);	// and its u, which nobody looks at
		least = vminq_f32(pos, least);	// not vcltq_f32 and vbslq_f32: without -ffast-math GCC makes four comparisons of that, one after the other
		most = vmaxq_f32(pos, most);
	}
	vst1q_f32(&low.x, vsetq_lane_f32(0.0f, least, 3));
	vst1q_f32(&high.x, vsetq_lane_f32(0.0f, most, 3));
#else
	CVuVector pos;
	pos.w = 0.0f;
	for(uint32 i = 0; i < num; i++){
		const cVertex3D &v = gVertices3D[GetIndex(indices, i)];
		pos.x = v.x;
		pos.y = v.y;
		pos.z = v.z;
		low = Min(pos, low);
		high = Max(pos, high);
	}
#endif
}

bool
Draw3DIndexedPrimitive(uint32 type, uint16 *indices, int32 numIndices)
{
	RslV4 box[2];
	uint32 num = numIndices;
	GetBox3D(box, indices, num);
	int32 visible = TestBound(box, true);
	if(visible == 0)
		return true;
	if(visible == 1)
		SetClipping(false);
	else
		SetClipping(true);
	if(type == 4){
		DrawVertices3D(PRIMTYPE_TRISTRIP, indices, num);
		return true;
	}
	if(type == 3){
		DrawVertices3D(PRIMTYPE_TRIANGLE, indices, num / 3 * 3);
		return true;
	}
	if(type == 2){
		BeginLines();
		uint32 numLines = num - 1;
		for(uint32 l = 0; l != numLines; l++){
			cVertex3D v[2];
			v[0] = gVertices3D[indices[0]];
			v[1] = gVertices3D[indices[1]];
			indices++;
			gLine[0].x = v[0].x;
			gLine[0].y = v[0].y;
			gLine[0].z = v[0].z;
			gLine[1].x = v[1].x;
			gLine[1].y = v[1].y;
			gLine[1].z = v[1].z;
			*(uint32*)gLine[1].colour = *(uint32*)gLine[0].colour = *(uint32*)&v[0].r;
			DrawLine(0, PRIM_IIP | PRIM_ABE, &gLine[0], &gLine[1]);
		}
		EndLines();
		return true;
	}
	return false;
}

bool
Draw3DPrimitive(uint32 type)
{
	RslV4 box[2];
	GetBox3D(box, nil, gNumVertices3D);
	int32 visible = TestBound(box, true);
	if(visible == 0)
		return true;
	if(visible == 1)
		SetClipping(false);
	else
		SetClipping(true);
	if(type == 4){
		DrawVertices3D(PRIMTYPE_TRISTRIP, nil, gNumVertices3D);
		return true;
	}
	if(type == 3){
		DrawVertices3D(PRIMTYPE_TRIANGLE, nil, gNumVertices3D / 3 * 3);
		return true;
	}
	return false;
}
