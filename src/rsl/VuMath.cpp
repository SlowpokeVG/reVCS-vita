// The mathematics of the display library in plain C++ (0x192b00-0x192bcc, 0x272058-0x27232c, 0x2babf0-0x2badd8, 0x183858-0x1838c4).
// The originals of nearly all of these are written for vector unit 0 and cannot be the same instructions.
// Differences in the last bit are possible: the vector unit rounds towards zero and has no NaN and no denormals
#include "vumath.h"
#include "display.h"
#if defined(REVCS_TRACE) && defined(__ARM_NEON)
#include <arm_neon.h>
#endif

struct CQuad { uint128 q; };

cVuMatrix::cVuMatrix() {}

// Written in assembler for vector unit 0 in the original: the results by value go straight to the address in $4, which is not returned in $2,
// and most of them do not start at a multiple of 8. Below the same in C++ for other machines
#ifndef LCS_PC
#define VU_FUNCTION(name, code) __asm__(".text\n.align 3\n.globl " #name "\n.ent " #name "\n" #name ":\n.set noreorder\n.set noat\n" code ".set at\n.set reorder\n.end " #name "\n");

VU_FUNCTION(__as__9cVuMatrixRC9cVuMatrix,	// returns the source
	"lq $2,0($5)\n"
	"lq $3,16($5)\n"
	"sq $2,0($4)\n"
	"sq $3,16($4)\n"
	"lq $2,32($5)\n"
	"lq $3,48($5)\n"
	"sq $2,32($4)\n"
	"sq $3,48($4)\n"
	"jr $31\n"
	"add $2,$0,$5\n")

VU_FUNCTION(__ml__FRC9cVuMatrixT0,	// a * b
	"lqc2 vf05,0($5)\n"
	"lqc2 vf06,16($5)\n"
	"lqc2 vf07,32($5)\n"
	"lqc2 vf08,48($5)\n"
	"lqc2 vf01,0($6)\n"
	"lqc2 vf02,16($6)\n"
	"lqc2 vf03,32($6)\n"
	"lqc2 vf04,48($6)\n"
	"vmulax.xyzw ACC,vf05,vf01x\n"
	"vmadday.xyzw ACC,vf06,vf01y\n"
	"vmaddaz.xyzw ACC,vf07,vf01z\n"
	"vmaddw.xyzw vf09,vf08,vf01w\n"
	"vmulax.xyzw ACC,vf05,vf02x\n"
	"vmadday.xyzw ACC,vf06,vf02y\n"
	"vmaddaz.xyzw ACC,vf07,vf02z\n"
	"vmaddw.xyzw vf10,vf08,vf02w\n"
	"vmulax.xyzw ACC,vf05,vf03x\n"
	"vmadday.xyzw ACC,vf06,vf03y\n"
	"vmaddaz.xyzw ACC,vf07,vf03z\n"
	"vmaddw.xyzw vf11,vf08,vf03w\n"
	"vmulax.xyzw ACC,vf05,vf04x\n"
	"vmadday.xyzw ACC,vf06,vf04y\n"
	"vmaddaz.xyzw ACC,vf07,vf04z\n"
	"vmaddw.xyzw vf12,vf08,vf04w\n"
	"sqc2 vf09,0($4)\n"
	"sqc2 vf10,16($4)\n"
	"sqc2 vf11,32($4)\n"
	"sqc2 vf12,48($4)\n"
	"jr $31\n"
	"nop\n")

VU_FUNCTION(__ml__FRC9cVuMatrixRC9CVuVector,	// m * v
	"lqc2 vf05,0($6)\n"
	"lqc2 vf01,0($5)\n"
	"lqc2 vf02,16($5)\n"
	"lqc2 vf03,32($5)\n"
	"lqc2 vf04,48($5)\n"
	"vmulax.xyzw ACC,vf01,vf05x\n"
	"vmadday.xyzw ACC,vf02,vf05y\n"
	"vmaddaz.xyzw ACC,vf03,vf05z\n"
	"vmaddw.xyzw vf02,vf04,vf05w\n"
	"sqc2 vf02,0($4)\n"
	"jr $31\n"
	"nop\n")

VU_FUNCTION(__pl__FRC9CVuVectorT0,
	"lqc2 vf01,0($5)\n"
	"lqc2 vf02,0($6)\n"
	"vadd.xyzw vf03,vf02,vf01\n"
	"nop\n"
	"nop\n"
	"nop\n"
	"sqc2 vf03,0($4)\n"
	"jr $31\n"
	"nop\n")

VU_FUNCTION(__mi__FRC9CVuVectorT0,
	"lqc2 vf01,0($5)\n"
	"lqc2 vf02,0($6)\n"
	"vsub.xyzw vf03,vf01,vf02\n"
	"nop\n"
	"nop\n"
	"nop\n"
	"sqc2 vf03,0($4)\n"
	"jr $31\n"
	"nop\n")

VU_FUNCTION(DotProduct4__FRC9CVuVectorT0,
	"vaddw.x vf04,vf00,vf00w\n"
	"lqc2 vf01,0($4)\n"
	"lqc2 vf02,0($5)\n"
	"vmul.xyzw vf03,vf02,vf01\n"
	"vmulax.x ACC,vf04,vf03x\n"
	"vmadday.x ACC,vf04,vf03y\n"
	"vmaddaz.x ACC,vf04,vf03z\n"
	"vmaddw.x vf02,vf04,vf03w\n"
	"nop\n"
	"nop\n"
	"nop\n"
	"qmfc2 $2,vf02\n"
	"nop\n"
	"mtc1 $2,$f0\n"
	"jr $31\n"
	"nop\n")

