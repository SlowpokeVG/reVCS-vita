// MPEG-2 video (ISO 13818-2) as far as the films of the PS2 disc use it: progressive sequences of whole pictures, 4:2:0, prediction and transform by pictures (frame_pred_frame_dct)
#include <stdlib.h>
#include <string.h>
#include "film.h"
#include "mpeg2tables.h"

namespace film {
namespace {

enum { INTRA = 1, CODED = 2, BACKWARD = 4, FORWARD = 8, QUANT = 16 };	// of a macroblock
enum { END_OF_BLOCK = 64, ESCAPE = 65 };
struct Code { short value; Byte length, level; };	// length 0: there is no such code

// The tables of the standard as text: the bits and what they mean
struct Written { const char *bits; short value; };
const Written INCREMENTS[] = { { "1", 1 }, { "011", 2 }, { "010", 3 }, { "0011", 4 }, { "0010", 5 }, { "00011", 6 }, { "00010", 7 }, { "0000111", 8 }, { "0000110", 9 },
	{ "00001011", 10 }, { "00001010", 11 }, { "00001001", 12 }, { "00001000", 13 }, { "00000111", 14 }, { "00000110", 15 }, { "0000010111", 16 }, { "0000010110", 17 },
	{ "0000010101", 18 }, { "0000010100", 19 }, { "0000010011", 20 }, { "0000010010", 21 }, { "00000100011", 22 }, { "00000100010", 23 }, { "00000100001", 24 },
	{ "00000100000", 25 }, { "00000011111", 26 }, { "00000011110", 27 }, { "00000011101", 28 }, { "00000011100", 29 }, { "00000011011", 30 }, { "00000011010", 31 },
	{ "00000011001", 32 }, { "00000011000", 33 }, { "00000001000", 0 }, { 0, 0 } };	// 0: 33 more, and another code
const Written TYPES_I[] = { { "1", INTRA }, { "01", INTRA | QUANT }, { 0, 0 } };
const Written TYPES_P[] = { { "1", FORWARD | CODED }, { "01", CODED }, { "001", FORWARD }, { "00011", INTRA }, { "00010", FORWARD | CODED | QUANT }, { "00001", CODED | QUANT },
	{ "000001", INTRA | QUANT }, { 0, 0 } };
const Written TYPES_B[] = { { "10", FORWARD | BACKWARD }, { "11", FORWARD | BACKWARD | CODED }, { "010", BACKWARD }, { "011", BACKWARD | CODED }, { "0010", FORWARD },
	{ "0011", FORWARD | CODED }, { "00011", INTRA }, { "00010", FORWARD | BACKWARD | CODED | QUANT }, { "000011", FORWARD | CODED | QUANT },
	{ "000010", BACKWARD | CODED | QUANT }, { "000001", INTRA | QUANT }, { 0, 0 } };
const Written PATTERNS[] = { { "111", 60 }, { "1101", 4 }, { "1100", 8 }, { "1011", 16 }, { "1010", 32 }, { "10011", 12 }, { "10010", 48 }, { "10001", 20 }, { "10000", 40 },
	{ "01111", 28 }, { "01110", 44 }, { "01101", 52 }, { "01100", 56 }, { "01011", 1 }, { "01010", 61 }, { "01001", 2 }, { "01000", 62 }, { "001111", 24 }, { "001110", 36 },
	{ "001101", 3 }, { "001100", 63 }, { "0010111", 5 }, { "0010110", 9 }, { "0010101", 17 }, { "0010100", 33 }, { "0010011", 6 }, { "0010010", 10 }, { "0010001", 18 },
	{ "0010000", 34 }, { "00011111", 7 }, { "00011110", 11 }, { "00011101", 19 }, { "00011100", 35 }, { "00011011", 13 }, { "00011010", 49 }, { "00011001", 21 },
	{ "00011000", 41 }, { "00010111", 14 }, { "00010110", 50 }, { "00010101", 22 }, { "00010100", 42 }, { "00010011", 15 }, { "00010010", 51 }, { "00010001", 23 },
	{ "00010000", 43 }, { "00001111", 25 }, { "00001110", 37 }, { "00001101", 26 }, { "00001100", 38 }, { "00001011", 29 }, { "00001010", 45 }, { "00001001", 53 },
	{ "00001000", 57 }, { "00000111", 30 }, { "00000110", 46 }, { "00000101", 54 }, { "00000100", 58 }, { "000000111", 31 }, { "000000110", 47 }, { "000000101", 55 },
	{ "000000100", 59 }, { "000000011", 27 }, { "000000010", 39 }, { 0, 0 } };
const Written MOTIONS[] = { { "1", 0 }, { "01", 1 }, { "001", 2 }, { "0001", 3 }, { "000011", 4 }, { "0000101", 5 }, { "0000100", 6 }, { "0000011", 7 }, { "000001011", 8 },
	{ "000001010", 9 }, { "000001001", 10 }, { "0000010001", 11 }, { "0000010000", 12 }, { "0000001111", 13 }, { "0000001110", 14 }, { "0000001101", 15 },
	{ "0000001100", 16 }, { 0, 0 } };	// the sign comes after it
const Written DC_LUMA[] = { { "100", 0 }, { "00", 1 }, { "01", 2 }, { "101", 3 }, { "110", 4 }, { "1110", 5 }, { "11110", 6 }, { "111110", 7 }, { "1111110", 8 }, { "11111110", 9 },
	{ "111111110", 10 }, { "111111111", 11 }, { 0, 0 } };
const Written DC_CHROMA[] = { { "00", 0 }, { "01", 1 }, { "10", 2 }, { "110", 3 }, { "1110", 4 }, { "11110", 5 }, { "111110", 6 }, { "1111110", 7 }, { "11111110", 8 },
	{ "111111110", 9 }, { "1111111110", 10 }, { "1111111111", 11 }, { 0, 0 } };
const Byte ZIGZAG[64] = { 0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
	35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63 };
const Byte ALTERNATE[64] = { 0, 8, 16, 24, 1, 9, 2, 10, 17, 25, 32, 40, 48, 56, 57, 49, 41, 33, 26, 18, 3, 11, 4, 12, 19, 27, 34, 42, 50, 58, 35, 43,
	51, 59, 20, 28, 5, 13, 6, 14, 21, 29, 36, 44, 52, 60, 37, 45, 53, 61, 22, 30, 7, 15, 23, 31, 38, 46, 54, 62, 39, 47, 55, 63 };
const Byte INTRA_MATRIX[64] = { 8, 16, 19, 22, 26, 27, 29, 34, 16, 16, 22, 24, 27, 29, 34, 37, 19, 22, 26, 27, 29, 34, 34, 38, 22, 22, 26, 27, 29, 34, 37, 40,
	22, 26, 27, 29, 32, 35, 40, 48, 26, 27, 29, 32, 35, 40, 48, 58, 26, 27, 29, 34, 38, 46, 56, 69, 27, 29, 35, 38, 46, 56, 69, 83 };
const Byte SCALES[32] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 12, 14, 16, 18, 20, 22, 24, 28, 32, 36, 40, 44, 48, 52, 56, 64, 72, 80, 88, 96, 104, 112 };

Code gIncrement[1 << 11], gType[3][1 << 6], gPattern[1 << 9], gMotion[1 << 10], gDc[2][1 << 10];
Code gShort[2][256], gLong[2][1024];	// of the coefficients: by the first 8 bits; those with more than 8 begin with 6 zeros and are looked up by 16

void
Spread(Code *table, int bits, const Written *w)
{
	for(; w->bits; w++){
		int code = 0, n = 0;
		for(; w->bits[n]; n++) code = code << 1 | (w->bits[n] - '0');
		for(int i = 0; i < 1 << (bits - n); i++){
			Code &c = table[(code << (bits - n)) + i];
			c.value = w->value; c.length = n;
		}
	}
}

void
MakeTables()
{
	static bool made;
	if(made) return;
	made = true;
	Spread(gIncrement, 11, INCREMENTS);
	Spread(gType[0], 6, TYPES_I);
	Spread(gType[1], 6, TYPES_P);
	Spread(gType[2], 6, TYPES_B);
	Spread(gPattern, 9, PATTERNS);
	Spread(gMotion, 10, MOTIONS);
	Spread(gDc[0], 10, DC_LUMA);
	Spread(gDc[1], 10, DC_CHROMA);
	for(int t = 0; t < 2; t++)
		for(int i = 0; i < NUM_COEFFICIENTS + 2; i++){
			const int code = COEFFICIENTS[t][i][0], n = COEFFICIENTS[t][i][1];
			Code c;
			c.value = i < NUM_COEFFICIENTS ? (int)RUNS[i] : i == NUM_COEFFICIENTS ? (int)ESCAPE : (int)END_OF_BLOCK;
			c.level = i < NUM_COEFFICIENTS ? LEVELS[i] : 0;
			c.length = n;
			if(n <= 8) for(int k = 0; k < 1 << (8 - n); k++) gShort[t][(code << (8 - n)) + k] = c;
			else for(int k = 0; k < 1 << (16 - n); k++) gLong[t][(code << (16 - n)) + k] = c;
		}
}

// ----- the inverse transform: Wang's with whole numbers, four columns at once
typedef int Four __attribute__((vector_size(16)));
const int W1 = 2841, W2 = 2676, W3 = 2408, W5 = 1609, W6 = 1108, W7 = 565;

inline void
Turn(Four *a)	// 4 x 4
{
	const Four p = __builtin_shuffle(a[0], a[1], (Four){ 0, 4, 1, 5 }), q = __builtin_shuffle(a[0], a[1], (Four){ 2, 6, 3, 7 });
	const Four r = __builtin_shuffle(a[2], a[3], (Four){ 0, 4, 1, 5 }), s = __builtin_shuffle(a[2], a[3], (Four){ 2, 6, 3, 7 });
	a[0] = __builtin_shuffle(p, r, (Four){ 0, 1, 4, 5 }); a[1] = __builtin_shuffle(p, r, (Four){ 2, 3, 6, 7 });
	a[2] = __builtin_shuffle(q, s, (Four){ 0, 1, 4, 5 }); a[3] = __builtin_shuffle(q, s, (Four){ 2, 3, 6, 7 });
}

template<int BEFORE, int ROUND, int INSIDE, int AFTER> inline void	// the first pass: 11, 128, 0, 8. The second one: 8, 8192, 3, 14
Pass(Four *b)
{
	const int half = INSIDE ? 1 << INSIDE >> 1 : 0;
	Four x0 = (b[0] << BEFORE) + ROUND, x1 = b[4] << BEFORE, x2 = b[6], x3 = b[2], x4 = b[1], x5 = b[7], x6 = b[5], x7 = b[3], x8;
	x8 = W7 * (x4 + x5) + half;
	x4 = (x8 + (W1 - W7) * x4) >> INSIDE;
	x5 = (x8 - (W1 + W7) * x5) >> INSIDE;
	x8 = W3 * (x6 + x7) + half;
	x6 = (x8 - (W3 - W5) * x6) >> INSIDE;
	x7 = (x8 - (W3 + W5) * x7) >> INSIDE;
	x8 = x0 + x1;
	x0 -= x1;
	x1 = W6 * (x3 + x2) + half;
	x2 = (x1 - (W2 + W6) * x2) >> INSIDE;
	x3 = (x1 + (W2 - W6) * x3) >> INSIDE;
	x1 = x4 + x6; x4 -= x6;
	x6 = x5 + x7; x5 -= x7;
	x7 = x8 + x3; x8 -= x3;
	x3 = x0 + x2; x0 -= x2;
	x2 = (181 * (x4 + x5) + 128) >> 8;
	x4 = (181 * (x4 - x5) + 128) >> 8;
	b[0] = (x7 + x1) >> AFTER; b[1] = (x3 + x2) >> AFTER; b[2] = (x0 + x4) >> AFTER; b[3] = (x8 + x6) >> AFTER;
	b[4] = (x8 - x6) >> AFTER; b[5] = (x0 - x4) >> AFTER; b[6] = (x3 - x2) >> AFTER; b[7] = (x7 - x1) >> AFTER;
}

void
Transform(int *block)	// 64, stored by columns: block[8 * x + y]. Afterwards by rows
{
	Four a[8], b[8];
	for(int i = 0; i < 8; i++){ memcpy(&a[i], block + 8 * i, 16); memcpy(&b[i], block + 8 * i + 4, 16); }	// a[x]: rows 0 to 3 of column x
	Pass<11, 128, 0, 8>(a);	// along x
	Pass<11, 128, 0, 8>(b);
	// now the same along y: lanes have to be columns
	Turn(a); Turn(a + 4); Turn(b); Turn(b + 4);	// a[y], x 0 to 3; a[4 + y], x 4 to 7; b: y 4 to 7
	Four l[8], r[8];
	for(int i = 0; i < 4; i++){ l[i] = a[i]; l[4 + i] = b[i]; r[i] = a[4 + i]; r[4 + i] = b[4 + i]; }
	Pass<8, 8192, 3, 14>(l);
	Pass<8, 8192, 3, 14>(r);
	for(int i = 0; i < 8; i++){ memcpy(block + 8 * i, &l[i], 16); memcpy(block + 8 * i + 4, &r[i], 16); }
}

// ----- prediction
template<int W, bool MEAN> inline void Put(Byte *to, int i, int x) { to[i] = MEAN ? (to[i] + x + 1) >> 1 : x; }
template<int W, bool MEAN> void
Predict(Byte *__restrict to, const Byte *__restrict from, int stride, int h, int halves)
{
	const Byte *below = from + stride;
	for(; h > 0; h--, to += stride, from += stride, below += stride) switch(halves){
	case 0: for(int i = 0; i < W; i++) Put<W, MEAN>(to, i, from[i]); break;
	case 1: for(int i = 0; i < W; i++) Put<W, MEAN>(to, i, (from[i] + from[i + 1] + 1) >> 1); break;
	case 2: for(int i = 0; i < W; i++) Put<W, MEAN>(to, i, (from[i] + below[i] + 1) >> 1); break;
	case 3: for(int i = 0; i < W; i++) Put<W, MEAN>(to, i, (from[i] + from[i + 1] + below[i] + below[i + 1] + 2) >> 2); break;
	}
}

struct Mpeg2 : Decoder {
	enum { MAX_SIDE = 1024 };
	int width, height, columns, rows;	// columns, rows: macroblocks
	Byte *memory;
	Byte *frames[3];	// two to predict from and one for B
	int older, newer;	// of them, -1: none
	bool waiting;		// frames[newer] has not been shown
	bool open;		// a picture is being made
	int drawn, type;	// 1 I, 2 P, 3 B
	int codes[2][2];	// f_code
	int precision;
	bool linear, tableB15, alternate, extended;
	Byte matrix[2][64];	// intra, other
	// of a slice
	Bits bits;
	int scale, dc[3], motion[2][2];

