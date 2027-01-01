#include "camera.h"
#include "render.h"
#include "rgba.h"
#include "particle.h"
#include "entityext.h"

float CSprite::m_f2DNearScreenZ;
float CSprite::m_f2DFarScreenZ;
float CSprite::m_fRecipNearClipPlane;
int32 CSprite::m_bFlushSpriteBufferSwitchZTest = 0;

// The sprites share the vertex buffer of the three-dimensional drawing: four vertices and six indices for each.
#define SPRITEBUFFERSIZE 96
#define SpriteBufferVerts ((cVertex2D*)TempVertexBuffer)
static int32 nSpriteBufferIndex = 0;
static cVertex2D verts[6];

// The colour in the two functions with a whole number of pixels has no alignment, unlike RslRGBA and CRGBA. Name ours.
struct SpriteColour { uint8 r, g, b, a; };

// two triangles of the quad. A function: the compiler reloads nSpriteBufferIndex after these stores.
inline void
SetQuadIndices(uint16 *indices, uint16 first)
{
	indices[0] = first + 0;
	indices[1] = first + 1;
	indices[2] = first + 2;
	indices[3] = first + 3;
	indices[4] = first + 0;
	indices[5] = first + 2;
}

// Buffers of the commands for the GS. Names ours.
#include "display.h"
extern int32 gFans2D;	// 3d71f0, DrawImmediate.cpp: the particles are being drawn

float
CalcScreenZ(float z)
{
	return RslCalcScreenZ(z) >> 4;
}

bool
CSprite::CalcScreenCoors(const CVector &in, CVector *out, float *outw, float *outh, bool farclip)
{
	float w;
	RslCameraProjectPoint(in.x + gCurrentViewOffs.x, in.y + gCurrentViewOffs.y, in.z + gCurrentViewOffs.z, &out->x, &out->y, &out->z, &w);
	if(out->z < CDraw::GetNearClipZ()) return false;
	if(out->z >= CDraw::GetFarClipZ() && farclip) return false;
	REPLAY(ReplayProjected(&in.x, &out->x);)
	float recip = 1.0f / out->z;
	*outh = recip * SCREEN_HEIGHT;
	*outw = *outh * (SCREEN_WIDTH / SCREEN_HEIGHT) / CDraw::GetAspectRatio();
	return true;
}

float
CSprite::CalcHorizonCoors()
{
	CVector p, unused, out;	// one vector more on the stack than used
	float w;
	p.y = TheCamera.GetPosition().y + TheCamera.CamFrontYNorm * 3000.0f;
	p.x = TheCamera.GetPosition().x + TheCamera.CamFrontXNorm * 3000.0f;
	p.z = 0.0f;
	CalcScreenCoors(p, &out, &w, &w, false);
	return out.y + 7.0f;
}

#ifdef LCS_LIBRW
// The sparks and the fire of an explosion: each of the sprites has one of two textures, in turn, and each change was a draw for the game, for its recording and for the card, more than a hundred
// of them when a few cars burn. Light adds up to the same in any order, so the buffer may hold several textures, and when it is emptied there is one draw for each
struct sTurn { RslRaster *raster; int32 first, num; };	// the sprites from number first on have it
static sTurn gTurns[SPRITEBUFFERSIZE + 1];
static int32 gNumTurns;	// 0: all of them have the texture that is set

bool
CSprite::TurnTo(RslRaster *from, RslRaster *to)
{
	if(nSpriteBufferIndex == 0 || !ReplaySortsLight()) return false;
	if(gNumTurns == 0){
		gTurns[0].raster = from; gTurns[0].first = 0;
		gNumTurns = 1;
	}
	if(gTurns[gNumTurns - 1].first < nSpriteBufferIndex) gTurns[gNumTurns++].first = nSpriteBufferIndex;
	gTurns[gNumTurns - 1].raster = to;
	return true;
}

static void
EndTurns()
{
	if(gNumTurns) RslRenderStateSet(rslRENDERSTATETEXTURERASTER, (void*)gTurns[gNumTurns - 1].raster);	// who asked for the turns has set none
	gNumTurns = 0;
}

static void
DrawTurns()
{
	static uint16 indices[SPRITEBUFFERSIZE * 6];
	uint8 which[SPRITEBUFFERSIZE];
	for(int32 i = 0; i < gNumTurns; i++) gTurns[i].num = (i + 1 < gNumTurns ? gTurns[i + 1].first : nSpriteBufferIndex) - gTurns[i].first;
	for(int32 i = 0; i < gNumTurns; i++){
		RslRaster *const raster = gTurns[i].raster;
		int32 num = 0;
		for(int32 k = i; k < gNumTurns; k++){
			sTurn &turn = gTurns[k];
			if(turn.raster != raster) continue;
			for(; turn.num > 0; turn.num--){
				SetQuadIndices(&indices[num * 6], turn.first * 4);
				which[num++] = turn.first++;
			}
		}
		if(num == 0) continue;	// was drawn with one before
		RslRenderStateSet(rslRENDERSTATETEXTURERASTER, (void*)raster);
		ReplayFlushSome(which, num);
		Draw2DIndexedPrimitive(rslPRIMTYPETRILIST, SpriteBufferVerts, nSpriteBufferIndex * 4, indices, num * 6);
	}
	EndTurns();
}
#endif

