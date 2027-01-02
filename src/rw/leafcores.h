// leafcores.h : leaves are drawn with a test of the alpha, and the card has to work out all layers of a bush, those that are covered, too: it knows only after the program which pixels
// stay. But most of a leaf is solid. So its middle is drawn first, without a test, and the card leaves out what lies behind it. Then the leaves as always: the picture stays the same.
// Here: which rectangles of a texture are solid, and the parts of the triangles of a model that lie in them. No state, any thread. See tests/leaf_cores.cpp
// A palm has nothing of that: a few large leaves far from each other, half of the texture is empty and the program runs for that, too. So its triangles are cut to what there is to see:
// FindLeafFields, CutToLeaves. Which of the two a plant needs: MeasureLeaves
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

// From which alpha on (128: solid) a field of the grid counts for the three tests that leaves are drawn with. A hair less than the tests: the card mixes with a few bits
static const float LEAF_FIELD_ALPHA[LEAF_FIELDS] = { 1.0f, 62.0f, 118.0f };

// alpha: of LeafAlpha, it stays. In the largest level as in the next one: the smaller ones are only seen when a field is less than a pixel
// In pieces: a texture of 128 x 128 takes the game's thread of the console up to ten milliseconds
struct LeafFieldSearch {
	enum { G = CORE_GRID };
	std::vector<unsigned char> half;
	std::vector<unsigned short> line, rows;	// 4 is 1
	int k, y;

	void Begin(const unsigned char *alpha, unsigned width, unsigned height)
	{
		half.resize((width / 2) * (height / 2));
		for(unsigned y = 0; y < height / 2; y++) for(unsigned x = 0; x < width / 2; x++){
			const unsigned char *p = &alpha[(2 * y * width + 2 * x)];
			half[y * (width / 2) + x] = (p[0] + p[1] + p[width] + p[width + 1] + 3) >> 2;
		}
		rows.assign(G * G, 0);
		k = y = 0;
	}
	bool Step(const unsigned char *alpha, unsigned width, unsigned height, int lines);	// true: that was all
	void End(LeafFields *out) const;
};

inline bool
LeafFieldSearch::Step(const unsigned char *alpha, unsigned width, unsigned height, int lines)
{
	for(; k < 2; k++, y = 0){
		const unsigned char *level = k ? &half[0] : alpha;
		const int w = width >> k, h = height >> k;
		// Between four middles the card mixes in both directions: the largest value of a field lies in a middle or on a border. Looked at are the middles and half of the way between them
		line.assign(w, 0);
		for(; y <= 2 * h; y++){
			if(lines-- <= 0) return false;
			const unsigned char *p = &level[((y >> 1) & (h - 1)) * w], *q = y & 1 ? p : &level[(((y >> 1) + h - 1) & (h - 1)) * w];
			for(int x = 0; x < w; x++) line[x] = p[x] + q[x];
			// The rows of fields that touch this point. A pixel of several fields: all rows as far as the next point
			const int y0 = h < G ? (y - 1) * (G / (2 * h)) : (y * G - 1) / (2 * h) - (y == 0), y1 = h < G ? (y + 1) * (G / (2 * h)) - 1 : y * G / (2 * h);
			unsigned short most[G] = {};
			if(w >= G){
				const int n = w / G;
				for(int x = 0; x < G; x++){
					const unsigned short *l = &line[x * n];
					unsigned short m = l[0] + line[(x * n + w - 1) & (w - 1)];
					for(int i = 0; i < n; i++) if(2 * l[i] > m) m = 2 * l[i];
					if(l[n - 1] + line[(x * n + n) & (w - 1)] > m) m = l[n - 1] + line[(x * n + n) & (w - 1)];
					most[x] = m;
				}
			}else{
				const int n = G / w;	// fields of a texel
				for(int x = 0; x < G; x++){
					const unsigned short own = line[x / n], next = x % n < n / 2 ? line[(x / n + w - 1) & (w - 1)] : line[(x / n + 1) & (w - 1)];
					most[x] = 2 * own > own + next ? 2 * own : own + next;
				}
			}
			for(int i = y0 < 0 ? 0 : y0; i <= y1 && i < G; i++) for(int x = 0; x < G; x++) if(most[x] > rows[i * G + x]) rows[i * G + x] = most[x];
		}
	}
	return true;
}