	Mpeg2(Show *s, void *w) : Decoder(s, w), width(0), memory(0), older(-1), newer(-1), waiting(false), open(false), extended(false) { MakeTables(); }
	~Mpeg2() { free(memory); }

	Byte *Plane(int frame, int plane) const { const int size = columns * rows * 256; return frames[frame] + (plane == 0 ? 0 : plane == 1 ? size : size + size / 4); }
	int Stride(int plane) const { return plane ? columns * 8 : columns * 16; }

	void
	Give(int frame)
	{
		Picture p;
		for(int i = 0; i < 3; i++) p.plane[i] = Plane(frame, i);
		p.width = width; p.height = height;
		p.stride[0] = Stride(0); p.stride[1] = Stride(1); p.full = false;
		show(who, p);
	}
	void
	EndPicture()
	{
		if(!open) return;
		open = false;
		if(type == 3) Give(drawn);
		else{
			if(waiting) Give(newer);
			older = newer;
			newer = drawn;
			waiting = true;
		}
	}
	void End() { EndPicture(); if(waiting) Give(newer); waiting = false; }

	void
	Matrix(Bits &b, int which)
	{
		for(int i = 0; i < 64; i++) matrix[which][ZIGZAG[i]] = b.Get(8);	// always in this order
	}

	bool
	Sequence(Bits &b)
	{
		const int w = b.Get(12), h = b.Get(12);
		b.Get(8);	// shape and rate
		b.Get(18); b.Get(1); b.Get(10); b.Get(1);
		for(int i = 0; i < 64; i++){ matrix[0][i] = INTRA_MATRIX[i]; matrix[1][i] = 16; }
		if(b.Get(1)) Matrix(b, 0);
		if(b.Get(1)) Matrix(b, 1);
		if(w == width && h == height) return true;
		if(memory || w < 16 || h < 16 || w > MAX_SIDE || h > MAX_SIDE) return false;
		width = w; height = h;
		columns = (w + 15) >> 4; rows = (h + 15) >> 4;
		const int size = columns * rows * 384;
		memory = (Byte*)malloc(3 * size + 64);
		if(memory == 0) return false;
		for(int i = 0; i < 3; i++){
			frames[i] = memory + (-(size_t)memory & 63) + i * size;
			memset(Plane(i, 0), 16, columns * rows * 256);
			memset(Plane(i, 1), 128, columns * rows * 128);
		}
		return true;
	}

