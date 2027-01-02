#include "collision.h"
#include "../skel/phase.h"
#ifdef LCS_LIBRW
#include "../extras/gamefixes.h"
#endif
// the VU0 part of CCollision: lines and spheres against triangles run as VU0 micro programs, started while the CPU unpacks the next triangle
#include "surface.h"
#include "vu0.h"
inline bool IsSeeThrough(uint8 surf) { return surf == SURFACE_GLASS || surf == SURFACE_TRANSPARENT_CLOTH || surf == SURFACE_16 || surf == SURFACE_31 || surf == SURFACE_12; }
inline bool IsShootThrough(uint8 surf) { return surf == SURFACE_TRANSPARENT_CLOTH || surf == SURFACE_16 || surf == SURFACE_31 || surf == SURFACE_12; }
CVector CrossProduct(const CVector &a, const CVector &b);
CVector operator*(const CMatrix &m, const CVector &v); CVector Multiply3x3(const CMatrix &m, const CVector &v);
// two overloads with identical code: RslV3 (2e7f98) for the spheres, CVector (2e8008) for the lines
void TransformPoints(CVuVector *out, int32 n, const CMatrix &mat, const RslV3 *in, int32 stride);
void TransformPoints(CVuVector *out, int32 n, const CMatrix &mat, const CVector *in, int32 stride);

struct CVuLine { CVuVector p0, p1; CVuLine() {} CColLine &Line() { return *(CColLine*)this; } };

#if defined(__ARM_NEON) && defined(REVCS_TRACE)
#include <arm_neon.h>
// Most rays miss the box of a model, and far: the ends in its space, then on which side of the box they are. What follows calculates in another way and rounds
// otherwise, but by less than a hundredth of a metre; so what is further away than MARGIN is a miss for TestLineBox as well. false: ask it
static inline bool
MissesBox(const CColLine &line, const CMatrix &matrix, const CBox &box)
{
	if(!revcs::trace::enabled(revcs::trace::LeanTick))
		return false;
	const float MARGIN = 0.0625f;
	const float32x4x4_t axes = vld4q_f32(matrix.f[0]);	// the x of right, forward, up and position, then the y and the z
	const float32x4_t place = vld1q_f32(matrix.f[3]);
	const float32x4_t from = vsubq_f32(vld1q_f32(&line.p0.x), place), to = vsubq_f32(vld1q_f32(&line.p1.x), place);
	const float32x4_t p0 = vmlaq_lane_f32(vmlaq_lane_f32(vmulq_lane_f32(axes.val[0], vget_low_f32(from), 0), axes.val[1], vget_low_f32(from), 1), axes.val[2], vget_high_f32(from), 0);
	const float32x4_t p1 = vmlaq_lane_f32(vmlaq_lane_f32(vmulq_lane_f32(axes.val[0], vget_low_f32(to), 0), axes.val[1], vget_low_f32(to), 1), axes.val[2], vget_high_f32(to), 0);
	const float32x4_t gap = vmaxq_f32(vsubq_f32(vminq_f32(p0, p1), vld1q_f32(&box.max.x)), vsubq_f32(vld1q_f32(&box.min.x), vmaxq_f32(p0, p1)));	// by axis
	const float32x2_t most = vmax_f32(vpmax_f32(vget_low_f32(gap), vget_low_f32(gap)), vget_high_f32(gap));
	return vget_lane_f32(most, 0) > MARGIN;
}
#define MISSES_BOX(line, matrix, model) AHEAD(&(model).boundingBox); if(MissesBox(line, matrix, (model).boundingBox)) return false;

#else
#define MISSES_BOX(line, matrix, model)
#endif

inline void UnpackTriangle(VuTriangleData &tri, const CompressedVector &a, const CompressedVector &b, const CompressedVector &c, const CColTrianglePlane &plane)
{
	tri.v0 = a.Unpack();
	tri.v1 = b.Unpack();
	tri.v2 = c.Unpack();
	tri.plane = plane.Unpack();
}
static float dist;	// of the last line/triangle hit, 0..1 along the line

// result of the last line/triangle program; the point is only replaced by a nearer one
inline bool ProcessLineTriangleResult(CColPoint &point, CVuVector &pnt, CVuVector &normal, const CColTriangle *tri, float &mindist)
{
	if(GetVUresult(pnt, normal, dist) && dist < mindist){
		point.point = pnt;
		point.normal = normal;
		mindist = dist;
		point.surfaceA.type = 0;
		point.surfaceA.piece = 0;
		point.surfaceB.type = tri->surface;
		point.surfaceB.piece = 0;
		return true;
	}
	return false;
}

inline bool TestSphereBox(const CVuVector &sph, const CBox &box)
{
	if(sph.x + sph.w < box.min.x || sph.x - sph.w > box.max.x || sph.y + sph.w < box.min.y || sph.y - sph.w > box.max.y || sph.z + sph.w < box.min.z || sph.z - sph.w > box.max.z) return false;
	return true;
}
// result of the last sphere/triangle program: the deepest hit is kept
inline bool ProcessSphereTriangleResult(CColPoint &point, CVuVector &pnt, CVuVector &normal, const CColSphere &sph, const CColTriangle *tri)
{
	float depth;
	if(GetVUresult(pnt, normal, depth)){
		depth = sph.radius - depth;
		if(depth > point.depth){
			point.point = pnt;
			point.normal = normal;
			point.depth = depth;
			point.surfaceA = sph.surface;
			point.surfaceB.type = tri->surface;
			point.surfaceB.piece = 0;
			return true;
		}
	}
	return false;
}

#define UNPACK_TRIANGLE(i) UnpackTriangle(vutri, GetVertex(verts, tri->a), GetVertex(verts, tri->b), GetVertex(verts, tri->c), model.GetTrianglePlanes()[i])

