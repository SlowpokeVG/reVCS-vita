// leafcores.h : leaves are drawn with a test of the alpha, and the card has to work out all layers of a bush, those that are covered, too: it knows only after the program which pixels
// stay. But most of a leaf is solid. So its middle is drawn first, without a test, and the card leaves out what lies behind it. Then the leaves as always: the picture stays the same.
// Here: which rectangles of a texture are solid, and the parts of the triangles of a model that lie in them. No state, any thread. See tests/leaf_cores.cpp
#pragma once
#include "gfx.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

namespace gfx {

// The alpha of the largest level, 0 to 128 (solid), which pixels have in their highest byte. nil: no leaves. malloc
inline unsigned char *
LeafAlpha(const unsigned *pixels, unsigned width, unsigned height)
{
	if(width < 32 || height < 32 || width > 512 || height > 512 || width & (width - 1) || height & (height - 1)) return nullptr;
	unsigned char *alpha = (unsigned char*)malloc(width * height);
	if(!alpha) return nullptr;
	unsigned stay = 0;
	for(unsigned i = 0; i < width * height; i++){
		const unsigned a = pixels[i] >> 24;
		alpha[i] = a < 128 ? a : 128;
		stay += a >> 6 != 0;
	}
	if(stay * 32 <= width * height * 31 && stay * 12 >= width * height) return alpha;
	free(alpha);	// hardly a hole, or hardly anything else
	return nullptr;
}

// The loops over lines are made for eight pixels at once by the compiler, whatever it does with the rest of the program: half of the instructions
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize("O2,tree-vectorize,vect-cost-model=dynamic")
#endif

// level: of LeafAlpha, it is used up. Solid is a field of the grid in which the alpha that the card finds is never less than `least`, in the largest level as
// in the next three. Between the middles of four pixels it is mixed in both directions, so the smallest one lies in a middle or on a border of the field
inline void
FindLeafCores(LeafCores *out, unsigned char *level, unsigned width, unsigned height, unsigned least)
{
	enum { G = CORE_GRID };
	out->num = 0; out->hash = 0;
	// Whole numbers: alpha 0 to 128, and a sixteenth of the way between two middles in each direction. No division: the processor of the Vita has none
	unsigned short lowest[G][G], line[513];
	memset(lowest, 0xFF, sizeof(lowest));
	int logW = 0, logH = 0;
	while(1u << logW < width) logW++;
	while(1u << logH < height) logH++;
	enum { LOG_G = 6 };
	for(int k = 0; k < 4; k++, logW--, logH--){
		const int w = 1 << logW, h = 1 << logH;
		if(k)	// half of the size
			for(int y = 0; y < h; y++){
				const unsigned char *p = &level[4 * y * w], *q = p + 2 * w;
				unsigned char *to = &level[y * w];
				for(int x = 0; x < w; x++) to[x] = (p[2 * x] + p[2 * x + 1] + q[2 * x] + q[2 * x + 1]) >> 2;
			}
		// The borders of the fields between the middles: the pixel to the left, and how far from it in sixteenths
		unsigned short pixel[G + 1]; unsigned char part[G + 1];
		for(int x = 0; x <= G; x++){
			const int at = (x << (logW + 4) >> LOG_G) - 8 + (w << 4);
			pixel[x] = (at >> 4) & (w - 1); part[x] = at & 15;
		}
		const auto look = [&](int y0, int y1){	// the line, for the fields of one or two rows
			unsigned short low[G];
			if(logW >= LOG_G){	// a border lies in the middle between two pixels
				unsigned short near[512 + 2];
				near[0] = line[w - 1];
				memcpy(near + 1, line, w * sizeof(line[0]));
				near[w + 1] = line[0];
				unsigned short least[512];
				for(int x = 0; x < w; x++){
					const unsigned short middle = near[x + 1] << 4, before = (near[x] + near[x + 1]) << 3, after = (near[x + 1] + near[x + 2]) << 3;
					const unsigned short side = before < after ? before : after;
					least[x] = side < middle ? side : middle;
				}
				for(int n = w; n > G; n /= 2)
					for(int x = 0; x < n / 2; x++) least[x] = least[2 * x] < least[2 * x + 1] ? least[2 * x] : least[2 * x + 1];
				memcpy(low, least, sizeof(low));
			}else{
				line[w] = line[0];
				unsigned short before = line[pixel[0]] * (16 - part[0]) + line[pixel[0] + 1] * part[0];
				for(int x = 0; x < G; x++){
					const unsigned short border = line[pixel[x + 1]] * (16 - part[x + 1]) + line[pixel[x + 1] + 1] * part[x + 1];
					low[x] = before < border ? before : border;
					before = border;
				}
				for(int x = 0; x < G / 2 >> logW; x++){	// outside the outer middles: with a texture that does not repeat there is only the outer pixel
					const unsigned short first = line[0] << 4, last = line[w - 1] << 4;
					if(first < low[x]) low[x] = first;
					if(last < low[G - 1 - x]) low[G - 1 - x] = last;
				}
			}
			for(int y = y0; y <= y1; y++)
				if(y >= 0 && y < G) for(int x = 0; x < G; x++) lowest[y][x] = low[x] < lowest[y][x] ? low[x] : lowest[y][x];
		};
		for(int y = 0; y <= G; y++){
			const int at = (y << (logH + 4) >> LOG_G) - 8 + (h << 4), between = at & 15;
			const unsigned char *p = &level[((at >> 4) & (h - 1)) * w], *q = &level[(((at >> 4) + 1) & (h - 1)) * w];
			for(int x = 0; x < w; x++) line[x] = p[x] * (16 - between) + q[x] * between;
			look(y - 1, y);
		}
		const int outer = G / 2 >> logH;
		for(int y = 0; y < h; y += logH >= LOG_G ? 1 : h - 1){
			const unsigned char *p = &level[y * w];
			for(int x = 0; x < w; x++) line[x] = p[x] << 4;
			if(logH >= LOG_G) look(y >> (logH - LOG_G), y >> (logH - LOG_G));
			else if(y == 0) look(0, outer - 1);
			else look(G - outer, G - 1);
		}
	}
	unsigned char solid[G][G], left[G][G];
	for(int y = 0; y < G; y++) for(int x = 0; x < G; x++) solid[y][x] = left[y][x] = lowest[y][x] >= least * 256;
	// All rectangles that cannot grow (histogram of each row), then always the one with the most that is not covered yet
	struct Rect { unsigned char x0, y0, x1, y1; };
	std::vector<Rect> rects;
	int tall[G + 1] = {};
	for(int y = 0; y < G; y++){
		int from[G + 1], high[G + 1], depth = 0;
		for(int x = 0; x <= G; x++){
			if(x < G) tall[x] = solid[y][x] ? tall[x] + 1 : 0;
			const int h = x < G ? tall[x] : 0;
			int start = x;
			while(depth && high[depth - 1] >= h){
				depth--;
				start = from[depth];
				if(high[depth] == h) continue;
				bool grows = y + 1 < G;	// downwards: then the next row has it
				for(int i = start; i < x && grows; i++) grows = solid[y + 1][i];
				if(!grows) rects.push_back({ (unsigned char)start, (unsigned char)(y + 1 - high[depth]), (unsigned char)x, (unsigned char)(y + 1) });
			}
			if(h){ from[depth] = start; high[depth++] = h; }
		}
	}
	std::vector<unsigned short> covers(rects.size());	// fields that are not covered yet: of a solid one all at first
	for(size_t i = 0; i < rects.size(); i++) covers[i] = (rects[i].x1 - rects[i].x0) * (rects[i].y1 - rects[i].y0);
	while(out->num < MAX_CORES){
		const int FEW = 5;	// fields: fewer are not worth their triangles
		int best = FEW - 1;
		size_t taken = 0;
		for(size_t i = 0; i < rects.size(); i++) if(covers[i] > best) best = covers[i], taken = i;
		if(best < FEW) break;
		const Rect t = rects[taken];
		for(unsigned char side : { t.x0, t.y0, t.x1, t.y1 }) out->hash = (out->hash ^ side) * 16777619u;
		memcpy(out->rects[out->num++], &t, 4);
		unsigned short sum[G + 1][G + 1];	// of those that it covers now, from its corner on
		memset(sum[0], 0, sizeof(sum[0]));
		for(int y = 0; y < t.y1 - t.y0; y++){
			int row = sum[y + 1][0] = 0;
			for(int x = 0; x < t.x1 - t.x0; x++){
				unsigned char &field = left[t.y0 + y][t.x0 + x];
				sum[y + 1][x + 1] = sum[y][x + 1] + (row += field);
				field = 0;
			}
		}
		for(size_t i = 0; i < rects.size(); i++){
			const Rect &r = rects[i];
			if(!covers[i] || r.x0 >= t.x1 || r.x1 <= t.x0 || r.y0 >= t.y1 || r.y1 <= t.y0) continue;
			const int x0 = r.x0 > t.x0 ? r.x0 - t.x0 : 0, x1 = (r.x1 < t.x1 ? r.x1 : t.x1) - t.x0, y0 = r.y0 > t.y0 ? r.y0 - t.y0 : 0, y1 = (r.y1 < t.y1 ? r.y1 : t.y1) - t.y0;
			covers[i] -= sum[y1][x1] - sum[y0][x1] - sum[y1][x0] + sum[y0][x0];
		}
	}
}

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif

inline void
FindLeafCores(LeafCores *out, const unsigned *pixels, unsigned width, unsigned height, unsigned least)
{
	out->num = 0; out->hash = 0;
	if(unsigned char *alpha = LeafAlpha(pixels, width, height)){
		FindLeafCores(out, alpha, width, height, least);
		free(alpha);
	}
}

// Vertex: PlainVertex. Adds to the vertices and indices those parts of the triangles that lie in the rectangles. false: too many
struct CoreCorner { float a, b, u, v; };	// weight of the second and third corner of the triangle

template<typename Vertex> bool
CutLeafCores(std::vector<Vertex> *vertices, std::vector<unsigned short> *indices, const Vertex *from, const unsigned short *triangles, unsigned num, const LeafCores &cores, bool repeatU, bool repeatV)
{
	enum { MOST = 8192, TILES = 4 };
	for(unsigned i = 0; i + 2 < num; i += 3){
		const Vertex *const c[3] = { &from[triangles[i]], &from[triangles[i + 1]], &from[triangles[i + 2]] };
		float low[2], high[2];
		for(int k = 0; k < 2; k++){
			low[k] = fminf(c[0]->uv[k], fminf(c[1]->uv[k], c[2]->uv[k])); high[k] = fmaxf(c[0]->uv[k], fmaxf(c[1]->uv[k], c[2]->uv[k]));
			if(!(high[k] - low[k] < TILES)) return true;	// not a leaf
		}
		const float area = (c[1]->uv[0] - c[0]->uv[0]) * (c[2]->uv[1] - c[0]->uv[1]) - (c[2]->uv[0] - c[0]->uv[0]) * (c[1]->uv[1] - c[0]->uv[1]);
		if(!(fabsf(area) > 1.0f / 4096.0f)) continue;	// of the texture: one field of the grid at least
		const int tile[4] = { repeatU ? (int)floorf(low[0]) : 0, repeatV ? (int)floorf(low[1]) : 0, repeatU ? (int)floorf(high[0]) : 0, repeatV ? (int)floorf(high[1]) : 0 };
		for(int tv = tile[1]; tv <= tile[3]; tv++) for(int tu = tile[0]; tu <= tile[2]; tu++)
			for(int r = 0; r < cores.num; r++){
				const unsigned char *rect = cores.rects[r];
				const float side[4] = { tu + rect[0] * (1.0f / CORE_GRID), tv + rect[1] * (1.0f / CORE_GRID), tu + rect[2] * (1.0f / CORE_GRID), tv + rect[3] * (1.0f / CORE_GRID) };
				if(side[0] >= high[0] || side[2] <= low[0] || side[1] >= high[1] || side[3] <= low[1]) continue;
				CoreCorner shape[2][8] = { { { 0, 0, c[0]->uv[0], c[0]->uv[1] }, { 1, 0, c[1]->uv[0], c[1]->uv[1] }, { 0, 1, c[2]->uv[0], c[2]->uv[1] } } };
				int n = 3, now = 0;
				for(int s = 0; s < 4 && n; s++){	// one side after the other
					const CoreCorner *in = shape[now];
					CoreCorner *to = shape[now ^= 1];
					int m = 0;
					const auto inside = [&](const CoreCorner &p){ return s == 0 ? p.u - side[0] : s == 1 ? p.v - side[1] : s == 2 ? side[2] - p.u : side[3] - p.v; };
					for(int k = 0; k < n; k++){
						const CoreCorner &p = in[k], &q = in[k + 1 == n ? 0 : k + 1];
						const float dp = inside(p), dq = inside(q);
						if(dp >= 0.0f) to[m++] = p;
						if((dp >= 0.0f) != (dq >= 0.0f)){
							const float t = dp / (dp - dq);
							to[m++] = { p.a + (q.a - p.a) * t, p.b + (q.b - p.b) * t, p.u + (q.u - p.u) * t, p.v + (q.v - p.v) * t };
						}
					}
					n = m;
				}
				const CoreCorner *p = shape[now];
				float size = 0.0f;
				for(int k = 2; k < n; k++) size += (p[k - 1].u - p[0].u) * (p[k].v - p[0].v) - (p[k].u - p[0].u) * (p[k - 1].v - p[0].v);
				if(n < 3 || !(fabsf(size) > 2.0f / 4096.0f)) continue;	// twice the area: less than one field
				const unsigned first = vertices->size();
				if(first + n > MOST) return false;
				for(int k = 0; k < n; k++){
					Vertex v = *c[0];
					for(int j = 0; j < 3; j++) v.v.position[j] = (short)lrintf(c[0]->v.position[j] + (c[1]->v.position[j] - c[0]->v.position[j]) * p[k].a + (c[2]->v.position[j] - c[0]->v.position[j]) * p[k].b);
					for(int j = 0; j < 4; j++) v.v.colour[j] = (unsigned char)lrintf(c[0]->v.colour[j] + (c[1]->v.colour[j] - c[0]->v.colour[j]) * p[k].a + (c[2]->v.colour[j] - c[0]->v.colour[j]) * p[k].b);
					v.uv[0] = p[k].u; v.uv[1] = p[k].v;
					vertices->push_back(v);
				}
				for(int k = 2; k < n; k++){
					indices->push_back(first); indices->push_back(first + k - 1); indices->push_back(first + k);
				}
			}
	}
	return true;
}

}