void
CSprite::FlushSpriteBuffer()
{
	if(gFans2D && gDisplayList.GetFree() < 0x64000){
		REPLAY(EndTurns();)
		nSpriteBufferIndex = 0;
		return;
	}
	if(nSpriteBufferIndex > 0){
		REPLAY(ReplayFlush(nSpriteBufferIndex);)
		if(m_bFlushSpriteBufferSwitchZTest){
			RslRenderStateSet(rslRENDERSTATEZTESTENABLE, (void*)false);
			REPLAY(if(gNumTurns) DrawTurns(); else)
			Draw2DIndexedPrimitive(rslPRIMTYPETRILIST, SpriteBufferVerts, nSpriteBufferIndex * 4, TempBufferRenderIndexList, nSpriteBufferIndex * 6);
			RslRenderStateSet(rslRENDERSTATEZTESTENABLE, (void*)true);
		}else
			REPLAY(if(gNumTurns) DrawTurns(); else)
			Draw2DIndexedPrimitive(rslPRIMTYPETRILIST, SpriteBufferVerts, nSpriteBufferIndex * 4, TempBufferRenderIndexList, nSpriteBufferIndex * 6);
		nSpriteBufferIndex = 0;
	}
}

void
CSprite::InitSpriteBuffer()
{
	m_f2DNearScreenZ = GetNearScreenZ();
	m_f2DFarScreenZ = 1.0f;
}

void
CSprite::InitSpriteBuffer2D()
{
	m_fRecipNearClipPlane = 1.0f / RslCameraGetNearClipPlane(Scene.camera);
	InitSpriteBuffer();
}

void
CSprite::RenderBufferedOneXLUSprite(float x, float y, float z, float w, float h, uint8 r, uint8 g, uint8 b, int16 intens, float recipz, uint8 a)
{
	m_bFlushSpriteBufferSwitchZTest = 0;
#ifdef LCS_LIBRW
	if(gReplaying && cVertex2D::fine){	// nothing is cut off: two places on each axis, and the rest is the same for the four corners. The same vertices as below
		const int32 left = cVertex2D::Sixteenths(x - w), right = cVertex2D::Sixteenths(x + w), top = cVertex2D::Sixteenths(y - h), bottom = cVertex2D::Sixteenths(y + h);
		const uint32 colour = (uint32)(r * intens >> 8 & 0xFF) | (uint32)(g * intens >> 8 & 0xFF) << 8 | (uint32)(b * intens >> 8 & 0xFF) << 16 | (uint32)a << 24;
		const uint32 depth = RslCalcScreenZ(z) >> 4 & 0xFFFFFF;
		const uint32 low = (uint32)(left >> 4) & 0xFFFF, high = (uint32)(right >> 4) & 0xFFFF, up = (uint32)(top >> 4) << 16, down = (uint32)(bottom >> 4) << 16;
		const uint32 lowPart = depth | (uint32)(left & 15) << 24, highPart = depth | (uint32)(right & 15) << 24, upPart = (uint32)(top & 15) << 28, downPart = (uint32)(bottom & 15) << 28;
		const uint32 corners[16] = {	// u and v, colour, x and y, z with the sixteenths
			0x00000000, colour, low | up, lowPart | upPart,
			0x80000000, colour, low | down, lowPart | downPart,
			0x80008000, colour, high | down, highPart | downPart,
			0x00008000, colour, high | up, highPart | upPart };
		typedef char isPacked[sizeof(cVertex2D) == 16 ? 1 : -1];
		memcpy((void*)&SpriteBufferVerts[nSpriteBufferIndex * 4], corners, sizeof(corners));
		SetQuadIndices(&TempBufferRenderIndexList[nSpriteBufferIndex * 6], nSpriteBufferIndex * 4);
		ReplaySprite(x, y, nSpriteBufferIndex);
		if(++nSpriteBufferIndex >= SPRITEBUFFERSIZE)
			FlushSpriteBuffer();
		return;
	}
#endif
	float xs[4];
	float ys[4];
	float us[4];
	float vs[4];

	xs[0] = x - w;
	xs[1] = x - w;
	xs[2] = x + w;
	xs[3] = x + w;

	ys[0] = y - h;
	ys[1] = y + h;
	ys[2] = y + h;
	ys[3] = y - h;

	us[0] = 0.0f;	vs[0] = 0.0f;
	us[1] = 0.0f;	vs[1] = 1.0f;
	us[2] = 1.0f;	vs[2] = 1.0f;
	us[3] = 1.0f;	vs[3] = 0.0f;

	// clip
	REPLAY(if(!gReplaying))
	for(int32 i = 0; i < 4; i++){
		if(xs[i] < 0.0f){
			us[i] = xs[i] / w * -0.5f;
			xs[i] = 0.0f;
		}
		if(xs[i] > SCREEN_WIDTH){
			us[i] = 1.0f - (xs[i] - SCREEN_WIDTH) * 0.5f / w;
			xs[i] = SCREEN_WIDTH;
		}
		if(ys[i] < 0.0f){
			vs[i] = ys[i] / h * -0.5f;
			ys[i] = 0.0f;
		}
		if(ys[i] > SCREEN_HEIGHT){
			vs[i] = 1.0f - (ys[i] - SCREEN_HEIGHT) * 0.5f / h;
			ys[i] = SCREEN_HEIGHT;
		}
	}

	cVertex2D *verts = &SpriteBufferVerts[nSpriteBufferIndex * 4];
	verts[0].SetX(xs[0]);
	verts[1].SetX(xs[1]);
	verts[2].SetX(xs[2]);
	verts[3].SetX(xs[3]);
	verts[0].SetY(ys[0]);
	verts[1].SetY(ys[1]);
	verts[2].SetY(ys[2]);
	verts[3].SetY(ys[3]);
	int32 screenz = CalcScreenZ(z);
	RslRGBA colour;
	colour.r = r * intens >> 8;
	colour.g = g * intens >> 8;
	colour.b = b * intens >> 8;
	colour.a = a;
	for(int32 i = 0; i < 4; i++){
		verts[i].SetZ(screenz);
		verts[i].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	}
	verts[0].SetU(us[0]);
	verts[0].SetV(vs[0]);
	verts[1].SetU(us[1]);
	verts[1].SetV(vs[1]);
	verts[2].SetU(us[2]);
	verts[2].SetV(vs[2]);
	verts[3].SetU(us[3]);
	verts[3].SetV(vs[3]);
	SetQuadIndices(&TempBufferRenderIndexList[nSpriteBufferIndex * 6], nSpriteBufferIndex * 4);
	REPLAY(ReplaySprite(x, y, nSpriteBufferIndex);)
	nSpriteBufferIndex++;
	if(nSpriteBufferIndex >= SPRITEBUFFERSIZE)
		FlushSpriteBuffer();
}

