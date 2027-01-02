// Sprites without their empty edges. Smoke, fire and the lights on a wet street are
// small spots in the middle of textures of which up to 3/4 are empty, and a card that
// blends needs as long for a pixel that changes nothing as for any other: near a fire
// that were more than two whole pictures. Here such a quad becomes a box or an octagon
// around what there is of its texture. Each pixel that is left gets what it had.
#pragma once
#include "gfx.h"
#include "sprite_skip.h"
#include <math.h>
#include <string.h>

namespace gfx {
inline bool traceBlend(const State &s)
{
	const Word blend = s.alpha & 255;
	return (s.prim & 0x70) == 0x50 && s.texture && !s.textureSurface &&
		((s.tex0 >> 34) & 7) == 1 && (s.zbuf >> 32 & 1) && !(s.test & (1 << 14)) &&
		(blend == 0x44 || blend == 0x48 || blend == 0x42);
}

inline bool softAlpha(const State &s)
{
	// Only a single KEEP pass, with no other channel affected by the ATEST.
	const Word test = s.test >> 1 & 7, ref = s.test >> 4 & 255;
	return traceBlend(s) && s.frame >> 56 == 255 && (s.test & 1) && !(s.test & 0x3000)
		&& (test == 5 || test == 6) && ref <= 8;
}

inline int shapeTexels(const SpriteShape &a)
{
	return (a.right - a.left) * (a.bottom - a.top) - (a.cut[0]*a.cut[0] + a.cut[1]*a.cut[1] + a.cut[2]*a.cut[2] + a.cut[3]*a.cut[3]) / 2;
}

// A sprite that fades away is smaller and smaller: where a texel times the corner's alpha is less than half a step, nothing of it arrives in the picture.
// (The GS even cuts off what it multiplies, there a whole step would do. But the card mixes with fractions, and ten flames over each other made 11 steps of 255.)
// So there is a shape for the texels of at least 1, one for those of at least 2 ...
inline Word shapeLevel(Word value)	// how many of the shapes a texel with this value is in
{
	return value <= 4 ? value : value < 6 ? 4 : value < 8 ? 5 : value < 12 ? 6 : value < 16 ? 7 : 8;
}

// The box and its corners around the texels that count, in texels: one more on each
// side for the filter, and another half for the card's rounding.
// A texel at one edge is filtered into the opposite one when the texture repeats.
template<class F>
inline void measureShapes(SpriteShape *shapes, int w, int h, F level)
{
	struct { int left, right, top, bottom, least, most, lowest, highest; } all[SHAPES];	// least, most: of x + y, lowest, highest: of x - y
	for(auto &a : all){
		a.left = w; a.right = 0; a.top = h; a.bottom = 0;
		a.least = a.lowest = 2*(w+h); a.most = a.highest = -2*(w+h);
	}
	for(int y = -1; y <= h; ++y){
		const Word row = (y + h) % h * w;
		int firsts[SHAPES], lasts[SHAPES];
		Word num = 0, back = 0;
		for(int x = 0; x < w && num < SHAPES; ++x)
			for(const Word l = level(row + x); num < l; ++num) firsts[num] = x;
		for(int x = w; back < num; )
			for(const Word l = level(row + --x); back < l; ++back) lasts[back] = x;
		for(Word i = 0; i < num; ++i){
			auto &a = all[i];
			const int first = lasts[i] == w - 1 ? -1 : firsts[i], last = firsts[i] == 0 ? w : lasts[i];
			if(first < a.left) a.left = first;
			if(last > a.right) a.right = last;
			if(y < a.top) a.top = y;
			a.bottom = y;
			if(first + y < a.least) a.least = first + y;
			if(last + y > a.most) a.most = last + y;
			if(first - y < a.lowest) a.lowest = first - y;
			if(last - y > a.highest) a.highest = last - y;
		}
	}
	memset(shapes, 0, SHAPES * sizeof(*shapes));
	const auto within = [](int x, int end){ return x < 0 ? 0 : x > end ? end : x; };
	for(Word i = 0; i < SHAPES; ++i){
		const auto &a = all[i];
		if(a.left == w) return; // nothing at all: those are not worth a rule
		const int left = within(a.left - 1, w), right = within(a.right + 2, w), top = within(a.top - 1, h), bottom = within(a.bottom + 2, h);
		const int width = right - left, height = bottom - top;
		int cut[4] = { a.least - 2 - left - top, right - top - (a.highest + 3), (a.lowest - 3) - (left - bottom), right + bottom - (a.most + 4) };
		for(int &c : cut) if(c < 0) c = 0;
		static const Byte sides[4][2] = { {0, 1}, {2, 3}, {0, 2}, {1, 3} };
		for(int k = 0; k < 4; ++k){ // two corners do not take more than the side between them
			int &one = cut[sides[k][0]], &two = cut[sides[k][1]];
			const int more = one + two - (k < 2 ? width : height);
			if(more > 0){ const int half = (more + 1) / 2; one = one > half ? one - half : 0; two = two > half ? two - half : 0; }
		}
		SpriteShape &shape = shapes[i];
		shape.left = left; shape.right = right; shape.top = top; shape.bottom = bottom;
		for(int k = 0; k < 4; ++k) shape.cut[k] = cut[k];
		if(shapeTexels(shape) * 20 > w * h * 19) memset(&shape, 0, sizeof(shape));
	}
}

inline void measureSprite(TextureInfo &info, Word w, Word h, const Word *pixels)
{
	if(w > 128 || h > 128 || w < 4 || h < 4 || info.numLevels != 1) return;
	measureShapes(info.seen, w, h, [=](Word i){ return shapeLevel(pixels[i] >> 24); });
	measureShapes(info.bright, w, h, [=](Word i){
		const Word p = pixels[i], r = p & 255, g = p >> 8 & 255, b = p >> 16 & 255, rg = r > g ? r : g;
		return shapeLevel(rg > b ? rg : b);
	});
}

// The shapes that hold all that a sprite of this state can change of the colours
struct SpriteTrim {
	const SpriteShape *shapes;	// nullptr: none
	float perWidth, perHeight;
	bool bright;	// by its colour, not by its alpha
};
inline SpriteTrim spriteTrim(const State &s, const TextureInfo &info)
{
	SpriteTrim trim = { nullptr, 0.0f, 0.0f, false };
	if((s.prim & 0x70) != 0x50 || !s.texture || s.textureSurface || ((s.tex0 >> 34) & 7) != 1 || (s.clamp & 0xa) ||
	   (s.tex0 >> 26 & 15) != info.logWidth || (s.tex0 >> 30 & 15) != info.logHeight) return trim;
	trim.bright = (s.alpha & 255) == 0x68;
	// Smoke leaves its alpha in the picture, also where it is 0. Nobody reads that, see AddsItsColour
	if(trim.bright ? !AddsItsColour(s) : !traceBlend(s)) return trim;
	const SpriteShape *shapes = trim.bright ? info.bright : info.seen;
	for(Word i = 0; i < SHAPES; ++i) if(shapes[i].right) trim.shapes = shapes;
	trim.perWidth = ldexpf(1.0f, -int(info.logWidth)); trim.perHeight = ldexpf(1.0f, -int(info.logHeight));
	return trim;
}

const float LEAST_TRIMMED = 512.0f; // pixels. For less it is not worth the work

// A strip, a fan or the two triangles of DrawScreenVertices that show the whole of their texture: its corners in the order of the texture, the second one is the
// right one and the third one the lower one. Only flat ones of one colour: the depth is the same everywhere, or goes evenly over it, as in the lights on a wet road
inline bool spriteCorners(const ScreenVertex *v, Word n, Primitive kind, const ScreenVertex *corners[4])
{
	unsigned ids[6];
	unsigned mask = 0;
	corners[0] = corners[1] = corners[2] = corners[3] = nullptr;
	for(unsigned i = 0; i < n; ++i){
		if(v[i].q != 1 || memcmp(v[i].colour, v[0].colour, 4)) return false;
		const float s = v[i].s, t = v[i].t;
		if((s != 0 && s != 1) || (t != 0 && t != 1)) return false;
		const unsigned id = ids[i] = (s == 1) + 2 * (t == 1);
		if(corners[id] && (v[i].x != corners[id]->x || v[i].y != corners[id]->y || v[i].z != corners[id]->z)) return false;
		corners[id] = v + i;
		mask |= 1u << id;
	}
	if(mask != 15) return false;
	if(n == 6){
		const unsigned one = (1u << ids[0]) | (1u << ids[1]) | (1u << ids[2]);
		const unsigned two = (1u << ids[3]) | (1u << ids[4]) | (1u << ids[5]);
		if((one & two) != 9 && (one & two) != 6) return false; // shared diagonal
	}else if((ids[kind == TRIANGLE_FAN ? 0 : 1] ^ ids[2]) != 3) return false;
	const float x = corners[0]->x, y = corners[0]->y;
	const float dx = corners[1]->x-x, dy = corners[1]->y-y, ex = corners[2]->x-x, ey = corners[2]->y-y;
	// z has 24 bits, and each corner was rounded
	return !(fabsf(x+dx+ex-corners[3]->x) > 0.01f || fabsf(y+dy+ey-corners[3]->y) > 0.01f || fabsf(corners[1]->z + corners[2]->z - corners[0]->z - corners[3]->z) > 8.0f);
}

// to: room for eight. How many corners it has now, as a fan; 0: it stays as it is
inline Word trimQuad(const ScreenVertex *v, Word n, const SpriteTrim &trim, Primitive kind, ScreenVertex *to)
{
	const float area = fabsf((v[1].x-v[0].x) * (v[2].y-v[0].y) - (v[2].x-v[0].x) * (v[1].y-v[0].y));
	if(!(area >= LEAST_TRIMMED)) return 0;
	const Byte *c = v[0].colour;
	const Word value = trim.bright ? (c[0] > c[1] ? c[0] > c[2] ? c[0] : c[2] : c[1] > c[2] ? c[1] : c[2]) : c[3];
	if(!value) return 0;	// nothing at all, others look at that
	const SpriteShape &shape = trim.shapes[shapeLevel(63 / value + 1) - 1];	// of the texels with texel * value >= 64
	const float perTexel = trim.perWidth * trim.perHeight * area;
	if(!shape.right || !(area - shapeTexels(shape) * perTexel >= LEAST_TRIMMED)) return 0;
	const ScreenVertex *corners[4];
	if(!spriteCorners(v, n, kind, corners)) return 0;
	const float x = corners[0]->x, y = corners[0]->y;
	const float dx = corners[1]->x-x, dy = corners[1]->y-y, ex = corners[2]->x-x, ey = corners[2]->y-y;
	const float z = corners[0]->z, dz = corners[1]->z-z, ez = corners[2]->z-z;
	const int l = shape.left, r = shape.right, u = shape.top, d = shape.bottom;
	int at[8][2] = { { l, u }, { r, u }, { r, d }, { l, d } };
	Word num = 4;
	if(((r - l) * (d - u) - shapeTexels(shape)) * perTexel >= LEAST_TRIMMED){
		const Byte *c = shape.cut;
		const int all[8][2] = { { l, u+c[0] }, { l+c[0], u }, { r-c[1], u }, { r, u+c[1] }, { r, d-c[3] }, { r-c[3], d }, { l+c[2], d }, { l, d-c[2] } };
		num = 0;
		for(const int *p : all)
			if(num == 0 || p[0] != at[num-1][0] || p[1] != at[num-1][1]){ at[num][0] = p[0]; at[num][1] = p[1]; ++num; }
		if(at[num-1][0] == at[0][0] && at[num-1][1] == at[0][1]) --num;
	}
	const float iw = trim.perWidth, ih = trim.perHeight;
	for(Word i = 0; i < num; ++i){
		to[i] = v[0];
		to[i].s = at[i][0] * iw;
		to[i].t = at[i][1] * ih;
		to[i].x = x + dx*to[i].s + ex*to[i].t;
		to[i].y = y + dy*to[i].s + ey*to[i].t;
		to[i].z = z + dz*to[i].s + ez*to[i].t;
	}
	return num;
}

// Big soft sprites. The flames of an explosion have 32 * 32 texels, and close to the camera each of them covers the whole screen: up to seven of them, and then the smoke, were ten
// pictures over each other, for which a card that blends needs longer than a picture may take. Where a texel is larger than a pixel of the small picture of the rain (half the width,
// a quarter of the height), nothing of it is lost there, only at the edges of what stands before it the steps are as large as its pixels. What adds only little light may have smaller
// texels: the drops on the glass, up to sixty of them, are not off by more than 5 of 255 for a single pixel, 0.01 on average
enum SoftSprite { NOT_SOFT, SOFT_ADDS, SOFT_MIXES };
inline SoftSprite softKind(const State &s)	// what sprites of this state would do in the small picture
{
	if((s.prim & 0x70) != 0x50 || !s.texture || s.textureSurface || ((s.tex0 >> 34) & 7) != 1 || !(s.zbuf >> 32 & 1) || (s.test & (1u << 14))) return NOT_SOFT;
	const Word blend = s.alpha & 255, depth = s.test >> 16 & 7;	// the first bit: there is a test. Then 1: all pass, 2: what is nearer
	if(depth != 3 && depth != 5) return NOT_SOFT;
	if(blend == 0x48 || (blend == 0x68 && (s.alpha >> 32 & 255) <= 0x80)) return SOFT_ADDS;	// not brighter than its colour says
	return blend == 0x44 && depth == 5 ? SOFT_MIXES : NOT_SOFT;	// a mixed one without a test is not in the world but a sheet over all of the picture
}
struct SoftLimits {
	float width, height;	// of the picture, in the units of the vertices
	float perX, perY;	// so many of them are a pixel of the small one
};
const float LEAST_SOFT = 0.015f, LEAST_DIM = 0.001f;	// of the picture. For less it is not worth the work
const Word MOST_DIM = 12;	// 128: the texture as it is
const float DIM_TEXELS = 16.0f;	// of a dim one in a pixel of the small picture
// The part of the picture that it covers; 0: it must not go there. v, n, form, corners: as for spriteCorners
inline float softArea(const ScreenVertex *v, Word n, Primitive form, const TextureInfo &info, const SoftLimits &limits, SoftSprite kind, const ScreenVertex *corners[4])
{
	const float all = limits.width * limits.height;
	if(!(fabsf((v[1].x-v[0].x) * (v[2].y-v[0].y) - (v[2].x-v[0].x) * (v[1].y-v[0].y)) >= LEAST_DIM * all)) return 0.0f;	// nearly all of them are small
	if(!spriteCorners(v, n, form, corners)) return 0.0f;
	const float x = corners[0]->x, y = corners[0]->y, dx = corners[1]->x - x, dy = corners[1]->y - y, ex = corners[2]->x - x, ey = corners[2]->y - y;
	const float area = fabsf(dx * ey - dy * ex);
	const Byte *c = v[0].colour;
	const bool dim = kind == SOFT_ADDS && c[0] <= MOST_DIM && c[1] <= MOST_DIM && c[2] <= MOST_DIM;
	if(!dim && area < LEAST_SOFT * all) return 0.0f;
	// how far the place in the texture goes, in texels, from one pixel of the small picture to the next
	const float w = float(1u << info.logWidth) / area, h = float(1u << info.logHeight) / area, most = dim ? DIM_TEXELS * DIM_TEXELS : 1.0f;
	const float sx = ey * w * limits.perX, tx = dy * h * limits.perX, sy = ex * w * limits.perY, ty = dx * h * limits.perY;
	if(!(sx * sx + tx * tx <= most) || !(sy * sy + ty * ty <= most)) return 0.0f;
	const float left = x + fminf(dx, 0.0f) + fminf(ex, 0.0f), right = x + fmaxf(dx, 0.0f) + fmaxf(ex, 0.0f);
	const float top = y + fminf(dy, 0.0f) + fminf(ey, 0.0f), bottom = y + fmaxf(dy, 0.0f) + fmaxf(ey, 0.0f);
	const float seenX = fminf(right, limits.width) - fmaxf(left, 0.0f), seenY = fminf(bottom, limits.height) - fmaxf(top, 0.0f);
	if(!(seenX > 0.0f) || !(seenY > 0.0f)) return 0.0f;
	const float seen = seenX / (right - left) * (seenY / (bottom - top)) * area / all;
	return seen >= (dim ? LEAST_DIM : LEAST_SOFT) ? seen : 0.0f;
}
}
