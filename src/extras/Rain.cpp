// Rain that is made of drops. The original (CWeather::RenderRainStreaks) hangs up to 35 sheets of 18 x 22 metres in front of the camera, with a texture of 64 x 64 pixels: up to three
// pictures over the picture, of which only a haze is seen. Here every streak is one drop in the air of the street, thin, bright at its head and nothing at the end and at the sides.
// All of them together cover some hundredths of the picture.
//
// They fill a box around the camera that repeats in all directions: a drop that leaves it below or at a side comes in again on the other side, where it is not shown yet.
// Nothing is remembered but how far the rain has fallen, and no random number of the game is taken. It does not rain under bridges and roofs
#include "weather.h"
#include "timecycle.h"
#include "render.h"
#include "camera.h"
#include "timer.h"
#include "world.h"
#include "waterlevel.h"
#include "settings.h"

static const int32 NUM_DROPS = 950;
static const float WIDTH = 17.0f, HEIGHT = 11.0f;	// of the box, in metres
static const float AHEAD = 6.5f;					// its middle lies so far in front of the camera
static const float FALL = 11.0f;					// metres a second
static const float SHUTTER = 0.036f;				// a streak is the way of a drop in this time
static const float NEAREST = 1.5f, NEAR_FULL = 3.0f, FAR_FULL = 6.0f, FARTHEST = 14.0f;	// distance: not shown, fully, fully, not shown
static const float ALPHA = 92.0f;
static const int32 VERTICES = 4, INDICES = 6;		// of a drop

bool
IsNewRain()
{
	return GetSetting(SETTING_NEWRAIN) != 0;
}

// v in 0 .. length
static float Repeat(float v, float length, float inverse) { v -= (float)(int32)(v * inverse) * length; return v < 0.0f ? v + length : v; }
static float Rise(float v, float none, float inverse) { return Clamp((v - none) * inverse, 0.0f, 1.0f); }

// How deep the rain comes: the highest roof, bridge or ground for squares of two metres around the camera
static const int32 SQUARES = 16, TESTS = 6;			// tests a tick at most
static const float SQUARE = 2.0f;
struct sSquare { int32 x, y; uint32 time; float height; };
static sSquare gSquares[SQUARES][SQUARES];

static void
TestSquares(const CVector &low, const CVector &camera)
{
	static uint32 next;
	const uint32 now = CTimer::m_snTimeInMilliseconds;
	const int32 x0 = (int32)floorf(low.x / SQUARE), y0 = (int32)floorf(low.y / SQUARE), num = (int32)(WIDTH / SQUARE) + 2;
	int32 tests = 0;
	for(int32 i = 0; i < num * num && tests < TESTS; i++){
		const uint32 n = (next + i) % (num * num);
		const int32 x = x0 + (int32)(n % num), y = y0 + (int32)(n / num);
		sSquare &s = gSquares[y & (SQUARES - 1)][x & (SQUARES - 1)];
		if(s.time && s.x == x && s.y == y && now - s.time < 5000) continue;		// again after five seconds: the city around may have been loaded since
		CColPoint point;
		CEntity *entity = nil;
		const CVector top((x + 0.5f) * SQUARE, (y + 0.5f) * SQUARE, camera.z + 40.0f);
		float water;
		s.x = x; s.y = y; s.time = now ? now : 1;
		s.height = CWorld::ProcessVerticalLine(top, camera.z - 15.0f, point, entity, true, false, false, false, false, true, nil) ? point.point.z : -1000.0f;
		if(CWaterLevel::GetWaterLevelNoWaves(top.x, top.y, camera.z, &water) && water > s.height) s.height = water;
		tests++;
		next = n + 1;
	}
}