	bool
	Extension(Bits &b)
	{
		switch(b.Get(4)){
		case 1:	// of the sequence
			b.Get(8);
			if(b.Get(1) != 1 || b.Get(2) != 1) return false;	// progressive, 4:2:0
			return b.Get(4) == 0;	// no larger sizes
		case 3:
			if(b.Get(1)) Matrix(b, 0);
			if(b.Get(1)) Matrix(b, 1);
			return true;
		case 8:	// of a picture
			for(int i = 0; i < 4; i++) codes[i >> 1][i & 1] = b.Get(4);
			precision = b.Get(2);
			if(b.Get(2) != 3) return false;
			b.Get(1);
			if(b.Get(1) != 1 || b.Get(1) != 0) return false;	// fields; vectors for lost blocks
			linear = b.Get(1) == 0;
			tableB15 = b.Get(1);
			alternate = b.Get(1);
			extended = true;
			return true;
		}
		return true;
	}

	bool
	Unit(const Byte *data, int size)
	{
		Bits b;
		b.Open(data + 1, size - 1);
		const int kind = data[0];
		if(kind >= 1 && kind <= 0xAF) return Slice(b, kind - 1);
		switch(kind){
		case 0xB3: EndPicture(); return Sequence(b);
		case 0xB5: return Extension(b);
		case 0xB8: EndPicture(); return true;
		case 0:
			EndPicture();
			if(memory == 0) return true;
			b.Get(10);
			type = b.Get(3);
			extended = false;
			if(type < 1 || type > 3) return false;
			if(type != 1 && newer < 0) return true;	// nothing to predict from
			drawn = 0;
			while(drawn == newer || (type == 3 && drawn == older)) drawn++;
			if(type != 3 && drawn == older && newer >= 0) drawn = 3 - older - newer;	// the one of the last B if it is free, else the older one goes
			open = true;
			return true;
		}
		return true;
	}

