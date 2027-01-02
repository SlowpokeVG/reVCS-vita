// DrawVertices.cpp : vertices that the game makes for one draw, on the screen and in space
#include "matrix.h"
#include "rsl.h"
#include "draw.h"
#include "replay.h"

struct sBuffer {
	gfx::ScreenVertex *vertices;
	uint32 size;
	gfx::ScreenVertex *Get(uint32 num)
	{
		if(num > size){
			size = num + 1024;
			vertices = rwResizeT(gfx::ScreenVertex, vertices, size, 0);
		}
		return vertices;
	}
};
static sBuffer gScreenBuffer, gWorldBuffer;	// the second one: DrawWorldNow draws the last tick while the first is filled for the next (Replay.cpp)

static bool
GetPrimitive(uint32 type, gfx::Primitive *out)
{
	switch(type & 7){
	case PRIMTYPE_LINE: *out = gfx::LINES; return true;
	case PRIMTYPE_LINESTRIP: *out = gfx::LINE_STRIP; return true;
	case PRIMTYPE_TRIANGLE: *out = gfx::TRIANGLES; return true;
	case PRIMTYPE_TRISTRIP: *out = gfx::TRIANGLE_STRIP; return true;
	case PRIMTYPE_TRIFAN: *out = gfx::TRIANGLE_FAN; return true;
	}
	return false;
}

static void
Convert(gfx::ScreenVertex *out, const sScreenVertex &v)
{
	out->x = v.x; out->y = v.y; out->z = v.z; out->fog = v.fog;
	out->s = v.s; out->t = v.t; out->q = v.q;
	out->colour[0] = v.r; out->colour[1] = v.g; out->colour[2] = v.b; out->colour[3] = v.a;
}

void
DrawScreenVertices(int32 context, uint32 primitive, const sScreenVertex *vertices, uint32 numVertices, const uint16 *indices, uint32 numIndices)
{
	gfx::Primitive kind;
	gfx::State state = MakeGfxState(context, primitive);
	if((primitive & 7) == PRIMTYPE_SPRITE){		// two corners; colour, z and fog of the second one count
		static const uint8 corners[6] = { 0, 1, 2, 2, 1, 3 };
		uint32 num = (indices ? numIndices : numVertices) / 2;
		gfx::ScreenVertex *all = gScreenBuffer.Get(num * 6), *to = all;
		for(uint32 i = 0; i < num; i++){
			const sScreenVertex &a = vertices[indices ? indices[i * 2] : i * 2], &b = vertices[indices ? indices[i * 2 + 1] : i * 2 + 1];
			for(int32 k = 0; k < 6; k++, to++){
				Convert(to, b);
				if(!(corners[k] & 1)){ to->x = a.x; to->s = a.s; }
				if(!(corners[k] & 2)){ to->y = a.y; to->t = a.t; }
			}
		}
		SubmitScreen(state, gfx::TRIANGLES, all, num * 6, nil, 0);
		return;
	}
	if(!GetPrimitive(primitive, &kind))
		return;
	gfx::ScreenVertex *to = gScreenBuffer.Get(numVertices);
	for(uint32 i = 0; i < numVertices; i++)
		Convert(&to[i], vertices[i]);
	SubmitScreen(state, kind, to, numVertices, indices, numIndices);
}

gfx::ScreenVertex *GetFanVertices(uint32 num) { return gScreenBuffer.Get(num); }

void
DrawFanVertices(int32 context, uint32 primitive, uint32 num)
{
	SubmitScreen(MakeGfxState(context, primitive | PRIMTYPE_TRIFAN), gfx::FANS, gScreenBuffer.vertices, num, nil, 0);
}

// ----- in space. The vertices are few and different each time: they are moved here, not on the card. Cut in front of the near and behind the far plane;
// the sides are cut by the card
struct sClipVertex { CVuVector pos; float s, t, colour[4]; };	// pos: x, y of the picture and z of the GS, all times w
struct sTransform { cVuMatrix matrix; gfx::Constants constants; };

static void
Transform(sClipVertex *out, const sTransform &t, float x, float y, float z, float u, float v, const uint8 *colour)
{
	const float (*uv)[4] = t.constants.uv;
	out->pos = t.matrix * CVuVector(x, y, z, 1.0f);
	out->s = uv[0][0] * u + uv[1][0] * v + uv[2][0];
	out->t = uv[0][1] * u + uv[1][1] * v + uv[2][1];
	for(int32 i = 0; i < 4; i++)
		out->colour[i] = colour[i];
}

