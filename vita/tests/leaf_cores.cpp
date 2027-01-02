// The solid middles of leaves (src/rw/leafcores.h): wherever one of them is drawn, the leaf itself would have been drawn, too, in all levels of the texture that are looked at. And what is
// cut out of a triangle lies in the triangle, with its texture, colour and place. And palms, whose triangles are cut to what is not empty: nothing that is seen is missing.
#undef NDEBUG
#include "../../src/rw/leafcores.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <random>

using namespace gfx;
typedef std::vector<float> Level;

static std::mt19937 gRandom(37);
static float Any(float a, float b) { return std::uniform_real_distribution<float>(a, b)(gRandom); }
static int Whole(int a, int b) { return std::uniform_int_distribution<int>(a, b)(gRandom); }

// Spots of leaves, soft or hard edges, holes; repeats
static std::vector<unsigned>
MakePicture(int w, int h)
{
	std::vector<float> a(w * h, 0.0f);
	const int spots = Whole(3, 60);
	for(int s = 0; s < spots; s++){
		const float x = Any(0, w), y = Any(0, h), rx = Any(1.5f, w / 5.0f), ry = Any(1.5f, h / 5.0f), edge = Whole(0, 1) ? 30.0f : Any(1.0f, 6.0f);
		const bool hole = Whole(0, 3) == 0;
		for(int j = 0; j < h; j++) for(int i = 0; i < w; i++){
			const float dx = fabsf(remainderf(i + 0.5f - x, w)) / rx, dy = fabsf(remainderf(j + 0.5f - y, h)) / ry;
			const float in = fminf(fmaxf((1.0f - sqrtf(dx * dx + dy * dy)) * edge + 0.5f, 0.0f), 1.0f);
			float &p = a[j * w + i];
			p = hole ? fminf(p, 1.0f - in) : fmaxf(p, in);
		}
	}
	std::vector<unsigned> pixels(w * h);
	for(int i = 0; i < w * h; i++) pixels[i] = (unsigned)lrintf(a[i] * 128.0f) << 24 | (gRandom() & 0xFFFFFF);
	return pixels;
}

static float
Filtered(const Level &l, int w, int h, float u, float v, bool repeat)
{
	const float x = u * w - 0.5f, y = v * h - 0.5f;
	const int i = (int)floorf(x), j = (int)floorf(y);
	const float s = x - i, t = y - j;
	const auto at = [&](int a, int b){
		if(repeat) a &= w - 1, b &= h - 1;
		else{ a = a < 0 ? 0 : a >= w ? w - 1 : a; b = b < 0 ? 0 : b >= h ? h - 1 : b; }
		return l[b * w + a];
	};
	return (at(i, j) * (1 - s) + at(i + 1, j) * s) * (1 - t) + (at(i, j + 1) * (1 - s) + at(i + 1, j + 1) * s) * t;
}