VU_FUNCTION(CrossProduct3__FRC9CVuVectorT0,	// w = 0
	"lqc2 vf01,0($5)\n"
	"lqc2 vf02,0($6)\n"
	"vopmula.xyz ACC,vf01,vf02\n"
	"vopmsub.xyz vf03,vf02,vf01\n"
	"nop\n"
	"nop\n"
	"nop\n"
	"nop\n"
	"sqc2 vf03,0($4)\n"
	"jr $31\n"
	"sw $0,12($4)\n")

VU_FUNCTION(Normalise3__FR9CVuVector,	// w = 0
	"lqc2 vf01,0($4)\n"
	"vmul.xyz vf02,vf01,vf01\n"
	"vmulax.w ACC,vf00,vf02x\n"
	"vmadday.w ACC,vf00,vf02y\n"
	"vmaddz.w vf02,vf00,vf02z\n"
	"vrsqrt Q,vf00w,vf02w\n"
	"vwaitq\n"
	"vmulq.xyzw vf01,vf01,Q\n"
	"sqc2 vf01,0($4)\n"
	"jr $31\n"
	"sw $0,12($4)\n")

VU_FUNCTION(NormaliseAndGetMagnitude3__FR9CVuVector,	// w = 0
	"lqc2 vf01,0($4)\n"
	"vmul.xyz vf02,vf01,vf01\n"
	"vmulax.w ACC,vf00,vf02x\n"
	"vmadday.w ACC,vf00,vf02y\n"
	"vmaddz.w vf02,vf00,vf02z\n"
	"vrsqrt Q,vf00w,vf02w\n"
	"vwaitq\n"
	"vmulq.xyzw vf03,vf01,Q\n"
	"vsqrt Q,vf02w\n"
	"vwaitq\n"
	"vaddq.x vf02,vf00,Q\n"
	"nop\n"
	"qmfc2 $2,vf02\n"
	"nop\n"
	"mtc1 $2,$f0\n"
	"sqc2 vf03,0($4)\n"
	"jr $31\n"
	"sw $0,12($4)\n")

VU_FUNCTION(VectorToInt__FPv,
	"lqc2 vf01,0($4)\n"
	"vftoi0.xyzw vf01,vf01\n"
	"vnop\n"
	"vnop\n"
	"vnop\n"
	"jr $31\n"
	"sqc2 vf01,0($4)\n")

VU_FUNCTION(IntToVector__FPv,
	"lqc2 vf01,0($4)\n"
	"vitof0.xyzw vf01,vf01\n"
	"vnop\n"
	"vnop\n"
	"vnop\n"
	"jr $31\n"
	"sqc2 vf01,0($4)\n")

VU_FUNCTION(VectorToFixed4__FPv,
	"lqc2 vf01,0($4)\n"
	"vftoi4.xyzw vf01,vf01\n"
	"vnop\n"
	"vnop\n"
	"vnop\n"
	"jr $31\n"
	"sqc2 vf01,0($4)\n")

VU_FUNCTION(GetClipFlags__FRC9CVuVector,
	"ctc2 $0,vi18\n"
	"lqc2 vf01,0($4)\n"
	"vclipw.xyz vf01,vf01w\n"
	"vnop\n"
	"vnop\n"
	"vnop\n"
	"vnop\n"
	"cfc2 $2,vi18\n"
	"jr $31\n"
	"nop\n")

VU_FUNCTION(__ml__FRC9CVuVectorf,
	"mfc1 $2,$f12\n"
	"lqc2 vf01,0($5)\n"
	"qmtc2 $2,vf02\n"
	"vmulx.xyzw vf01,vf01,vf02x\n"
	"sqc2 vf01,0($4)\n"
	"jr $31\n"
	"nop\n")

VU_FUNCTION(Min__FRC9CVuVectorT0,
	"lqc2 vf01,0($5)\n"
	"lqc2 vf02,0($6)\n"
	"vmini.xyzw vf03,vf02,vf01\n"
	"jr $31\n"
	"sqc2 vf03,0($4)\n")

VU_FUNCTION(Max__FRC9CVuVectorT0,
	"lqc2 vf01,0($5)\n"
	"lqc2 vf02,0($6)\n"
	"vmax.xyzw vf03,vf02,vf01\n"
	"jr $31\n"
	"sqc2 vf03,0($4)\n")

#else