#ifdef LCS_LIBRW
const float FARTHEST_GROUND = 200.0f, NEAREST_GROUND = 0.5f;	// no light is so far away, no road so close

int32 CSprite::DepthBefore(float distance, float room) { return (int32)CalcScreenZ(Max(distance - room, NEAREST_GROUND)); }

// How much the direction through a place on the screen goes down or up, for a way of one unit forward: one + perX * x + perY * y
static struct { float one, perX, perY, height; } gGround;

void
CSprite::LookAtGround()
{
	const CVector forward = TheCamera.GetForward(), right = TheCamera.GetRight(), up = TheCamera.GetUp(), at = TheCamera.GetPosition() + forward * 10.0f;
	const CVector points[3] = { at, at + right, at + up };
	float x[3], y[3], z, w;
	for(int32 i = 0; i < 3; i++)
		RslCameraProjectPoint(points[i].x + gCurrentViewOffs.x, points[i].y + gCurrentViewOffs.y, points[i].z + gCurrentViewOffs.z, &x[i], &y[i], &z, &w);
	gGround.perX = right.z / ((x[1] - x[0]) * 10.0f);
	gGround.perY = up.z / ((y[2] - y[0]) * 10.0f);
	gGround.one = forward.z - gGround.perX * x[0] - gGround.perY * y[0];
	gGround.height = TheCamera.GetPosition().z;
}

void
CSprite::RenderBufferedOnGround(float ground, float rise, float distance, float x, float y, float w, float h, uint8 r, uint8 g, uint8 b)
{
	m_bFlushSpriteBufferSwitchZTest = 0;
	// 1 / distance of a flat ground goes evenly over the screen, and so does the depth. A little higher, for a kerb and for a road that is not quite flat
	const float above = Max(gGround.height - ground, 0.1f), room = above - Min(0.25f, above * 0.5f);
	rise = Min(rise, room * 0.8f / Max(distance, 1.0f));	// not above the camera
	const float factor = -1.0f / (room - rise * distance);
	const float perX = gGround.perX * factor, perY = gGround.perY * factor, one = (gGround.one + rise) * factor;
	const float left = x - w, right = x + w;
	float top = y - h, bottom = y + h;
	// Without the part above the horizon and that in front of the glass: the depth has no numbers for them
	const float least = one + Min(perX * left, perX * right), most = one + Max(perX * left, perX * right);
	if(perY > 1e-6f){
		top = Max(top, (1.0f / FARTHEST_GROUND - least) / perY);
		bottom = Min(bottom, (1.0f / NEAREST_GROUND - most) / perY);
	}else if(least + perY * bottom < 1.0f / FARTHEST_GROUND || most + perY * top > 1.0f / NEAREST_GROUND)	// the camera looks straight down or lies on its side
		return;
	if(top >= bottom) return;
	const float xs[4] = { left, left, right, right }, ys[4] = { top, bottom, bottom, top };
	cVertex2D *verts = &SpriteBufferVerts[nSpriteBufferIndex * 4];
	for(int32 i = 0; i < 4; i++){
		verts[i].SetX(xs[i]);
		verts[i].SetY(ys[i]);
		verts[i].SetZ((int32)CalcScreenZ(1.0f / (one + perX * xs[i] + perY * ys[i])));
		verts[i].SetRGBA(r * 255 >> 8, g * 255 >> 8, b * 255 >> 8, 255);	// as there with an intensity of 255
		verts[i].SetU(i < 2 ? 0.0f : 1.0f);
		verts[i].SetV((ys[i] - (y - h)) / (2.0f * h));
	}
	SetQuadIndices(&TempBufferRenderIndexList[nSpriteBufferIndex * 6], nSpriteBufferIndex * 4);
	ReplaySprite(x, y, nSpriteBufferIndex);
	if(++nSpriteBufferIndex >= SPRITEBUFFERSIZE)
		FlushSpriteBuffer();
}
#endif

void
CSprite::RenderOneXLUSprite(float x, float y, float z, float w, float h, uint8 r, uint8 g, uint8 b, int16 intens, float recipz, uint8 a)
{
	float xs[4];
	float ys[4];
	float us[4];
	float vs[4];
	int32 i;

	xs[0] = x - w;
	xs[1] = x - w;
	xs[2] = x + w;
	xs[3] = x + w;

	ys[0] = y - h;
	ys[1] = y + h;
	ys[2] = y + h;
	ys[3] = y - h;

	us[0] = 0.0f;	vs[0] = 0.0f;
	us[1] = 0.0f;	vs[1] = 1.0f;
	us[2] = 1.0f;	vs[2] = 1.0f;
	us[3] = 1.0f;	vs[3] = 0.0f;

	// clip
	REPLAY(if(!gReplaying))
	for(i = 0; i < 4; i++){
		if(xs[i] < 0.0f){
			us[i] = xs[i] / w * -0.5f;
			xs[i] = 0.0f;
		}
		if(xs[i] > SCREEN_WIDTH){
			us[i] = 1.0f - (xs[i] - SCREEN_WIDTH) * 0.5f / w;
			xs[i] = SCREEN_WIDTH;
		}
		if(ys[i] < 0.0f){
			vs[i] = ys[i] / h * -0.5f;
			ys[i] = 0.0f;
		}
		if(ys[i] > SCREEN_HEIGHT){
			vs[i] = 1.0f - (ys[i] - SCREEN_HEIGHT) * 0.5f / h;
			ys[i] = SCREEN_HEIGHT;
		}
	}

	verts[0].SetX(xs[0]);
	verts[1].SetX(xs[1]);
	verts[2].SetX(xs[2]);
	verts[3].SetX(xs[3]);
	verts[0].SetY(ys[0]);
	verts[1].SetY(ys[1]);
	verts[2].SetY(ys[2]);
	verts[3].SetY(ys[3]);
	int32 screenz = CalcScreenZ(z);
	RslRGBA colour;
	colour.r = r * intens >> 8;
	colour.g = g * intens >> 8;
	colour.b = b * intens >> 8;
	colour.a = a;
	verts[0].SetZ(screenz);
	verts[1].SetZ(screenz);
	verts[2].SetZ(screenz);
	verts[3].SetZ(screenz);
	verts[0].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	verts[1].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	verts[2].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	verts[3].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	verts[0].SetU(us[0]);
	verts[0].SetV(vs[0]);
	verts[1].SetU(us[1]);
	verts[1].SetV(vs[1]);
	verts[2].SetU(us[2]);
	verts[2].SetV(vs[2]);
	verts[3].SetU(us[3]);
	verts[3].SetV(vs[3]);
	REPLAY(ReplaySprite(x, y, -1);)
	Draw2DPrimitive(rslPRIMTYPETRIFAN, verts, 4);
}