// Palms: their triangles without what is empty in them. Wherever the whole triangle would draw a pixel the cut one has it, too, with the same texture
static void
TestCut(int rounds)
{
	int triangles = 0, corners = 0, seen = 0;
	double before = 0, after = 0, fields = 0;
	for(int round = 0; round < rounds; round++){
		const int w = 32 << Whole(0, 2), h = 32 << Whole(0, 2);
		const std::vector<unsigned> pixels = MakePicture(w, h);
		std::vector<unsigned char> alpha(w * h);
		for(int i = 0; i < w * h; i++) alpha[i] = pixels[i] >> 24;
		LeafFields f;
		memset(&f, 0xAA, sizeof(f));
		FindLeafFields(&f, &alpha[0], w, h);
		{	// in pieces it is the same
			LeafFieldSearch search;
			LeafFields g;
			search.Begin(&alpha[0], w, h);
			int steps = 1;
			while(!search.Step(&alpha[0], w, h, Whole(1, 200))) steps++;
			search.End(&g);
			assert(!memcmp(&f, &g, sizeof(f)) && steps <= 3 * h + 3);
			std::vector<PlainVertex> many(Whole(3, 60)), whole, pieces;
			for(PlainVertex &p : many){
				for(int k = 0; k < 4; k++) p.v.position[k] = Whole(-32767, 32767), p.v.colour[k] = Whole(0, 255);
				p.uv[0] = Any(-1, 2); p.uv[1] = Any(-1, 2);
			}
			std::vector<unsigned short> all(3 * Whole(1, 150)), a, b;
			for(unsigned short &i : all) i = Whole(0, many.size() - 1);
			std::vector<int> p(many.size(), -1), q = p;
			const float size[3] = { 1.0f, 4.0f, 9.0f };
			float left[2] = {}, right[2] = {};
			const bool fits = CutToLeaves(&whole, &a, &p, left, &many[0], &all[0], all.size(), size, f.rows[HALF_LEAF], true, true);
			bool fit = true;
			for(size_t i = 0; i < all.size() && fit; ){
				const size_t n = std::min(all.size() - i, size_t(3 * Whole(1, 60)));
				fit = CutToLeaves(&pieces, &b, &q, right, &many[0], &all[i], n, size, f.rows[HALF_LEAF], true, true);
				i += n;
			}
			assert(fits == fit && (!fits || (a == b && p == q && whole.size() == pieces.size() && left[0] == right[0] && left[1] == right[1])));
			if(fits) for(size_t i = 0; i < whole.size(); i++) assert(!memcmp(&whole[i], &pieces[i], sizeof(PlainVertex)));
		}
		Level levels[2] = { Level(alpha.begin(), alpha.end()), Level(w * h / 4) };
		for(int j = 0; j < h / 2; j++) for(int i = 0; i < w / 2; i++)
			levels[1][j * (w / 2) + i] = (levels[0][2 * j * w + 2 * i] + levels[0][2 * j * w + 2 * i + 1] + levels[0][(2 * j + 1) * w + 2 * i] + levels[0][(2 * j + 1) * w + 2 * i + 1]) / 4;
		const bool repeat = Whole(0, 1);
		for(int n = 0; n < 3000; n++){	// no pixel above a limit in a field without its bit
			const float u = Any(0, 1), v = Any(0, 1), a = fmaxf(Filtered(levels[0], w, h, u, v, repeat), Filtered(levels[1], w / 2, h / 2, u, v, repeat));
			for(int k = 0; k < LEAF_FIELDS; k++)
				assert(a < LEAF_FIELD_ALPHA[k] + 0.3f || f.rows[k][(int)(v * CORE_GRID)] >> (int)(u * CORE_GRID) & 1);
		}
		for(int y = 0; y < CORE_GRID; y++){
			fields += __builtin_popcountll(f.rows[HALF_LEAF][y]) / double(CORE_GRID * CORE_GRID) / rounds;
			assert(!(f.rows[SOLID_LEAF][y] & ~f.rows[HALF_LEAF][y]) && !(f.rows[HALF_LEAF][y] & ~f.rows[SOME_LEAF][y]));
		}
		std::vector<PlainVertex> from(4), to;
		std::vector<unsigned short> indices;
		std::vector<int> places(4, -1);
		const unsigned short two[6] = { 0, 1, 2, 2, 1, 3 };
		const float scale[3] = { 1.0f, 4.0f, 9.0f };
		for(PlainVertex &p : from){
			for(int k = 0; k < 4; k++) p.v.position[k] = Whole(-32767, 32767), p.v.colour[k] = Whole(0, 255);
			p.uv[0] = repeat ? Any(-1.2f, 1.7f) : Any(-0.02f, 1); p.uv[1] = repeat ? Any(-1.2f, 1.7f) : Any(0, 1.02f);
		}
		const int test = Whole(0, LEAF_FIELDS - 1);
		float left[2] = {};
		assert(CutToLeaves(&to, &indices, &places, left, &from[0], two, 6, scale, f.rows[test], repeat, repeat));
		assert(indices.size() % 3 == 0 && left[0] <= left[1] * 1.0001f && to.size() <= 22);
		before += left[1]; after += left[0]; triangles += indices.size() / 3; corners += to.size();
		// Which of the two a cut triangle comes from, and that it lies in it: by its colours and places, which are mixed in the same way as s, t
		for(int t = 0; t < 2; t++){
			const PlainVertex &a = from[two[t * 3]], &b = from[two[t * 3 + 1]], &c = from[two[t * 3 + 2]];
			const float area = (b.uv[0] - a.uv[0]) * (c.uv[1] - a.uv[1]) - (c.uv[0] - a.uv[0]) * (b.uv[1] - a.uv[1]);
			if(fabsf(area) < 0.01f) continue;
			const auto where = [&](const float *uv, float *x, float *y){
				*x = ((uv[0] - a.uv[0]) * (c.uv[1] - a.uv[1]) - (c.uv[0] - a.uv[0]) * (uv[1] - a.uv[1])) / area;
				*y = ((b.uv[0] - a.uv[0]) * (uv[1] - a.uv[1]) - (uv[0] - a.uv[0]) * (b.uv[1] - a.uv[1])) / area;
			};
			std::vector<size_t> own;	// of its parts
			for(size_t i = 0; i < indices.size(); i += 3){
				bool in = true;
				for(int k = 0; k < 3 && in; k++){
					const PlainVertex &p = to[indices[i + k]];
					float x, y;
					where(p.uv, &x, &y);
					in = x > -1e-3f && y > -1e-3f && x + y < 1.001f;
					for(int j = 0; j < 3 && in; j++) in = fabsf(a.v.position[j] + (b.v.position[j] - a.v.position[j]) * x + (c.v.position[j] - a.v.position[j]) * y - p.v.position[j]) < 40.0f;
					for(int j = 0; j < 4 && in; j++) in = fabsf(a.v.colour[j] + (b.v.colour[j] - a.v.colour[j]) * x + (c.v.colour[j] - a.v.colour[j]) * y - p.v.colour[j]) < 1.5f;
				}
				if(!in) continue;
				own.push_back(i);
				const float *p = to[indices[i]].uv, *q = to[indices[i + 1]].uv, *r = to[indices[i + 2]].uv;
				assert(((q[0] - p[0]) * (r[1] - p[1]) - (r[0] - p[0]) * (q[1] - p[1])) * area >= -1e-6f);	// it turns as before
			}
			for(int n = 0; n < 2000; n++){
				float x = Any(0, 1), y = Any(0, 1);
				if(x + y > 1.0f) x = 1.0f - x, y = 1.0f - y;
				const float uv[2] = { a.uv[0] + (b.uv[0] - a.uv[0]) * x + (c.uv[0] - a.uv[0]) * y, a.uv[1] + (b.uv[1] - a.uv[1]) * x + (c.uv[1] - a.uv[1]) * y };
				if(fmaxf(Filtered(levels[0], w, h, uv[0], uv[1], repeat), Filtered(levels[1], w / 2, h / 2, uv[0], uv[1], repeat)) < LEAF_FIELD_ALPHA[test] + 0.3f) continue;
				seen++;
				bool there = false;
				for(size_t i : own){
					const float *p = to[indices[i]].uv, *q = to[indices[i + 1]].uv, *r = to[indices[i + 2]].uv, turn = area < 0.0f ? -1.0f : 1.0f;
					const auto side = [&](const float *l, const float *m){ return ((m[0] - l[0]) * (uv[1] - l[1]) - (uv[0] - l[0]) * (m[1] - l[1])) * turn > -1e-5f; };
					there = there || (side(p, q) && side(q, r) && side(r, p));
				}
				assert(there);
			}
		}
	}
	assert(seen > rounds * 100 && after < before * 0.95);
	printf("cut leaves: %d pictures, %.2f of them not empty; %d triangles became %d with %d corners, %.2f of the area; %d points that are seen are all there\n", rounds, fields, rounds * 2, triangles, corners,
		after / before, seen);

	// A wall is flat, two that stand on each other are not; six in a row lie behind each other
	PlainVertex v[4] = {}, x[4] = {};
	const short wall[4][3] = { { -32767, 0, -32767 }, { 32767, 0, -32767 }, { -32767, 0, 32767 }, { 32767, 0, 32767 } };
	for(int i = 0; i < 4; i++) for(int k = 0; k < 3; k++) v[i].v.position[k] = wall[i][k], x[i].v.position[k] = wall[i][(k + 1) % 3];
	std::vector<PlainVertex> cross(v, v + 4);
	cross.insert(cross.end(), x, x + 4);
	const unsigned short both[12] = { 0, 1, 2, 2, 1, 3, 4, 5, 6, 6, 5, 7 };
	const float scale[3] = { 1.0f, 1.0f, 1.0f };
	LeafShape shape = MeasureLeaves(&cross[0], both, 6, scale);
	assert(shape.flat > 0.999f && fabsf(shape.area - 4.0f) < 0.01f);
	shape = MeasureLeaves(&cross[0], both, 12, scale);
	assert(fabsf(shape.flat - 0.5f) < 0.001f && fabsf(shape.area - 8.0f) < 0.01f && shape.layers < 1.0f);
}

