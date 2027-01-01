// H.264 (ISO 14496-10) as far as the films of the PSP disc use it: Main profile with CABAC, whole pictures, I and P, each of one slice, predicted from one picture, 4x4 transforms.
#include <stdlib.h>
#include <string.h>
#include "film.h"
#include "h264tables.h"

namespace film {
namespace {

enum { PAD = 32 };	// around a picture that others are predicted from
enum Kind { NOTHING, INTRA4, INTRA16, RAW, INTER, SKIP };	// of a macroblock; NOTHING: not there

const Byte LOW_RANGE[64][4] = { { 128, 176, 208, 240 }, { 128, 167, 197, 227 }, { 128, 158, 187, 216 }, { 123, 150, 178, 205 }, { 116, 142, 169, 195 }, { 111, 135, 160, 185 },
	{ 105, 128, 152, 175 }, { 100, 122, 144, 166 }, { 95, 116, 137, 158 }, { 90, 110, 130, 150 }, { 85, 104, 123, 142 }, { 81, 99, 117, 135 }, { 77, 94, 111, 128 },
	{ 73, 89, 105, 122 }, { 69, 85, 100, 116 }, { 66, 80, 95, 110 }, { 62, 76, 90, 104 }, { 59, 72, 86, 99 }, { 56, 69, 81, 94 }, { 53, 65, 77, 89 }, { 51, 62, 73, 85 },
	{ 48, 59, 69, 80 }, { 46, 56, 66, 76 }, { 43, 53, 63, 72 }, { 41, 50, 59, 69 }, { 39, 48, 56, 65 }, { 37, 45, 54, 62 }, { 35, 43, 51, 59 }, { 33, 41, 48, 56 },
	{ 32, 39, 46, 53 }, { 30, 37, 43, 50 }, { 29, 35, 41, 48 }, { 27, 33, 39, 45 }, { 26, 31, 37, 43 }, { 24, 30, 35, 41 }, { 23, 28, 33, 39 }, { 22, 27, 32, 37 },
	{ 21, 26, 30, 35 }, { 20, 24, 29, 33 }, { 19, 23, 27, 31 }, { 18, 22, 26, 30 }, { 17, 21, 25, 28 }, { 16, 20, 23, 27 }, { 15, 19, 22, 25 }, { 14, 18, 21, 24 },
	{ 14, 17, 20, 23 }, { 13, 16, 19, 22 }, { 12, 15, 18, 21 }, { 12, 14, 17, 20 }, { 11, 14, 16, 19 }, { 11, 13, 15, 18 }, { 10, 12, 15, 17 }, { 10, 12, 14, 16 },
	{ 9, 11, 13, 15 }, { 9, 11, 12, 14 }, { 8, 10, 12, 14 }, { 8, 9, 11, 13 }, { 7, 9, 11, 12 }, { 7, 9, 10, 12 }, { 7, 8, 10, 11 }, { 6, 8, 9, 11 }, { 6, 7, 9, 10 },
	{ 6, 7, 8, 9 }, { 2, 2, 2, 2 } };
const Byte AFTER_LOW[64] = { 0, 0, 1, 2, 2, 4, 4, 5, 6, 7, 8, 9, 9, 11, 11, 12, 13, 13, 15, 15, 16, 16, 18, 18, 19, 19, 21, 21, 22, 22, 23, 24, 24, 25, 26, 26, 27, 27, 28, 29, 29, 30,
	30, 30, 31, 32, 32, 33, 33, 33, 34, 34, 35, 35, 35, 36, 36, 36, 37, 37, 37, 38, 38, 63 };
const Byte ORDER[16] = { 0, 1, 4, 8, 5, 2, 3, 6, 9, 12, 13, 10, 7, 11, 14, 15 };	// of the coefficients of a block
const Byte PLACE[16] = { 0, 1, 4, 5, 2, 3, 6, 7, 8, 9, 12, 13, 10, 11, 14, 15 };	// of the blocks of a macroblock: x | y << 2
const Byte STEPS[6][3] = { { 10, 13, 16 }, { 11, 14, 18 }, { 13, 16, 20 }, { 14, 18, 23 }, { 16, 20, 25 }, { 18, 23, 29 } };	// even places, mixed, odd
const Byte CHROMA_QP[22] = { 29, 30, 31, 32, 32, 33, 34, 34, 35, 35, 36, 36, 37, 37, 37, 38, 38, 38, 39, 39, 39, 39 };	// from 30 on
const Byte ALPHA[52] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 4, 5, 6, 7, 8, 9, 10, 12, 13, 15, 17, 20, 22, 25, 28, 32, 36, 40, 45, 50, 56, 63, 71, 80, 90, 101, 113,
	127, 144, 162, 182, 203, 226, 255, 255 };
const Byte BETA[52] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15, 16, 16,
	17, 17, 18, 18 };
const Byte LIMITS[3][52] = {
	{ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 6, 7, 8, 9, 10, 11, 13 },
	{ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 5, 5, 6, 7, 8, 8, 10, 11, 12, 13, 15, 17 },
	{ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 6, 7, 8, 9, 10, 11, 13, 14, 16, 18, 20, 23, 25 } };

// ----- the arithmetic decoder
struct Arithmetic {
	const Byte *p, *end;
	Word range, value;	// value: 9 bits, and 7 more behind them
	int missing;		// -8 to -1: how many shifts until the next byte is needed
	Byte state[NUM_CONTEXTS];	// number << 1 | likely bit

	Word Next() { return p < end ? *p++ : (p++, 0); }
	void Start(const Byte *from, const Byte *to) { p = from; end = to; range = 510; missing = -8; value = Next() << 8; value |= Next(); }
	void
	Contexts(int table, int qp)
	{
		for(int i = 0; i < NUM_CONTEXTS; i++){
			const int x = Clamp((CONTEXTS[table][i][0] * qp >> 4) + CONTEXTS[table][i][1], 1, 126);
			state[i] = x <= 63 ? (63 - x) << 1 : (x - 64) << 1 | 1;
		}
	}
	inline int
	Bit(int context)
	{
		Byte &s = state[context];
		const Word low = LOW_RANGE[s >> 1][range >> 6 & 3];
		int bit = s & 1;
		range -= low;
		const Word limit = range << 7;
		if(value < limit){
			if(s < 62 << 1) s += 2;
			if(range < 256){
				range <<= 1;
				value <<= 1;
				if(++missing == 0){ missing = -8; value |= Next(); }
			}
		}else{
			value -= limit;
			const int shift = __builtin_clz(low) - 23;
			range = low << shift;
			value <<= shift;
			missing += shift;
			if(missing >= 0){ value |= Next() << missing; missing -= 8; }
			bit ^= 1;
			if(s >> 1 == 0) s ^= 1;
			s = AFTER_LOW[s >> 1] << 1 | (s & 1);
		}
		return bit;
	}
	inline int
	Even()	// both values are as likely
	{
		value <<= 1;
		if(++missing == 0){ missing = -8; value |= Next(); }
		const Word limit = range << 7;
		if(value < limit) return 0;
		value -= limit;
		return 1;
	}
	bool
	Ends()
	{
		range -= 2;
		if(value >= range << 7) return true;
		if(range < 256){
			range <<= 1;
			value <<= 1;
			if(++missing == 0){ missing = -8; value |= Next(); }
		}
		return false;
	}
	const Byte *Behind() const { return p + (missing > -8); }	// after Ends() was true: the next whole byte
};