void
CSprite::RenderBufferedOneXLUSprite_Rotate_Aspect(float x, float y, float z, float w, float h, uint8 r, uint8 g, uint8 b, int16 intens, float recipz, float rotation, uint8 a)
{
	m_bFlushSpriteBufferSwitchZTest = 0;
	float s = Sin(rotation);
	float c = Cos(rotation);

	float xs[4];
	float ys[4];
	float us[4];
	float vs[4];
	int32 i;

	xs[0] = x + w * (-c - s);
	xs[1] = x + w * (-c + s);
	xs[2] = x + w * (+c + s);
	xs[3] = x + w * (+c - s);

	ys[0] = y + h * (-c + s);
	ys[1] = y + h * (+c + s);
	ys[2] = y + h * (+c - s);
	ys[3] = y + h * (-c - s);

	us[0] = 0.0f;	vs[0] = 0.0f;
	us[1] = 0.0f;	vs[1] = 1.0f;
	us[2] = 1.0f;	vs[2] = 1.0f;
	us[3] = 1.0f;	vs[3] = 0.0f;

	// no clipping, just culling
	REPLAY(if(!gReplaying){)
	if(xs[0] < 0.0f && xs[1] < 0.0f && xs[2] < 0.0f && xs[3] < 0.0f) return;
	if(ys[0] < 0.0f && ys[1] < 0.0f && ys[2] < 0.0f && ys[3] < 0.0f) return;
	if(xs[0] > SCREEN_WIDTH && xs[1] > SCREEN_WIDTH && xs[2] > SCREEN_WIDTH && xs[3] > SCREEN_WIDTH) return;
	if(ys[0] > SCREEN_HEIGHT && ys[1] > SCREEN_HEIGHT && ys[2] > SCREEN_HEIGHT && ys[3] > SCREEN_HEIGHT) return;
	REPLAY(})

	cVertex2D *verts = &SpriteBufferVerts[nSpriteBufferIndex * 4];
	verts[0].SetX(xs[0]);
	verts[1].SetX(xs[1]);
	verts[2].SetX(xs[2]);
	verts[3].SetX(xs[3]);
	verts[0].SetY(ys[0]);
	verts[1].SetY(ys[1]);
	verts[2].SetY(ys[2]);
	verts[3].SetY(ys[3]);
	int32 screenz = CalcScreenZ(z);
	RslRGBA colour;
	colour.r = r * intens >> 8;
	colour.g = g * intens >> 8;
	colour.b = b * intens >> 8;
	colour.a = a;
	for(i = 0; i < 4; i++){
		verts[i].SetZ(screenz);
		verts[i].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	}
	verts[0].SetU(us[0]);
	verts[0].SetV(vs[0]);
	verts[1].SetU(us[1]);
	verts[1].SetV(vs[1]);
	verts[2].SetU(us[2]);
	verts[2].SetV(vs[2]);
	verts[3].SetU(us[3]);
	verts[3].SetV(vs[3]);
	SetQuadIndices(&TempBufferRenderIndexList[nSpriteBufferIndex * 6], nSpriteBufferIndex * 4);
	REPLAY(ReplaySprite(x, y, nSpriteBufferIndex);)
	nSpriteBufferIndex++;
	if(nSpriteBufferIndex >= SPRITEBUFFERSIZE)
		FlushSpriteBuffer();
}