#ifdef LCS_64	// the same multiplications and additions in the same order, four at a time: x86-64 and ARM64 alike
// In place, not as calls: a CVuVector goes back in registers and from there through memory, for which a small processor waits every time
typedef float vFloats __attribute__((vector_size(16)));
typedef int32 vInts __attribute__((vector_size(16)));
struct sRows { vFloats right, up, at, pos; };
static inline vFloats Load(const void *p) { vFloats v; __builtin_memcpy(&v, p, 16); return v; }
static inline void Store(void *p, vFloats v) { __builtin_memcpy(p, &v, 16); }
static inline sRows LoadRows(const cVuMatrix &m) { sRows r = { Load(&m.right), Load(&m.up), Load(&m.at), Load(&m.pos) }; return r; }
static inline vFloats Transform(const sRows &m, vFloats v) { return m.right * v[0] + m.up * v[1] + m.at * v[2] + m.pos * v[3]; }
static inline void
Multiply(cVuMatrix *r, const cVuMatrix &a, const cVuMatrix &b)	// r may be a or b
{
	const sRows m = LoadRows(a), n = LoadRows(b);
	Store(&r->right, Transform(m, n.right));
	Store(&r->up, Transform(m, n.up));
	Store(&r->at, Transform(m, n.at));
	Store(&r->pos, Transform(m, n.pos));
}
#else
// The Vita's scalar VFP honours the game's round-towards-zero mode.
// Write each column to its destination without a vector-return ABI round
// trip or an intermediate matrix. The destination must be distinct.
static inline void
TransformColumn(CVuVector &r, const cVuMatrix &m, const CVuVector &v)
{
	r.x = m.right.x * v.x + m.up.x * v.y + m.at.x * v.z + m.pos.x * v.w;
	r.y = m.right.y * v.x + m.up.y * v.y + m.at.y * v.z + m.pos.y * v.w;
	r.z = m.right.z * v.x + m.up.z * v.y + m.at.z * v.z + m.pos.z * v.w;
	r.w = m.right.w * v.x + m.up.w * v.y + m.at.w * v.z + m.pos.w * v.w;
}

#ifdef REVCS_TRACE
static inline void
Multiply(cVuMatrix *__restrict__ r, const cVuMatrix &a, const cVuMatrix &b)
{
	TransformColumn(r->right, a, b.right);
	TransformColumn(r->up, a, b.up);
	TransformColumn(r->at, a, b.at);
	TransformColumn(r->pos, a, b.pos);
}
#endif
#endif

cVuMatrix &
cVuMatrix::operator=(const cVuMatrix &src)
{
	right = src.right;
	up = src.up;
	at = src.at;
	pos = src.pos;
	return (cVuMatrix&)src;	// the original returns the source as well
}

cVuMatrix
operator*(const cVuMatrix &a, const cVuMatrix &b)
{
	cVuMatrix r;
#if defined(LCS_64) || defined(REVCS_TRACE)
	Multiply(&r, a, b);
#else
	r.right = a * b.right;
	r.up = a * b.up;
	r.at = a * b.at;
	r.pos = a * b.pos;
#endif
	return r;
}

CVuVector
operator*(const cVuMatrix &m, const CVuVector &v)
{
	CVuVector r;
#ifdef LCS_64
	Store(&r, Transform(LoadRows(m), Load(&v)));
#else
	TransformColumn(r, m, v);
#endif
	return r;
}

CVuVector
operator+(const CVuVector &a, const CVuVector &b)
{
	CVuVector r;
	r.x = a.x + b.x;
	r.y = a.y + b.y;
	r.z = a.z + b.z;
	r.w = a.w + b.w;
	return r;
}

CVuVector
operator-(const CVuVector &a, const CVuVector &b)	// 0x2BAC14
{
	CVuVector r;
	r.x = a.x - b.x;
	r.y = a.y - b.y;
	r.z = a.z - b.z;
	r.w = a.w - b.w;
	return r;
}

float
DotProduct4(const CVuVector &a, const CVuVector &b)
{
	return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}

CVuVector
CrossProduct3(const CVuVector &a, const CVuVector &b)	// 0x2BAC78
{
	CVuVector r;
	r.x = a.y * b.z - a.z * b.y;
	r.y = a.z * b.x - a.x * b.z;
	r.z = a.x * b.y - a.y * b.x;
	r.w = 0.0f;
	return r;
}

void
Normalise3(CVuVector &v)
{
	float f = 1.0f / Sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
	PC_ONLY(f = MinOp(f, 3.40282347e+38f);)	// 1/0 is the largest number on the PS2, so a vector of zeros stays one (cLightState::cLightState)
	v.x *= f;
	v.y *= f;
	v.z *= f;
	v.w = 0.0f;
}

float
NormaliseAndGetMagnitude3(CVuVector &v)	// 0x2BACD4
{
	float magnitude = Sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
	float f = 1.0f / magnitude;
	v.x *= f;
	v.y *= f;
	v.z *= f;
	v.w = 0.0f;
	return magnitude;
}

void
VectorToInt(void *v)
{
	for(int32 i = 0; i < 4; i++)
		((int32*)v)[i] = (int32)((float*)v)[i];
}

void
IntToVector(void *v)
{
	for(int32 i = 0; i < 4; i++)
		((float*)v)[i] = ((int32*)v)[i];
}

void
VectorToFixed4(void *v)
{
	for(int32 i = 0; i < 4; i++)
		((int32*)v)[i] = (int32)(((float*)v)[i] * 16.0f);
}

uint32
GetClipFlags(const CVuVector &v)	// against the absolute value of w; the original empties the clipping register first
{
	float w = v.w < 0.0f ? -v.w : v.w;
	uint32 flags = 0;
	if(v.x > w) flags |= 1;
	if(v.x < -w) flags |= 2;
	if(v.y > w) flags |= 4;
	if(v.y < -w) flags |= 8;
	if(v.z > w) flags |= 0x10;
	if(v.z < -w) flags |= 0x20;
	return flags;
}

CVuVector
operator*(const CVuVector &v, float f)
{
	CVuVector r;
	r.x = v.x * f;
	r.y = v.y * f;
	r.z = v.z * f;
	r.w = v.w * f;
	return r;
}