struct Block4 { short v[16]; };	// by columns is the same as by rows as long as both sides agree; here: x | y << 2

void
AddBlock(Byte *to, int stride, short *c)
{
	int t[16];
	for(int i = 0; i < 4; i++){	// rows
		const int a = c[4 * i] + c[4 * i + 2], b = c[4 * i] - c[4 * i + 2], d = (c[4 * i + 1] >> 1) - c[4 * i + 3], e = c[4 * i + 1] + (c[4 * i + 3] >> 1);
		t[4 * i] = a + e; t[4 * i + 1] = b + d; t[4 * i + 2] = b - d; t[4 * i + 3] = a - e;
	}
	for(int i = 0; i < 4; i++){
		const int a = t[i] + t[8 + i] + 32, b = t[i] - t[8 + i] + 32, d = (t[4 + i] >> 1) - t[12 + i], e = t[4 + i] + (t[12 + i] >> 1);
		Byte *p = to + i;
		p[0] = ToByte(p[0] + ((a + e) >> 6));
		p[stride] = ToByte(p[stride] + ((b + d) >> 6));
		p[2 * stride] = ToByte(p[2 * stride] + ((b - d) >> 6));
		p[3 * stride] = ToByte(p[3 * stride] + ((a - e) >> 6));
	}
	memset(c, 0, 32);
}
void
AddFlat(Byte *to, int stride, short *c)	// only the first coefficient
{
	const int x = (c[0] + 32) >> 6;
	c[0] = 0;
	for(int i = 0; i < 4; i++, to += stride) for(int k = 0; k < 4; k++) to[k] = ToByte(to[k] + x);
}

// ----- prediction from another picture, in quarters of a pixel
inline int Six(int a, int b, int c, int d, int e, int f) { return a + f - 5 * (b + e) + 20 * (c + d); }
template<int W> void
Across(Byte *__restrict to, const Byte *__restrict from, int stride, int h)	// between two pixels beside each other. to: lines of 16
{
	for(; h > 0; h--, to += 16, from += stride)
		for(int i = 0; i < W; i++) to[i] = ToByte((Six(from[i - 2], from[i - 1], from[i], from[i + 1], from[i + 2], from[i + 3]) + 16) >> 5);
}
template<int W> void
Down(Byte *__restrict to, const Byte *__restrict from, int stride, int h)
{
	for(; h > 0; h--, to += 16, from += stride)
		for(int i = 0; i < W; i++)
			to[i] = ToByte((Six(from[i - 2 * stride], from[i - stride], from[i], from[i + stride], from[i + 2 * stride], from[i + 3 * stride]) + 16) >> 5);
}
template<int W> void
Middle(Byte *__restrict to, const Byte *__restrict from, int stride, int h)
{
	short t[21][16];
	from -= 2 * stride;
	for(int y = 0; y < h + 5; y++, from += stride)
		for(int i = 0; i < W; i++) t[y][i] = Six(from[i - 2], from[i - 1], from[i], from[i + 1], from[i + 2], from[i + 3]);
	for(int y = 0; y < h; y++, to += 16)
		for(int i = 0; i < W; i++) to[i] = ToByte((Six(t[y][i], t[y + 1][i], t[y + 2][i], t[y + 3][i], t[y + 4][i], t[y + 5][i]) + 512) >> 10);
}
template<int W> void
Copy(Byte *__restrict to, int toStride, const Byte *__restrict from, int stride, int h)
{
	for(; h > 0; h--, to += toStride, from += stride) memcpy(to, from, W);
}
template<int W> void
Mean(Byte *__restrict to, int toStride, const Byte *__restrict a, int strideA, const Byte *__restrict b, int h)	// b: lines of 16
{
	for(; h > 0; h--, to += toStride, a += strideA, b += 16) for(int i = 0; i < W; i++) to[i] = (a[i] + b[i] + 1) >> 1;
}
template<int W> void
Luma(Byte *to, const Byte *from, int stride, int h, int x, int y)
{
	Byte a[16 * 16], b[16 * 16];
	if(x == 0 && y == 0) return Copy<W>(to, stride, from, stride, h);
	if(y == 0){
		Across<W>(a, from, stride, h);
		return x == 2 ? Copy<W>(to, stride, a, 16, h) : Mean<W>(to, stride, from + (x >> 1), stride, a, h);
	}
	if(x == 0){
		Down<W>(a, from, stride, h);
		return y == 2 ? Copy<W>(to, stride, a, 16, h) : Mean<W>(to, stride, from + (y >> 1) * stride, stride, a, h);
	}
	if(x == 2 || y == 2){
		Middle<W>(a, from, stride, h);
		if(x == 2 && y == 2) return Copy<W>(to, stride, a, 16, h);
		if(x == 2) Across<W>(b, from + (y >> 1) * stride, stride, h);
		else Down<W>(b, from + (x >> 1), stride, h);
	}else{
		Across<W>(a, from + (y >> 1) * stride, stride, h);
		Down<W>(b, from + (x >> 1), stride, h);
	}
	Mean<W>(to, stride, a, 16, b, h);
}
template<int W> void
Chroma(Byte *__restrict to, const Byte *__restrict from, int stride, int h, int x, int y)	// in eighths
{
	const int a = (8 - x) * (8 - y), b = x * (8 - y), c = (8 - x) * y, d = x * y;
	for(; h > 0; h--, to += stride, from += stride)
		for(int i = 0; i < W; i++) to[i] = (a * from[i] + b * from[i + 1] + c * from[i + stride] + d * from[i + stride + 1] + 32) >> 6;
}