	static int Look(const Code *table, int n, Bits &b) { const Code &c = table[b.Peek(n)]; b.Skip(c.length); return c.length ? c.value : -1000; }

	bool
	Block(int *block, int plane, bool intra)	// block: zeros, by columns
	{
		const Byte *order = alternate ? ALTERNATE : ZIGZAG, *m = matrix[!intra];
		int n = 0, sum = 0;
		if(intra){
			bits.Fill();
			const int size = Look(gDc[plane != 0], 10, bits);
			if(size < 0) return false;
			if(size){
				const int x = bits.Get(size);
				dc[plane] += x >> (size - 1) ? x : x - (1 << size) + 1;
			}
			sum = block[0] = dc[plane] << (3 - precision);
			n = 1;
		}
		const int table = intra && tableB15, by = scale;
		for(bool first = !intra; ; first = false){
			bits.Fill();
			int run, level;
			const Word look = bits.Peek(16);
			if(first && look >> 15){	// at the beginning 1 is a level, there is no end
				level = look >> 14 & 1 ? -1 : 1;
				run = 0;
				bits.Skip(2);
			}else{
				const Code &c = look >= 1024 ? gShort[table][look >> 8] : gLong[table][look];
				if(c.length == 0) return false;
				bits.Skip(c.length);
				if(c.value == END_OF_BLOCK) break;
				if(c.value == ESCAPE){
					run = bits.Peek(6);
					bits.Skip(6);
					level = (int)(bits.cache) >> 20;
					bits.Skip(12);
				}else{
					run = c.value;
					level = bits.Peek(1) ? -(int)c.level : c.level;
					bits.Skip(1);
				}
			}
			n += run;
			if(n > 63) return false;
			int x = 2 * level;
			if(!intra) x += level < 0 ? -1 : 1;
			const int at = order[n++];
			x = Clamp(x * m[at] * by / 32, -2048, 2047);
			sum += x;
			block[(at & 7) << 3 | at >> 3] = x;
		}
		if((sum & 1) == 0) block[63] ^= 1;
		return true;
	}

