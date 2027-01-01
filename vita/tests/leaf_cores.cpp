// The solid middles of leaves (src/rw/leafcores.h): wherever one of them is drawn, the leaf itself would have been drawn, too, in all levels of the texture that are looked at. And what is
// cut out of a triangle lies in the triangle, with its texture, colour and place.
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
}