// ----- the smoothing of the edges. step: across the edge, along: from one pixel of the edge to the next
void
SmoothLuma(Byte *p, int step, int along, const Byte *strength, int alpha, int beta, int index)
{
	for(int part = 0; part < 4; part++){
		const int s = strength[part];
		if(s == 0){ p += 4 * along; continue; }
		const int limit = s < 4 ? LIMITS[s - 1][index] : 0;
		for(int i = 0; i < 4; i++, p += along){
			const int p0 = p[-step], p1 = p[-2 * step], q0 = p[0], q1 = p[step];
			if(abs(p0 - q0) >= alpha || abs(p1 - p0) >= beta || abs(q1 - q0) >= beta) continue;
			const int p2 = p[-3 * step], q2 = p[2 * step];
			const bool flatP = abs(p2 - p0) < beta, flatQ = abs(q2 - q0) < beta;
			if(s == 4){
				const bool close = abs(p0 - q0) < (alpha >> 2) + 2;
				if(close && flatP){
					const int p3 = p[-4 * step];
					p[-step] = (p2 + 2 * p1 + 2 * p0 + 2 * q0 + q1 + 4) >> 3;
					p[-2 * step] = (p2 + p1 + p0 + q0 + 2) >> 2;
					p[-3 * step] = (2 * p3 + 3 * p2 + p1 + p0 + q0 + 4) >> 3;
				}else p[-step] = (2 * p1 + p0 + q1 + 2) >> 2;
				if(close && flatQ){
					const int q3 = p[3 * step];
					p[0] = (p1 + 2 * p0 + 2 * q0 + 2 * q1 + q2 + 4) >> 3;
					p[step] = (p0 + q0 + q1 + q2 + 2) >> 2;
					p[2 * step] = (2 * q3 + 3 * q2 + q1 + q0 + p0 + 4) >> 3;
				}else p[0] = (2 * q1 + q0 + p1 + 2) >> 2;
			}else{
				const int most = limit + flatP + flatQ;
				const int d = Clamp((((q0 - p0) * 4) + (p1 - q1) + 4) >> 3, -most, most);
				if(flatP) p[-2 * step] = p1 + Clamp((p2 + ((p0 + q0 + 1) >> 1) - 2 * p1) >> 1, -limit, limit);
				if(flatQ) p[step] = q1 + Clamp((q2 + ((p0 + q0 + 1) >> 1) - 2 * q1) >> 1, -limit, limit);
				p[-step] = ToByte(p0 + d);
				p[0] = ToByte(q0 - d);
			}
		}
	}
}
void
SmoothChroma(Byte *p, int step, int along, const Byte *strength, int alpha, int beta, int index)
{
	for(int part = 0; part < 4; part++){
		const int s = strength[part];
		if(s == 0){ p += 2 * along; continue; }
		const int most = s < 4 ? LIMITS[s - 1][index] + 1 : 0;
		for(int i = 0; i < 2; i++, p += along){
			const int p0 = p[-step], p1 = p[-2 * step], q0 = p[0], q1 = p[step];
			if(abs(p0 - q0) >= alpha || abs(p1 - p0) >= beta || abs(q1 - q0) >= beta) continue;
			if(s == 4){
				p[-step] = (2 * p1 + p0 + q1 + 2) >> 2;
				p[0] = (2 * q1 + q0 + p1 + 2) >> 2;
			}else{
				const int d = Clamp((((q0 - p0) * 4) + (p1 - q1) + 4) >> 3, -most, most);
				p[-step] = ToByte(p0 + d);
				p[0] = ToByte(q0 - d);
			}
		}
	}
}

struct Vector { short x, y; };
struct Macroblock {
	Byte kind, pattern, qp, chromaMode;	// pattern: which 8x8 have coefficients, and those of the colours << 4
	Half filled;		// a bit for each 4x4: it has coefficients
	Byte dc;		// 1: luma of INTRA16, 2, 4: the two colours
	Byte colours[2];	// a bit for each 4x4
	SByte modes[16];	// of INTRA4; else 2
	Vector v[16];		// where kind is INTER or SKIP
	Byte difference[16][2];	// of the vectors, as the contexts want it
};

struct H264 : Decoder {
	int width, height, columns, rows, stride[2];
	Byte *memory, *clean;
	Byte *frames[2][3];	// the first pixel
	int reference, drawn;	// of frames; reference -1: none
	Macroblock *mbs;	// with one of NOTHING to the left of each row, and a row above
	int pitch;
	Arithmetic in;
	bool haveSequence, full;	// full: 0 to 255
	int frameBits, orderKind, orderBits;
	struct Set { bool there, control; int references, qp, chromaOffset; } sets[16];
	// of the slice
	Macroblock *mb;
	int column, row, qp, lastDelta;
	bool intraSlice;
	short coefficients[24][16];

	H264(Show *s, void *w) : Decoder(s, w), width(0), memory(0), clean(0), reference(-1), drawn(0), mbs(0), haveSequence(false), full(false)
	{ memset(sets, 0, sizeof(sets)); memset(coefficients, 0, sizeof(coefficients)); }
	~H264() { free(memory); free(clean); free(mbs); }
	void End() {}

	struct Fields : Bits {
		int Unsigned() { Fill(); int n = 0; while(n < 23 && !Peek(1)){ Skip(1); n++; } Skip(1); return n ? (1 << n) - 1 + Get(n) : 0; }
		int Signed() { const int x = Unsigned(); return x & 1 ? (x + 1) >> 1 : -(x >> 1); }
	};

	bool
	Sequence(Fields &b)
	{
		const int profile = b.Get(8);
		b.Get(8); b.Get(8);
		b.Unsigned();
		if(profile != 66 && profile != 77) return false;
		frameBits = b.Unsigned() + 4;
		orderKind = b.Unsigned();
		if(orderKind == 0) orderBits = b.Unsigned() + 4;
		else if(orderKind != 2) return false;
		if(b.Unsigned() > 1) return false;	// pictures to predict from
		b.Get(1);
		const int c = b.Unsigned() + 1, r = b.Unsigned() + 1;
		if(!b.Get(1)) return false;		// fields
		b.Get(1);
		int cut[4] = { 0, 0, 0, 0 };
		if(b.Get(1)) for(int i = 0; i < 4; i++) cut[i] = b.Unsigned();
		const int w = c * 16 - 2 * (cut[0] + cut[1]), h = r * 16 - 2 * (cut[2] + cut[3]);
		if(cut[0] || cut[2] || c > 64 || r > 64) return false;
		full = false;
		if(b.Get(1)){
			if(b.Get(1) && b.Get(8) == 255){ b.Get(16); b.Get(16); }	// shape of a pixel
			if(b.Get(1)) b.Get(1);		// edges that a television does not show
			if(b.Get(1)) full = b.Get(4) & 1;
		}
		haveSequence = true;
		if(memory) return w == width && h == height;
		width = w; height = h; columns = c; rows = r;
		stride[0] = c * 16 + 2 * PAD; stride[1] = c * 8 + PAD;
		const int luma = stride[0] * (r * 16 + 2 * PAD), chroma = stride[1] * (r * 8 + PAD);
		memory = (Byte*)malloc(2 * (luma + 2 * chroma) + 64);
		pitch = c + 2;	// the one to the right of a row is the one to the left of the next
		mbs = (Macroblock*)calloc((r + 1) * pitch + 1, sizeof(Macroblock));
		if(memory == 0 || mbs == 0) return false;
		Byte *p = memory + (-(size_t)memory & 63);
		for(int i = 0; i < 2; i++){
			frames[i][0] = p + PAD * stride[0] + PAD; p += luma;
			frames[i][1] = p + PAD / 2 * stride[1] + PAD / 2; p += chroma;
			frames[i][2] = p + PAD / 2 * stride[1] + PAD / 2; p += chroma;
		}
		return true;
	}

