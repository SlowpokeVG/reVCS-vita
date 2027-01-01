#include <initializer_list>
#include "trace_sprites.h"
#include <cassert>
#include <cstdio>
#include <cmath>
using namespace gfx;


static unsigned seed = 1;
static unsigned Random(unsigned n) { seed = seed * 1103515245 + 12345; return (seed >> 8) % n; }

// How far a point of the texture is inside of the corners of a shape, in texels; less than 0: outside
static float Inside(const SpriteShape &a, float s, float t)
{
	const float d[8] = { s - a.left, a.right - s, t - a.top, a.bottom - t, (s-a.left) + (t-a.top) - a.cut[0], (a.right-s) + (t-a.top) - a.cut[1],
		(s-a.left) + (a.bottom-t) - a.cut[2], (a.right-s) + (a.bottom-t) - a.cut[3] };
	float least = 1000.0f;
	for(float x : d) if(x < least) least = x;
	return least;
}

static const Word LEVELS[SHAPES] = { 1, 2, 3, 4, 6, 8, 12, 16 };
static Word Alpha(Word p) { return p >> 24; }
static Word Brightest(Word p) { Word m = 0; for(int k = 0; k < 24; k += 8) if((p >> k & 255) > m) m = p >> k & 255; return m; }

// Nothing that the filter of the card takes from a texel that counts is cut off, wherever in the texture, also when it repeats
static int CheckShape(const SpriteShape &a, int w, int h, const Word *pixels, Word (*value)(Word), Word least)
{
	if(!a.right) return 0;
	assert(shapeTexels(a) > 0 && shapeTexels(a) * 20 <= w * h * 19 + 20);
	unsigned inside = 0;
	for(int y = 0; y < h * 8; ++y)
		for(int x = 0; x < w * 8; ++x){
			const float s = (x + 0.5f) / 8, t = (y + 0.5f) / 8;
			const int left = int(floorf(s - 0.5f)), top = int(floorf(t - 0.5f));
			bool counts = false;
			for(int k = 0; k < 4; ++k) counts |= value(pixels[((top + k/2 + h) % h) * w + (left + k%2 + w) % w]) >= least;
			const float d = Inside(a, s, t);
			inside += d >= 0;
			// at the edge of the texture there is nothing beyond
			assert(!counts || d > 0.0f);
		}
	assert(fabsf(inside / 64.0f - shapeTexels(a)) <= 0.02f * w * h + 1.0f);
	return 1;
}

