#include <initializer_list>
#include "trace_sprites.h"
#include <cassert>
#include <cstdio>
using namespace gfx;

int main()
{
	Word pixels[64 * 32]{};
	for(Word y = 5; y < 27; ++y)
		for(Word x = 8; x < 56; ++x) pixels[y*64+x] = 0x01000000;
	TextureInfo info{};
	info.logWidth = 6;
	info.logHeight = 5;
	info.numLevels = 1;
	measureSprite(info, 64, 32, pixels);
	assert(info.left == 7 && info.right == 57 && info.top == 4 && info.bottom == 28);
	State s{};
	s.prim = 0x50;
	s.texture = reinterpret_cast<Texture *>(pixels);
	s.tex0 = 1ull << 34 | 6ull << 26 | 5ull << 30;
	s.zbuf = 1ull << 32;
	s.frame = 255ull << 56;
	s.alpha = 0x44;
	s.test = 1 | 6 << 1 | 8 << 4;
	assert(canTrim(s, info) && softAlpha(s));
	for(unsigned test = 0; test < 7; ++test){
		State invalid = s;
		switch(test){
		case 0: invalid.zbuf = 0; break;
		case 1: invalid.alpha = 0x54; break;
		case 2: invalid.prim |= 0x20; break;
		case 3: invalid.test |= 1 << 14; break;
		case 4: invalid.tex0 ^= 1ull << 34; break;
		case 5: invalid.textureSurface = reinterpret_cast<Surface *>(pixels); break;
		case 6: invalid.frame = 0; invalid.test = 0; break;
		}
		assert(!canTrim(invalid, info) && !softAlpha(invalid));
	}
	s.test += 1 << 4;
	assert(!softAlpha(s));
	s.test -= 1 << 4;
	s.frame = 0;
	assert(!softAlpha(s) && canTrim(s, info));
	// Rotated UV-aligned affine quads. UV at each retained position must
	// interpolate to the original value, for triangles, a strip and a fan.
	for(Primitive kind : {TRIANGLES, TRIANGLE_STRIP, TRIANGLE_FAN}){
		const unsigned n = kind == TRIANGLES ? 6 : 4;
		ScreenVertex v[6]{};
		const unsigned order[] = {0,1,2,2,1,3}, fan[] = {0,1,3,2};
		for(unsigned i = 0; i < n; ++i){
			unsigned c = kind == TRIANGLES ? order[i] : kind == TRIANGLE_FAN ? fan[i] : i;
			v[i].q = 1;
			v[i].s = c & 1;
			v[i].t = c >> 1;
			v[i].x = 24 + v[i].s * 64 + v[i].t * 48;
			v[i].y = 52 - v[i].s * 48 + v[i].t * 64;
		}
		v[1].colour[3] = 1;
		assert(!trimQuad(v, n, info, kind));
		v[1].colour[3] = 0;
		assert(trimQuad(v, n, info, kind));
		for(unsigned i = 0; i < n; ++i){
			assert(v[i].s >= 7.f/64 && v[i].s <= 57.f/64);
			assert(v[i].t >= .125f && v[i].t <= .875f);
			assert(v[i].x == 24 + v[i].s*64 + v[i].t*48);
			assert(v[i].y == 52 - v[i].s*48 + v[i].t*64);
		}
	}
	puts("Trace graphics: sprite bounds, UV preservation, alpha/depth/stencil checks OK");
}