	bool
	PictureSet(Fields &b)
	{
		const int id = b.Unsigned();
		if(id > 15) return false;
		Set &s = sets[id];
		b.Unsigned();
		if(!b.Get(1)) return false;	// not CABAC
		if(b.Get(1)) return false;	// order of fields
		if(b.Unsigned()) return false;	// groups of slices
		s.references = b.Unsigned() + 1;
		b.Unsigned();
		if(b.Get(1)) return false;	// weights
		b.Get(2);
		s.qp = b.Signed() + 26;
		b.Signed();
		s.chromaOffset = b.Signed();
		s.control = b.Get(1);
		if(b.Get(1)) return false;	// careful intra prediction
		b.Get(1);
		s.there = true;
		return true;
	}

	bool
	Unit(const Byte *data, int size)
	{
		const int kind = data[0] & 31, importance = data[0] >> 5 & 3;
		if(kind != 1 && kind != 5 && kind != 7 && kind != 8) return true;	// 2 to 4: slices in parts, not in Main
		// without the bytes that only keep start codes from appearing
		Byte *p = (Byte*)realloc(clean, size + UNIT_ROOM);
		if(p == 0) return false;
		clean = p;
		int n = 0;
		for(int i = 1, zeros = 0; i < size; i++){
			if(zeros >= 2 && data[i] == 3){ zeros = 0; continue; }
			zeros = data[i] ? 0 : zeros + 1;
			clean[n++] = data[i];
		}
		memset(clean + n, 0, UNIT_ROOM);
		Fields b;
		b.Open(clean, n);
		if(kind == 7) return Sequence(b);
		if(kind == 8) return PictureSet(b);
		return !haveSequence || Slice(b, n, kind == 5, importance);
	}

	bool
	Slice(Fields &b, int size, bool fresh, int importance)
	{
		if(b.Unsigned()) return false;	// more than one of a picture
		const int type = b.Unsigned() % 5, id = b.Unsigned();
		if((type != 0 && type != 2) || id > 15 || !sets[id].there) return false;
		const Set &s = sets[id];
		intraSlice = type == 2;
		b.Get(frameBits);
		if(fresh) b.Unsigned();
		if(orderKind == 0) b.Get(orderBits);
		if(!intraSlice){
			if((b.Get(1) ? b.Unsigned() + 1 : s.references) != 1) return false;
			if(b.Get(1)) while(b.Unsigned() != 3){ b.Unsigned(); if(b.Over()) return false; }	// with one picture there is nothing to put into another order
		}
		if(importance){
			if(fresh) b.Get(2);
			else if(b.Get(1)) return false;
		}
		const int table = intraSlice ? 0 : 1 + b.Unsigned();
		if(table > 3) return false;
		qp = s.qp + b.Signed();
		int smooth = 0, offsetA = 0, offsetB = 0;
		if(s.control){
			smooth = b.Unsigned();
			if(smooth != 1){ offsetA = b.Signed() * 2; offsetB = b.Signed() * 2; }
		}
		if(qp < 0 || qp > 51) return false;
		if(!intraSlice && reference < 0) return true;	// nothing to predict from
		const int bits = (int)(b.p - clean) * 8 - b.have;
		drawn = reference == 0;
		in.Start(clean + (bits + 7) / 8, clean + size);
		in.Contexts(table, qp);
		lastDelta = 0;
		memset(mbs, 0, ((rows + 1) * pitch + 1) * sizeof(Macroblock));
		bool whole = false;
		for(row = 0; row < rows; row++)
			for(column = 0; column < columns; column++){
				mb = &mbs[(row + 1) * pitch + column + 1];
				mb->kind = NOTHING;
				if(!whole && in.p <= in.end + 2){
					if(!Read(s)) return false;
					whole = in.Ends();
				}else Lost();
			}
		if(smooth != 1) Smooth(s.chromaOffset, offsetA, offsetB);
		Picture p;
		for(int i = 0; i < 3; i++) p.plane[i] = frames[drawn][i];
		p.width = width; p.height = height; p.stride[0] = stride[0]; p.stride[1] = stride[1]; p.full = full;
		if(importance){
			Extend();
			reference = drawn;
		}
		show(who, p);
		return true;
	}

	// ----- one macroblock
	const Macroblock *Left() const { return mb - 1; }
	const Macroblock *Above() const { return mb - pitch; }
	Byte *At(int plane) const { return frames[drawn][plane] + (row * stride[plane > 0] + column) * (plane ? 8 : 16); }
	static bool IsIntra(const Macroblock *m) { return m->kind >= INTRA4 && m->kind <= RAW; }

	void
	Lost()	// the data has ended too early
	{
		mb->kind = SKIP;
		mb->qp = qp;
		if(reference >= 0) for(int i = 0; i < 3; i++)
			for(int y = 0; y < (i ? 8 : 16); y++) memcpy(At(i) + y * stride[i > 0], At(i) - frames[drawn][i] + frames[reference][i] + y * stride[i > 0], i ? 8 : 16);
	}

