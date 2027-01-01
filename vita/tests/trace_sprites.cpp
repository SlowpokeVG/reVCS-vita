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
	for(unsigned round = 0; round < 2; ++round){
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
				v[i].z = 7; v[i].colour[2] = round ? 40 : 9; v[i].colour[3] = round ? 9 : 40;	// 63 / 40 + 1: the second shape
			}
			v[1].colour[3] ^= 1; assert(!trimQuad(v, n, trim, kind, to)); v[1].colour[3] ^= 1;	// not one colour
			v[2].z = 8; assert(!trimQuad(v, n, trim, kind, to)); v[2].z = 7;
			v[2].q = 2; assert(!trimQuad(v, n, trim, kind, to)); v[2].q = 1;
			v[2].x += 1; assert(!trimQuad(v, n, trim, kind, to)); v[2].x -= 1;		// no parallelogram
			const Word num = trimQuad(v, n, trim, kind, to);
			assert(num == (round ? 5 : 4));
			float area = 0;
			for(unsigned i = 0; i < num; ++i){
				assert(fabsf(Inside(a, to[i].s * 64, to[i].t * 32)) < 0.001f);	// on its edge
				assert(fabsf(to[i].x - (24 + to[i].s*128 + to[i].t*48)) < 0.001f);
				assert(fabsf(to[i].y - (52 - to[i].s*48 + to[i].t*64)) < 0.001f);
				assert(to[i].z == 7 && to[i].q == 1 && !memcmp(to[i].colour, v[0].colour, 4));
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
	puts("Trace graphics: shapes of sprites, UV preservation, alpha/depth/stencil checks OK");
}