void
CSprite::RenderOneXLUSprite_Rotate_Aspect(float x, float y, float z, float w, float h, uint8 r, uint8 g, uint8 b, int16 intens, float recipz, float rotation, uint8 a, bool close)
{
	// fade out when too near
	float fadeEnd = close ? 1.2f : 2.3f;
	float fadeStart = close ? 0.2f : 1.3f;
	if(z < fadeEnd){
		if(z < fadeStart)
			return;
		int32 f = (z - fadeStart) / (fadeEnd - fadeStart) * 255;
		r = f * r >> 8;
		g = f * g >> 8;
		b = f * b >> 8;
		intens = f * intens >> 8;
	}

	float s = Sin(rotation);
	float c = Cos(rotation);

	float xs[4];
	float ys[4];
	float us[4];
	float vs[4];
	int32 i;

	xs[0] = x + w * (-c - s);
	xs[1] = x + w * (-c + s);
	xs[2] = x + w * (+c + s);
	xs[3] = x + w * (+c - s);

	ys[0] = y + h * (-c + s);
	ys[1] = y + h * (+c + s);
	ys[2] = y + h * (+c - s);
	ys[3] = y + h * (-c - s);

	us[0] = 0.0f;	vs[0] = 0.0f;
	us[1] = 0.0f;	vs[1] = 1.0f;
	us[2] = 1.0f;	vs[2] = 1.0f;
	us[3] = 1.0f;	vs[3] = 0.0f;

	// no clipping, just culling
	REPLAY(if(!gReplaying){)
	if(xs[0] < 0.0f && xs[1] < 0.0f && xs[2] < 0.0f && xs[3] < 0.0f) return;
	if(ys[0] < 0.0f && ys[1] < 0.0f && ys[2] < 0.0f && ys[3] < 0.0f) return;
	if(xs[0] > SCREEN_WIDTH && xs[1] > SCREEN_WIDTH && xs[2] > SCREEN_WIDTH && xs[3] > SCREEN_WIDTH) return;
	if(ys[0] > SCREEN_HEIGHT && ys[1] > SCREEN_HEIGHT && ys[2] > SCREEN_HEIGHT && ys[3] > SCREEN_HEIGHT) return;
	REPLAY(})

	verts[0].SetX(xs[0]);
	verts[1].SetX(xs[1]);
	verts[2].SetX(xs[2]);
	verts[3].SetX(xs[3]);
	verts[0].SetY(ys[0]);
	verts[1].SetY(ys[1]);
	verts[2].SetY(ys[2]);
	verts[3].SetY(ys[3]);
	int32 screenz = CalcScreenZ(z);
	RslRGBA colour;
	colour.r = r * intens >> 8;
	colour.g = g * intens >> 8;
	colour.b = b * intens >> 8;
	colour.a = a;
	verts[0].SetZ(screenz);
	verts[1].SetZ(screenz);
	verts[2].SetZ(screenz);
	verts[3].SetZ(screenz);
	verts[0].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	verts[1].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	verts[2].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	verts[3].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	verts[0].SetU(us[0]);
	verts[0].SetV(vs[0]);
	verts[1].SetU(us[1]);
	verts[1].SetV(vs[1]);
	verts[2].SetU(us[2]);
	verts[2].SetV(vs[2]);
	verts[3].SetU(us[3]);
	verts[3].SetV(vs[3]);
	REPLAY(ReplaySprite(x, y, -1);)
	Draw2DPrimitive(rslPRIMTYPETRIFAN, verts, 4);
}

// the same as two triangles, name not good: nothing is clipped
void
CSprite::RenderOneXLUSprite_Rotate_Aspect_Clipped(float x, float y, float z, float w, float h, uint8 r, uint8 g, uint8 b, int16 intens, float recipz, float rotation, uint8 a, bool close)
{
	// fade out when too near
	float fadeEnd = close ? 1.2f : 2.3f;
	float fadeStart = close ? 0.2f : 1.3f;
	if(z < fadeEnd){
		if(z < fadeStart)
			return;
		int32 f = (z - fadeStart) / (fadeEnd - fadeStart) * 255;
		r = f * r >> 8;
		g = f * g >> 8;
		b = f * b >> 8;
		intens = f * intens >> 8;
	}

	float s = Sin(rotation);
	float c = Cos(rotation);

	float xs[4];
	float ys[4];
	float us[4];
	float vs[4];
	int32 i;

	xs[0] = x + w * (-c - s);
	xs[1] = x + w * (-c + s);
	xs[2] = x + w * (+c + s);
	xs[3] = x + w * (+c - s);

	ys[0] = y + h * (-c + s);
	ys[1] = y + h * (+c + s);
	ys[2] = y + h * (+c - s);
	ys[3] = y + h * (-c - s);

	us[0] = 0.0f;	vs[0] = 0.0f;
	us[1] = 0.0f;	vs[1] = 1.0f;
	us[2] = 1.0f;	vs[2] = 1.0f;
	us[3] = 1.0f;	vs[3] = 0.0f;

	// no clipping, just culling
	if(xs[0] < 0.0f && xs[1] < 0.0f && xs[2] < 0.0f && xs[3] < 0.0f) return;
	if(ys[0] < 0.0f && ys[1] < 0.0f && ys[2] < 0.0f && ys[3] < 0.0f) return;
	if(xs[0] > SCREEN_WIDTH && xs[1] > SCREEN_WIDTH && xs[2] > SCREEN_WIDTH && xs[3] > SCREEN_WIDTH) return;
	if(ys[0] > SCREEN_HEIGHT && ys[1] > SCREEN_HEIGHT && ys[2] > SCREEN_HEIGHT && ys[3] > SCREEN_HEIGHT) return;

	verts[0].SetX(xs[0]);
	verts[1].SetX(xs[1]);
	verts[2].SetX(xs[2]);
	verts[3].SetX(xs[0]);
	verts[4].SetX(xs[2]);
	verts[5].SetX(xs[3]);
	verts[0].SetY(ys[0]);
	verts[1].SetY(ys[1]);
	verts[2].SetY(ys[2]);
	verts[3].SetY(ys[0]);
	verts[4].SetY(ys[2]);
	verts[5].SetY(ys[3]);
	int32 screenz = CalcScreenZ(z);
	RslRGBA colour;
	colour.r = r * intens >> 8;
	colour.g = g * intens >> 8;
	colour.b = b * intens >> 8;
	colour.a = a;
	verts[0].SetZ(screenz);
	verts[1].SetZ(screenz);
	verts[2].SetZ(screenz);
	verts[3].SetZ(screenz);
	verts[4].SetZ(screenz);
	verts[5].SetZ(screenz);
	verts[0].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	verts[1].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	verts[2].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	verts[3].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	verts[4].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	verts[5].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	verts[0].SetU(us[0]);
	verts[0].SetV(vs[0]);
	verts[1].SetU(us[1]);
	verts[1].SetV(vs[1]);
	verts[2].SetU(us[2]);
	verts[2].SetV(vs[2]);
	verts[3].SetU(us[0]);
	verts[3].SetV(vs[0]);
	verts[4].SetU(us[2]);
	verts[4].SetV(vs[2]);
	verts[5].SetU(us[3]);
	verts[5].SetV(vs[3]);
	Draw2DPrimitive(rslPRIMTYPETRILIST, verts, 6);
}