static void
Mix(sClipVertex *out, const sClipVertex &a, const sClipVertex &b, float t)
{
	out->pos = a.pos * (1.0f - t) + b.pos * t;
	out->s = a.s * (1.0f - t) + b.s * t;
	out->t = a.t * (1.0f - t) + b.t * t;
	for(int32 i = 0; i < 4; i++)
		out->colour[i] = a.colour[i] * (1.0f - t) + b.colour[i] * t;
}

static void
Project(gfx::ScreenVertex *out, const sClipVertex &v, const gfx::Constants &c)
{
	float q = 1.0f / v.pos.w;
	out->x = v.pos.x * q;
	out->y = v.pos.y * q;
	out->z = Max(v.pos.z * q, 0.0f);
	out->fog = Clamp(v.pos.w * c.fogScale + c.fogOffset, 0.0f, 255.0f);
	out->s = v.s * q;
	out->t = v.t * q;
	out->q = q;
	for(int32 i = 0; i < 4; i++)
		out->colour[i] = (uint8)v.colour[i];
}

// ----- triangles. A corner that several of them share is worked out once, and of one that lies behind the camera only w: the rain are 35 squares of four triangles
// each, larger than the picture and all around the camera
struct sCorner {
	const cVertex3D *vertex;	// nil: made by Cut, with the colour in mixed
	float x, y, z, w, s, t, mixed[4];	// x to t: as in sClipVertex
	bool moved, placed;		// x to t are there (w always is); screen is there
	gfx::ScreenVertex screen;
};
struct sTriangles { cVuMatrix matrix; const gfx::Constants *constants; gfx::ScreenVertex *out; };

static inline void
Start(sCorner *c, const sTriangles &t, const cVertex3D *v)
{
	const cVuMatrix &m = t.matrix;
	c->vertex = v;
	c->w = m.right.w * v->x + m.up.w * v->y + m.at.w * v->z + m.pos.w;
	c->moved = c->placed = false;
}

static inline void
Move(sCorner *c, const sTriangles &t)
{
	const cVuMatrix &m = t.matrix;
	const float (*uv)[4] = t.constants->uv;
	const cVertex3D &v = *c->vertex;
	if(c->moved)
		return;
	c->x = m.right.x * v.x + m.up.x * v.y + m.at.x * v.z + m.pos.x;
	c->y = m.right.y * v.x + m.up.y * v.y + m.at.y * v.z + m.pos.y;
	c->z = m.right.z * v.x + m.up.z * v.y + m.at.z * v.z + m.pos.z;
	c->s = uv[0][0] * v.u + uv[1][0] * v.v + uv[2][0];
	c->t = uv[0][1] * v.u + uv[1][1] * v.v + uv[2][1];
	c->moved = true;
}

static void
Mix(sCorner *out, const sCorner &a, const sCorner &b, float t)
{
	const float s = 1.0f - t;
	const uint8 *from = a.vertex ? &a.vertex->r : nil, *to = b.vertex ? &b.vertex->r : nil;
	out->x = a.x * s + b.x * t; out->y = a.y * s + b.y * t; out->z = a.z * s + b.z * t; out->w = a.w * s + b.w * t;
	out->s = a.s * s + b.s * t; out->t = a.t * s + b.t * t;
	for(int32 i = 0; i < 4; i++)
		out->mixed[i] = (from ? from[i] : a.mixed[i]) * s + (to ? to[i] : b.mixed[i]) * t;
	out->vertex = nil;
	out->moved = true; out->placed = false;
}

static int32
Cut(sCorner *const *in, int32 num, sCorner **out, sCorner *made, float limit, float sign)	// what lies at w * sign >= limit * sign. made: for two new corners
{
	int32 n = 0;
	for(int32 i = 0; i < num; i++){
		sCorner *a = in[i], *b = in[i + 1 < num ? i + 1 : 0];
		const float da = (a->w - limit) * sign, db = (b->w - limit) * sign;
		if(da >= 0.0f)
			out[n++] = a;
		if((da >= 0.0f) != (db >= 0.0f)){
			Mix(made, *a, *b, da / (da - db));
			out[n++] = made++;
		}
	}
	return n;
}

