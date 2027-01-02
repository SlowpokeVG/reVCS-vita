// pc/vu0.cpp: the two collision programs of VU0 in plain C++ (PC only), read from the micro code of the original (0x386600, 8 bytes per step).
// Same steps in the same order, so that every value has its counterpart. Differences: see game/vu0.h
#include "vu0.h"
#ifdef __vita__
#include <arm_neon.h>
#endif

CVu0Result gVu0Result;
uint8 gScratchPad[0x4000] __attribute__((aligned(16)));

static inline RslV3 Sub(const RslV3 &a, const RslV3 &b) { RslV3 r = { a.x - b.x, a.y - b.y, a.z - b.z }; return r; }
static inline RslV3 Scale(const RslV3 &a, float f) { RslV3 r = { a.x * f, a.y * f, a.z * f }; return r; }
static inline float Dot(const RslV3 &a, const RslV3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline RslV3 Cross(const RslV3 &a, const RslV3 &b) { RslV3 r = { a.y * b.z - b.y * a.z, a.z * b.x - b.z * a.x, a.x * b.y - b.x * a.y }; return r; }	// opmula, opmsub
static inline void Set(CVuVector &out, const RslV3 &v) { out.x = v.x; out.y = v.y; out.z = v.z; out.w = 0.0f; }

static inline const RslV3 &Vertex(const CVuVector &v) { return v; }
static inline RslV3 Vertex(const CompressedVector &v)
{
	RslV3 result = { v.x * (1.0f / 128), v.y * (1.0f / 128), v.z * (1.0f / 128) };
	return result;
}

// 0x68: the line p0 p1 against a triangle. Hit: point, normal of the plane, dist 0..1 along the line. No hit: only hit = 0 has a meaning (in the original too)
template<class V>
static inline void
LineToTriangle(const CVuVector &p0, const CVuVector &p1, const V &a, const V &b, const V &c, const CVuVector &plane, bool contact)
{
	gVu0Result.hit = 0;
	float d0 = Dot(plane, p0), d1 = Dot(plane, p1);
	// both ends on the same side
	if(__builtin_signbit(plane.w - d0) == __builtin_signbit(plane.w - d1))
		return;
	const RslV3 &v0 = Vertex(a), &v1 = Vertex(b), &v2 = Vertex(c);
	float t = VuDiv(plane.w - d0, d1 - d0);
	RslV3 dir = Sub(p1, p0);
	RslV3 p = { p0.x + dir.x * t, p0.y + dir.y * t, p0.z + dir.z * t };
	// the point has to lie on the same side of all three edges, seen along the axes where the normal is large
	int32 axes = VuAxes(plane, 0.5f);
	int32 s0 = VuSigns(Cross(Sub(p, v0), Sub(v1, v0))) & axes;
	int32 s1 = VuSigns(Cross(Sub(p, v1), Sub(v2, v1))) & axes;
	int32 s2 = VuSigns(Cross(Sub(p, v2), Sub(v0, v2))) & axes;
	if(s1 != s0 || s2 != s0)
		return;
	gVu0Result.hit = 1;
	if(!contact) return;
	Set(gVu0Result.point, p);
	Set(gVu0Result.normal, plane);
	gVu0Result.dist = t;
}

// 0x228: the point of the edge a, a + d that is nearest to c, and its squared distance
static float
NearestPointOnEdge(RslV3 &out, const RslV3 &c, const RslV3 &a, const RslV3 &d)
{
	RslV3 ac = Sub(c, a);
	float dot = Dot(ac, d);
	if(__builtin_signbit(dot)){
		out = a;
		return Dot(ac, ac);
	}
	float t = VuDiv(dot, Dot(d, d));
	if(t > 1.0f){
		out.x = a.x + d.x; out.y = a.y + d.y; out.z = a.z + d.z;
	}else{
		out.x = a.x + d.x * t; out.y = a.y + d.y * t; out.z = a.z + d.z * t;
	}
	RslV3 e = Sub(out, c);
	return Dot(e, e);
}

// 0x3A0: a sphere (radius in w) against a triangle. Hit: nearest point of the triangle, direction from there to the centre, distance
template<class V>
static inline void
SphereToTriangle(const CVuVector &sphere, const V &a, const V &b, const V &c, const CVuVector &plane, bool contact)
{
	gVu0Result.hit = 0;
	float s = Dot(sphere, plane) - plane.w;
	if(!(sphere.w > Abs(s) || sphere.w < -Abs(s)))	// the clip test looks at both sides; a radius is never negative
		return;
	const RslV3 &v0 = Vertex(a), &v1 = Vertex(b), &v2 = Vertex(c);
	RslV3 p = { sphere.x - plane.x * s, sphere.y - plane.y * s, sphere.z - plane.z * s };
	RslV3 e0 = Sub(v1, v0), e1 = Sub(v2, v1), e2 = Sub(v0, v2);
	int32 axes = VuAxes(plane, 0.1f);
	int32 signs = VuSigns(plane) & axes;
	bool in0 = (VuSigns(Cross(Sub(p, v0), e0)) & axes) == signs;
	bool in1 = (VuSigns(Cross(Sub(p, v1), e1)) & axes) == signs;
	bool in2 = (VuSigns(Cross(Sub(p, v2), e2)) & axes) == signs;
	int32 inside = in0 + in1 + in2;
	RslV3 nearest;
	if(inside == 3){
		gVu0Result.hit = 1;
		if(!contact) return;
		RslV3 dir = Sub(sphere, p);
		Set(gVu0Result.point, p);
		Set(gVu0Result.normal, Scale(dir, VuDiv(1.0f, Sqrt(Dot(dir, dir)))));
		gVu0Result.dist = Abs(s);
		return;
	}
	float distSqr;
	if(inside == 2){
		if(!in0)
			distSqr = NearestPointOnEdge(nearest, sphere, v0, e0);
		else if(!in1)
			distSqr = NearestPointOnEdge(nearest, sphere, v1, e1);
		else
			distSqr = NearestPointOnEdge(nearest, sphere, v2, e2);
	}else{
		// only inside of one edge: the corner opposite of it. Inside of none cannot happen except by rounding; the original then takes a register that was not set
		nearest = in2 ? v1 : in1 ? v0 : v2;
		RslV3 d = Sub(nearest, sphere);
		distSqr = Dot(d, d);
	}
	if(!(sphere.w * sphere.w > distSqr))
		return;
	gVu0Result.hit = 1;
	if(!contact) return;
	float dist = Sqrt(distSqr);
	Set(gVu0Result.point, nearest);
	Set(gVu0Result.normal, Scale(Sub(sphere, nearest), VuDiv(1.0f, dist)));
	gVu0Result.dist = dist;
}

void
Vu0LineToTriangle(const CVuVector &p0, const CVuVector &p1, const CVuVector &v0, const CVuVector &v1, const CVuVector &v2, const CVuVector &plane)
{
	LineToTriangle(p0, p1, v0, v1, v2, plane, true);
}

void
Vu0SphereToTriangle(const CVuVector &sphere, const CVuVector &v0, const CVuVector &v1, const CVuVector &v2, const CVuVector &plane)
{
	SphereToTriangle(sphere, v0, v1, v2, plane, true);
}

#ifdef __vita__
// Keep the VU plane scale (slightly different from 1/4096) and the order
// of edge tests. A predicate can omit normalisation, including sqrt/divide.
bool
Vu0LineToModelTriangle(const CVuVector &p0, const CVuVector &p1, const CompressedVector *verts, const CColTriangle &tri, const CColTrianglePlane &plane, bool contact)
{
	LineToTriangle(p0, p1, GetVertex(verts, tri.a), GetVertex(verts, tri.b), GetVertex(verts, tri.c),
	               VuScale(plane.Unpack(), 0.00024414f, 1.0f / 128), contact);
	return gVu0Result.hit;
}

bool
Vu0SphereToModelTriangle(const CVuVector &sphere, const CompressedVector *verts, const CColTriangle &tri, const CColTrianglePlane &plane, bool contact)
{
	SphereToTriangle(sphere, GetVertex(verts, tri.a), GetVertex(verts, tri.b), GetVertex(verts, tri.c),
	                 VuScale(plane.Unpack(), 0.00024414f, 1.0f / 128), contact);
	return gVu0Result.hit;
}

// A model against a model: many spheres and lines of the one against the same triangles of the other, those that the sphere around all of them touches. The same steps as above with
// the same numbers, but what does not depend on the sphere or the line is worked out once for each triangle, of the products that say on which side of an edge a point lies only those
// that the normal asks for, and a contact is only completed if it replaces the one that is known.
// Corners and edges are whole numbers of 1/128 and below 512: no rounding, so that the vector unit, which rounds differently, gives the same
struct sReadyTriangle {
	CVuVector corners[3], edges[3];	// edges: 0 to 1, 1 to 2, 2 to 0
	int32 normal[3];	// only for the signs
	uint8 sphereAxes, lineAxes, surface;	// axes: 1 x, 2 y, 4 z
};
enum { MOST_READY_TRIANGLES = 1024 };	// the original has room for 616 and writes over other things if there are more
static CVuVector gReadyPlanes[MOST_READY_TRIANGLES];
static sReadyTriangle gReadyTriangles[MOST_READY_TRIANGLES];
static int32 gNumReady;

// With leanTick nothing of that is worked out before somebody asks for it. Of the triangles there is a box each at first, made once with the planes of the model (ColModel.cpp): that of the
// corners in steps of 1/128. What has contact with a triangle touches its box as well: the nearest point lies on the triangle, or on its plane between the edges, and that is off by a hundredth
// of a metre at most (the normals are rounded). So a sphere or a line whose own box, ROOM wider on each side, does not reach the one of the triangle needs no other test. Most do not
enum { ONLY_BOX, ONLY_PLANE, IS_READY, NOT_TOUCHED };	// what is known of a triangle. The last two: whether the sphere around all touches it, the rest is made with that
static CColTriangleBox gReadyBoxes[MOST_READY_TRIANGLES + 3];	// the last three: see WhichReach
static uint16 gReadyIndices[MOST_READY_TRIANGLES];
static uint8 gReadyStates[MOST_READY_TRIANGLES];
static struct { CVuVector sphere; const CompressedVector *verts; const CColTriangle *tris; const CColTrianglePlane *planes; } gReadyFrom;
static const float ROOM = 0.125f;

static inline int16x8_t
BoxOf(float32x4_t low, float32x4_t high)	// of a sphere or a line, to be compared with those of the triangles
{
	const float32x4_t room = vdupq_n_f32(ROOM);
	const int16x4_t from = vqmovn_s32(vcvtq_n_s32_f32(vsubq_f32(low, room), 7)), to = vqmovn_s32(vcvtq_n_s32_f32(vaddq_f32(high, room), 7));
	return vcombine_s16(vset_lane_s16(32767, to, 3), vset_lane_s16(32767, vmvn_s16(from), 3));
}

static inline uint16x4_t
Apart(const CColTriangleBox &triangle, int16x8_t other)
{
	const uint16x8_t apart = vcgtq_s16(vld1q_s16(triangle.low), other);
	return vorr_u16(vget_low_u16(apart), vget_high_u16(apart));
}
static inline uint32
WhichReach(const CColTriangleBox *four, int16x8_t other)	// bits 0, 8, 16, 24. The way from the vectors to the processor is long: one for four
{
	const uint16x4_t apart = vpmax_u16(vpmax_u16(Apart(four[0], other), Apart(four[1], other)), vpmax_u16(Apart(four[2], other), Apart(four[3], other)));
	return ~vget_lane_u32(vreinterpret_u32_u8(vmovn_u16(vcombine_u16(apart, apart))), 0) & 0x01010101;
}

static inline int32 FloatBits(float f) { int32 i; __builtin_memcpy(&i, &f, 4); return i; }
static inline int32 AxesOf(const int16 *n, int32 least) { return (n[0] >= least || n[0] <= -least) | (n[1] >= least || n[1] <= -least) << 1 | (n[2] >= least || n[2] <= -least) << 2; }

static inline void
MakeReady(sReadyTriangle &t, const CompressedVector *verts, const CColTriangle &tri, const CColTrianglePlane &plane)
{
	const int16x4_t a = vld1_s16(&GetVertex(verts, tri.a).x), b = vld1_s16(&GetVertex(verts, tri.b).x), c = vld1_s16(&GetVertex(verts, tri.c).x);	// the fourth is not looked at
	vst1q_f32(&t.corners[0].x, vcvtq_n_f32_s32(vmovl_s16(a), 7)); vst1q_f32(&t.corners[1].x, vcvtq_n_f32_s32(vmovl_s16(b), 7)); vst1q_f32(&t.corners[2].x, vcvtq_n_f32_s32(vmovl_s16(c), 7));
	vst1q_f32(&t.edges[0].x, vcvtq_n_f32_s32(vsubl_s16(b, a), 7)); vst1q_f32(&t.edges[1].x, vcvtq_n_f32_s32(vsubl_s16(c, b), 7)); vst1q_f32(&t.edges[2].x, vcvtq_n_f32_s32(vsubl_s16(a, c), 7));
	t.normal[0] = plane.normal.x; t.normal[1] = plane.normal.y; t.normal[2] = plane.normal.z;
	t.sphereAxes = AxesOf(&plane.normal.x, 410);	// n * 0.00024414f > 0.1f
	t.lineAxes = AxesOf(&plane.normal.x, 2049);	// n * 0.00024414f > 0.5f
	t.surface = tri.surface;
}

// The sign bits of Cross(Sub(p, corner), edge), of the axes that count, against others: negative if one differs
template<bool X, bool Y, bool Z>
static inline int32
OtherSide(const RslV3 &p, const RslV3 &corner, const RslV3 &edge, const int32 *signs)
{
	const RslV3 d = Sub(p, corner);
	int32 differ = 0;
	if(X) differ |= FloatBits(d.y * edge.z - edge.y * d.z) ^ signs[0];
	if(Y) differ |= FloatBits(d.z * edge.x - edge.z * d.x) ^ signs[1];
	if(Z) differ |= FloatBits(d.x * edge.y - edge.x * d.y) ^ signs[2];
	return differ;
}

template<bool X, bool Y, bool Z>
static inline int32
InsideOfEdges(const RslV3 &p, const sReadyTriangle &t)	// a bit for each
{
	return (OtherSide<X, Y, Z>(p, t.corners[0], t.edges[0], t.normal) >= 0) | (OtherSide<X, Y, Z>(p, t.corners[1], t.edges[1], t.normal) >= 0) << 1 |
		(OtherSide<X, Y, Z>(p, t.corners[2], t.edges[2], t.normal) >= 0) << 2;
}

template<bool X, bool Y, bool Z>
static inline bool
IsBetweenEdges(const RslV3 &p, const sReadyTriangle &t)	// on the same side of all three
{
	const RslV3 d = Sub(p, t.corners[0]), &e = t.edges[0];
	int32 signs[3];
	if(X) signs[0] = FloatBits(d.y * e.z - e.y * d.z);
	if(Y) signs[1] = FloatBits(d.z * e.x - e.z * d.x);
	if(Z) signs[2] = FloatBits(d.x * e.y - e.x * d.y);
	return OtherSide<X, Y, Z>(p, t.corners[1], t.edges[1], signs) >= 0 && OtherSide<X, Y, Z>(p, t.corners[2], t.edges[2], signs) >= 0;
}

#define FOR_AXES(axes, function, ...) \
	((axes) == 1 ? function<true, false, false>(__VA_ARGS__) : (axes) == 2 ? function<false, true, false>(__VA_ARGS__) : (axes) == 4 ? function<false, false, true>(__VA_ARGS__) : \
	(axes) == 3 ? function<true, true, false>(__VA_ARGS__) : (axes) == 5 ? function<true, false, true>(__VA_ARGS__) : (axes) == 6 ? function<false, true, true>(__VA_ARGS__) : \
	(axes) == 7 ? function<true, true, true>(__VA_ARGS__) : function<false, false, false>(__VA_ARGS__))

// The rest of SphereToTriangle for a sphere that reaches the plane, s away from it. contact nil: only whether they touch. Else the contact is replaced by a deeper one, and only then the result is true
static inline bool
SphereToReadyTriangle(const CVuVector &sphere, float s, const CVuVector &plane, const sReadyTriangle &t, const CColSphere *original, CColPoint *contact)
{
	const RslV3 p = { sphere.x - plane.x * s, sphere.y - plane.y * s, sphere.z - plane.z * s };
	const int32 inside = FOR_AXES(t.sphereAxes, InsideOfEdges, p, t);
	RslV3 nearest, normal;
	float dist;
	if(inside == 7){
		if(contact == nil) return true;
		dist = Abs(s);
		if(!(original->radius - dist > contact->depth)) return false;
		nearest = p;
		const RslV3 dir = Sub(sphere, p);
		normal = Scale(dir, VuDiv(1.0f, Sqrt(Dot(dir, dir))));
	}else{
		float distSqr;
		if(inside == 6 || inside == 5 || inside == 3){	// outside of one: the nearest point of that edge
			const int32 edge = inside == 6 ? 0 : inside == 5 ? 1 : 2;
			distSqr = NearestPointOnEdge(nearest, sphere, t.corners[edge], t.edges[edge]);
		}else{
			nearest = t.corners[inside & 4 ? 1 : inside & 2 ? 0 : 2];
			const RslV3 d = Sub(nearest, sphere);
			distSqr = Dot(d, d);
		}
		if(!(sphere.w * sphere.w > distSqr))
			return false;
		if(contact == nil) return true;
		dist = Sqrt(distSqr);
		if(!(original->radius - dist > contact->depth)) return false;
		normal = Scale(Sub(sphere, nearest), VuDiv(1.0f, dist));
	}
	contact->point.x = nearest.x; contact->point.y = nearest.y; contact->point.z = nearest.z; contact->point.w = 0.0f;
	contact->normal.x = normal.x; contact->normal.y = normal.y; contact->normal.z = normal.z; contact->normal.w = 0.0f;
	contact->depth = original->radius - dist;
	contact->surfaceA = original->surface;
	contact->surfaceB.type = t.surface;
	contact->surfaceB.piece = 0;
	return true;
}

void
ForgetReadyTriangles()
{
	gNumReady = 0;
}

static inline void
SetPlane(CVuVector &plane, const CColTrianglePlane &from)
{
	plane.x = (int32)from.normal.x * 0.00024414f; plane.y = (int32)from.normal.y * 0.00024414f; plane.z = (int32)from.normal.z * 0.00024414f; plane.w = (int32)from.dist * (1.0f / 128);
}

static inline float DistanceTo(const CVuVector &plane, float x, float y, float z) { return x * plane.x + y * plane.y + z * plane.z - plane.w; }

void
MakeTriangleBoxes(CColTriangleBox *boxes, const CompressedVector *verts, const CColTriangle *tris, const CColTrianglePlane *planes, int32 num)
{
	for(int32 i = 0; i < num; i++){
		const int16x4_t a = vld1_s16(&GetVertex(verts, tris[i].a).x), b = vld1_s16(&GetVertex(verts, tris[i].b).x), c = vld1_s16(&GetVertex(verts, tris[i].c).x);	// the fourth is not looked at
		// One without a normal has contact with everything that its plane, which is none, lets through
		vst1q_s16(boxes[i].low, AxesOf(&planes[i].normal.x, 2049) ? vcombine_s16(vmin_s16(vmin_s16(a, b), c), vmvn_s16(vmax_s16(vmax_s16(a, b), c))) : vdupq_n_s16(-32768));
	}
	for(int32 i = num; i < num + 3; i++)
		vst1q_s16(boxes[i].low, vdupq_n_s16(32767));	// far from everything
}

static bool
MakeWhole(int32 i)	// true: the sphere around all touches it
{
	const CVuVector &sphere = gReadyFrom.sphere, &plane = gReadyPlanes[i];
	const int32 index = gReadyIndices[i];
	const float s = DistanceTo(plane, sphere.x, sphere.y, sphere.z);
	bool touches = false;
	if(Abs(sphere.w) > Abs(s)){
		MakeReady(gReadyTriangles[i], gReadyFrom.verts, gReadyFrom.tris[index], gReadyFrom.planes[index]);
		touches = SphereToReadyTriangle(sphere, s, plane, gReadyTriangles[i], nil, nil);
	}
	gReadyStates[i] = touches ? IS_READY : NOT_TOUCHED;
	return touches;
}

static __attribute__((noinline)) void
MakePlane(int32 i)
{
	SetPlane(gReadyPlanes[i], gReadyFrom.planes[gReadyIndices[i]]);
	gReadyStates[i] = ONLY_PLANE;
}

static __attribute__((noinline)) int32
KeepTouching(int32 num)	// the list is full of those that may touch: only those that do stay
{
	int32 kept = 0;
	for(int32 i = 0; i < num; i++){
		if(gReadyStates[i] == ONLY_BOX)
			MakePlane(i);
		if(gReadyStates[i] == ONLY_PLANE)
			MakeWhole(i);
		if(gReadyStates[i] == NOT_TOUCHED)
			continue;
		if(kept != i){
			gReadyPlanes[kept] = gReadyPlanes[i]; gReadyTriangles[kept] = gReadyTriangles[i]; gReadyBoxes[kept] = gReadyBoxes[i];
			gReadyIndices[kept] = gReadyIndices[i]; gReadyStates[kept] = IS_READY;
		}
		kept++;
	}
	return kept;
}

static inline bool
AddReaching(int32 &num, const CColTriangleBox *boxes, int32 i, uint32 reach)	// false: no room for four
{
	if(num + 4 > MOST_READY_TRIANGLES && (num = KeepTouching(num)) + 4 > MOST_READY_TRIANGLES)
		return false;
	for(; reach; reach >>= 8, i++)
		if(reach & 1){
			vst1q_s16(gReadyBoxes[num].low, vld1q_s16(boxes[i].low));
			gReadyIndices[num] = i;
			gReadyStates[num++] = ONLY_BOX;
		}
	return true;
}

// Those of first..last - 1 that the sphere touches; with boxes (nil: none) all that may do so: only the number 0 has a meaning
int32
FindReadyTriangles(const CVuVector &sphere, const CompressedVector *verts, const CColTriangle *tris, const CColTrianglePlane *planes, const CColTriangleBox *boxes, int32 first, int32 last)
{
	int32 num = gNumReady, i = first;
	gReadyFrom.sphere = sphere; gReadyFrom.verts = verts; gReadyFrom.tris = tris; gReadyFrom.planes = planes;
	if(boxes){
		const float32x4_t centre = vld1q_f32(&sphere.x), radius = vabsq_f32(vdupq_lane_f32(vget_high_f32(centre), 1));
		const int16x8_t box = BoxOf(vsubq_f32(centre, radius), vaddq_f32(centre, radius));
		bool room = true;
		for(; i + 4 <= last && room; i += 4){
			const uint32 reach = WhichReach(&boxes[i], box);
			if(reach)
				room = AddReaching(num, boxes, i, reach);
		}
		if(i < last && room)
			AddReaching(num, boxes, i, WhichReach(&boxes[i], box) & 0xFFFFFFFFu >> (4 - (last - i)) * 8);
	}else{
		const float x = sphere.x, y = sphere.y, z = sphere.z, reach = Abs(sphere.w);
		for(; i < last && num < MOST_READY_TRIANGLES; i++){
			CVuVector &plane = gReadyPlanes[num];
			SetPlane(plane, planes[i]);
			const float s = DistanceTo(plane, x, y, z);
			if(!(reach > Abs(s)))
				continue;
			MakeReady(gReadyTriangles[num], verts, tris[i], planes[i]);
			if(SphereToReadyTriangle(sphere, s, plane, gReadyTriangles[num], nil, nil)){
				vst1q_s16(gReadyBoxes[num].low, vdupq_n_s16(-32768));
				gReadyStates[num++] = IS_READY;
			}
		}
	}
	for(i = 0; i < 3; i++)
		vst1q_s16(gReadyBoxes[num + i].low, vdupq_n_s16(32767));
	return gNumReady = num;
}

// The next one that has not been ruled out: its plane is there. reach: see WhichReach
static inline bool
TakeReady(uint32 *reach, int32 first, int32 *i)
{
	while(*reach){
		const int32 k = first + (__builtin_ctz(*reach) >> 3);
		*reach &= *reach - 1;
		if(gReadyStates[k] == NOT_TOUCHED)
			continue;
		if(gReadyStates[k] == ONLY_BOX)
			MakePlane(k);
		*i = k;
		return true;
	}
	return false;
}

bool
SphereToReadyTriangles(const CVuVector &sphere, const CColSphere &original, CColPoint &contact)	// the deepest contact is kept; true: there was a deeper one
{
	const float32x4_t centre = vld1q_f32(&sphere.x), radius = vabsq_f32(vdupq_lane_f32(vget_high_f32(centre), 1));
	const int16x8_t box = BoxOf(vsubq_f32(centre, radius), vaddq_f32(centre, radius));
	const int32 num = gNumReady;
	bool found = false;
	for(int32 first = 0; first < num; first += 4){
		uint32 reach = WhichReach(&gReadyBoxes[first], box);
		for(int32 i; TakeReady(&reach, first, &i); ){
			const CVuVector &plane = gReadyPlanes[i];
			const float s = DistanceTo(plane, sphere.x, sphere.y, sphere.z);
			if(!(Abs(sphere.w) > Abs(s)) || (gReadyStates[i] == ONLY_PLANE && !MakeWhole(i)))
				continue;
			if(SphereToReadyTriangle(sphere, s, plane, gReadyTriangles[i], &original, &contact))
				found = true;
		}
	}
	return found;
}

bool
LineToReadyTriangles(const CVuVector &p0, const CVuVector &p1, CColPoint &contact, float &nearest)	// the nearest contact is kept, 0..1 along the line; true: there was a nearer one
{
	const RslV3 from = p0, to = p1;
	const float32x4_t start = vld1q_f32(&p0.x), end = vld1q_f32(&p1.x);
	const int16x8_t box = BoxOf(vminq_f32(start, end), vmaxq_f32(start, end));
	const int32 num = gNumReady;
	bool found = false;
	for(int32 first = 0; first < num; first += 4){
		uint32 reach = WhichReach(&gReadyBoxes[first], box);
		for(int32 i; TakeReady(&reach, first, &i); ){
			const CVuVector &plane = gReadyPlanes[i];
			const float d0 = Dot(plane, from), d1 = Dot(plane, to);
			if((FloatBits(plane.w - d0) ^ FloatBits(plane.w - d1)) >= 0)	// both ends on the same side
				continue;
			const float along = VuDiv(plane.w - d0, d1 - d0);
			if(!(along < nearest) || (gReadyStates[i] == ONLY_PLANE && !MakeWhole(i)))
				continue;
			const sReadyTriangle &t = gReadyTriangles[i];
			const RslV3 dir = Sub(to, from);
			const RslV3 p = { from.x + dir.x * along, from.y + dir.y * along, from.z + dir.z * along };
			if(!FOR_AXES(t.lineAxes, IsBetweenEdges, p, t))
				continue;
			contact.point.x = p.x; contact.point.y = p.y; contact.point.z = p.z; contact.point.w = 0.0f;
			contact.normal.x = plane.x; contact.normal.y = plane.y; contact.normal.z = plane.z; contact.normal.w = 0.0f;
			nearest = along;
			contact.surfaceA.type = 0; contact.surfaceA.piece = 0;
			contact.surfaceB.type = t.surface; contact.surfaceB.piece = 0;
			found = true;
		}
	}
	return found;
}
#endif