void
RenderDrops(float strength)	// the game's heaviest rain: 0.5
{
	static float places[NUM_DROPS][3];
	static CVector fallen, lastCamera, drive;
	static cVertex3D vertices[NUM_DROPS * VERTICES];
	static uint16 indices[NUM_DROPS * INDICES];
	static bool made;
	if(!made){
		uint32 n = 0x2F6E2B1;
		for(int32 i = 0; i < NUM_DROPS; i++){
			static const uint8 corners[INDICES] = { 0, 1, 2, 0, 2, 3 };	// the end above, left, the head, right
			const float size[3] = { WIDTH, WIDTH, HEIGHT };
			for(int32 k = 0; k < 3; k++){
				n = n * 1664525 + 1013904223;
				places[i][k] = (n >> 8) * (1.0f / 16777216.0f) * size[k];
			}
			for(int32 k = 0; k < INDICES; k++) indices[i * INDICES + k] = i * VERTICES + corners[k];
		}
		made = true;
	}
	const CVector camera = TheCamera.GetPosition(), ahead = TheCamera.GetForward(), right = TheCamera.GetRight();
	const float seconds = CTimer::GetTimeStepInSeconds();
	const CVector speed(CWeather::WindVector.x * 1.6f, CWeather::WindVector.y * 1.6f, -FALL);
	fallen += speed * seconds;
	if(fallen.z < -16384.0f) fallen = CVector(0.0f, 0.0f, 0.0f);	// 25 minutes of rain

	// Who drives into the rain sees it coming. Only a part of it, or it looks like flying through the stars
	CVector went = camera - lastCamera;
	lastCamera = camera;
	if(seconds > 0.0f && went.MagnitudeSqr() < 9.0f){
		went *= 1.0f / seconds;
		drive += (went - drive) * Min(seconds * 6.0f, 1.0f);
	}else
		drive = CVector(0.0f, 0.0f, 0.0f);
	CVector side = drive * 0.3f;
	const float sideways = side.Magnitude();
	if(sideways > 6.0f) side *= 6.0f / sideways;
	CVector way = speed - side;
	const float length = way.Magnitude() * SHUTTER;
	way.Normalise();

	const CVector low(camera.x + ahead.x * AHEAD - WIDTH * 0.5f, camera.y + ahead.y * AHEAD - WIDTH * 0.5f, camera.z + ahead.z * AHEAD * 0.7f - HEIGHT * 0.5f);
	TestSquares(low, camera);
	const CVector start(fallen.x - low.x, fallen.y - low.y, fallen.z - low.z);
	const float shiftX = Repeat(start.x, WIDTH, 1.0f / WIDTH), shiftY = Repeat(start.y, WIDTH, 1.0f / WIDTH), shiftZ = Repeat(start.z, HEIGHT, 1.0f / HEIGHT);
	const int32 num = (int32)(NUM_DROPS * Min(strength * 2.0f, 1.0f));
	// as bright as the air: the light of the sky, and at night that of the street
	const uint8 red = (uint8)Min(pTimeCycle->m_nCurrentSkyBottomRed * 0.55f + 100.0f, 235.0f), green = (uint8)Min(pTimeCycle->m_nCurrentSkyBottomGreen * 0.55f + 108.0f, 240.0f),
		blue = (uint8)Min(pTimeCycle->m_nCurrentSkyBottomBlue * 0.55f + 120.0f, 250.0f);
	int32 shown = 0;
	for(int32 i = 0; i < num; i++){
		float x = places[i][0] + shiftX, y = places[i][1] + shiftY, z = places[i][2] + shiftZ;
		if(x >= WIDTH) x -= WIDTH;
		if(y >= WIDTH) y -= WIDTH;
		if(z >= HEIGHT) z -= HEIGHT;
		const CVector pos(low.x + x, low.y + y, low.z + z);
		const CVector to = pos - camera;
		const float depth = DotProduct(to, ahead);
		if(depth < 0.5f || Abs(DotProduct(to, right)) > depth * 0.95f + 0.7f) continue;	// not in the picture
		const float distance = to.Magnitude();
		const float alpha = Rise(distance, NEAREST, 1.0f / (NEAR_FULL - NEAREST)) * Rise(distance, FARTHEST, 1.0f / (FAR_FULL - FARTHEST));
		if(alpha <= 0.03f) continue;
		const int32 squareX = (int32)floorf(pos.x / SQUARE), squareY = (int32)floorf(pos.y / SQUARE);
		const sSquare &square = gSquares[squareY & (SQUARES - 1)][squareX & (SQUARES - 1)];
		if(square.x == squareX && square.y == squareY && pos.z < square.height) continue;	// below a roof
		CVector across = CrossProduct(to, way);
		const float size = across.Magnitude();
		if(size < 0.05f) continue;
		across *= (0.005f + 0.0025f * distance) / size;		// far away not thinner than the pixels
		const CVector head = pos + way * (length * 0.35f), end = pos - way * (length * 0.65f), wide = pos + way * (length * 0.27f);
		cVertex3D *v = &vertices[shown * VERTICES];
		v[0].SetPos(end.x, end.y, end.z);
		v[1].SetPos(wide.x - across.x, wide.y - across.y, wide.z - across.z);
		v[2].SetPos(head.x, head.y, head.z);
		v[3].SetPos(wide.x + across.x, wide.y + across.y, wide.z + across.z);
		for(int32 k = 0; k < VERTICES; k++){
			v[k].SetUV(0.0f, 0.0f);
			v[k].SetRGBA(red, green, blue, k == 2 ? (uint8)(alpha * ALPHA) : 0);
		}
		shown++;
	}
	if(shown == 0) return;
	RslRenderStateSet(rslRENDERSTATEZWRITEENABLE, (void *)false);
	RslRenderStateSet(rslRENDERSTATEZTESTENABLE, (void *)true);
	RslRenderStateSet(rslRENDERSTATEFOGENABLE, (void *)false);
	RslRenderStateSet(rslRENDERSTATESRCBLEND, (void *)rslBLENDSRCALPHA);
	RslRenderStateSet(rslRENDERSTATEDESTBLEND, (void *)rslBLENDINVSRCALPHA);
	RslRenderStateSet(rslRENDERSTATEVERTEXALPHAENABLE, (void *)true);
	RslRenderStateSet(rslRENDERSTATETEXTURERASTER, nil);
	EnableTextureMapping(0);	// without it the last texture stays, and the drops take the colour of its corner
	REPLAY(ReplayMoves((uintptr)&fallen, &fallen.x);)
	if(Draw3DBegin(vertices, shown * VERTICES, 0, 1)){
		Draw3DIndexedPrimitive(rslPRIMTYPETRILIST, indices, shown * INDICES);
		Draw3DEnd();
	}
	REPLAY(ReplayKey(0);)
	EnableTextureMapping(1);
	RslRenderStateSet(rslRENDERSTATEZWRITEENABLE, (void *)true);
	RslRenderStateSet(rslRENDERSTATEVERTEXALPHAENABLE, (void *)false);
}