#ifdef __vita__
// ARM runs the VU calculation synchronously. Consume each hit immediately:
// no lookahead, no duplicate test of the first eligible triangle.
static inline bool LineHitsTriangle(CColModel &model, int32 i, const CVuLine &line, bool contact)
{
	return Vu0LineToModelTriangle(line.p0, line.p1, model.vertices, model.triangles[i], model.GetTrianglePlanes()[i], contact);
}
#endif

void CCollision::ProcessLineTriangles(CColModel &model, int32 first, int32 last, bool ignoreSeeThrough, bool ignoreShootThrough, const CVuLine &line, CColPoint &point, float &mindist)
{
#ifdef __vita__
	CVuVector pnt, normal;
	for(int32 i = first; i < last; i++){
		CColTriangle *tri = &model.triangles[i];
		if(ignoreSeeThrough && IsSeeThrough(tri->surface)) continue;
		if(ignoreShootThrough && IsShootThrough(tri->surface)) continue;
		if(LineHitsTriangle(model, i, line, true))
			ProcessLineTriangleResult(point, pnt, normal, tri, mindist);
	}
#else
	CompressedVector *verts = model.vertices;
	CColTriangle *tris = model.triangles;
	VuTriangle vutri;
	CVuVector pnt, normal;
	CColTriangle *lasttri = 0;
	int32 i;
	for(i = first; i < last; i++){
		CColTriangle *tri = &tris[i];
		if(ignoreSeeThrough && IsSeeThrough(tri->surface)) continue;
		if(ignoreShootThrough && IsShootThrough(tri->surface)) continue;
		UNPACK_TRIANGLE(i);
		LineToTriangleCollisionCompressed(line.p0, line.p1, vutri);
		lasttri = tri;
		break;
	}
	// i is not advanced here: the first triangle is tested twice, in the original too
	for(; i < last; i++){
		CColTriangle *tri = &tris[i];
		if(ignoreSeeThrough && IsSeeThrough(tri->surface)) continue;
		if(ignoreShootThrough && IsShootThrough(tri->surface)) continue;
		UNPACK_TRIANGLE(i);
		ProcessLineTriangleResult(point, pnt, normal, lasttri, mindist);
		LineToTriangleCollisionCompressed(line.p0, line.p1, vutri);
		lasttri = tri;
	}
	if(lasttri)
		ProcessLineTriangleResult(point, pnt, normal, lasttri, mindist);
#endif
}

bool CCollision::TestLineTriangles(CColModel &model, int32 first, int32 last, bool ignoreSeeThrough, bool ignoreShootThrough, const CVuLine &line)
{
#ifdef __vita__
	for(int32 i = first; i < last; i++){
		CColTriangle *tri = &model.triangles[i];
		if(ignoreSeeThrough && IsSeeThrough(tri->surface)) continue;
		if(ignoreShootThrough && IsShootThrough(tri->surface)) continue;
		if(LineHitsTriangle(model, i, line, false)) return true;
	}
#else
	int32 lastTest = -1;
	CompressedVector *verts = model.vertices;
	CColTriangle *tris = model.triangles;
	VuTriangle vutri;
	int32 i;
	for(i = first; i < last; i++){
		CColTriangle *tri = &tris[i];
		if(ignoreSeeThrough && IsSeeThrough(tri->surface)) continue;
		if(ignoreShootThrough && IsShootThrough(tri->surface)) continue;
		UNPACK_TRIANGLE(i);
		LineToTriangleCollisionCompressed(line.p0, line.p1, vutri);
		lastTest = i;
		break;
	}
	for(; i < last; i++){
		CColTriangle *tri = &tris[i];
		if(ignoreSeeThrough && IsSeeThrough(tri->surface)) continue;
		if(ignoreShootThrough && IsShootThrough(tri->surface)) continue;
		UNPACK_TRIANGLE(i);
		if(GetVUresult())
			return true;
		LineToTriangleCollisionCompressed(line.p0, line.p1, vutri);
		lastTest = i;
	}
	if(lastTest != -1 && GetVUresult())
		return true;
#endif
	return false;
}

inline void StorePoly(CStoredCollPoly &poly, const CompressedVector *verts, const CColTriangle *tri)
{
	GetVertex(verts, tri->a).Get(poly.vert0);
	GetVertex(verts, tri->b).Get(poly.vert1);
	GetVertex(verts, tri->c).Get(poly.vert2);
	poly.valid = true;
}

void CCollision::ProcessVerticalLineTriangles(CColModel &model, const CVuLine &line, CColPoint &point, float &mindist, CStoredCollPoly &poly, int32 first, int32 last)
{
#ifdef __vita__
	CVuVector pnt, normal;
	const CColTriangle *nearest = nil;
	for(int32 i = first; i < last; i++)
		if(LineHitsTriangle(model, i, line, true) &&
		   ProcessLineTriangleResult(point, pnt, normal, &model.triangles[i], mindist))
			nearest = &model.triangles[i];
	if(nearest) StorePoly(poly, model.vertices, nearest);
#else
	CompressedVector *verts = model.vertices;
	CColTriangle *tris = model.triangles;
	CColTriangle *lasttri = 0;
	VuTriangle vutri;
	CVuVector pnt, normal;
	int32 i;
	for(i = first; i < last; i++){
		CColTriangle *tri = &tris[i];
		UNPACK_TRIANGLE(i);
		LineToTriangleCollisionCompressed(line.p0, line.p1, vutri);
		lasttri = tri;
		break;
	}
	for(; i < last; i++){
		CColTriangle *tri = &tris[i];
		UNPACK_TRIANGLE(i);
		bool registered = ProcessLineTriangleResult(point, pnt, normal, lasttri, mindist);
		LineToTriangleCollisionCompressed(line.p0, line.p1, vutri);
		if(registered)
			StorePoly(poly, verts, lasttri);
		lasttri = tri;
	}
	if(lasttri){
		bool registered = ProcessLineTriangleResult(point, pnt, normal, lasttri, mindist);
		if(registered)
			StorePoly(poly, verts, lasttri);
	}
#endif
}