CVuVector
Min(const CVuVector &a, const CVuVector &b)	// 0x2BADB4
{
	CVuVector r;
	r.x = Min(a.x, b.x);
	r.y = Min(a.y, b.y);
	r.z = Min(a.z, b.z);
	r.w = Min(a.w, b.w);
	return r;
}

CVuVector
Max(const CVuVector &a, const CVuVector &b)	// 0x2BADC8
{
	CVuVector r;
	r.x = Max(a.x, b.x);
	r.y = Max(a.y, b.y);
	r.z = Max(a.z, b.z);
	r.w = Max(a.w, b.w);
	return r;
}

#endif

void
cVuMatrix::SetIdentity()
{
#if defined(__ARM_NEON) && defined(REVCS_TRACE)
	static const float unit[8] __attribute__((aligned(16))) = { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f };	// its rows are four windows of this
	vst1q_f32(&right.x, vld1q_f32(unit + 3));
	vst1q_f32(&up.x, vld1q_f32(unit + 2));
	vst1q_f32(&at.x, vld1q_f32(unit + 1));
	vst1q_f32(&pos.x, vld1q_f32(unit));
#else
	float *p = (float*)this;
	for(int32 i = 15; i >= 0; i--)
		*p++ = 0.0f;
	right.x = 1.0f;
	up.y = 1.0f;
	at.z = 1.0f;
	pos.w = 1.0f;
#endif
}

void
cVuMatrix::SetRow(int32 row, float x, float y, float z, float w)
{
	switch(row){
	case 1: right.x = x; up.x = y; at.x = z; pos.x = w; break;
	case 2: right.y = x; up.y = y; at.y = z; pos.y = w; break;
	case 3: right.z = x; up.z = y; at.z = z; pos.z = w; break;
	case 4: right.w = x; up.w = y; at.w = z; pos.w = w; break;
	}
}

void
cVuMatrix::SetTranslate(const CVector &v)
{
	SetIdentity();
	*(CQuad*)&pos = *(const CQuad*)&v;
	pos.w = 1.0f;
}

void
cVuMatrix::SetViewport(float nearZ, float farZ, const sDisplayRect *rect, float offsetX, float offsetY)
{
	float z = (nearZ + farZ) * 0.5f;
	float depth = (farZ - nearZ) * 0.5f;
	float w = rect->w * 0.5f;
	float h = rect->h * -0.5f;
	float x = w + offsetX + rect->x;
	float y = rect->h * 0.5f + offsetY + rect->y;
	SetIdentity();
	pos.z = z;
	right.x = w;
	pos.x = x;
	up.y = h;
	pos.y = y;
	at.z = depth;
}

void
cVuMatrix::SetProjection(float nearZ, float farZ, float width, float height)
{
	SetIdentity();
	right.x = 1.0f / width;
	up.y = height / width;
	at.z = -(farZ + nearZ) / (nearZ - farZ);
	at.w = 1.0f;
	pos.z = 2.0f * farZ * nearZ / (nearZ - farZ);
	pos.w = 0.0f;
}

CVuVector::CVuVector(float a, float b, float c)
{
	x = a;
	y = b;
	z = c;
	w = 1.0f;
}

CVuVector::CVuVector(float a, float b, float c, float d)
{
	x = a;
	y = b;
	z = c;
	w = d;
}

cVuPlane::cVuPlane() {}

void
cVuPlane::Set(const CVuVector &normal, const CVuVector &point)
{
	CVuVector n = normal;
	CVuVector p = point;
	Normalise3(n);
	n.w = 0.0f;
	p.w = 0.0f;
	*(CVuVector*)this = n;
	d = -DotProduct4(n, p);
}

// ---- 0x2E3DB8-0x2E3E90: tests of visibility.
// The originals only load the arguments into the registers of vector unit 0, start one of the programs at 0x2FA800-0x2FABB0 and fetch the
// results; here is what these programs compute (read from their code). Loaded at 0x180 (Display.cpp), so `program` has these values
#ifndef LCS_PC
VU_FUNCTION(VuTestSphere__FUiPC9CVuVectorPiT2,
	"ctc2.i $4,vi27\n"
	"lqc2 vf01,0($5)\n"
	"vnop\n"
	"vcallmsr $vi27\n"
	"cfc2.i $4,vi01\n"
	"cfc2 $5,vi02\n"
	"sra $4,$4,4\n"
	"sra $5,$5,4\n"
	"sw $4,0($6)\n"
	"jr $31\n"
	"sw $5,0($7)\n")

VU_FUNCTION(VuTestBox__FUiPC9CVuVectorPiT2,
	"ctc2.i $4,vi27\n"
	"lqc2 vf01,0($5)\n"
	"lqc2 vf02,16($5)\n"
	"vcallmsr $vi27\n"
	"cfc2.i $4,vi01\n"
	"cfc2 $5,vi02\n"
	"sra $4,$4,4\n"
	"sra $5,$5,4\n"
	"sw $4,0($6)\n"
	"jr $31\n"
	"sw $5,0($7)\n")