int
main(int argc, char **argv)
{
	const int rounds = argc > 1 ? atoi(argv[1]) : 400;
	int found = 0, points = 0, cuts = 0;
	double covered = 0, stays = 0;
	float lowest = 128.0f;
	for(int round = 0; round < rounds; round++){
		const int w = 32 << Whole(0, 2), h = 32 << Whole(0, 2);
		const std::vector<unsigned> pixels = MakePicture(w, h);
		LeafCores cores;
		memset(&cores, 0xAA, sizeof(cores));
		FindLeafCores(&cores, &pixels[0], w, h, 68);
		assert(cores.num <= MAX_CORES);
		if(cores.num == 0) continue;
		found++;
		std::vector<Level> levels(1, Level(w * h));
		for(int i = 0; i < w * h; i++){ levels[0][i] = pixels[i] >> 24; stays += (levels[0][i] >= 63.75f) / (double)(w * h); }
		for(int k = 1; k < 4; k++){
			const int a = w >> k, b = h >> k;
			Level l(a * b);
			for(int j = 0; j < b; j++) for(int i = 0; i < a; i++){
				const Level &p = levels[k - 1];
				l[j * a + i] = (p[2 * j * 2 * a + 2 * i] + p[2 * j * 2 * a + 2 * i + 1] + p[(2 * j + 1) * 2 * a + 2 * i] + p[(2 * j + 1) * 2 * a + 2 * i + 1]) / 4;
			}
			levels.push_back(l);
		}
		static bool seen[CORE_GRID][CORE_GRID];
		memset(seen, 0, sizeof(seen));
		for(int r = 0; r < cores.num; r++){
			const unsigned char *c = cores.rects[r];
			assert(c[0] < c[2] && c[1] < c[3] && c[2] <= CORE_GRID && c[3] <= CORE_GRID);
			for(int y = c[1]; y < c[3]; y++) for(int x = c[0]; x < c[2]; x++) covered += !seen[y][x] / double(CORE_GRID * CORE_GRID), seen[y][x] = true;
			for(int n = 0; n < 200; n++, points++){	// anywhere in it, between any two levels
				const float u = Any(c[0], c[2]) / CORE_GRID, v = Any(c[1], c[3]) / CORE_GRID;
				const bool repeat = Whole(0, 1);
				for(int k = 0; k < 4; k++){
					const float a = Filtered(levels[k], w >> k, h >> k, u, v, repeat);
					lowest = fminf(lowest, a);
					assert(a >= 65.0f);	// they stay from 63.75 on
				}
			}
		}
		// Triangles
		std::vector<PlainVertex> from(3), to;
		std::vector<unsigned short> indices;
		const unsigned short corners[3] = { 0, 1, 2 };
		const bool repeat = Whole(0, 1);
		for(PlainVertex &p : from){
			for(int k = 0; k < 4; k++) p.v.position[k] = Whole(-32767, 32767), p.v.colour[k] = Whole(0, 255);
			p.uv[0] = repeat ? Any(-1.2f, 1.7f) : Any(0, 1); p.uv[1] = repeat ? Any(-1.2f, 1.7f) : Any(0, 1);
		}
		assert(CutLeafCores(&to, &indices, &from[0], corners, 3, cores, repeat, repeat));
		const float *a = from[0].uv, *b = from[1].uv, *c = from[2].uv, area = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]);
		if(fabsf(area) < 0.01f) continue;
		for(const PlainVertex &p : to){
			cuts++;
			const float s = ((p.uv[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (p.uv[1] - a[1])) / area, t = ((b[0] - a[0]) * (p.uv[1] - a[1]) - (p.uv[0] - a[0]) * (b[1] - a[1])) / area;
			assert(s > -1e-3f && t > -1e-3f && s + t < 1.001f);
			for(int k = 0; k < 3; k++) assert(fabsf(from[0].v.position[k] + (from[1].v.position[k] - from[0].v.position[k]) * s + (from[2].v.position[k] - from[0].v.position[k]) * t - p.v.position[k]) < 70.0f);	// of 65535
			for(int k = 0; k < 4; k++) assert(fabsf(from[0].v.colour[k] + (from[1].v.colour[k] - from[0].v.colour[k]) * s + (from[2].v.colour[k] - from[0].v.colour[k]) * t - p.v.colour[k]) < 1.0f);
		}
		double cut = 0, whole = 0;
		assert(indices.size() % 3 == 0);
		for(size_t i = 0; i < indices.size(); i += 3){	// all of them turn as the triangle does, and each lies in a rectangle
			const float *p = to[indices[i]].uv, *q = to[indices[i + 1]].uv, *r = to[indices[i + 2]].uv;
			const float one = (q[0] - p[0]) * (r[1] - p[1]) - (r[0] - p[0]) * (q[1] - p[1]);
			assert(one * area >= -1e-6f);
			cut += fabsf(one);
			const float u = (p[0] + q[0] + r[0]) / 3, v = (p[1] + q[1] + r[1]) / 3, fu = (repeat ? u - floorf(u) : u) * CORE_GRID, fv = (repeat ? v - floorf(v) : v) * CORE_GRID;
			bool in = false;
			for(int k = 0; k < cores.num; k++) in |= fu > cores.rects[k][0] - 0.01f && fu < cores.rects[k][2] + 0.01f && fv > cores.rects[k][1] - 0.01f && fv < cores.rects[k][3] + 0.01f;
			assert(in);
		}
		// None is missing: the same area by counting points
		if(!repeat) continue;
		int hits = 0;
		enum { N = 300 };
		for(int j = 0; j < N; j++) for(int i = 0; i < N; i++){
			const float s = (i + 0.5f) / N, t = (j + 0.5f) / N;
			if(s + t > 1.0f) continue;
			float u = a[0] + (b[0] - a[0]) * s + (c[0] - a[0]) * t, v = a[1] + (b[1] - a[1]) * s + (c[1] - a[1]) * t;
			u = (u - floorf(u)) * CORE_GRID; v = (v - floorf(v)) * CORE_GRID;
			for(int k = 0; k < cores.num; k++) hits += u >= cores.rects[k][0] && u < cores.rects[k][2] && v >= cores.rects[k][1] && v < cores.rects[k][3];
		}
		whole = hits * 2.0 / (N * N) * fabsf(area);
		if(fabsf(area) > 0.2f) assert(fabs(cut - whole) < 0.02 * fabsf(area) + 0.03);
	}
	assert(found > rounds / 3);
	printf("leaf cores: %d pictures, %d with solid middles: %.2f of the texture, %.2f of it stays; the smallest alpha in them %.1f at %d points; %d corners cut\n", rounds, found, covered / found, stays / found, lowest, points, cuts);
	TestCut(rounds);
}