	bool
	Read(const Set &s)
	{
		const Macroblock *a = Left(), *b = Above();
		mb->pattern = 0;
		memset(mb->modes, 2, sizeof(mb->modes));
		mb->qp = qp;
		if(!intraSlice){
			if(in.Bit(11 + (a->kind != NOTHING && a->kind != SKIP) + (b->kind != NOTHING && b->kind != SKIP))){
				mb->kind = SKIP;
				lastDelta = 0;
				const Vector v = SkippedVector();
				for(int i = 0; i < 16; i++) mb->v[i] = v;
				Predict(0, 0, 4, 4, v);
				return true;
			}
			if(!in.Bit(14)){
				const int type = in.Bit(15) ? 2 - in.Bit(17) : in.Bit(16) * 3;	// 0: one vector, 1: two halves one above the other, 2: beside each other, 3: quarters
				mb->kind = INTER;
				Vectors(type);
				return Rest(s, 0);
			}
		}
		// intra. 0: 4x4, 25: raw, else 1 + mode + 4 * colours + 12 * luma
		const int base = intraSlice ? 3 : 17, more = intraSlice;
		if(intraSlice){
			if(!in.Bit(3 + (a->kind != NOTHING && a->kind != INTRA4) + (b->kind != NOTHING && b->kind != INTRA4))) mb->kind = INTRA4;
		}else if(!in.Bit(17)) mb->kind = INTRA4;
		if(mb->kind == INTRA4){
			for(int i = 0; i < 16; i++){
				const int at = PLACE[i], x = at & 3, y = at >> 2;
				const Macroblock *ma = x ? mb : a, *mc = y ? mb : b;
				int mode = 2;
				if(ma->kind != NOTHING && mc->kind != NOTHING){
					const int l = ma->modes[x ? at - 1 : at + 3], u = mc->modes[y ? at - 4 : at + 12];
					mode = l < u ? l : u;
				}
				if(!in.Bit(68)){
					int other = in.Bit(69);
					other |= in.Bit(69) << 1;
					other |= in.Bit(69) << 2;
					mode = other + (other >= mode);
				}
				mb->modes[at] = mode;
			}
			ChromaMode();
			return Rest(s, 0);
		}
		if(in.Ends()){
			mb->kind = RAW;
			const Byte *p = in.Behind();
			if(p + 384 > in.end) return false;
			for(int i = 0; i < 3; i++)
				for(int y = 0; y < (i ? 8 : 16); y++){ memcpy(At(i) + y * stride[i > 0], p, i ? 8 : 16); p += i ? 8 : 16; }
			in.Start(p, in.end);
			mb->pattern = 0x2F; mb->filled = 0xFFFF; mb->dc = 7; mb->colours[0] = mb->colours[1] = 15;
			mb->qp = 0;
			lastDelta = 0;
			return true;
		}
		mb->kind = INTRA16;
		// contexts: in I the first bit has three of its own
		const int c = base + (intraSlice ? 2 : 0);
		mb->pattern = in.Bit(c + 1) ? 15 : 0;
		if(in.Bit(c + 2)) mb->pattern |= in.Bit(c + 2 + more) ? 0x20 : 0x10;
		int mode = in.Bit(c + 3 + more) << 1;
		mode |= in.Bit(c + 3 + 2 * more);
		ChromaMode();
		return Rest(s, mode);
	}

	void
	ChromaMode()
	{
		const Macroblock *a = Left(), *b = Above();
		int mode = 0;
		if(in.Bit(64 + (a->chromaMode != 0) + (b->chromaMode != 0)))
			for(mode = 1; mode < 3 && in.Bit(67); ) mode++;
		mb->chromaMode = mode;
	}

	bool
	Rest(const Set &s, int mode)	// coefficients, and the picture
	{
		const Macroblock *a = Left(), *b = Above();
		const bool intra = IsIntra(mb);
		if(mb->kind != INTRA16){
			int pattern = 0;
			const int pa = a->kind == NOTHING ? 15 : a->pattern, pb = b->kind == NOTHING ? 15 : b->pattern;
			for(int i = 0; i < 4; i++){
				const int l = i & 1 ? pattern >> (i - 1) : pa >> (i + 1), u = i & 2 ? pattern >> (i - 2) : pb >> (i + 2);
				pattern |= in.Bit(73 + !(l & 1) + 2 * !(u & 1)) << i;
			}
			const int ca = a->pattern >> 4, cb = b->pattern >> 4;
			if(in.Bit(77 + (ca != 0) + 2 * (cb != 0))) pattern |= in.Bit(81 + (ca == 2) + 2 * (cb == 2)) ? 0x20 : 0x10;
			mb->pattern = pattern;
		}
		if(mb->pattern || mb->kind == INTRA16){
			int context = 60 + (lastDelta != 0), n = 0;
			while(in.Bit(context)){
				context = n ? 63 : 62;
				if(++n > 104) return false;
			}
			lastDelta = n & 1 ? (n + 1) >> 1 : -(n >> 1);
			qp += lastDelta;
			if(qp < 0) qp += 52;
			else if(qp > 51) qp -= 52;
			mb->qp = qp;
		}else lastDelta = 0;

		if(mb->kind == INTRA16){
			Whole(At(0), 16, stride[0], mode);	// 0 down, 1 across, 2 mean, 3 slope
			short dc[16];
			memset(dc, 0, sizeof(dc));
			if(Coefficients(dc, 0, 16, (a->kind == NOTHING || (a->dc & 1)) + 2 * (b->kind == NOTHING || (b->dc & 1)), 0, 0)){
				mb->dc |= 1;
				LumaDc(dc);
			}
		}
		const int step = qp / 6;
		const Byte *steps = STEPS[qp % 6];
		for(int i = 0; i < 16; i++){
			const int at = PLACE[i], x = at & 3, y = at >> 2;
			Byte *to = At(0) + 4 * y * stride[0] + 4 * x;
			short *c = coefficients[at];
			if(mb->kind == INTRA4) Small(to, mb->modes[at], x, y, i);
			bool coded = false;
			if(mb->pattern >> (i >> 2) & 1){
				const Macroblock *ma = x ? mb : a, *mc = y ? mb : b;
				const int l = ma->kind == NOTHING ? intra : ma->filled >> (x ? at - 1 : at + 3) & 1, u = mc->kind == NOTHING ? intra : mc->filled >> (y ? at - 4 : at + 12) & 1;
				coded = mb->kind == INTRA16 ? Coefficients(c, 1, 15, l + 2 * u, steps, step) : Coefficients(c, 2, 16, l + 2 * u, steps, step);
				if(coded) mb->filled |= 1 << at;
			}
			if(coded) AddBlock(to, stride[0], c);
			else if(c[0]) AddFlat(to, stride[0], c);
		}
		// the colours
		if(intra) for(int i = 1; i < 3; i++) Whole(At(i), 8, stride[1], mb->chromaMode == 0 ? 2 : mb->chromaMode == 1 ? 1 : mb->chromaMode == 2 ? 0 : 3);
		if(mb->pattern >> 4){
			const int index = Clamp(qp + s.chromaOffset, 0, 51), q = index < 30 ? index : CHROMA_QP[index - 30];
			const Byte *steps = STEPS[q % 6];
			for(int i = 0; i < 2; i++){
				short dc[4] = { 0, 0, 0, 0 };
				const int l = a->kind == NOTHING ? intra : a->dc >> (i + 1) & 1, u = b->kind == NOTHING ? intra : b->dc >> (i + 1) & 1;
				if(!Coefficients(dc, 3, 4, l + 2 * u, 0, 0)) continue;
				mb->dc |= 2 << i;
				const int p = dc[0] + dc[1], m = dc[0] - dc[1], r = dc[2] + dc[3], t = dc[2] - dc[3], by = steps[0] * 16;
				coefficients[16 + 4 * i][0] = (((p + r) * by) << (q / 6)) >> 5;
				coefficients[17 + 4 * i][0] = (((m + t) * by) << (q / 6)) >> 5;
				coefficients[18 + 4 * i][0] = (((p - r) * by) << (q / 6)) >> 5;
				coefficients[19 + 4 * i][0] = (((m - t) * by) << (q / 6)) >> 5;
			}
			for(int i = 0; i < 2; i++) for(int k = 0; k < 4; k++){
				const int x = k & 1, y = k >> 1;
				short *c = coefficients[16 + 4 * i + k];
				Byte *to = At(i + 1) + 4 * y * stride[1] + 4 * x;
				bool coded = false;
				if(mb->pattern >> 4 == 2){
					const Macroblock *ma = x ? mb : a, *mc = y ? mb : b;
					const int l = ma->kind == NOTHING ? intra : ma->colours[i] >> (k ^ 1) & 1, u = mc->kind == NOTHING ? intra : mc->colours[i] >> (k ^ 2) & 1;
					coded = Coefficients(c, 4, 15, l + 2 * u, steps, q / 6);
					if(coded) mb->colours[i] |= 1 << k;
				}
				if(coded) AddBlock(to, stride[1], c);
				else if(c[0]) AddFlat(to, stride[1], c);
			}
		}
		return true;
	}