VU_FUNCTION(VuSetPlanes__FUiPC9cVuMatrix,
	"ctc2.i $4,vi27\n"
	"lqc2 vf01,0($5)\n"
	"lqc2 vf02,16($5)\n"
	"lqc2 vf03,32($5)\n"
	"lqc2 vf04,48($5)\n"
	"lqc2 vf05,64($5)\n"
	"lqc2 vf06,80($5)\n"
	"lqc2 vf07,96($5)\n"
	"lqc2 vf08,112($5)\n"
	"lqc2 vf09,128($5)\n"
	"lqc2 vf10,144($5)\n"
	"lqc2 vf11,160($5)\n"
	"lqc2 vf12,176($5)\n"
	"vcallmsr $vi27\n"
	"jr $31\n"
	"nop\n")

VU_FUNCTION(VuSetMatrix__FUiPC9cVuMatrix,
	"ctc2.i $4,vi27\n"
	"lqc2 vf01,0($5)\n"
	"lqc2 vf02,16($5)\n"
	"lqc2 vf03,32($5)\n"
	"lqc2 vf04,48($5)\n"
	"vcallmsr $vi27\n"
	"jr $31\n"
	"nop\n")

// Starts a program that takes nothing from the main processor; not called in the released game, name ours
VU_FUNCTION(VuCallProgram__FUi,
	"ctc2.i $4,vi27\n"
	"vnop\n"
	"vnop\n"
	"vcallmsr $vi27\n"
	"jr $31\n"
	"nop\n")

VU_FUNCTION(VuSetData__FUi,
	"ctc2.i $4,vi15\n"
	"jr $31\n"
	"nop\n")
#else
enum {
	VU0_TEST_SPHERE = 0x180, VU0_TEST_SPHERE2 = 0x182, VU0_TEST_BOX = 0x19D, VU0_TEST_BOX2 = 0x19F,
	VU0_SET_PLANES = 0x1C6, VU0_SET_VIEW = 0x1D3, VU0_SET_WORLD = 0x1D7
};
static cVuMatrix gVu0Planes[3][3];	// 12 planes: [0] relative to the camera, [1] in the world, [2] in the space of the model. Four planes in each matrix:
					// right, up, at: x, y, z of the normals, pos: distances
static uint32 gVu0Data;	// the original keeps the planes at this address
#if defined(REVCS_TRACE) && !defined(LCS_64)
// The planes in the space of a model are worked out when a test asks for them: most of what is tested is outside already for the first or second one
#define PLANES_ON_DEMAND
static cVuMatrix gVu0World;
static uint32 gVu0Missing;	// a bit for each plane

static inline float
MakeRow(const cVuMatrix &m, int32 row, const CVuVector &v)	// as TransformColumn
{
	return (&m.right.x)[row] * v.x + (&m.up.x)[row] * v.y + (&m.at.x)[row] * v.z + (&m.pos.x)[row] * v.w;
}

static void
MakePlane(int32 n)
{
	const cVuMatrix &from = gVu0Planes[1][n / 4];
	cVuMatrix &to = gVu0Planes[2][n / 4];
	const int32 row = n % 4;
	(&to.right.x)[row] = MakeRow(from, row, gVu0World.right);
	(&to.up.x)[row] = MakeRow(from, row, gVu0World.up);
	(&to.at.x)[row] = MakeRow(from, row, gVu0World.at);
	(&to.pos.x)[row] = MakeRow(from, row, gVu0World.pos);
	gVu0Missing &= ~(1u << n);
}

static void
MakePlanes()
{
	for(int32 n = 0; gVu0Missing; n++)
		if(gVu0Missing >> n & 1) MakePlane(n);
}
#endif

void VuSetData(uint32 address) { gVu0Data = address; }

// The bits of the four planes: x is the highest
static uint32
GetSigns(const CVuVector &v)
{
	return (v.x < 0.0f ? 8 : 0) | (v.y < 0.0f ? 4 : 0) | (v.z < 0.0f ? 2 : 0) | (v.w < 0.0f ? 1 : 0);
}

#ifdef LCS_64
static inline int32
GetSigns(vFloats v)
{
	const vInts bits = { 8, 4, 2, 1 }, set = (vInts)(v < 0.0f) & bits;
	return set[0] | set[1] | set[2] | set[3];
}
#endif

// outside: planes with the whole sphere on their positive side, inside: on their negative side; 12 bits, the first four planes are the highest.
// The second program uses the planes in the space of the model
void
VuTestSphere(uint32 program, const CVuVector *sphere, int32 *outside, int32 *inside)
{
	const cVuMatrix *planes = gVu0Planes[program == VU0_TEST_SPHERE ? 1 : 2];
#ifdef PLANES_ON_DEMAND
	if(program != VU0_TEST_SPHERE) MakePlanes();
#endif
	CVuVector centre = *sphere;
	centre.w = 1.0f;
	*outside = 0;
	*inside = 0;
	for(int32 i = 0; i < 3; i++){
#ifdef LCS_64
		const vFloats d = Transform(LoadRows(planes[i]), Load(&centre));
		*outside = *outside << 4 | GetSigns(sphere->w - d);
		*inside = *inside << 4 | GetSigns(d + sphere->w);
#else
		CVuVector distance = planes[i] * centre;
		CVuVector a, b;
		a.x = sphere->w - distance.x; b.x = distance.x + sphere->w;
		a.y = sphere->w - distance.y; b.y = distance.y + sphere->w;
		a.z = sphere->w - distance.z; b.z = distance.z + sphere->w;
		a.w = sphere->w - distance.w; b.w = distance.w + sphere->w;
		*outside = *outside << 4 | GetSigns(a);
		*inside = *inside << 4 | GetSigns(b);
#endif
	}
}