int main()
{
	static Word pixels[128 * 128];
	for(Word y = 5; y < 27; ++y)
		for(Word x = 8; x < 56; ++x) pixels[y*64+x] = 0x01000000;
	TextureInfo info{};
	info.logWidth = 6;
	info.logHeight = 5;
	info.numLevels = 1;
	measureSprite(info, 64, 32, pixels);
	assert(info.seen[0].left == 7 && info.seen[0].right == 57 && info.seen[0].top == 4 && info.seen[0].bottom == 28 && !info.seen[1].right && !info.bright[0].right);
	State s{};
	s.prim = 0x50;
	s.texture = reinterpret_cast<Texture *>(pixels);
	s.tex0 = 1ull << 34 | 6ull << 26 | 5ull << 30;
	s.zbuf = 1ull << 32;
	s.frame = 255ull << 56;
	s.alpha = 0x44;
	s.test = 1 | 6 << 1 | 8 << 4;
	assert(spriteTrim(s, info).shapes == info.seen && !spriteTrim(s, info).bright && softAlpha(s));
	assert(spriteTrim(s, info).perWidth == 1.0f/64 && spriteTrim(s, info).perHeight == 1.0f/32);
	for(unsigned test = 0; test < 9; ++test){
		State invalid = s;
		switch(test){
		case 0: invalid.zbuf = 0; break;
		case 1: invalid.alpha = 0x54; break;
		case 2: invalid.prim |= 0x20; break;
		case 3: invalid.test |= 1 << 14; break;
		case 4: invalid.tex0 ^= 1ull << 34; break;
		case 5: invalid.textureSurface = reinterpret_cast<Surface *>(pixels); break;
		case 6: invalid.clamp = 2; break;
		case 7: invalid.tex0 ^= 1ull << 26; break;
		case 8: invalid.frame = 0; invalid.test = 0; break;
		}
		assert(!spriteTrim(invalid, info).shapes == (test < 8) && ((test == 6 || test == 7) || !softAlpha(invalid)));	// the alpha that the last one leaves in the picture is read by nobody
	}
	s.test += 1 << 4;
	assert(!softAlpha(s));
	s.test -= 1 << 4;
	s.frame = 0;
	assert(!softAlpha(s) && spriteTrim(s, info).shapes);
	// What is added: black is nothing, whatever its alpha is; but not with fog, and not when the depth is written
	s.alpha = 128ull << 32 | 0x68;
	s.test = 0;
	assert(!spriteTrim(s, info).shapes);	// nothing but black: there is no shape for that
	for(Word y = 9; y < 20; ++y)
		for(Word x = 20; x < 40; ++x) pixels[y*64+x] |= 0x000100;
	measureSprite(info, 64, 32, pixels);
	assert(spriteTrim(s, info).shapes == info.bright && spriteTrim(s, info).bright && info.bright[0].left == 19 && info.bright[0].bottom == 21 && !info.bright[1].right);
	s.prim |= 0x20; assert(!spriteTrim(s, info).shapes); s.prim &= ~0x20;
	s.zbuf = 0; assert(!spriteTrim(s, info).shapes); s.zbuf = 1ull << 32;
	s.tex0 |= 1ull << 35; assert(!spriteTrim(s, info).shapes);

	for(Word v = 0; v < 256; ++v){ Word num = 0; for(Word l : LEVELS) num += v >= l; assert(shapeLevel(v) == num); }

	// Spots of any form: in the middle, at the edges, in the corners, each texel with a value of its own, and some fade away to the edge
	int shapes = 0;
	for(unsigned i = 0; i < 400; ++i){
		const int w = 4 << Random(4), h = 4 << Random(4);
		memset(pixels, 0, sizeof(pixels));
		const float cx = Random(w), cy = Random(h), rx = 0.5f + Random(w) * 0.4f, ry = 0.5f + Random(h) * 0.4f;
		const unsigned form = Random(5), every = 1 + Random(3);
		for(int y = 0; y < h; ++y)
			for(int x = 0; x < w; ++x){
				const float dx = fabsf(x - cx) / rx, dy = fabsf(y - cy) / ry;
				if(form == 4) pixels[y*w+x] = Word(1 + 25 * fmaxf(0, 1 - sqrtf(dx*dx + dy*dy))) * (i & 1 ? 1u << 24 : 1u << 8*Random(3));
				else if((form == 0 ? dx*dx + dy*dy < 1 : form == 1 ? dx + dy < 1 : form == 2 ? fabsf(dx - dy) < 0.2f && dx < 1 : dx < 1 && dy < 1) && Random(every) == 0)
					pixels[y*w+x] = (1 + Random(20)) << (Random(2) ? 24 : 8*Random(3));
			}
		TextureInfo one{};
		one.numLevels = 1;
		measureSprite(one, w, h, pixels);
		for(Word l = 0; l < SHAPES; ++l)
			shapes += CheckShape(one.seen[l], w, h, pixels, Alpha, LEVELS[l]) + CheckShape(one.bright[l], w, h, pixels, Brightest, LEVELS[l]);
	}
	assert(shapes > 2000);

	// Rotated affine quads. What is drawn has the texture where the whole quad had it, for triangles, a strip and a fan, and all of the shape is there
	for(unsigned turn = 0; turn < 4; ++turn){
		const unsigned round = turn & 1;
		const float slopeX = turn & 2 ? 4000 : 0, slopeY = turn & 2 ? -90000 : 0;	// of the depth
		SpriteShape all[SHAPES]{}, &a = all[1];
		const SpriteTrim trim = { all, 1.0f/64, 1.0f/32, round == 1 };
		a.left = 7; a.right = 57; a.top = 4; a.bottom = 28;
		if(round){ a.cut[0] = 10; a.cut[1] = 24; a.cut[2] = 14; a.cut[3] = 0; }	// the right side is a single cut and a corner that stays
		for(Primitive kind : {TRIANGLES, TRIANGLE_STRIP, TRIANGLE_FAN}){
			const unsigned n = kind == TRIANGLES ? 6 : 4;
			ScreenVertex v[6]{}, to[8];
			const unsigned order[] = {0,1,2,2,1,3}, fan[] = {0,1,3,2};
			for(unsigned i = 0; i < n; ++i){
				unsigned c = kind == TRIANGLES ? order[i] : kind == TRIANGLE_FAN ? fan[i] : i;
				v[i].q = 1;
				v[i].s = c & 1;
				v[i].t = c >> 1;
				v[i].x = 24 + v[i].s * 128 + v[i].t * 48;
				v[i].y = 52 - v[i].s * 48 + v[i].t * 64;
				v[i].z = 700000 + v[i].s * slopeX + v[i].t * slopeY; v[i].colour[2] = round ? 40 : 9; v[i].colour[3] = round ? 9 : 40;	// 63 / 40 + 1: the second shape
			}
			v[1].colour[3] ^= 1; assert(!trimQuad(v, n, trim, kind, to)); v[1].colour[3] ^= 1;	// not one colour
			v[2].z += 9; assert(!trimQuad(v, n, trim, kind, to)); v[2].z -= 9;	// not flat
			v[2].q = 2; assert(!trimQuad(v, n, trim, kind, to)); v[2].q = 1;
			v[2].x += 1; assert(!trimQuad(v, n, trim, kind, to)); v[2].x -= 1;		// no parallelogram
			const Word num = trimQuad(v, n, trim, kind, to);
			assert(num == (round ? 5 : 4));
			float area = 0;
			for(unsigned i = 0; i < num; ++i){
				assert(fabsf(Inside(a, to[i].s * 64, to[i].t * 32)) < 0.001f);	// on its edge
				assert(fabsf(to[i].x - (24 + to[i].s*128 + to[i].t*48)) < 0.001f);
				assert(fabsf(to[i].y - (52 - to[i].s*48 + to[i].t*64)) < 0.001f);
				assert(fabsf(to[i].z - (700000 + to[i].s*slopeX + to[i].t*slopeY)) < 0.2f);
				assert(to[i].q == 1 && !memcmp(to[i].colour, v[0].colour, 4));
				const ScreenVertex &b = to[(i + 1) % num];
				area += (to[i].x * b.y - b.x * to[i].y) / 2;
			}
			const float whole = 128*64 + 48*48;
			assert(fabsf(fabsf(area) - whole * shapeTexels(a) / 2048.0f) < 1.0f);
			for(Word value : {0, 21, 64}){	// none, the third shape and the first one: there are none here
				for(unsigned i = 0; i < n; ++i) v[i].colour[round ? 2 : 3] = value;
				assert(!trimQuad(v, n, trim, kind, to));
			}
			for(unsigned i = 0; i < n; ++i) v[i].colour[round ? 2 : 3] = 40;
			for(unsigned i = 0; i < n; ++i){ v[i].x /= 8; v[i].y /= 8; }
			assert(!trimQuad(v, n, trim, kind, to));	// small ones stay as they are
		}
	}

	// What may go to the small picture
	State soft{};
	soft.prim = 0x50; soft.texture = s.texture; soft.tex0 = 1ull << 34; soft.zbuf = 1ull << 32; soft.test = 5 << 16;
	for(Word blend : {0x44, 0x48, 0x68, 0x42, 0x64, 0x54})
		for(Word depth = 0; depth < 8; ++depth)
			for(Word fix : {0, 0x80, 0x81}){
				soft.alpha = Long(fix) << 32 | blend; soft.test = depth << 16;
				const bool adds = (blend == 0x48 || (blend == 0x68 && fix <= 0x80)) && (depth == 3 || depth == 5);
				assert(softKind(soft) == (adds ? SOFT_ADDS : blend == 0x44 && depth == 5 ? SOFT_MIXES : NOT_SOFT));
			}
	soft.alpha = 0x44; soft.test = 5 << 16;
	for(unsigned test = 0; test < 8; ++test){
		State other = soft;
		switch(test){
		case 0: other.prim |= 0x20; break;
		case 1: other.prim &= ~0x40; break;
		case 2: other.texture = nullptr; break;
		case 3: other.textureSurface = reinterpret_cast<Surface *>(pixels); break;
		case 4: other.tex0 |= 1ull << 35; break;
		case 5: other.zbuf = 0; break;
		case 6: other.test |= 1 << 14; break;
		case 7: other.tex0 = 0; break;
		}
		assert(softKind(soft) == SOFT_MIXES && softKind(other) == NOT_SOFT);
	}
	// Any parallelogram, in every form in which the game draws them: the part of the picture that is covered, counted pixel by pixel where it lies within it, and how far
	// its texture goes from one pixel of the small picture to the next
	const SoftLimits limits = { 640, 448, 640 / 480.0f, 448 / 136.0f };
	unsigned held = 0, dims = 0, cut = 0;
	for(unsigned i = 0; i < 20000; ++i){
		TextureInfo one{};
		one.logWidth = 3 + Random(5); one.logHeight = 3 + Random(5);
		const float turn = Random(3) ? 0.0f : Random(628) * 0.01f, wide = 8 + Random(900), high = 8 + Random(900), x = float(Random(900)) - 250, y = float(Random(700)) - 250;
		const float dx = cosf(turn) * wide, dy = sinf(turn) * wide, ex = -sinf(turn) * high, ey = cosf(turn) * high;
		const Primitive form = Primitive(TRIANGLES + Random(3));
		const unsigned n = form == TRIANGLES ? 6 : 4, order[2][6] = { {0,1,2,2,1,3}, {0,2,3,0,3,1} }, fan[] = {0,1,3,2}, which = Random(2), bright = Random(40);
		ScreenVertex v[6]{};
		for(unsigned k = 0; k < n; ++k){
			const unsigned c = form == TRIANGLES ? order[which][k] : form == TRIANGLE_FAN ? fan[k] : k;
			v[k].q = 1; v[k].s = c & 1; v[k].t = c >> 1; v[k].x = x + v[k].s * dx + v[k].t * ex; v[k].y = y + v[k].s * dy + v[k].t * ey; v[k].colour[Random(1)] = bright; v[k].colour[3] = 128;
		}
		const SoftSprite kind = Random(2) ? SOFT_ADDS : SOFT_MIXES;
		const bool dim = kind == SOFT_ADDS && bright <= MOST_DIM;
		const ScreenVertex *corners[4];
		const float area = softArea(v, n, form, one, limits, kind, corners);
		// s, t at a place of the picture
		const float det = dx * ey - dy * ex, perX = hypotf(ey / det * (1 << one.logWidth), dy / det * (1 << one.logHeight)) * limits.perX, perY = hypotf(ex / det * (1 << one.logWidth), dx / det * (1 << one.logHeight)) * limits.perY;
		const float most = dim ? DIM_TEXELS : 1.0f;
		if(area > 0.0f){
			assert(perX <= most * 1.001f && perY <= most * 1.001f && area >= (dim ? LEAST_DIM : LEAST_SOFT) && area <= 1.001f);
			for(unsigned k = 0; k < 4; ++k) assert(corners[k]->s == (k & 1) && corners[k]->t == k >> 1);
			held++; dims += dim;
		}
		const float left = x + fminf(dx, 0) + fminf(ex, 0), right = x + fmaxf(dx, 0) + fmaxf(ex, 0), top = y + fminf(dy, 0) + fminf(ey, 0), bottom = y + fmaxf(dy, 0) + fmaxf(ey, 0);
		const bool within = left >= 0 && top >= 0 && right <= limits.width && bottom <= limits.height;
		if(!within && turn != 0.0f) continue;	// for those it is an estimate
		const float seen = within ? fabsf(det) : fmaxf(fminf(right, limits.width) - fmaxf(left, 0), 0) * fmaxf(fminf(bottom, limits.height) - fmaxf(top, 0), 0), part = seen / (limits.width * limits.height);
		if(perX > most * 1.001f || perY > most * 1.001f || part < (dim ? LEAST_DIM : LEAST_SOFT) * 0.999f) assert(area == 0.0f);
		else if(perX < most * 0.999f && perY < most * 0.999f && part > (dim ? LEAST_DIM : LEAST_SOFT) * 1.001f) assert(fabsf(area - part) < 0.001f);
		cut += !within && area > 0.0f;
		if(area > 0.0f && i % 16 == 0){	// what is no whole flat sprite is not held
			v[1].z = 9; assert(softArea(v, n, form, one, limits, kind, corners) == 0.0f); v[1].z = 0;
			v[2].q = 2; assert(softArea(v, n, form, one, limits, kind, corners) == 0.0f); v[2].q = 1;
			v[0].s += 0.5f; assert(softArea(v, n, form, one, limits, kind, corners) == 0.0f); v[0].s -= 0.5f;
			v[1].colour[3]--; assert(softArea(v, n, form, one, limits, kind, corners) == 0.0f); v[1].colour[3]++;
			v[1].x += 40; assert(softArea(v, n, form, one, limits, kind, corners) == 0.0f); v[1].x -= 40;
		}
	}
	assert(held > 3000 && dims > 500 && cut > 1000);
	puts("Trace graphics: shapes of sprites, UV preservation, soft ones for the small picture, alpha/depth/stencil checks OK");
}