	// steps: nil: as they are in the data
	bool
	Coefficients(short *out, int kind, int most, int context, const Byte *steps, int shift)
	{
		static const Byte MAPS[5] = { 0, 15, 29, 44, 47 }, LEVELS[5] = { 0, 10, 20, 30, 39 };
		if(!in.Bit(85 + 4 * kind + context)) return false;
		const int map = 105 + MAPS[kind], last = 166 + MAPS[kind], level = 227 + LEVELS[kind];
		Byte found[16];
		int n = 0, i = 0;
		for(; i < most - 1; i++)
			if(in.Bit(map + i)){
				found[n++] = i;
				if(in.Bit(last + i)) break;
			}
		if(i == most - 1) found[n++] = i;
		int ones = 0, large = 0;
		const int top = kind == 3 ? 3 : 4, first = kind == 1 || kind == 4;
		while(n-- > 0){
			int x = 1;
			if(in.Bit(level + (large ? 0 : ones < 3 ? ones + 1 : 4))){
				const int next = level + 5 + (large < top ? large : top);
				for(x = 2; x < 15 && in.Bit(next); ) x++;
				if(x == 15){
					int k = 0;
					while(k < 16 && in.Even()) x += 1 << k++;
					while(k--) x += in.Even() << k;
				}
				large++;
			}else ones++;
			if(in.Even()) x = -x;
			if(kind == 3){ out[found[n]] = x; continue; }
			const int at = ORDER[found[n] + first];
			out[at] = steps ? (x * steps[(at & 1) + (at >> 2 & 1)]) << shift : x;
		}
		return true;
	}

	void
	LumaDc(const short *c)
	{
		int t[16];
		for(int i = 0; i < 4; i++){
			const int a = c[4 * i] + c[4 * i + 1], b = c[4 * i] - c[4 * i + 1], d = c[4 * i + 2] + c[4 * i + 3], e = c[4 * i + 2] - c[4 * i + 3];
			t[4 * i] = a + d; t[4 * i + 1] = a - d; t[4 * i + 2] = b - e; t[4 * i + 3] = b + e;
		}
		const int by = STEPS[qp % 6][0] * 16, step = qp / 6;
		for(int i = 0; i < 4; i++){
			const int a = t[i] + t[4 + i], b = t[i] - t[4 + i], d = t[8 + i] + t[12 + i], e = t[8 + i] - t[12 + i];
			const int f[4] = { a + d, a - d, b - e, b + e };
			for(int k = 0; k < 4; k++) coefficients[4 * k + i][0] = step >= 6 ? (f[k] * by) << (step - 6) : (f[k] * by + (1 << (5 - step))) >> (6 - step);
		}
	}

	// ----- prediction inside a picture
	void
	Whole(Byte *to, int size, int line, int mode)	// 0 down, 1 across, 2 mean, 3 slope
	{
		const bool left = Left()->kind != NOTHING, above = Above()->kind != NOTHING;
		const Byte *up = to - line;
		if(mode == 0) for(int y = 0; y < size; y++) memcpy(to + y * line, up, size);
		else if(mode == 1) for(int y = 0; y < size; y++) memset(to + y * line, to[y * line - 1], size);
		else if(mode == 3){
			const int half = size / 2;
			int h = 0, v = 0;
			for(int i = 1; i <= half; i++){
				h += i * (up[half - 1 + i] - up[half - 1 - i]);
				v += i * (to[(half - 1 + i) * line - 1] - to[(half - 1 - i) * line - 1]);
			}
			const int b = size == 16 ? (5 * h + 32) >> 6 : (34 * h + 32) >> 6, c = size == 16 ? (5 * v + 32) >> 6 : (34 * v + 32) >> 6;
			const int a = 16 * (to[(size - 1) * line - 1] + up[size - 1]);
			for(int y = 0; y < size; y++) for(int x = 0; x < size; x++) to[y * line + x] = ToByte((a + b * (x - half + 1) + c * (y - half + 1) + 16) >> 5);
		}else if(size == 16){
			int sum = 0;
			if(above) for(int i = 0; i < 16; i++) sum += up[i];
			if(left) for(int i = 0; i < 16; i++) sum += to[i * line - 1];
			sum = above && left ? (sum + 16) >> 5 : above || left ? (sum + 8) >> 4 : 128;
			for(int y = 0; y < 16; y++) memset(to + y * line, sum, 16);
		}else{
			int u[2] = { 0, 0 }, l[2] = { 0, 0 };
			for(int i = 0; i < 8; i++){
				if(above) u[i >> 2] += up[i];
				if(left) l[i >> 2] += to[i * line - 1];
			}
			for(int i = 0; i < 4; i++){
				const int x = i & 1, y = i >> 1;
				int mean = 128;
				if(above && left && x == y) mean = (u[x] + l[y] + 4) >> 3;
				else if(above && (x > y || !left || x == y)) mean = (u[x] + 2) >> 2;
				else if(left) mean = (l[y] + 2) >> 2;
				else if(above) mean = (u[x] + 2) >> 2;
				for(int k = 0; k < 4; k++) memset(to + (4 * y + k) * line + 4 * x, mean, 4);
			}
		}
	}