// The same for a box (min, max); but the first result has the planes with at least one corner on their negative side
static void
TestBoxPlanes(const cVuMatrix *planes, const CVuVector *box, int32 *outside, int32 *inside)
{
	CVuVector corner = box[0];
	corner.w = 1.0f;
	float size[3];
	size[0] = box[1].x - box[0].x;
	size[1] = box[1].y - box[0].y;
	size[2] = box[1].z - box[0].z;
	*outside = 0;
	*inside = 0;
	for(int32 i = 0; i < 3; i++){
#ifdef LCS_64
		const sRows m = LoadRows(planes[i]);
		vFloats n = Transform(m, Load(&corner)), f = n;
		const vFloats moves[3] = { m.right * size[0], m.up * size[1], m.at * size[2] };
		for(int32 axis = 0; axis < 3; axis++){
			const vFloats d = moves[axis];
			const vInts less = (vInts)(d < 0.0f);
			n += (vFloats)((vInts)d & less);
			f += (vFloats)((vInts)d & ~less);
		}
		*outside = *outside << 4 | GetSigns(n);
		*inside = *inside << 4 | GetSigns(f);
#else
		CVuVector nearest = planes[i] * corner;
		CVuVector farthest = nearest;
		const float *normal = &planes[i].right.x;
		for(int32 axis = 0; axis < 3; axis++)
			for(int32 k = 0; k < 4; k++){
				float d = normal[axis * 4 + k] * size[axis];
				if(d < 0.0f)
					(&nearest.x)[k] += d;
				else
					(&farthest.x)[k] += d;
			}
		*outside = *outside << 4 | GetSigns(nearest);
		*inside = *inside << 4 | GetSigns(farthest);
#endif
	}
}

void
VuTestBox(uint32 program, const CVuVector *box, int32 *outside, int32 *inside)
{
#ifdef PLANES_ON_DEMAND
	if(program != VU0_TEST_BOX) MakePlanes();
#endif
	TestBoxPlanes(gVu0Planes[program == VU0_TEST_BOX ? 1 : 2], box, outside, inside);
}

#ifdef REVCS_TRACE
// TestBound needs only the final class. Check one plane at a time so an
// outside box can stop immediately. Keep the VU order of the corner dot
// product and the three displacements, including edges exactly on a plane.
static inline void
ExpandRange(float delta, float &nearDistance, float &farDistance)
{
	if(delta < 0.0f)
		nearDistance += delta;
	else
		farDistance += delta;
}

static inline int32
ClassifyPlane(const cVuMatrix &planes, int row, const CVuVector &corner, const CVuVector &size)
{
	const float x = (&planes.right.x)[row];
	const float y = (&planes.up.x)[row];
	const float z = (&planes.at.x)[row];
	float nearDistance = x * corner.x + y * corner.y + z * corner.z + (&planes.pos.x)[row];
	float farDistance = nearDistance;
	ExpandRange(x * size.x, nearDistance, farDistance);
	ExpandRange(y * size.y, nearDistance, farDistance);
	ExpandRange(z * size.z, nearDistance, farDistance);
	if(!(nearDistance < 0.0f)) return 0;
	return farDistance < 0.0f ? 1 : 2;
}

#if defined(PLANES_ON_DEMAND) && defined(__ARM_NEON)
#define PLANES_AT_ONCE
// Nearly everything that is tested lies far from every plane, on the one side or on the other. That shows in the world as well as in the space of the model: four planes at a time, and
// without the planes in that space. The sums go another way here than in the tests below, and are rounded another way. Whatever comes closer to a plane than the errors of both is left
// to these tests, so the answer is always theirs: a distance is a sum of products, plane * point, with less than 12 roundings of 2^-23 on the way; CLOSE is 64 of them, of the largest
// sum that there can be
static const float VU0_CLOSE = 1.0f / 131072.0f;
enum { VU0_UNKNOWN = -1 };
struct sVuRows { float32x4_t x, y, z, w; };	// of a matrix; or the planes: x of all four, y ...
struct sVuSides { uint32x4_t out, in, farOut, farIn; };	// for certain. out, in: the point that is nearest to the inside, farOut, farIn: the farthest one
static float32x4_t gVu0Largest;	// x, y, z and distance of the planes in the world without the sign, the largest of all twelve
static const float gVu0NoMatrix[16] = { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f };

static inline sVuRows
LoadRows(const float *m)
{
	const sVuRows r = { vld1q_f32(m), vld1q_f32(m + 4), vld1q_f32(m + 8), vld1q_f32(m + 12) };
	return r;
}

static inline float32x2_t Largest(float32x4_t a, float32x4_t b, float32x4_t c) { a = vmaxq_f32(vmaxq_f32(vabsq_f32(a), vabsq_f32(b)), vabsq_f32(c)); return vpmax_f32(vget_low_f32(a), vget_high_f32(a)); }

static void
FindLargestPlanes()
{
	const sVuRows a = LoadRows(&gVu0Planes[1][0].right.x), b = LoadRows(&gVu0Planes[1][1].right.x), c = LoadRows(&gVu0Planes[1][2].right.x);
	gVu0Largest = vcombine_f32(vpmax_f32(Largest(a.x, b.x, c.x), Largest(a.y, b.y, c.y)), vpmax_f32(Largest(a.z, b.z, c.z), Largest(a.w, b.w, c.w)));
}