static void
Place(sCorner *v, const gfx::Constants &c)
{
	gfx::ScreenVertex &out = v->screen;
	const float q = 1.0f / v->w;
	out.x = v->x * q;
	out.y = v->y * q;
	out.z = Max(v->z * q, 0.0f);
	out.fog = Clamp(v->w * c.fogScale + c.fogOffset, 0.0f, 255.0f);
	out.s = v->s * q;
	out.t = v->t * q;
	out.q = q;
	if(v->vertex)
		memcpy(out.colour, &v->vertex->r, 4);
	else
		for(int32 i = 0; i < 4; i++) out.colour[i] = (uint8)v->mixed[i];
	v->placed = true;
}

static void
AddTriangle(sTriangles &t, sCorner *a, sCorner *b, sCorner *c)
{
	const float nearZ = t.constants->nearZ, farZ = t.constants->farZ;
	sCorner *corners[5] = { a, b, c }, *cut[5], made[4];
	int32 num = 3;
	const int32 before = !(a->w >= nearZ) + !(b->w >= nearZ) + !(c->w >= nearZ), behind = !(a->w <= farZ) + !(b->w <= farZ) + !(c->w <= farZ);
	if(before == 3 || behind == 3)
		return;
	Move(a, t); Move(b, t); Move(c, t);
	if(before){
		num = Cut(corners, 3, cut, made, nearZ, 1.0f);
		if(!behind) memcpy(corners, cut, sizeof(cut));
	}
	if(behind)
		num = before ? Cut(cut, num, corners, made + 2, farZ, -1.0f) : (memcpy(cut, corners, sizeof(cut)), Cut(cut, num, corners, made + 2, farZ, -1.0f));
	for(int32 k = 0; k < num; k++)
		if(!corners[k]->placed) Place(corners[k], *t.constants);
	for(int32 k = 2; k < num; k++){
		*t.out++ = corners[0]->screen;
		*t.out++ = corners[k - 1]->screen;
		*t.out++ = corners[k]->screen;
	}
}

static inline bool
IsSame(const cVertex3D &a, const cVertex3D &b)
{
	uint32 p[6], q[6];
	memcpy(p, &a, sizeof(p)); memcpy(q, &b, sizeof(q));
	return ((p[0] ^ q[0]) | (p[1] ^ q[1]) | (p[2] ^ q[2]) | (p[3] ^ q[3]) | (p[4] ^ q[4]) | (p[5] ^ q[5])) == 0;
}

static uint32
PlaceTriangles(gfx::ScreenVertex *out, const cVuMatrix &matrix, const gfx::Constants &c, uint32 type, const cVertex3D *vertices, const uint16 *indices, uint32 num)
{
	sTriangles t;
	t.matrix = matrix; t.constants = &c; t.out = out;
	#define VERTEX(i) &vertices[indices ? indices[i] : (i)]
	if(type != PRIMTYPE_TRIANGLE){	// a strip or a fan
		sCorner corners[3];	// i: of vertex i % 3. The first one of a fan stays in 0, the others take turns in 1 and 2
		if(num < 3)
			return 0;
		for(uint32 i = 0; i < num; i++){
			sCorner *now = type == PRIMTYPE_TRIFAN ? &corners[i ? 1 + (i & 1) : 0] : &corners[i % 3];
			Start(now, t, VERTEX(i));
			if(i < 2)
				continue;
			if(type == PRIMTYPE_TRIFAN) AddTriangle(t, &corners[0], &corners[1 + ((i - 1) & 1)], now);
			else AddTriangle(t, &corners[(i - 2) % 3], &corners[(i - 1) % 3], now);
		}
		return t.out - out;
	}
	// The lists have no indices any more (DrawVertices3D): the same corner comes again as another vertex. Looked for among the last six
	enum { LAST = 6 };
	sCorner corners[LAST + 3], *last[LAST + 3];
	uint32 numLast = 0;
	for(uint32 i = 0; i + 3 <= num; i += 3){
		uint32 used = 0;
		for(uint32 k = 0; k < numLast; k++) used |= 1u << (last[k] - corners);
		for(uint32 k = 0; k < 3; k++){
			const cVertex3D *v = VERTEX(i + k);
			int32 l = numLast + k;
			while(--l >= 0 && (last[l]->vertex->x != v->x || !IsSame(*last[l]->vertex, *v))) {}
			if(l < 0){
				const uint32 free = __builtin_ctz(~used);
				used |= 1u << free;
				Start(&corners[free], t, v);
				last[numLast + k] = &corners[free];
			}else
				last[numLast + k] = last[l];
		}
		AddTriangle(t, last[numLast], last[numLast + 1], last[numLast + 2]);
		if(numLast < LAST) numLast += 3;
		else for(uint32 k = 0; k < LAST; k++) last[k] = last[k + 3];
	}
	#undef VERTEX
	return t.out - out;
}