inline void
LeafFieldSearch::End(LeafFields *out) const
{
	memset(out, 0, sizeof(*out));
	out->hash = 2166136261u;
	for(int f = 0; f < LEAF_FIELDS; f++) for(int y = 0; y < G; y++){
		unsigned long long bits = 0;
		for(int x = 0; x < G; x++) bits |= (unsigned long long)(rows[y * G + x] >= LEAF_FIELD_ALPHA[f] * 4.0f) << x;
		out->rows[f][y] = bits;
		out->hash = ((out->hash ^ (unsigned)bits) * 16777619u ^ (unsigned)(bits >> 32)) * 16777619u;
	}
}

inline void
FindLeafFields(LeafFields *out, const unsigned char *alpha, unsigned width, unsigned height)
{
	LeafFieldSearch search;
	search.Begin(alpha, width, height);
	while(!search.Step(alpha, width, height, 1 << 20)) {}
	search.End(out);
}

inline int LeafFloor(float x) { const int i = (int)x; return i - ((float)i > x); }	// without a call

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
			low[k] = high[k] = c[0]->uv[k];
			for(int j = 1; j < 3; j++){
				if(c[j]->uv[k] < low[k]) low[k] = c[j]->uv[k];
				if(c[j]->uv[k] > high[k]) high[k] = c[j]->uv[k];
			}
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
					for(int j = 0; j < 3; j++) v.v.position[j] = (short)LeafFloor(c[0]->v.position[j] + (c[1]->v.position[j] - c[0]->v.position[j]) * p[k].a + (c[2]->v.position[j] - c[0]->v.position[j]) * p[k].b + 0.5f);
					for(int j = 0; j < 4; j++) v.v.colour[j] = (unsigned char)LeafFloor(c[0]->v.colour[j] + (c[1]->v.colour[j] - c[0]->v.colour[j]) * p[k].a + (c[2]->v.colour[j] - c[0]->v.colour[j]) * p[k].b + 0.5f);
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

// scale: of the three axes of the model, squares. layers: how many leaves lie behind each other, the mean of all directions. flat: 1.0 is a wall, 0.5 two walls that stand on each other. area: of all triangles
struct LeafShape { float layers, flat, area; };

template<typename Vertex> LeafShape
MeasureLeaves(const Vertex *from, const unsigned short *triangles, unsigned num, const float *scale)
{
	float low[3] = { 1e9f, 1e9f, 1e9f }, high[3] = { -1e9f, -1e9f, -1e9f }, all = 0.0f, m[6] = {};
	const float size[3] = { sqrtf(scale[0]), sqrtf(scale[1]), sqrtf(scale[2]) };
	for(unsigned i = 0; i + 2 < num; i += 3){
		float p[3][3], n[3];
		for(int c = 0; c < 3; c++) for(int k = 0; k < 3; k++){
			p[c][k] = from[triangles[i + c]].v.position[k] * (size[k] / 32768.0f);
			low[k] = fminf(low[k], p[c][k]); high[k] = fmaxf(high[k], p[c][k]);
		}
		for(int k = 0; k < 3; k++){
			const int a = (k + 1) % 3, b = (k + 2) % 3;
			n[k] = (p[1][a] - p[0][a]) * (p[2][b] - p[0][b]) - (p[1][b] - p[0][b]) * (p[2][a] - p[0][a]);
		}
		const float area = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
		if(!(area > 0.0f)) continue;
		all += area;
		const float f = 1.0f / area;
		m[0] += n[0] * n[0] * f; m[1] += n[1] * n[1] * f; m[2] += n[2] * n[2] * f; m[3] += n[0] * n[1] * f; m[4] += n[1] * n[2] * f; m[5] += n[2] * n[0] * f;
	}
	const float x = high[0] - low[0], y = high[1] - low[1], z = high[2] - low[2], sides = x * y + y * z + z * x;
	const LeafShape shape = { sides > 0.0f ? all * 0.5f / sides : 0.0f,
		all > 0.0f ? (m[0] * m[0] + m[1] * m[1] + m[2] * m[2] + 2.0f * (m[3] * m[3] + m[4] * m[4] + m[5] * m[5])) / (all * all) : 1.0f, all * 0.5f };
	return shape;
}