static inline float32x4_t
SumRows(const sVuRows &m, float32x4_t v)	// m * v
{
	float32x4_t r = vmulq_lane_f32(m.x, vget_low_f32(v), 0);
	r = vmlaq_lane_f32(r, m.y, vget_low_f32(v), 1);
	r = vmlaq_lane_f32(r, m.z, vget_high_f32(v), 0);
	return vmlaq_lane_f32(r, m.w, vget_high_f32(v), 1);
}

static inline float32x4_t
SumPoint(const sVuRows &m, float32x4_t v)	// the same with 1 for v.w
{
	float32x4_t r = vmlaq_lane_f32(m.w, m.x, vget_low_f32(v), 0);
	r = vmlaq_lane_f32(r, m.y, vget_low_f32(v), 1);
	return vmlaq_lane_f32(r, m.z, vget_high_f32(v), 0);
}

static inline float32x4_t
GetClose(const sVuRows &world, float32x4_t reach, float32x4_t radius)	// reach: how far x, y, z go, without the sign
{
	const sVuRows m = { vabsq_f32(world.x), vabsq_f32(world.y), vabsq_f32(world.z), vabsq_f32(world.w) };
	const float32x4_t d = vmulq_f32(SumPoint(m, reach), gVu0Largest);
	float32x2_t sum = vpadd_f32(vget_low_f32(d), vget_high_f32(d));
	sum = vpadd_f32(sum, sum);
	return vmlaq_f32(vdupq_n_f32(0.000001f), vaddq_f32(vcombine_f32(sum, sum), radius), vdupq_n_f32(VU0_CLOSE));
}

static inline void
SetSides(sVuSides *s, float32x4_t nearest, float32x4_t farthest, float32x4_t close)	// compared as integers, which is the same as close is above 0; of comparisons of floats the compiler makes single ones
{
	const int32x4_t least = vreinterpretq_s32_f32(close);
	s->out = vcgeq_s32(vreinterpretq_s32_f32(nearest), least);
	s->in = vcgtq_s32(vreinterpretq_s32_f32(vnegq_f32(nearest)), least);
	s->farOut = vcgeq_s32(vreinterpretq_s32_f32(farthest), least);
	s->farIn = vcgtq_s32(vreinterpretq_s32_f32(vnegq_f32(farthest)), least);
}

struct sVuBox {
	float32x4_t corner, x, y, z, close;	// a corner and the three sides from there
	inline sVuSides Look(const cVuMatrix &matrix) const {
		const sVuRows planes = LoadRows(&matrix.right.x);
		const float32x4_t zero = vdupq_n_f32(0.0f), at = SumRows(planes, corner), a = SumRows(planes, x), b = SumRows(planes, y), c = SumRows(planes, z);
		sVuSides s;
		SetSides(&s, vaddq_f32(vaddq_f32(vaddq_f32(at, vminq_f32(a, zero)), vminq_f32(b, zero)), vminq_f32(c, zero)),
		         vaddq_f32(vaddq_f32(vaddq_f32(at, vmaxq_f32(a, zero)), vmaxq_f32(b, zero)), vmaxq_f32(c, zero)), close);
		return s;
	}
};

struct sVuSphere {
	float32x4_t centre, radius, close;
	inline sVuSides Look(const cVuMatrix &matrix) const {
		const float32x4_t at = SumRows(LoadRows(&matrix.right.x), centre);
		sVuSides s;
		SetSides(&s, vsubq_f32(at, radius), vaddq_f32(at, radius), close);
		return s;
	}
};

static inline uint32x2_t Any(uint32x4_t a, uint32x2_t b) { return vorr_u32(vorr_u32(vget_low_u32(a), vget_high_u32(a)), b); }
static inline uint32x2_t All(uint32x4_t a, uint32x2_t b) { return vand_u32(vand_u32(vget_low_u32(a), vget_high_u32(a)), b); }

static inline uint64	// of six planes. Bits 0-15: one of them has it outside, 32-47: none has; 16-31, 48-63: the same for the farthest points
JoinSides(const sVuSides &four, uint32x2_t out, uint32x2_t in, uint32x2_t farOut, uint32x2_t farIn)
{
	const uint32x2_t any = vpmax_u32(Any(four.out, out), Any(four.farOut, farOut)), all = vpmin_u32(All(four.in, in), All(four.farIn, farIn));
	return vget_lane_u64(vreinterpret_u64_u16(vmovn_u32(vcombine_u32(any, all))), 0);
}

template<class T>
static inline int32
ClassifyAtOnce(const T &thing)
{
	const sVuSides two = thing.Look(gVu0Planes[1][1]);
	uint64 sides = JoinSides(thing.Look(gVu0Planes[1][2]), vget_high_u32(two.out), vget_high_u32(two.in), vget_high_u32(two.farOut), vget_high_u32(two.farIn));	// the frustum
	uint32 any = (uint32)sides, all = (uint32)(sides >> 32);
	if(any & 0xFFFF) return 0;
	if(!(all & 0xFFFF)) return VU0_UNKNOWN;
	if(any == 0) return all >> 16 ? 1 : VU0_UNKNOWN;
	sides = JoinSides(thing.Look(gVu0Planes[1][0]), vget_low_u32(two.out), vget_low_u32(two.in), vget_low_u32(two.farOut), vget_low_u32(two.farIn));	// where it must be clipped
	any = (uint32)sides; all = (uint32)(sides >> 32);
	if(any) return 2;
	return all == 0xFFFFFFFF ? 1 : VU0_UNKNOWN;
}
#endif