void
CSprite::RenderBufferedOneXLUSprite_Rotate_Dimension(float x, float y, float z, float w, float h, uint8 r, uint8 g, uint8 b, int16 intens, float recipz, float rotation, uint8 a)
{
	m_bFlushSpriteBufferSwitchZTest = 0;
	int32 angle = (int32)(rotation * (1024.0f / TWOPI)) & 1023;
	float c = CParticle::Cos(angle);
	float s = CParticle::Sin(angle);

	float xs[4];
	float ys[4];
	float us[4];
	float vs[4];
	int32 i;

	xs[0] = x - c * w - s * h;
	xs[1] = x - c * w + s * h;
	xs[2] = x + c * w + s * h;
	xs[3] = x + c * w - s * h;

	ys[0] = y - c * h + s * w;
	ys[1] = y + c * h + s * w;
	ys[2] = y + c * h - s * w;
	ys[3] = y - c * h - s * w;

	us[0] = 0.0f;	vs[0] = 0.0f;
	us[1] = 0.0f;	vs[1] = 1.0f;
	us[2] = 1.0f;	vs[2] = 1.0f;
	us[3] = 1.0f;	vs[3] = 0.0f;

	// no clipping, just culling
	REPLAY(if(!gReplaying){)
	if(xs[0] < 0.0f && xs[1] < 0.0f && xs[2] < 0.0f && xs[3] < 0.0f) return;
	if(ys[0] < 0.0f && ys[1] < 0.0f && ys[2] < 0.0f && ys[3] < 0.0f) return;
	if(xs[0] > SCREEN_WIDTH && xs[1] > SCREEN_WIDTH && xs[2] > SCREEN_WIDTH && xs[3] > SCREEN_WIDTH) return;
	if(ys[0] > SCREEN_HEIGHT && ys[1] > SCREEN_HEIGHT && ys[2] > SCREEN_HEIGHT && ys[3] > SCREEN_HEIGHT) return;
	REPLAY(})

	cVertex2D *verts = &SpriteBufferVerts[nSpriteBufferIndex * 4];
	verts[0].SetX(xs[0]);
	verts[1].SetX(xs[1]);
	verts[2].SetX(xs[2]);
	verts[3].SetX(xs[3]);
	verts[0].SetY(ys[0]);
	verts[1].SetY(ys[1]);
	verts[2].SetY(ys[2]);
	verts[3].SetY(ys[3]);
	int32 screenz = CalcScreenZ(z);
	RslRGBA colour;
	colour.r = r * intens >> 8;
	colour.g = g * intens >> 8;
	colour.b = b * intens >> 8;
	colour.a = a;
	for(i = 0; i < 4; i++){
		verts[i].SetZ(screenz);
		verts[i].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	}
	verts[0].SetU(us[0]);
	verts[0].SetV(vs[0]);
	verts[1].SetU(us[1]);
	verts[1].SetV(vs[1]);
	verts[2].SetU(us[2]);
	verts[2].SetV(vs[2]);
	verts[3].SetU(us[3]);
	verts[3].SetV(vs[3]);
	SetQuadIndices(&TempBufferRenderIndexList[nSpriteBufferIndex * 6], nSpriteBufferIndex * 4);
	REPLAY(ReplaySprite(x, y, nSpriteBufferIndex);)
	nSpriteBufferIndex++;
	if(nSpriteBufferIndex >= SPRITEBUFFERSIZE)
		FlushSpriteBuffer();
}

void
CSprite::RenderOneXLUSprite_Rotate_Dimension(float x, float y, float z, float w, float h, uint8 r, uint8 g, uint8 b, int16 intens, float recipz, float rotation, uint8 a)
{
	int32 angle = (int32)(rotation * (1024.0f / TWOPI)) & 1023;
	float c = CParticle::Cos(angle);
	float s = CParticle::Sin(angle);

	float xs[4];
	float ys[4];
	float us[4];
	float vs[4];
	int32 i;

	xs[0] = x - c * w - s * h;
	xs[1] = x - c * w + s * h;
	xs[2] = x + c * w + s * h;
	xs[3] = x + c * w - s * h;

	ys[0] = y - c * h + s * w;
	ys[1] = y + c * h + s * w;
	ys[2] = y + c * h - s * w;
	ys[3] = y - c * h - s * w;

	us[0] = 0.0f;	vs[0] = 0.0f;
	us[1] = 0.0f;	vs[1] = 1.0f;
	us[2] = 1.0f;	vs[2] = 1.0f;
	us[3] = 1.0f;	vs[3] = 0.0f;

	// no clipping, just culling
	REPLAY(if(!gReplaying){)
	if(xs[0] < 0.0f && xs[1] < 0.0f && xs[2] < 0.0f && xs[3] < 0.0f) return;
	if(ys[0] < 0.0f && ys[1] < 0.0f && ys[2] < 0.0f && ys[3] < 0.0f) return;
	if(xs[0] > SCREEN_WIDTH && xs[1] > SCREEN_WIDTH && xs[2] > SCREEN_WIDTH && xs[3] > SCREEN_WIDTH) return;
	if(ys[0] > SCREEN_HEIGHT && ys[1] > SCREEN_HEIGHT && ys[2] > SCREEN_HEIGHT && ys[3] > SCREEN_HEIGHT) return;
	REPLAY(})

	verts[0].SetX(xs[0]);
	verts[1].SetX(xs[1]);
	verts[2].SetX(xs[2]);
	verts[3].SetX(xs[3]);
	verts[0].SetY(ys[0]);
	verts[1].SetY(ys[1]);
	verts[2].SetY(ys[2]);
	verts[3].SetY(ys[3]);
	int32 screenz = CalcScreenZ(z);
	RslRGBA colour;
	colour.r = r * intens >> 8;
	colour.g = g * intens >> 8;
	colour.b = b * intens >> 8;
	colour.a = a;
	verts[0].SetZ(screenz);
	verts[1].SetZ(screenz);
	verts[2].SetZ(screenz);
	verts[3].SetZ(screenz);
	verts[0].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	verts[1].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	verts[2].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	verts[3].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	verts[0].SetU(us[0]);
	verts[0].SetV(vs[0]);
	verts[1].SetU(us[1]);
	verts[1].SetV(vs[1]);
	verts[2].SetU(us[2]);
	verts[2].SetV(vs[2]);
	verts[3].SetU(us[3]);
	verts[3].SetV(vs[3]);
	REPLAY(ReplaySprite(x, y, -1);)
	Draw2DPrimitive(rslPRIMTYPETRIFAN, verts, 4);
}