	void
	Small(Byte *to, int mode, int x, int y, int number)	// 4x4
	{
		const int line = stride[0];
		const bool left = x || Left()->kind != NOTHING, above = y || Above()->kind != NOTHING;
		// n[4]: the corner; down to n[0]: the left side from above; up to n[12]: the line above and what is right of it
		Byte n[13];
		if(left) for(int i = 0; i < 4; i++) n[3 - i] = to[i * line - 1];
		if(left && above) n[4] = to[-line - 1];
		if(above){
			memcpy(n + 5, to - line, 4);
			const bool right = number == 5 ? (Above() + 1)->kind != NOTHING : !(number == 3 || number == 7 || number == 11 || number == 13 || number == 15);
			if(right) memcpy(n + 9, to - line + 4, 4);
			else memset(n + 9, n[8], 4);
		}
#define SOFT(i) ((n[(i) - 1] + 2 * n[i] + n[(i) + 1] + 2) >> 2)
#define PAIR(i) ((n[i] + n[(i) + 1] + 1) >> 1)
#define AT(i, k) to[(k) * line + (i)]
		switch(mode){
		case 0: for(int i = 0; i < 4; i++) memcpy(to + i * line, n + 5, 4); break;
		case 1: for(int i = 0; i < 4; i++) memset(to + i * line, n[3 - i], 4); break;
		case 2: {
			int sum = 0;
			if(above) sum += n[5] + n[6] + n[7] + n[8];
			if(left) sum += n[0] + n[1] + n[2] + n[3];
			sum = above && left ? (sum + 4) >> 3 : above || left ? (sum + 2) >> 2 : 128;
			for(int i = 0; i < 4; i++) memset(to + i * line, sum, 4);
			break;
		}
		case 3:	// down and to the left
			for(int k = 0; k < 4; k++) for(int i = 0; i < 4; i++) AT(i, k) = i + k == 6 ? (n[11] + 3 * n[12] + 2) >> 2 : SOFT(6 + i + k);
			break;
		case 4:	// down and to the right
			for(int k = 0; k < 4; k++) for(int i = 0; i < 4; i++) AT(i, k) = SOFT(4 + i - k);
			break;
		case 5:	// more down than right
			for(int k = 0; k < 4; k++) for(int i = 0; i < 4; i++){
				const int z = 2 * i - k;
				AT(i, k) = z >= 0 ? (z & 1 ? SOFT(4 + (z >> 1) + 1 - 0) : PAIR(4 + (z >> 1))) : z == -1 ? SOFT(4) : SOFT(4 - k + 1);
			}
			break;
		case 6:	// more right than down
			for(int k = 0; k < 4; k++) for(int i = 0; i < 4; i++){
				const int z = 2 * k - i;
				AT(i, k) = z >= 0 ? (z & 1 ? SOFT(4 - (z >> 1) - 1) : PAIR(3 - (z >> 1))) : z == -1 ? SOFT(4) : SOFT(4 + i - 1);
			}
			break;
		case 7:	// more down than left
			for(int k = 0; k < 4; k++) for(int i = 0; i < 4; i++) AT(i, k) = k & 1 ? SOFT(6 + i + (k >> 1)) : PAIR(5 + i + (k >> 1));
			break;
		case 8:	// up and to the right
			for(int k = 0; k < 4; k++) for(int i = 0; i < 4; i++){
				const int z = i + 2 * k, j = k + (i >> 1);	// j: of the left side from above
				AT(i, k) = z > 5 ? n[0] : z == 5 ? (n[1] + 3 * n[0] + 2) >> 2 : z & 1 ? SOFT(3 - j - 1) : PAIR(2 - j);
			}
			break;
		}
#undef SOFT
#undef PAIR
#undef AT
	}

	// ----- vectors
	Vector
	Guess(int x, int y, int w, int shape, Word done)	// shape 0: the median; 1, 2: first from the left, from above, 3: from the corner to the right. done: the 4x4 of this macroblock that have a vector
	{
		const Macroblock *m[3];
		int at[3];
		m[0] = x ? mb : Left(); at[0] = (y << 2) + (x ? x - 1 : 3);
		m[1] = y ? mb : Above(); at[1] = y ? ((y - 1) << 2) + x : 12 + x;
		const int right = x + w;
		bool there;
		if(y == 0){
			m[2] = right < 4 ? Above() : Above() + 1;
			at[2] = 12 + (right & 3);
			there = m[2]->kind != NOTHING;
		}else{
			m[2] = mb;
			at[2] = ((y - 1) << 2) + (right & 3);
			there = right < 4 && (done >> at[2] & 1);
		}
		if(!there){	// then the other corner
			m[2] = y ? (x ? mb : Left()) : (x ? Above() : Above() - 1);
			at[2] = ((y - 1) & 3) << 2 | ((x - 1) & 3);
		}
		Vector v[3];
		bool same[3];
		const Vector none = { 0, 0 };
		for(int i = 0; i < 3; i++){
			same[i] = m[i]->kind == INTER || m[i]->kind == SKIP;
			v[i] = same[i] ? m[i]->v[at[i]] : none;
		}
		if(shape && same[shape - 1]) return v[shape - 1];
		if(m[1]->kind == NOTHING && m[2]->kind == NOTHING && m[0]->kind != NOTHING) return v[0];
		if(same[0] + same[1] + same[2] == 1) return same[0] ? v[0] : same[1] ? v[1] : v[2];
		Vector r;
		r.x = Median(v[0].x, v[1].x, v[2].x);
		r.y = Median(v[0].y, v[1].y, v[2].y);
		return r;
	}
	static int Median(int a, int b, int c) { const int low = a < b ? a : b, high = a < b ? b : a; return c < low ? low : c > high ? high : c; }

	Vector
	SkippedVector()
	{
		const Macroblock *a = Left(), *b = Above();
		const Vector none = { 0, 0 };
		if(a->kind == NOTHING || b->kind == NOTHING) return none;
		if((a->kind == INTER || a->kind == SKIP) && a->v[3].x == 0 && a->v[3].y == 0) return none;
		if((b->kind == INTER || b->kind == SKIP) && b->v[12].x == 0 && b->v[12].y == 0) return none;
		return Guess(0, 0, 4, 0, 0);
	}

	int
	Difference(int base, int sum)
	{
		if(!in.Bit(base + (sum > 2) + (sum > 32))) return 0;
		int x = 1, context = base + 3;
		while(x < 9 && in.Bit(context)){ if(x < 4) context++; x++; }
		if(x >= 9){
			int k = 3;
			while(k < 16 && in.Even()) x += 1 << k++;
			while(k--) x += in.Even() << k;
		}
		return in.Even() ? -x : x;
	}

	void
	Part(int x, int y, int w, int h, int shape, Word *done)
	{
		const int at = y << 2 | x;
		const Byte *l = x ? mb->difference[at - 1] : Left()->difference[at + 3], *u = y ? mb->difference[at - 4] : Above()->difference[at + 12];
		Vector v = Guess(x, y, w, shape, *done);
		const int dx = Difference(40, l[0] + u[0]), dy = Difference(47, l[1] + u[1]);
		v.x += dx;
		v.y += dy;
		const Byte ax = abs(dx) < 64 ? abs(dx) : 64, ay = abs(dy) < 64 ? abs(dy) : 64;
		for(int k = y; k < y + h; k++) for(int i = x; i < x + w; i++){
			const int n = k << 2 | i;
			mb->v[n] = v;
			mb->difference[n][0] = ax;
			mb->difference[n][1] = ay;
			*done |= 1 << n;
		}
	}