int32
VuClassifyBox(uint32 program, const CVuVector *box)
{
#ifdef PLANES_AT_ONCE
	const float32x4_t low = vld1q_f32(&box[0].x), sides = vsubq_f32(vld1q_f32(&box[1].x), low);
	const sVuRows world = LoadRows(program != VU0_TEST_BOX ? &gVu0World.right.x : gVu0NoMatrix);
	const sVuBox atOnce = { SumPoint(world, low), vmulq_lane_f32(world.x, vget_low_f32(sides), 0), vmulq_lane_f32(world.y, vget_low_f32(sides), 1), vmulq_lane_f32(world.z, vget_high_f32(sides), 0),
	                        GetClose(world, vaddq_f32(vabsq_f32(low), vabsq_f32(sides)), vdupq_n_f32(0.0f)) };
	const int32 visibility = ClassifyAtOnce(atOnce);
	if(visibility != VU0_UNKNOWN) return visibility;
#endif
	const cVuMatrix *planes = gVu0Planes[program == VU0_TEST_BOX ? 1 : 2];
	const CVuVector size(box[1].x - box[0].x, box[1].y - box[0].y, box[1].z - box[0].z, 0.0f);
	// Low six bits of VuTestBox are the frustum. Its high six are needed
	// only when the box intersects the frustum and might need clipping.
	bool inside = true;
	for(int i = 6; i < 12; ++i){
#ifdef PLANES_ON_DEMAND
		if(program != VU0_TEST_BOX && gVu0Missing >> i & 1) MakePlane(i);
#endif
		const int32 side = ClassifyPlane(planes[i / 4], i % 4, box[0], size);
		if(side == 0) return 0;
		if(side == 2) inside = false;
	}
	if(inside) return 1;
	for(int i = 0; i < 6; ++i){
#ifdef PLANES_ON_DEMAND
		if(program != VU0_TEST_BOX && gVu0Missing >> i & 1) MakePlane(i);
#endif
		if(ClassifyPlane(planes[i / 4], i % 4, box[0], size) != 1)
			return 2;
	}
	return 1;
}

// The same for a sphere, with a radius that is not negative: VuTestSphere and what IsSphereInFrustum makes of it
int32
VuClassifySphere(uint32 program, const CVuVector *sphere)
{
	const bool model = program != VU0_TEST_SPHERE;
#ifdef PLANES_AT_ONCE
	const float32x4_t centre = vld1q_f32(&sphere->x), size = vdupq_n_f32(sphere->w);
	const sVuRows world = LoadRows(model ? &gVu0World.right.x : gVu0NoMatrix);
	const sVuSphere atOnce = { SumPoint(world, centre), size, GetClose(world, vabsq_f32(centre), size) };
	const int32 visibility = ClassifyAtOnce(atOnce);
	if(visibility != VU0_UNKNOWN) return visibility;
#endif
	const cVuMatrix *planes = gVu0Planes[model ? 2 : 1];
	const float x = sphere->x, y = sphere->y, z = sphere->z, radius = sphere->w;
	bool inside = true;
	for(int32 n = 0; n < 12; n++){
		const int32 i = n < 6 ? n + 6 : n - 6, row = i % 4;
		if(n == 6 && inside) return 1;
#ifdef PLANES_ON_DEMAND
		if(model && gVu0Missing >> i & 1) MakePlane(i);
#endif
		const cVuMatrix &p = planes[i / 4];
		const float distance = (&p.right.x)[row] * x + (&p.up.x)[row] * y + (&p.at.x)[row] * z + (&p.pos.x)[row];
		if(n < 6){
			if(radius - distance < 0.0f) return 0;
			if(!(distance + radius < 0.0f)) inside = false;
		}else if(!(distance + radius < 0.0f))
			return 2;
	}
	return 1;
}

void VuCopyWorldPlanes(cVuMatrix *planes)
{
	for(int i = 0; i < 3; ++i)
		planes[i] = gVu0Planes[1][i];
}
#endif

void
VuSetPlanes(uint32 program, const cVuMatrix *planes)
{
	for(int32 i = 0; i < 3; i++)
		gVu0Planes[0][i] = planes[i];
}

// Brings the planes into the space before the matrix: camera to world (view) or world to model (world)
void
VuSetMatrix(uint32 program, const cVuMatrix *matrix)
{
#ifdef PLANES_ON_DEMAND
	if(program != VU0_SET_VIEW){
		memcpy((void*)&gVu0World, (const void*)matrix, sizeof(gVu0World));
		gVu0Missing = 0xFFF;
		return;
	}
#endif
	int32 from = program == VU0_SET_VIEW ? 0 : 1;
	for(int32 i = 0; i < 3; i++)
#if defined(LCS_64) || defined(REVCS_TRACE)
		Multiply(&gVu0Planes[from + 1][i], gVu0Planes[from][i], *matrix);
#else
		gVu0Planes[from + 1][i] = gVu0Planes[from][i] * *matrix;
#endif
#ifdef PLANES_AT_ONCE
	FindLargestPlanes();
#endif
}
#endif