void CCollision::FindSphereTriangles(const CColTriangle *tris, const CompressedVector *verts, CColModel &model, const CVuVector &sphere, int32 first, int32 last, int32 *indices, int32 &numIndices, VuTriangle &vutri)
{
	for(int32 i = first; i < last; i++){
		const CColTriangle *tri = &tris[i];
#ifdef __vita__
		if(Vu0SphereToModelTriangle(sphere, verts, *tri, model.GetTrianglePlanes()[i], false)){
#else
		UNPACK_TRIANGLE(i);
		SphereToTriangleCollisionCompressed(sphere, vutri);
		if(GetVUresult()){
#endif
			indices[numIndices] = i;
			numIndices++;
		}
	}
}

bool CCollision::TestLineOfSight(const CColLine &line, const CMatrix &matrix, CColModel &model, bool ignoreSeeThrough, bool ignoreShootThrough)
{
	MISSES_BOX(line, matrix, model)
	CMatrix matTransform;

	// line to model space
	Invert(matrix, matTransform);
	CVuLine newline;
	TransformPoints(&newline.p0, 2, matTransform, &line.p0, sizeof(CColLine) / 2);

	if(!TestLineBox(newline.Line(), model.boundingBox))
		return false;

	for(int32 i = 0; i < model.numSpheres; i++){
		if(ignoreSeeThrough && IsSeeThrough(model.spheres[i].surface.type)) continue;
		if(ignoreShootThrough && IsShootThrough(model.spheres[i].surface.type)) continue;
		if(TestLineSphere(newline.Line(), model.spheres[i]))
			return true;
	}
	for(int32 i = 0; i < model.numBoxes; i++){
		if(ignoreSeeThrough && IsSeeThrough(model.boxes[i].surface.type)) continue;
		if(ignoreShootThrough && IsShootThrough(model.boxes[i].surface.type)) continue;
		if(TestLineBox(newline.Line(), model.boxes[i]))
			return true;
	}

	CalculateTrianglePlanes(&model);
	if(model.numTriangles == 0)
		return false;
	int32 numDisks = model.numDisks;
	if(numDisks > 1){
		// only the first run whose box is hit is looked at; the PSP version goes on with the others, or the sun and the eyes of people go through houses
		for(int32 i = 0; i < numDisks; i++){
			CColDisk &disk = model.disks[i];
			CBox box = disk;
			if(TestLineBox(newline.Line(), box)){
				const bool hit = TestLineTriangles(model, disk.firstTriangle, disk.lastTriangle + 1, ignoreSeeThrough, ignoreShootThrough, newline);
				REPLAY(if(!hit && EngineFixes()) continue;)
				return hit;
			}
		}
	}else
		return TestLineTriangles(model, 0, model.numTriangles, ignoreSeeThrough, ignoreShootThrough, newline);
	return false;
}

bool CCollision::ProcessLineOfSight(const CColLine &line, const CMatrix &matrix, CColModel &model, CColPoint &point, float &mindist, bool ignoreSeeThrough, bool ignoreShootThrough)
{
	MISSES_BOX(line, matrix, model)
	CMatrix matTransform;

	// line to model space
	Invert(matrix, matTransform);
	CVuLine newline;
	TransformPoints(&newline.p0, 2, matTransform, &line.p0, sizeof(CColLine) / 2);
	if(mindist < 1.0f)
		newline.p1 = newline.p0 + (newline.p1 - newline.p0) * mindist;
	if(!TestLineBox(newline.Line(), model.boundingBox))
		return false;

	float coldist = 1.0f;
	for(int32 i = 0; i < model.numSpheres; i++){
		if(ignoreSeeThrough && IsSeeThrough(model.spheres[i].surface.type)) continue;
		if(ignoreShootThrough && IsShootThrough(model.spheres[i].surface.type)) continue;
		ProcessLineSphere(newline.Line(), model.spheres[i], point, coldist);
	}
	for(int32 i = 0; i < model.numBoxes; i++){
		if(ignoreSeeThrough && IsSeeThrough(model.boxes[i].surface.type)) continue;
		if(ignoreShootThrough && IsShootThrough(model.boxes[i].surface.type)) continue;
		ProcessLineBox(newline.Line(), model.boxes[i], point, coldist);
	}

	CalculateTrianglePlanes(&model);
	if(model.numTriangles){
		int32 numDisks = model.numDisks;
		if(numDisks > 1){
			for(int32 i = 0; i < numDisks; i++){
				CColDisk &disk = model.disks[i];
				CBox box = disk;
				if(TestLineBox(newline.Line(), box))
					ProcessLineTriangles(model, disk.firstTriangle, disk.lastTriangle + 1, ignoreSeeThrough, ignoreShootThrough, newline, point, coldist);
			}
		}else
			ProcessLineTriangles(model, 0, model.numTriangles, ignoreSeeThrough, ignoreShootThrough, newline, point, coldist);
	}

	if(coldist < 1.0f){
		point.point = matrix * point.point;
point.normal = Multiply3x3(matrix, point.GetNormal());
		mindist *= coldist;
		return true;
	}
	return false;
}

bool CCollision::ProcessVerticalLine(const CColLine &line, const CMatrix &matrix, CColModel &model, CColPoint &point, float &mindist, bool ignoreSeeThrough, bool ignoreShootThrough, CStoredCollPoly *poly)
{
	// both ignore flags are not looked at
	MISSES_BOX(line, matrix, model)
	CMatrix matTransform;
	CStoredCollPoly storedPoly;

	// line to model space
	Invert(matrix, matTransform);
	CVuLine newline;
	TransformPoints(&newline.p0, 2, matTransform, &line.p0, sizeof(CColLine) / 2);
	if(mindist < 1.0f)
		newline.p1 = newline.p0 + (newline.p1 - newline.p0) * mindist;
	if(!TestLineBox(newline.Line(), model.boundingBox))
		return false;

	float coldist = 1.0f;
	for(int32 i = 0; i < model.numSpheres; i++)
		ProcessLineSphere(newline.Line(), model.spheres[i], point, coldist);
	for(int32 i = 0; i < model.numBoxes; i++)
		ProcessLineBox(newline.Line(), model.boxes[i], point, coldist);

	CalculateTrianglePlanes(&model);
	storedPoly.valid = false;
	if(model.numTriangles){
		int32 numDisks = model.numDisks;
		if(numDisks > 1){
			for(int32 i = 0; i < numDisks; i++){
				CColDisk &disk = model.disks[i];
				CBox box = disk;
				if(TestVerticalLineBox(newline.Line(), box))
					ProcessVerticalLineTriangles(model, newline, point, coldist, storedPoly, disk.firstTriangle, disk.lastTriangle + 1);
			}
		}else
			ProcessVerticalLineTriangles(model, newline, point, coldist, storedPoly, 0, model.numTriangles);
	}

	if(coldist < 1.0f){
		point.point = matrix * point.point;
		point.normal = Multiply3x3(matrix, point.GetNormal());
		if(storedPoly.valid && poly){
			*poly = storedPoly;
			poly->vert0 = matrix * poly->vert0;
			poly->vert1 = matrix * poly->vert1;
			poly->vert2 = matrix * poly->vert2;
		}
		mindist *= coldist;
		return true;
	}
	return false;
}

bool CCollision::IsStoredPolyStillValidVerticalLine(const CVector &pos, float z, CColPoint &point, CStoredCollPoly *poly)
{
	if(!poly->valid)
		return false;
	CVuVector p0 = pos;
	CVuVector p1 = pos;
	p1.z = z;
	CVuVector plane, pnt;
	plane = CrossProduct(poly->vert2 - poly->vert0, poly->vert1 - poly->vert0);
	plane.Normalise();
	plane.w = DotProduct(plane, poly->vert0);
	LineToTriangleCollision(p0, p1, *(CVuVector*)&poly->vert0, *(CVuVector*)&poly->vert1, *(CVuVector*)&poly->vert2, plane);
	float dist;
	if(GetVUresult(pnt, plane, dist)){
		point.point = pnt;
		return true;
	}
	return false;
}

// matrixA/modelA against matrixB/modelB: A's spheres give up to 32 points, A's lines (wheels) one point and distance each.
// Work arrays are in the scratchpad.
#define SPR(offset) SCRATCHPAD(offset)
enum { MAX_COLLISION_POINTS = 32 };

#if defined(__ARM_NEON) && defined(REVCS_TRACE)
// The spheres of a model in the space of another one, against a box there. In four lanes, which round otherwise than the game does: that is enough for all but those within MARGIN of the border.
// Only for them the game's own matrix is made and its own question asked. Two of three times nothing touches anything, and most of the rest is far inside
static const float MARGIN = 0.0625f;
struct sSpace {
	float32x4_t x, y, z, place;	// Invert(a) * b
	float32x4_t centre, half;	// the box
	const CMatrix *a, *b;
	CMatrix *exact;		// the game's, if isExact
	const CBox *box;
	bool isExact;
};
#define NOT_CLEARED __attribute__((uninitialized))	// against -ftrivial-auto-var-init=zero

static inline float32x4_t
Turn(const float32x4x4_t &axes, float32x4_t v)
{
	return vmlaq_lane_f32(vmlaq_lane_f32(vmulq_lane_f32(axes.val[0], vget_low_f32(v), 0), axes.val[1], vget_low_f32(v), 1), axes.val[2], vget_high_f32(v), 0);
}

static inline void
Enter(sSpace &s, const CMatrix &a, const CMatrix &b, const CBox &box, CMatrix *exact)
{
	const float32x4x4_t axes = vld4q_f32(a.f[0]);
	s.x = Turn(axes, vld1q_f32(b.f[0])); s.y = Turn(axes, vld1q_f32(b.f[1])); s.z = Turn(axes, vld1q_f32(b.f[2]));
	s.place = Turn(axes, vsubq_f32(vld1q_f32(b.f[3]), vld1q_f32(a.f[3])));
	const float32x4_t low = vld1q_f32(&box.min.x), high = vld1q_f32(&box.max.x), by2 = vdupq_n_f32(0.5f);
	s.centre = vmulq_f32(vaddq_f32(low, high), by2); s.half = vmulq_f32(vsubq_f32(high, low), by2);
	s.a = &a; s.b = &b; s.box = &box; s.exact = exact; s.isExact = false;
}

static inline void
MakeExact(sSpace &s)
{
	if(s.isExact)
		return;
	s.exact->m_attachment = 0;
	Invert(*s.a, *s.exact);
	*s.exact *= *s.b;
	s.isExact = true;
}

static inline uint32x4_t
Greater(float32x4_t a, float32x4_t b)	// not vcgtq_f32: without -ffast-math GCC makes four comparisons of that, one after the other
{
	uint32x4_t r;
	__asm__("vcgt.f32 %q0, %q1, %q2" : "=w"(r) : "w"(a), "w"(b));
	return r;
}

static inline float32x4_t
Beyond(float32x4_t p, float32x4_t radius, float32x2_t centre, float32x2_t half, const int lane)	// one axis: how far four spheres are from the box, negative inside
{
	return vsubq_f32(vabdq_f32(p, lane ? vdupq_lane_f32(centre, 1) : vdupq_lane_f32(centre, 0)), vaddq_f32(radius, lane ? vdupq_lane_f32(half, 1) : vdupq_lane_f32(half, 0)));
}

static inline uint64
TestFour(const sSpace &s, const CSphere &a, const CSphere &b, const CSphere &c, const CSphere &d)	// a byte for each: the first four are not 0 if it is surely outside, the others if it surely touches
{
	const float32x4x2_t ab = vtrnq_f32(vld1q_f32(&a.center.x), vld1q_f32(&b.center.x)), cd = vtrnq_f32(vld1q_f32(&c.center.x), vld1q_f32(&d.center.x));
	const float32x4_t x = vcombine_f32(vget_low_f32(ab.val[0]), vget_low_f32(cd.val[0])), z = vcombine_f32(vget_high_f32(ab.val[0]), vget_high_f32(cd.val[0]));
	const float32x4_t y = vcombine_f32(vget_low_f32(ab.val[1]), vget_low_f32(cd.val[1])), radius = vcombine_f32(vget_high_f32(ab.val[1]), vget_high_f32(cd.val[1]));
	const float32x2_t mx = vget_low_f32(s.x), my = vget_low_f32(s.y), mz = vget_low_f32(s.z), place = vget_low_f32(s.place);
	const float32x4_t px = vmlaq_lane_f32(vmlaq_lane_f32(vmlaq_lane_f32(vdupq_lane_f32(place, 0), x, mx, 0), y, my, 0), z, mz, 0);
	const float32x4_t py = vmlaq_lane_f32(vmlaq_lane_f32(vmlaq_lane_f32(vdupq_lane_f32(place, 1), x, mx, 1), y, my, 1), z, mz, 1);
	const float32x4_t pz = vmlaq_lane_f32(vmlaq_lane_f32(vmlaq_lane_f32(vdupq_lane_f32(vget_high_f32(s.place), 0), x, vget_high_f32(s.x), 0), y, vget_high_f32(s.y), 0), z, vget_high_f32(s.z), 0);
	const float32x4_t beyond = vmaxq_f32(vmaxq_f32(Beyond(px, radius, vget_low_f32(s.centre), vget_low_f32(s.half), 0), Beyond(py, radius, vget_low_f32(s.centre), vget_low_f32(s.half), 1)),
	    Beyond(pz, radius, vget_high_f32(s.centre), vget_high_f32(s.half), 0));
	const float32x4_t margin = vdupq_n_f32(MARGIN);
	const uint16x8_t both = vcombine_u16(vmovn_u32(Greater(beyond, margin)), vmovn_u32(Greater(vnegq_f32(margin), beyond)));
	return vget_lane_u64(vreinterpret_u64_u8(vmovn_u16(both)), 0);
}

static inline bool
IsAsked(sSpace &s, const CSphere &sphere)	// as the game would say
{
	NOT_CLEARED CVuVector moved;
	MakeExact(s);
	TransformPoint(moved, *s.exact, sphere.center);
	moved.w = sphere.radius;
	return TestSphereBox(moved, *s.box);
}

static inline bool
Touches(sSpace &s, const CSphere &sphere)	// a single one
{
	const float32x4_t v = vld1q_f32(&sphere.center.x);	// and the radius
	const float32x4_t p = vmlaq_lane_f32(vmlaq_lane_f32(vmlaq_lane_f32(s.place, s.x, vget_low_f32(v), 0), s.y, vget_low_f32(v), 1), s.z, vget_high_f32(v), 0);
	const float32x4_t beyond = vsubq_f32(vabdq_f32(p, s.centre), vaddq_f32(s.half, vdupq_lane_f32(vget_high_f32(v), 1)));	// by axis
	const float32x2_t most = vmax_f32(vpmax_f32(vget_low_f32(beyond), vget_low_f32(beyond)), vget_high_f32(beyond));
	const float far = vget_lane_f32(most, 0);
	return far < -MARGIN || (!(far > MARGIN) && IsAsked(s, sphere));
}

static int32
FindSpheres(sSpace &s, const CColModel &model, int32 *indices)
{
	const int32 last = model.numSpheres - 1;
	int32 num = 0;
	for(int32 j = 0; j <= last; j += 4){
		const CColSphere *four = &model.spheres[j];
		const uint64 which = TestFour(s, four[0], four[Min(1, last - j)], four[Min(2, last - j)], four[Min(3, last - j)]);
		uint32 left = ~(uint32)which & 0x01010101;
		const uint32 sure = (uint32)(which >> 32);
		if(last - j < 3)
			left &= 0x00FFFFFF >> (2 - (last - j)) * 8;
		for(; left; left &= left - 1){
			const int32 bit = __builtin_ctz(left), i = j + (bit >> 3);
			if(sure >> bit & 1 || IsAsked(s, model.spheres[i]))
				indices[num++] = i;
		}
	}
	return num;
}

static void
Move(CVuVector *moved, const CMatrix &matrix, const CColSphere *spheres, const int32 *indices, int32 num)
{
	for(int32 i = 0; i < num; i++){
		const CColSphere &sphere = spheres[indices[i]];
		TransformPoint(moved[i], matrix, sphere.center);
		moved[i].w = sphere.radius;
	}
}

// ProcessColModels below with the same answers: what surely does not touch is left out before the game's arithmetic is done
static int32
ProcessModels(const CMatrix &matrixA, CColModel &modelA, const CMatrix &matrixB, CColModel &modelB, CColPoint *spherepoints, CColPoint *linepoints, float *linedists)
{
	static CMatrix matAB, matBA;
	static CVuVector spheresA[256];
	enum { MOST_BOXES = 256 };
	static int32 indicesA[256], indicesB[256], boxes[MOST_BOXES];
	NOT_CLEARED sSpace space;
	Enter(space, matrixB, matrixA, modelB.boundingBox, &matAB);
	if(!Touches(space, modelA.boundingSphere))
		return 0;
	const int32 numSpheresA = FindSpheres(space, modelA, indicesA);
	if(numSpheresA == 0 && modelA.numLines == 0)
		return 0;
	MakeExact(space);
	NOT_CLEARED CVuVector around;	// A in B space
	TransformPoint(around, matAB, (const RslV3&)modelA.boundingSphere.center);
	around.w = modelA.boundingSphere.radius;

	int32 numSpheresB = 0, numBoxesB = 0, numTrianglesB = 0;
	if(modelB.numSpheres){
		NOT_CLEARED sSpace back;
		Enter(back, matrixA, matrixB, modelA.boundingBox, &matBA);
		numSpheresB = FindSpheres(back, modelB, indicesB);
	}
	for(int32 j = 0; j < modelB.numBoxes; j++)
		if(TestSphereBox(around, modelB.boxes[j]) && numBoxesB < MOST_BOXES)
			boxes[numBoxesB++] = j;
	CCollision::CalculateTrianglePlanes(&modelB);
	ForgetReadyTriangles();
	if(modelB.numTriangles){
		const CColTriangleBox *triangleBoxes = modelB.GetTriangleBoxes();
		if(modelB.numDisks > 1){
			for(int32 n = 0; n < modelB.numDisks; n++){
				const CColDisk &disk = modelB.disks[n];
				if(TestSphereBox(around, disk))
					numTrianglesB = FindReadyTriangles(around, modelB.vertices, modelB.triangles, modelB.GetTrianglePlanes(), triangleBoxes, disk.firstTriangle, disk.lastTriangle + 1);
			}
		}else
			numTrianglesB = FindReadyTriangles(around, modelB.vertices, modelB.triangles, modelB.GetTrianglePlanes(), triangleBoxes, 0, modelB.numTriangles);
	}
	if(numSpheresB == 0 && numBoxesB == 0 && numTrianglesB == 0)
		return 0;

	int32 numCollisions = 0;
	spherepoints[0].depth = -1.0f;
	Move(spheresA, matAB, modelA.spheres, indicesA, numSpheresA);
	for(int32 i = 0; i < numSpheresA; i++){
		const CColSphere &original = modelA.spheres[indicesA[i]];
		const CColSphere &sphere = (const CColSphere&)spheresA[i];
		CColPoint &point = spherepoints[numCollisions];
		bool hasCollided = false;
		float coldist = 1.0e24f;
		for(int32 j = 0; j < numSpheresB; j++)
			if(CCollision::ProcessSphereSphere(sphere, modelB.spheres[indicesB[j]], point, coldist)){
				point.surfaceA = original.surface;
				hasCollided = true;
			}
		for(int32 j = 0; j < numBoxesB; j++)
			if(CCollision::ProcessSphereBox(sphere, modelB.boxes[boxes[j]], point, coldist)){
				point.surfaceA = original.surface;
				hasCollided = true;
			}
		if(numTrianglesB && SphereToReadyTriangles(spheresA[i], original, point))
			hasCollided = true;
		if(hasCollided){
			if(++numCollisions == MAX_COLLISION_POINTS)
				break;
			spherepoints[numCollisions].depth = -1.0f;
		}
	}
	for(int32 j = 0; j < numCollisions; j++){
		TransformPoint(spherepoints[j].point, matrixB, spherepoints[j].point);
		RotateVector(spherepoints[j].normal, matrixB, spherepoints[j].normal);
	}

	NOT_CLEARED CVuLine line;
	for(int32 i = 0; i < modelA.numLines; i++){
		bool hasCollided = false;
		TransformPoints(&line.p0, 2, matAB, &modelA.lines[i].p0, sizeof(CColLine) / 2);
		for(int32 j = 0; j < numSpheresB; j++)
			if(CCollision::ProcessLineSphere(line.Line(), modelB.spheres[indicesB[j]], linepoints[i], linedists[i]))
				hasCollided = true;
		for(int32 j = 0; j < numBoxesB; j++)
			if(CCollision::ProcessLineBox(line.Line(), modelB.boxes[boxes[j]], linepoints[i], linedists[i]))
				hasCollided = true;
		if(numTrianglesB && LineToReadyTriangles(line.p0, line.p1, linepoints[i], linedists[i]))
			hasCollided = true;
		if(hasCollided){
			TransformPoint(linepoints[i].point, matrixB, linepoints[i].point);
			RotateVector(linepoints[i].GetNormal(), matrixB, linepoints[i].GetNormal());
		}
	}
	return numCollisions;
}
#endif

int32 CCollision::ProcessColModels(const CMatrix &matrixA, CColModel &modelA, const CMatrix &matrixB, CColModel &modelB, CColPoint *spherepoints, CColPoint *linepoints, float *linedists)
{
	REVCS_PHASE(ColModels);
#if defined(__ARM_NEON) && defined(REVCS_TRACE)
	if(revcs::trace::enabled(revcs::trace::LeanTick))
		return ProcessModels(matrixA, modelA, matrixB, modelB, spherepoints, linepoints, linedists);
#endif
	CMatrix &matAB = *(CMatrix*)SPR(0x2020);
	VuTriangle vutri;
	int32 i, j, k;
	bool hasCollided;

	// A space to B space
	matAB.m_attachment = 0;
	Invert(matrixB, matAB);
	matAB *= matrixA;

	CVuVector bsphereAB;	// bounding sphere of A in B space
	TransformPoint(bsphereAB, matAB, (const RslV3&)modelA.boundingSphere.center);
	bsphereAB.w = modelA.boundingSphere.radius;
	if(!TestSphereBox(bsphereAB, modelB.boundingBox))
		return 0;

	CVuVector *aSpheresA = (CVuVector*)SPR(0x0000);
	int32 *aSphereIndicesA = (int32*)SPR(0x1200);
	// A's spheres in B space, against B's bounding box
	if(modelA.numSpheres){
		TransformPoints(aSpheresA, modelA.numSpheres, matAB, &modelA.spheres->center, sizeof(CColSphere));
		for(j = 0; j < modelA.numSpheres; j++)
			aSpheresA[j].w = modelA.spheres[j].radius;
	}
	int32 numSpheresA = 0;
	for(j = 0; j < modelA.numSpheres; j++)
		if(TestSphereBox(aSpheresA[j], modelB.boundingBox))
			aSphereIndicesA[numSpheresA++] = j;
	if(numSpheresA == 0 && modelA.numLines == 0)
		return 0;

	// B space to A space
	CMatrix &matBA = *(CMatrix*)SPR(0x2020 + sizeof(CMatrix));
	CVuVector *aSpheresB = (CVuVector*)SPR(0x0800);
	int32 *aSphereIndicesB = (int32*)SPR(0x1400);
	int32 *aBoxIndicesB = (int32*)SPR(0x1600);
	int32 *aTriangleIndicesB = (int32*)SPR(0x1680);
	// B's volumes against A's bounding volumes
	int32 numSpheresB = 0;
	if(modelB.numSpheres){
		matBA.m_attachment = 0;
		Invert(matrixA, matBA);
		matBA *= matrixB;
		TransformPoints(aSpheresB, modelB.numSpheres, matBA, &modelB.spheres->center, sizeof(CColSphere));
		for(j = 0; j < modelB.numSpheres; j++)
			aSpheresB[j].w = modelB.spheres[j].radius;
		for(j = 0; j < modelB.numSpheres; j++)
			if(TestSphereBox(aSpheresB[j], modelA.boundingBox))
				aSphereIndicesB[numSpheresB++] = j;
	}
	int32 numBoxesB = 0;
	for(j = 0; j < modelB.numBoxes; j++)
		if(TestSphereBox(bsphereAB, modelB.boxes[j]))
			aBoxIndicesB[numBoxesB++] = j;
	CompressedVector *verts;
	CColTriangle *tris;
#ifndef __vita__
	CColTriangle *tri, *lasttri;
#endif
	CalculateTrianglePlanes(&modelB);
	verts = modelB.vertices;
	tris = modelB.triangles;
	int32 numTrianglesB = 0;
#ifdef __vita__
	ForgetReadyTriangles();
#endif
	if(modelB.numTriangles){
		int32 numDisks = modelB.numDisks;
		if(numDisks > 1){
			for(int32 n = 0; n < numDisks; n++){
				CColDisk &disk = modelB.disks[n];
				CBox box = disk;
				if(TestSphereBox(bsphereAB, box))
#ifdef __vita__
					numTrianglesB = FindReadyTriangles(bsphereAB, verts, tris, modelB.GetTrianglePlanes(), nil, disk.firstTriangle, disk.lastTriangle + 1);
#else
					FindSphereTriangles(tris, verts, modelB, bsphereAB, disk.firstTriangle, disk.lastTriangle + 1, (int32*)SPR(0x1680), numTrianglesB, vutri);
#endif
			}
		}else
#ifdef __vita__
			numTrianglesB = FindReadyTriangles(bsphereAB, verts, tris, modelB.GetTrianglePlanes(), nil, 0, modelB.numTriangles);
#else
			FindSphereTriangles(tris, verts, modelB, bsphereAB, 0, modelB.numTriangles, (int32*)SPR(0x1680), numTrianglesB, vutri);
#endif
	}
	if(numSpheresB == 0 && numBoxesB == 0 && numTrianglesB == 0)
		return 0;

	// A's spheres against what is left of B
	CVuVector pnt, normal;
	int32 numCollisions = 0;
	spherepoints[0].depth = -1.0f;
	for(i = 0; i < numSpheresA; i++){
		CColSphere &sphA = modelA.spheres[aSphereIndicesA[i]];
		hasCollided = false;
		CVuVector &vusphA = aSpheresA[aSphereIndicesA[i]];
		float coldist = 1.0e24f;

		for(j = 0; j < numSpheresB; j++)
			if(ProcessSphereSphere((CColSphere&)vusphA, modelB.spheres[aSphereIndicesB[j]], spherepoints[numCollisions], coldist)){
				spherepoints[numCollisions].surfaceA = sphA.surface;
				hasCollided = true;
			}
		for(j = 0; j < numBoxesB; j++)
			if(ProcessSphereBox((CColSphere&)vusphA, modelB.boxes[aBoxIndicesB[j]], spherepoints[numCollisions], coldist)){
				spherepoints[numCollisions].surfaceA = sphA.surface;
				hasCollided = true;
			}
		if(numTrianglesB){
#ifdef __vita__
			if(SphereToReadyTriangles(vusphA, sphA, spherepoints[numCollisions]))
				hasCollided = true;
#else
			k = aTriangleIndicesB[0];
			tri = &tris[k];
			UnpackTriangle(vutri, GetVertex(verts, tri->a), GetVertex(verts, tri->b), GetVertex(verts, tri->c), modelB.GetTrianglePlanes()[k]);
			SphereToTriangleCollisionCompressed(vusphA, vutri);
			for(j = 1; j < numTrianglesB; j++){
				lasttri = tri;
				k = aTriangleIndicesB[j];
				tri = &tris[k];
				UnpackTriangle(vutri, GetVertex(verts, tri->a), GetVertex(verts, tri->b), GetVertex(verts, tri->c), modelB.GetTrianglePlanes()[k]);
				if(ProcessSphereTriangleResult(spherepoints[numCollisions], pnt, normal, sphA, lasttri))
					hasCollided = true;
				SphereToTriangleCollisionCompressed(vusphA, vutri);
			}
			if(ProcessSphereTriangleResult(spherepoints[numCollisions], pnt, normal, sphA, tri))
				hasCollided = true;
#endif
		}

		if(hasCollided){
			numCollisions++;
			if(numCollisions == MAX_COLLISION_POINTS)
				break;
			spherepoints[numCollisions].depth = -1.0f;
		}
	}
	for(j = 0; j < numCollisions; j++){
		TransformPoint(spherepoints[j].point, matrixB, spherepoints[j].point);
		RotateVector(spherepoints[j].normal, matrixB, spherepoints[j].normal);
	}

	// the same for A's lines
	bool *aCollided = (bool*)SPR(0x1FE0);
	CVuVector *aLinesA = (CVuVector*)SPR(0x1000);
	if(modelA.numLines)
		TransformPoints(aLinesA, modelA.numLines * 2, matAB, &modelA.lines->p0, sizeof(CColLine) / 2);
	for(i = 0; i < modelA.numLines; i++){
		aCollided[i] = false;
		CVuLine &lineA = ((CVuLine*)aLinesA)[i];

		for(j = 0; j < numSpheresB; j++)
			if(ProcessLineSphere(lineA.Line(), modelB.spheres[aSphereIndicesB[j]], linepoints[i], linedists[i]))
				aCollided[i] = true;
		for(j = 0; j < numBoxesB; j++)
			if(ProcessLineBox(lineA.Line(), modelB.boxes[aBoxIndicesB[j]], linepoints[i], linedists[i]))
				aCollided[i] = true;
		if(numTrianglesB){
#ifdef __vita__
			if(LineToReadyTriangles(lineA.p0, lineA.p1, linepoints[i], linedists[i]))
				aCollided[i] = true;
#else
			k = aTriangleIndicesB[0];
			tri = &tris[k];
			UnpackTriangle(vutri, GetVertex(verts, tri->a), GetVertex(verts, tri->b), GetVertex(verts, tri->c), modelB.GetTrianglePlanes()[k]);
			LineToTriangleCollisionCompressed(lineA.p0, lineA.p1, vutri);
			for(j = 1; j < numTrianglesB; j++){
				lasttri = tri;
				k = aTriangleIndicesB[j];
				tri = &tris[k];
				UnpackTriangle(vutri, GetVertex(verts, tri->a), GetVertex(verts, tri->b), GetVertex(verts, tri->c), modelB.GetTrianglePlanes()[k]);
				if(ProcessLineTriangleResult(linepoints[i], pnt, normal, lasttri, linedists[i]))
					aCollided[i] = true;
				LineToTriangleCollisionCompressed(lineA.p0, lineA.p1, vutri);
			}
			if(ProcessLineTriangleResult(linepoints[i], pnt, normal, tri, linedists[i]))
				aCollided[i] = true;
#endif
		}

		if(aCollided[i]){
			TransformPoint(linepoints[i].point, matrixB, linepoints[i].point);
			RotateVector(linepoints[i].GetNormal(), matrixB, linepoints[i].GetNormal());
		}
	}
	return numCollisions;
}

bool CCollision::TestSphereTriangle(const CColSphere &sphere, const CompressedVector *verts, const CColTriangle &tri, const CColTrianglePlane &plane)
{
	CVuVector vusphere;
	vusphere = *(const CVector*)&sphere.center;
	vusphere.w = sphere.radius;
#ifdef __vita__
	return Vu0SphereToModelTriangle(vusphere, verts, tri, plane, false);
#else
	VuTriangleData vutri;
	UnpackTriangle(vutri, GetVertex(verts, tri.a), GetVertex(verts, tri.b), GetVertex(verts, tri.c), plane);
	SphereToTriangleCollisionCompressed(vusphere, vutri);
	return GetVUresult() != 0;
#endif
}

// like TestLineOfSight, but only triangles with one surface, no spheres and no boxes
bool CCollision::TestLineOfSightSurface(const CColLine &line, const CMatrix &matrix, CColModel &model, uint8 surface)
{
	CMatrix matTransform;

	Invert(matrix, matTransform);
	CVuLine newline;
	TransformPoints(&newline.p0, 2, matTransform, &line.p0, sizeof(CColLine) / 2);

	if(!TestLineBox(newline.Line(), model.boundingBox))
		return false;

	CalculateTrianglePlanes(&model);
	if(model.numTriangles){
#ifdef __vita__
		for(int32 i = 0; i < model.numTriangles; i++)
			if(model.triangles[i].surface == surface && LineHitsTriangle(model, i, newline, false))
				return true;
#else
		int32 lastTest = -1;
		CompressedVector *verts = model.vertices;
		CColTriangle *tris = model.triangles;
		VuTriangle vutri;
		int32 i;
		for(i = 0; i < model.numTriangles; i++){
			CColTriangle *tri = &tris[i];
			if(tri->surface != surface) continue;
			UNPACK_TRIANGLE(i);
			LineToTriangleCollisionCompressed(newline.p0, newline.p1, vutri);
			lastTest = i;
			break;
		}
		for(; i < model.numTriangles; i++){
			CColTriangle *tri = &tris[i];
			if(tri->surface != surface) continue;
			UNPACK_TRIANGLE(i);
			if(GetVUresult())
				return true;
			LineToTriangleCollisionCompressed(newline.p0, newline.p1, vutri);
			lastTest = i;
		}
		if(lastTest != -1 && GetVUresult())
			return true;
#endif
	}
	return false;
}