void
CSprite::RenderBufferedOneXLUSprite_Rotate_2Colours(float x, float y, float z, float w, float h, uint8 r1, uint8 g1, uint8 b1, uint8 r2, uint8 g2, uint8 b2, float cx, float cy, float recipz, float rotation, uint8 a)
{
	m_bFlushSpriteBufferSwitchZTest = 0;
	float s = Sin(rotation);
	float c = Cos(rotation);

	float xs[4];
	float ys[4];
	float us[4];
	float vs[4];
	int32 i;

	xs[0] = x + w * (-c - s);
	xs[1] = x + w * (-c + s);
	xs[2] = x + w * (+c + s);
	xs[3] = x + w * (+c - s);

	ys[0] = y + h * (-c + s);
	ys[1] = y + h * (+c + s);
	ys[2] = y + h * (+c - s);
	ys[3] = y + h * (-c - s);

	us[0] = 0.0f;	vs[0] = 0.0f;
	us[1] = 0.0f;	vs[1] = 1.0f;
	us[2] = 1.0f;	vs[2] = 1.0f;
	us[3] = 1.0f;	vs[3] = 0.0f;

	// no clipping, just culling
	REPLAY(if(!gReplaying){)
	if(xs[0] < 0.0f && xs[1] < 0.0f && xs[2] < 0.0f && xs[3] < 0.0f) return;
	if(ys[0] < 0.0f && ys[1] < 0.0f && ys[2] < 0.0f && ys[3] < 0.0f) return;
	if(xs[0] > SCREEN_WIDTH && xs[1] > SCREEN_WIDTH && xs[2] > SCREEN_WIDTH && xs[3] > SCREEN_WIDTH) return;
	if(ys[0] > SCREEN_HEIGHT && ys[1] > SCREEN_HEIGHT && ys[2] > SCREEN_HEIGHT && ys[3] > SCREEN_HEIGHT) return;
	REPLAY(})

	cVertex2D *verts = &SpriteBufferVerts[nSpriteBufferIndex * 4];
	verts[0].SetX(xs[0]);
	verts[1].SetX(xs[1]);
	verts[2].SetX(xs[2]);
	verts[3].SetX(xs[3]);
	verts[0].SetY(ys[0]);
	verts[1].SetY(ys[1]);
	verts[2].SetY(ys[2]);
	verts[3].SetY(ys[3]);
	int32 screenz = CalcScreenZ(z);
	for(i = 0; i < 4; i++)
		verts[i].SetZ(screenz);

	// colour factors, cx/cy is the direction in which the colours change from rgb1 to rgb2
	float f, inv;
	f = ((-c - s) * cx + (-c + s) * cy) * 0.5f + 0.5f;
	float cf0 = MinF(MaxF(0.0f, f), 1.0f);
	f = ((-c + s) * cx + (+c + s) * cy) * 0.5f + 0.5f;
	float cf1 = MinF(MaxF(0.0f, f), 1.0f);
	f = ((+c + s) * cx + (+c - s) * cy) * 0.5f + 0.5f;
	float cf2 = MinF(MaxF(0.0f, f), 1.0f);
	f = ((+c - s) * cx + (-c - s) * cy) * 0.5f + 0.5f;
	float cf3 = MinF(MaxF(0.0f, f), 1.0f);
	RslRGBA colour;
	colour.a = a;
	inv = 1.0f - cf0;
	colour.r = r1 * cf0 + r2 * inv;
	colour.g = g1 * cf0 + g2 * inv;
	colour.b = b1 * cf0 + b2 * inv;
	verts[0].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	inv = 1.0f - cf1;
	colour.r = r1 * cf1 + r2 * inv;
	colour.g = g1 * cf1 + g2 * inv;
	colour.b = b1 * cf1 + b2 * inv;
	verts[1].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	inv = 1.0f - cf2;
	colour.r = r1 * cf2 + r2 * inv;
	colour.g = g1 * cf2 + g2 * inv;
	colour.b = b1 * cf2 + b2 * inv;
	verts[2].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	inv = 1.0f - cf3;
	colour.r = r1 * cf3 + r2 * inv;
	colour.g = g1 * cf3 + g2 * inv;
	colour.b = b1 * cf3 + b2 * inv;
	verts[3].SetRGBA(colour.r, colour.g, colour.b, colour.a);
	verts[0].SetU(us[0]);
	verts[0].SetV(vs[0]);
	verts[1].SetU(us[1]);
	verts[1].SetV(vs[1]);
	verts[2].SetU(us[2]);
	verts[2].SetV(vs[2]);
	verts[3].SetU(us[3]);
	verts[3].SetV(vs[3]);
	SetQuadIndices(&TempBufferRenderIndexList[nSpriteBufferIndex * 6], nSpriteBufferIndex * 4);
	REPLAY(ReplaySprite(x, y, nSpriteBufferIndex);)
	nSpriteBufferIndex++;
	if(nSpriteBufferIndex >= SPRITEBUFFERSIZE)
		FlushSpriteBuffer();
}