// The same triangles without what is empty in them: each keeps its corners or becomes a polygon with up to eleven. rows: of LeafFields, those that count for the test. Adds to the vertices
// and indices. Several calls with a part of the triangles each give the same. places: for each vertex of the model where it lies in `vertices`, -1: not yet. left: adds the area that stays and the one of before. false: too many
template<typename Vertex> bool
CutToLeaves(std::vector<Vertex> *vertices, std::vector<unsigned short> *indices, std::vector<int> *places, float *left, const Vertex *from, const unsigned short *triangles, unsigned num, const float *scale,
	const unsigned long long *rows, bool repeatU, bool repeatV)
{
	enum { MOST = 8192, TILES = 4, G = CORE_GRID, LOG_G = 6, MOST_LINES = TILES * G / 4 + 4 };
	unsigned long long small[G];
	const unsigned long long *const tall[3] = { rows, small, small + G / 2 };
	for(int log = 1, to = 0; log < 3; log++) for(int y = 0; y < G >> log; y++) small[to++] = tall[log - 1][2 * y] | tall[log - 1][2 * y + 1];
	static const signed char WAYS[8][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { -1, -1 }, { 1, -1 }, { -1, 1 } };
	for(unsigned i = 0; i + 2 < num; i += 3){
		const Vertex *const c[3] = { &from[triangles[i]], &from[triangles[i + 1]], &from[triangles[i + 2]] };
		float low[2], high[2], e[2][3];
		bool whole = false;
		for(int k = 0; k < 2; k++){
			low[k] = high[k] = c[0]->uv[k];
			for(int j = 1; j < 3; j++){
				if(c[j]->uv[k] < low[k]) low[k] = c[j]->uv[k];
				if(c[j]->uv[k] > high[k]) high[k] = c[j]->uv[k];
			}
			if(!(high[k] - low[k] < TILES) || (!(k ? repeatV : repeatU) && (low[k] < 0.0f || high[k] > 1.0f))) whole = true;
		}
		for(int k = 0; k < 3; k++){
			e[0][k] = (c[1]->v.position[k] - c[0]->v.position[k]) * (1.0f / 32768.0f); e[1][k] = (c[2]->v.position[k] - c[0]->v.position[k]) * (1.0f / 32768.0f);
		}
		float world = 0.0f;
		for(int k = 0; k < 3; k++){
			const int a = (k + 1) % 3, b = (k + 2) % 3;
			const float n = e[0][a] * e[1][b] - e[0][b] * e[1][a];
			world += n * n * scale[a] * scale[b];
		}
		world = sqrtf(world);
		const float area = (c[1]->uv[0] - c[0]->uv[0]) * (c[2]->uv[1] - c[0]->uv[1]) - (c[2]->uv[0] - c[0]->uv[0]) * (c[1]->uv[1] - c[0]->uv[1]);
		whole = whole || !(fabsf(area) > 1.0f / 65536.0f);
		left[1] += world;
		CoreCorner shape[2][12] = { { { 0, 0, c[0]->uv[0], c[0]->uv[1] }, { 1, 0, c[1]->uv[0], c[1]->uv[1] }, { 0, 1, c[2]->uv[0], c[2]->uv[1] } } };
		int n = 3, now = 0;
		if(!whole){
			// How far the fields with something in them that touch the triangle reach in each of the eight directions. In a row of the grid only the first and the last one count. With
			// more than one tile below each other two or four rows are taken at once: what is in one of them is in all
			enum { NONE = -1000000 };
			int reach[8] = { NONE, NONE, NONE, NONE, NONE, NONE, NONE, NONE }, log = 0;
			while(log < 2 && (high[1] - low[1]) * (G >> log) > G + 1.0f) log++;
			const int top = LeafFloor(low[1] * (G >> log)), lines = LeafFloor(high[1] * (G >> log)) - top + 1;	// at most G + 3
			float begin[MOST_LINES], finish[MOST_LINES];
			for(int y = 0; y < lines; y++) begin[y] = 1e9f, finish[y] = -1e9f;
			for(int k = 0; k < 3; k++){
				const float *p = c[k]->uv, *q = c[k == 2 ? 0 : k + 1]->uv;
				if(p[1] > q[1]){ const float *t = p; p = q; q = t; }
				const float v = p[1] * (G >> log) - top, end = q[1] * (G >> log) - top, last = q[0] * G;
				int y = LeafFloor(v);
				const int bottom = LeafFloor(end);
				const float slope = y < bottom ? (q[0] - p[0]) * G / (end - v) : 0.0f, zero = p[0] * G - v * slope;
				for(float u = p[0] * G; ; y++){
					const float next = y < bottom ? zero + (y + 1) * slope : last, less = u < next ? u : next, more = u < next ? next : u;
					if(less < begin[y]) begin[y] = less;
					if(more > finish[y]) finish[y] = more;
					if(y >= bottom) break;
					u = next;
				}
			}
			for(int y = 0; y < lines; y++){
				const unsigned long long row = tall[log][(top + y) & ((G >> log) - 1)];
				if(row == 0 || begin[y] > finish[y]) continue;
				const int x0 = LeafFloor(begin[y] - 0.01f), x1 = LeafFloor(finish[y] + 0.01f);
				int first = NONE, end = NONE;	// end: not included
				for(int t = x0 >> LOG_G; t <= x1 >> LOG_G; t++){
					unsigned long long bits = row;
					if(t == x0 >> LOG_G) bits &= ~0ull << (x0 & (G - 1));
					if(t == x1 >> LOG_G) bits &= ~0ull >> (G - 1 - (x1 & (G - 1)));
					if(bits == 0) continue;
					if(first == NONE) first = t * G + __builtin_ctzll(bits);
					end = t * G + G - __builtin_clzll(bits);
				}
				if(first == NONE) continue;
				const int v0 = (top + y) * (1 << log), v1 = v0 + (1 << log);
				const int to[8] = { end, -first, v1, -v0, end + v1, -(first + v0), end - v0, v1 - first };
				for(int k = 0; k < 8; k++) if(to[k] > reach[k]) reach[k] = to[k];
			}
			if(reach[0] == NONE) continue;	// nothing of it can be seen
			float size = fabsf(area);
			for(int s = 0; s < 8 && n; s++){	// one side after the other, if it takes away something
				const float a = WAYS[s][0], b = WAYS[s][1], most = (reach[s] + 0.05f) * (1.0f / G);
				const CoreCorner *in = shape[now];
				CoreCorner *to = shape[now ^ 1];
				float d[13];
				int m = 0;
				bool outside = false;
				for(int k = 0; k < n; k++) d[k] = most - (in[k].u * a + in[k].v * b), outside = outside || d[k] < 0.0f;
				if(!outside) continue;
				d[n] = d[0];
				for(int k = 0; k < n; k++){
					const CoreCorner &p = in[k], &q = in[k + 1 == n ? 0 : k + 1];
					const float dp = d[k], dq = d[k + 1];
					if(dp >= 0.0f) to[m++] = p;
					if((dp >= 0.0f) != (dq >= 0.0f)){
						const float t = dp / (dp - dq);
						to[m++] = { p.a + (q.a - p.a) * t, p.b + (q.b - p.b) * t, p.u + (q.u - p.u) * t, p.v + (q.v - p.v) * t };
					}
				}
				float stays = 0.0f;
				for(int k = 2; k < m; k++) stays += (to[k - 1].u - to[0].u) * (to[k].v - to[0].v) - (to[k].u - to[0].u) * (to[k - 1].v - to[0].v);
				stays = fabsf(stays);
				if(stays > size - 0.04f * fabsf(area)) continue;	// not worth a corner
				size = stays; n = m; now ^= 1;
			}
			if(n < 3) continue;
			left[0] += world * size / fabsf(area);
		}else
			left[0] += world;
		if(vertices->size() + n > MOST) return false;
		int at[12];
		const CoreCorner *p = shape[now];
		for(int k = 0; k < n; k++){
			const int corner = p[k].a == 0.0f && p[k].b == 0.0f ? 0 : p[k].a == 1.0f && p[k].b == 0.0f ? 1 : p[k].a == 0.0f && p[k].b == 1.0f ? 2 : -1;
			int *place = corner < 0 ? nullptr : &(*places)[triangles[i + corner]];
			if(place && *place >= 0){ at[k] = *place; continue; }
			at[k] = vertices->size();
			if(place){
				*place = at[k];
				vertices->push_back(*c[corner]);
				continue;
			}
			Vertex v = *c[0];
			for(int j = 0; j < 3; j++) v.v.position[j] = (short)LeafFloor(c[0]->v.position[j] + (c[1]->v.position[j] - c[0]->v.position[j]) * p[k].a + (c[2]->v.position[j] - c[0]->v.position[j]) * p[k].b + 0.5f);
			for(int j = 0; j < 4; j++) v.v.colour[j] = (unsigned char)LeafFloor(c[0]->v.colour[j] + (c[1]->v.colour[j] - c[0]->v.colour[j]) * p[k].a + (c[2]->v.colour[j] - c[0]->v.colour[j]) * p[k].b + 0.5f);
			v.uv[0] = p[k].u; v.uv[1] = p[k].v;
			vertices->push_back(v);
		}
		for(int k = 2; k < n; k++){
			indices->push_back(at[0]); indices->push_back(at[k - 1]); indices->push_back(at[k]);
		}
	}
	return true;
}

}