	void
	Add(const int *block, int plane, int x, int y, bool intra)
	{
		const int stride = Stride(plane);
		Byte *to = Plane(drawn, plane) + y * stride + x;
		for(int i = 0; i < 8; i++, to += stride, block += 8)
			if(intra) for(int k = 0; k < 8; k++) to[k] = ToByte(block[k]);
			else for(int k = 0; k < 8; k++) to[k] = ToByte(to[k] + block[k]);
	}

	void
	Move(int column, int row, int ways, const int (*v)[2])
	{
		bool mean = false;
		for(int way = 0; way < 2; way++){
			if(!(ways & (way ? BACKWARD : FORWARD))) continue;
			const int from = type == 3 && way == 0 && older >= 0 ? older : newer;	// the first B of a film may have no older one and not use it
			for(int plane = 0; plane < 3; plane++){
				const int s = plane ? 8 : 16, stride = Stride(plane);
				const int vx = plane ? v[way][0] / 2 : v[way][0], vy = plane ? v[way][1] / 2 : v[way][1];
				const int x = Clamp(column * s * 2 + vx, 0, (columns - 1) * s * 2), y = Clamp(row * s * 2 + vy, 0, (rows - 1) * s * 2);
				Byte *to = Plane(drawn, plane) + row * s * stride + column * s;
				const Byte *p = Plane(from, plane) + (y >> 1) * stride + (x >> 1);
				const int halves = (x & 1) | (y & 1) << 1;
				if(plane == 0) (mean ? Predict<16, true> : Predict<16, false>)(to, p, stride, 16, halves);
				else (mean ? Predict<8, true> : Predict<8, false>)(to, p, stride, 8, halves);
			}
			mean = true;
		}
	}