void
CSprite::RenderBufferedOneXLUSprite2D(float x, float y, float w, float h, const RslRGBA &colour, int16 intens, uint8 a)
{
	m_bFlushSpriteBufferSwitchZTest = 1;
	SpriteColour col;
	col.r = colour.r * intens >> 8;
	col.g = colour.g * intens >> 8;
	col.b = colour.b * intens >> 8;
	col.a = a;
	cVertex2D *verts = &SpriteBufferVerts[nSpriteBufferIndex * 4];
	CRect rect(x - w, y - h, x + w, y + h);
	Set4Vertices2D(verts, rect, (CRGBA&)col, (CRGBA&)col, (CRGBA&)col, (CRGBA&)col);
	SetQuadIndices(&TempBufferRenderIndexList[nSpriteBufferIndex * 6], nSpriteBufferIndex * 4);
	REPLAY(ReplaySprite(x, y, nSpriteBufferIndex);)
	nSpriteBufferIndex++;
	if(nSpriteBufferIndex >= SPRITEBUFFERSIZE)
		FlushSpriteBuffer();
}

void
CSprite::RenderBufferedOneXLUSprite2D_Rotate_Dimension(float x, float y, float w, float h, const RslRGBA &colour, int16 intens, float rotation, uint8 a)
{
	m_bFlushSpriteBufferSwitchZTest = 1;
	int32 angle = (int32)(rotation * (1024.0f / TWOPI)) & 1023;
	float s = CParticle::Sin(angle);
	float c = CParticle::Cos(angle);

	SpriteColour col;
	col.r = colour.r * intens >> 8;
	col.g = colour.g * intens >> 8;
	col.b = colour.b * intens >> 8;
	col.a = a;
	Set4Vertices2D(&SpriteBufferVerts[nSpriteBufferIndex * 4],
		x + c * w - s * h, y - c * h - s * w,
		x + c * w + s * h, y + c * h - s * w,
		x - c * w - s * h, y - c * h + s * w,
		x - c * w + s * h, y + c * h + s * w,
		(CRGBA&)col, (CRGBA&)col, (CRGBA&)col, (CRGBA&)col);
	SetQuadIndices(&TempBufferRenderIndexList[nSpriteBufferIndex * 6], nSpriteBufferIndex * 4);
	REPLAY(ReplaySprite(x, y, nSpriteBufferIndex);)
	nSpriteBufferIndex++;
	if(nSpriteBufferIndex >= SPRITEBUFFERSIZE)
		FlushSpriteBuffer();
}

void
CSprite::Set4Vertices2D(cVertex2D *verts, const CRect &r, const CRGBA &c0, const CRGBA &c1, const CRGBA &c2, const CRGBA &c3)
{
	int32 screenz = m_f2DNearScreenZ;
	cVertex2D *v;
	v = &verts[0];
	v->SetX(r.left);
	v->SetY(r.top);
	v->SetZ(screenz);
	v->SetU(0.0f);
	v->SetV(0.0f);
	v->SetRGBA(c2.r, c2.g, c2.b, c2.a);
	v = &verts[1];
	v->SetX(r.right);
	v->SetY(r.top);
	v->SetZ(screenz);
	v->SetU(1.0f);
	v->SetV(0.0f);
	v->SetRGBA(c3.r, c3.g, c3.b, c3.a);
	v = &verts[2];
	v->SetX(r.right);
	v->SetY(r.bottom);
	v->SetZ(screenz);
	v->SetU(1.0f);
	v->SetV(1.0f);
	v->SetRGBA(c1.r, c1.g, c1.b, c1.a);
	v = &verts[3];
	v->SetX(r.left);
	v->SetY(r.bottom);
	v->SetZ(screenz);
	v->SetU(0.0f);
	v->SetV(1.0f);
	v->SetRGBA(c0.r, c0.g, c0.b, c0.a);
}

void
CSprite::Set4Vertices2D(cVertex2D *verts, float x1, float y1, float x2, float y2, float x3, float y3, float x4, float y4,
	const CRGBA &c0, const CRGBA &c1, const CRGBA &c2, const CRGBA &c3)
{
	int32 screenz = m_f2DNearScreenZ;
	cVertex2D *v;
	v = &verts[0];
	v->SetX(x3);
	v->SetY(y3);
	v->SetZ(screenz);
	v->SetU(0.0f);
	v->SetV(0.0f);
	v->SetRGBA(c2.r, c2.g, c2.b, c2.a);
	v = &verts[1];
	v->SetX(x4);
	v->SetY(y4);
	v->SetZ(screenz);
	v->SetU(1.0f);
	v->SetV(0.0f);
	v->SetRGBA(c3.r, c3.g, c3.b, c3.a);
	v = &verts[2];
	v->SetX(x2);
	v->SetY(y2);
	v->SetZ(screenz);
	v->SetU(1.0f);
	v->SetV(1.0f);
	v->SetRGBA(c1.r, c1.g, c1.b, c1.a);
	v = &verts[3];
	v->SetX(x1);
	v->SetY(y1);
	v->SetZ(screenz);
	v->SetU(0.0f);
	v->SetV(1.0f);
	v->SetRGBA(c0.r, c0.g, c0.b, c0.a);
}

// Data that other files use (values and addresses from the original program)
float gParticleValue556 = 1.0f;	// 0x489EC4 (between two variables of this file), name ours: set by the script command 0x556, nothing reads it