void
DrawWorldNow(const gfx::State &state, const gfx::Constants &constants, uint32 primitive, const cVertex3D *vertices, uint32 numVertices, const uint16 *indices, uint32 numIndices)
{
	sTransform transform;
	uint32 type = primitive & 7, num = indices ? numIndices : numVertices, n = 0;
	if(num == 0)
		return;
#ifdef LCS_LIBRW
	if(!indices && (type == PRIMTYPE_TRIANGLE || type == PRIMTYPE_TRISTRIP || type == PRIMTYPE_TRIFAN) &&
	   gfx::DrawInSpace(state, constants, type == PRIMTYPE_TRIANGLE ? gfx::TRIANGLES : type == PRIMTYPE_TRIFAN ? gfx::TRIANGLE_FAN : gfx::TRIANGLE_STRIP, (const gfx::WorldVertex*)vertices, num))
		return;
#endif
	transform.constants = constants;
	memcpy((void*)&transform.matrix, constants.toScreen, sizeof(transform.matrix));
	const gfx::Constants &c = transform.constants;
	bool lines = type == PRIMTYPE_LINE || type == PRIMTYPE_LINESTRIP;
	gfx::ScreenVertex *out = gWorldBuffer.Get(num * (lines ? 2 : 9));	// a triangle has five corners at most when it is cut
	if(!lines)
		n = PlaceTriangles(out, transform.matrix, c, type, vertices, indices, num);
	else for(uint32 i = 0; i + 2 <= num; i += type == PRIMTYPE_LINE ? 2 : 1){
		sClipVertex p[2], cut;
		for(int32 k = 0; k < 2; k++){
			const cVertex3D &v = vertices[indices ? indices[i + k] : i + k];
			Transform(&p[k], transform, v.x, v.y, v.z, v.u, v.v, &v.r);
		}
		if((p[0].pos.w < c.nearZ && p[1].pos.w < c.nearZ) || (p[0].pos.w > c.farZ && p[1].pos.w > c.farZ))
			continue;
		for(int32 k = 0; k < 2; k++){
			float limit = p[k].pos.w < c.nearZ ? c.nearZ : c.farZ;
			if(p[k].pos.w < c.nearZ || p[k].pos.w > c.farZ){
				Mix(&cut, p[k], p[k ^ 1], (limit - p[k].pos.w) / (p[k ^ 1].pos.w - p[k].pos.w));
				p[k] = cut;
			}
		}
		Project(&out[n++], p[0], c);
		Project(&out[n++], p[1], c);
	}
	const uint32 most = 65535 / 6 * 6;	// indices have 16 bits
	for(uint32 i = 0; i < n; i += most)
		gfx::DrawScreen(state, lines ? gfx::LINES : gfx::TRIANGLES, out + i, Min(most, n - i), nil, 0);
}

void
DrawWorldVertices(uint32 primitive, const cVertex3D *vertices, uint32 numVertices, const uint16 *indices, uint32 numIndices)
{
	gfx::Constants constants;
	sShaderStages none = { 0, nil, nil, nil, nil, nil };
	if((indices ? numIndices : numVertices) == 0)
		return;
	FillConstants(&constants, none);
	SubmitWorld(MakeGfxState(0, primitive), constants, primitive, vertices, numVertices, indices, numIndices);
}

// ----- lines (DrawLine of display.h)
void BeginLines() {}
void EndLines() {}

void
DrawLine(int32 context, uint32 primitive, const sLinePoint *a, const sLinePoint *b)
{
	cVertex3D v[2];
	const sLinePoint *points[2] = { a, b };
	for(int32 i = 0; i < 2; i++){
		v[i].SetPos(points[i]->x, points[i]->y, points[i]->z);
		v[i].SetRGBA(points[i]->colour[0], points[i]->colour[1], points[i]->colour[2], points[i]->colour[3]);
		v[i].SetUV(points[i]->u, points[i]->v);
	}
	DrawWorldVertices(primitive & ~(7 | PRIM_FGE) | PRIMTYPE_LINE, v, 2, nil, 0);	// no fog, as in the original
}