	bool
	Vector(int way)
	{
		for(int i = 0; i < 2; i++){
			bits.Fill();
			const int code = Look(gMotion, 10, bits), size = codes[way][i] - 1;
			if(code < 0 || size < 0 || size > 8) return false;
			if(code == 0) continue;
			const bool minus = bits.Peek(1);
			bits.Skip(1);
			int delta = code;
			if(size){ delta = ((code - 1) << size) + bits.Peek(size) + 1; bits.Skip(size); }
			const int range = 16 << size;
			int &v = motion[way][i];
			v += minus ? -delta : delta;
			if(v >= range) v -= 2 * range;
			else if(v < -range) v += 2 * range;
		}
		return true;
	}

	bool
	Slice(Bits &b, int row)	// false only if this is no video for us; what is broken in a slice stays as it was
	{
		if(!open) return true;
		if(!extended) return false;	// MPEG-1
		if(row >= rows) return true;
		bits = b;
		int code = bits.Get(5);
		scale = linear ? code * 2 : SCALES[code];
		while(bits.Get(1)) bits.Get(8);
		int column = -1, ways = 0;
		bool start = true;
		for(int i = 0; i < 3; i++) dc[i] = 128 << precision;
		memset(motion, 0, sizeof(motion));
		static const int STILL[2][2] = { { 0, 0 }, { 0, 0 } };
		do{
			int step = 0, n;
			while(true){
				bits.Fill();
				n = Look(gIncrement, 11, bits);
				if(n < 0) return true;
				if(n) break;
				step += 33;
			}
			step += n;
			if(!start && step > 1){
				for(int i = 0; i < 3; i++) dc[i] = 128 << precision;
				if(type == 2) memset(motion, 0, sizeof(motion));
				for(int i = 1; i < step && column + i < columns; i++)
					if(type == 2) Move(column + i, row, FORWARD, STILL);
					else if(type == 3) Move(column + i, row, ways, motion);
			}
			start = false;
			column += step;
			if(column >= columns) return true;

			bits.Fill();
			const int mode = Look(gType[type - 1], 6, bits);
			if(mode < 0) return true;
			if(mode & QUANT){
				code = bits.Get(5);
				scale = linear ? code * 2 : SCALES[code];
			}
			int pattern = 0;
			if(mode & INTRA){
				memset(motion, 0, sizeof(motion));
				pattern = 63;
				ways = 0;
			}else{
				for(int i = 0; i < 3; i++) dc[i] = 128 << precision;
				if((mode & FORWARD) && !Vector(0)) return true;
				if((mode & BACKWARD) && !Vector(1)) return true;
				ways = mode & (FORWARD | BACKWARD);
				if(ways == 0){	// P without a vector
					memset(motion, 0, sizeof(motion));
					ways = FORWARD;
				}
				Move(column, row, ways, motion);
				if(mode & CODED){
					bits.Fill();
					pattern = Look(gPattern, 9, bits);
					if(pattern < 0) return true;
				}
			}
			for(int i = 0; i < 6; i++){
				if(!(pattern & 32 >> i)) continue;
				int block[64] __attribute__((aligned(16)));
				memset(block, 0, sizeof(block));
				const int plane = i < 4 ? 0 : i - 3;
				if(!Block(block, plane, mode & INTRA)) return true;
				Transform(block);
				if(plane) Add(block, plane, column * 8, row * 8, mode & INTRA);
				else Add(block, 0, column * 16 + (i & 1) * 8, row * 16 + (i >> 1) * 8, mode & INTRA);
			}
			if(bits.Over()) return true;
			bits.Fill();
		}while(bits.Peek(23) != 0);
		return true;
	}
};
}

Decoder *NewMpeg2(Decoder::Show *show, void *who) { return new Mpeg2(show, who); }
}
