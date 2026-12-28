// GPU-1 on the PS2 renderer. Only trim zero-coverage texels. The GS can
// write separate alpha, depth and stencil even for apparently black RGB.
#pragma once
#include "gfx.h"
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

inline void measureSprite(TextureInfo &info, Word w, Word h, const Word *pixels)
{
	if(w > 256 || h > 256 || w < 4 || h < 4 || info.numLevels != 1) return;
	Word left = w, right = 0, top = h, bottom = 0;
	for(Word y = 0; y < h; ++y){
		for(Word x = 0; x < w; ++x){
			if(!(*pixels++ >> 24)) continue;
			if(x < left) left = x;
			if(y < top) top = y;
			if(x + 1 > right) right = x + 1;
			bottom = y + 1;
		}
	}
	// One texel of padding on every side for bilinear filtering. Leave
	// textures without a usable inner rectangle on the existing path.
	if(!right) return;
	if(left) --left;
	if(top) --top;
	if(right < w) ++right;
	if(bottom < h) ++bottom;
	if((right-left)*(bottom-top)*20 >= w*h*19) return;
	info.left = left; info.right = right; info.top = top; info.bottom = bottom;
}

inline bool canTrim(const State &s, const TextureInfo &info)
{
	if(!info.right || !traceBlend(s) || (s.clamp & 0xa) ||
	   (s.tex0 >> 26 & 15) != info.logWidth || (s.tex0 >> 30 & 15) != info.logHeight)
		return false;
	// Wrapping can sample a nonzero texel from the opposite edge.
	const Word w = 1u << info.logWidth, h = 1u << info.logHeight;
	if(!(s.clamp & 1) && (!info.left || info.right == w)) return false;
	if(!(s.clamp & 4) && (!info.top || info.bottom == h)) return false;
	if(s.frame >> 56 == 255) return true;
	const Word test = s.test >> 1 & 7;
	return (s.test & 1) && !(s.test & 0x3000) && (test == 6 || (test == 5 && (s.test & 0xff0)));
}

// Support both a strip/fan and the two triangles emitted by DrawScreenVertices.
// The original UV mapping is affine. Vertex order, including repeats, survives.
inline bool trimQuad(ScreenVertex *v, Word n, const TextureInfo &info, Primitive kind)
{
	const ScreenVertex *corners[4]{};
	unsigned ids[6];
	unsigned mask = 0;
	for(unsigned i = 0; i < n; ++i){
		if(v[i].q != 1 || v[i].z != v[0].z || memcmp(v[i].colour, v[0].colour, 4)) return false;
		const float s = v[i].s, t = v[i].t;
		if((s != 0 && s != 1) || (t != 0 && t != 1)) return false;
		const unsigned id = ids[i] = (s == 1) + 2 * (t == 1);
		if(corners[id] && (v[i].x != corners[id]->x || v[i].y != corners[id]->y)) return false;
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
	if(fabsf(dx*ey - ex*dy) < 1024 || fabsf(x+dx+ex-corners[3]->x) > 0.01f ||
	   fabsf(y+dy+ey-corners[3]->y) > 0.01f) return false;
	const float iw = 1.f / (1u << info.logWidth), ih = 1.f / (1u << info.logHeight);
	for(unsigned i = 0; i < n; ++i){
		v[i].s = (ids[i] & 1 ? info.right : info.left) * iw;
		v[i].t = (ids[i] & 2 ? info.bottom : info.top) * ih;
		v[i].x = x + dx*v[i].s + ex*v[i].t;
		v[i].y = y + dy*v[i].s + ey*v[i].t;
	}
	return true;
}
}