	void
	Vectors(int type)
	{
		Word done = 0;
		int parts[4] = { 0, 0, 0, 0 };
		switch(type){
		case 0: Part(0, 0, 4, 4, 0, &done); Predict(0, 0, 4, 4, mb->v[0]); return;
		case 1:
			Part(0, 0, 4, 2, 2, &done); Part(0, 2, 4, 2, 1, &done);
			Predict(0, 0, 4, 2, mb->v[0]); Predict(0, 2, 4, 2, mb->v[8]);
			return;
		case 2:
			Part(0, 0, 2, 4, 1, &done); Part(2, 0, 2, 4, 3, &done);
			Predict(0, 0, 2, 4, mb->v[0]); Predict(2, 0, 2, 4, mb->v[2]);
			return;
		}
		for(int i = 0; i < 4; i++) parts[i] = in.Bit(21) ? 0 : !in.Bit(22) ? 1 : in.Bit(23) ? 2 : 3;	// whole, two below each other, two beside each other, four
		for(int i = 0; i < 4; i++){
			const int x = (i & 1) * 2, y = (i >> 1) * 2, w = parts[i] < 2 ? 2 : 1, h = parts[i] == 0 || parts[i] == 2 ? 2 : 1;
			for(int k = 0; k < 2; k += h) for(int j = 0; j < 2; j += w) Part(x + j, y + k, w, h, 0, &done);
		}
		for(int i = 0; i < 4; i++){
			const int x = (i & 1) * 2, y = (i >> 1) * 2, w = parts[i] < 2 ? 2 : 1, h = parts[i] == 0 || parts[i] == 2 ? 2 : 1;
			for(int k = 0; k < 2; k += h) for(int j = 0; j < 2; j += w) Predict(x + j, y + k, w, h, mb->v[(y + k) << 2 | (x + j)]);
		}
	}

	void
	Predict(int x, int y, int w, int h, Vector v)	// x to h: in 4x4
	{
		int px = column * 16 + x * 4 + (v.x >> 2), py = row * 16 + y * 4 + (v.y >> 2);
		px = Clamp(px, -(PAD - 6), columns * 16 + 7);	// farther away there is nothing but the edge
		py = Clamp(py, -(PAD - 6), rows * 16 + 7);
		Byte *to = At(0) + 4 * y * stride[0] + 4 * x;
		const Byte *from = frames[reference][0] + py * stride[0] + px;
		(w == 4 ? Luma<16> : w == 2 ? Luma<8> : Luma<4>)(to, from, stride[0], 4 * h, v.x & 3, v.y & 3);
		px = Clamp(column * 8 + x * 2 + (v.x >> 3), -(PAD / 2 - 4), columns * 8 + 3);
		py = Clamp(row * 8 + y * 2 + (v.y >> 3), -(PAD / 2 - 4), rows * 8 + 3);
		for(int i = 1; i < 3; i++)
			(w == 4 ? Chroma<8> : w == 2 ? Chroma<4> : Chroma<2>)(At(i) + 2 * y * stride[1] + 2 * x, frames[reference][i] + py * stride[1] + px, stride[1], 2 * h, v.x & 7, v.y & 7);
	}

	// ----- after the picture
	static bool Apart(Vector a, Vector b) { return abs(a.x - b.x) >= 4 || abs(a.y - b.y) >= 4; }
	void
	Edge(const Macroblock *other, bool across, int edge, int chromaOffset, int offsetA, int offsetB)	// edge 0: between two macroblocks. across: the edge stands upright
	{
		Byte strength[4];
		const bool intra = IsIntra(mb) || IsIntra(other);
		Word any = 0;
		for(int i = 0; i < 4; i++){
			const int q = across ? i << 2 | edge : edge << 2 | i, p = across ? i << 2 | ((edge - 1) & 3) : ((edge - 1) & 3) << 2 | i;
			strength[i] = intra ? (edge ? 3 : 4) : (mb->filled >> q & 1) || (other->filled >> p & 1) ? 2 : Apart(mb->v[q], other->v[p]);
			any |= strength[i];
		}
		if(any == 0) return;
		for(int plane = 0; plane < 3; plane++){
			if(plane && (edge & 1)) break;
			int a = mb->qp, b = other->qp;
			if(plane){
				a = Clamp(a + chromaOffset, 0, 51); b = Clamp(b + chromaOffset, 0, 51);
				a = a < 30 ? a : CHROMA_QP[a - 30]; b = b < 30 ? b : CHROMA_QP[b - 30];
			}
			const int mean = (a + b + 1) >> 1, index = Clamp(mean + offsetA, 0, 51), alpha = ALPHA[index], beta = BETA[Clamp(mean + offsetB, 0, 51)];
			if(alpha == 0 || beta == 0) continue;
			const int line = stride[plane > 0];
			Byte *p = At(plane) + (plane ? edge * 2 : edge * 4) * (across ? 1 : line);
			(plane ? SmoothChroma : SmoothLuma)(p, across ? 1 : line, across ? line : 1, strength, alpha, beta, index);
		}
	}
	void
	Smooth(int chromaOffset, int offsetA, int offsetB)
	{
		for(row = 0; row < rows; row++) for(column = 0; column < columns; column++){
			mb = &mbs[(row + 1) * pitch + column + 1];
			const bool plain = mb->kind == SKIP;	// nothing inside of it
			for(int i = column ? 0 : 1; i < (plain ? 1 : 4); i++) Edge(i ? mb : Left(), true, i, chromaOffset, offsetA, offsetB);
			for(int i = row ? 0 : 1; i < (plain ? 1 : 4); i++) Edge(i ? mb : Above(), false, i, chromaOffset, offsetA, offsetB);
		}
	}
	void
	Extend()
	{
		for(int i = 0; i < 3; i++){
			const int pad = i ? PAD / 2 : PAD, line = stride[i > 0], w = columns * (i ? 8 : 16), h = rows * (i ? 8 : 16);
			Byte *p = frames[drawn][i];
			for(int y = 0; y < h; y++){
				memset(p + y * line - pad, p[y * line], pad);
				memset(p + y * line + w, p[y * line + w - 1], pad);
			}
			for(int y = 1; y <= pad; y++){
				memcpy(p - y * line - pad, p - pad, line);
				memcpy(p + (h - 1 + y) * line - pad, p + (h - 1) * line - pad, line);
			}
		}
	}
};
}

Decoder *NewH264(Decoder::Show *show, void *who) { return new H264(show, who); }
}
