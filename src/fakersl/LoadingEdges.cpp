// LoadingEdges.cpp : what stands beside the 4:3 pictures of loading on a wide screen. Nothing of it is the game's: a PNG per picture, drawn on.
// Looked for in VCS_EDGES, then beside the game (the Vita: ux0:data/reVCS/loading, then the package), as loadsc0.png. Two kinds:
//	EDGES_WIDTH x EDGES_HEIGHT: the left edge and the right one side by side, as vita/loading_edges.py makes them
//	the whole wide picture in any size of 16:9: its sides are taken. With alpha in the middle also what reaches over the 4:3 picture
// Not there: the sides stay black.
#include "rsllib.h"
#include "../rw/gfx.h"
#include "replay.h"
#include "../../vendor/librw/src/lodepng/lodepng.h"
#include <string>
#include <vector>

enum { WIDE = 960, EDGES_HEIGHT = 544, SIDE = 117, OVER = 30, EDGE = SIDE + OVER, EDGES_WIDTH = 2 * EDGE, HALF = 256, LINES = 1024 };	// HALF, LINES: textures are powers of two

static bool
ReadEdges(const std::string &file, std::vector<uint32> *out, bool *reach)	// 2 * HALF x LINES, each edge at the beginning of its half
{
	unsigned char *data = nil, *pixels = nil;
	size_t size = 0;
	unsigned w = 0, h = 0;
	if(lodepng_load_file(&data, &size, file.c_str()) != 0) return false;	// not there
	const unsigned error = lodepng_decode32(&pixels, &w, &h, data, size);
	free(data);
	if(error || w == 0 || h == 0 || (w == EDGES_WIDTH) != (h == EDGES_HEIGHT && w < WIDE)){
		fprintf(stderr, "loading: %s cannot be used: %s, %u x %u\n", file.c_str(), error ? lodepng_error_text(error) : "its size", w, h);
		free(pixels);
		return false;
	}
	const uint32 *from = (const uint32*)pixels;
	const bool whole = w != EDGES_WIDTH;
	const bool over = !whole || from[h / 2 * w + w / 2] >> 24 < 128;
	const float stepX = whole ? w / float(WIDE) : 1.0f, stepY = h / float(EDGES_HEIGHT);
	out->assign(2 * HALF * LINES, 0);
	*reach = false;
	for(int y = 0; y < EDGES_HEIGHT; y++) for(int x = 0; x < EDGES_WIDTH; x++){
		const int wide = whole && x >= EDGE ? x + WIDE - EDGES_WIDTH : x;
		const int into = x < EDGE ? x - SIDE : EDGE + OVER - 1 - x;	// >= 0: over the 4:3 picture
		if(into >= 0 && !over) continue;
		// The mean of what one pixel of ours covers. Colours count by their alpha
		const int x0 = wide * stepX, y0 = y * stepY, x1 = Max(x0 + 1, int((wide + 1) * stepX)), y1 = Max(y0 + 1, int((y + 1) * stepY));
		uint32 sum[4] = { 0, 0, 0, 0 }, n = 0;
		for(int v = y0; v < y1 && v < int(h); v++) for(int u = x0; u < x1 && u < int(w); u++, n++){
			const uint8 *p = (const uint8*)&from[v * w + u];
			for(int i = 0; i < 3; i++) sum[i] += p[i] * p[3];
			sum[3] += p[3];
		}
		if(n == 0 || sum[3] == 0) continue;
		uint8 *to = (uint8*)&(*out)[y * 2 * HALF + (x < EDGE ? x : x - EDGE + HALF)];
		for(int i = 0; i < 3; i++) to[i] = (sum[i] + sum[3] / 2) / sum[3];
		to[3] = (sum[3] * 128 / 255 + n / 2) / n;	// 128 is 1.0
		if(into >= 0 && to[3]) *reach = true;
	}
	// For the filter: one more pixel where the screen ends and where the picture begins (that is at 117.3), and behind it a colour without alpha
	for(int y = 0; y < EDGES_HEIGHT; y++){
		uint32 *left = &(*out)[y * 2 * HALF], *right = left + HALF;
		right[EDGE] = right[EDGE - 1];
		for(int i = 0; i < OVER; i++){
			uint32 &a = left[SIDE + i], &b = right[OVER - 1 - i];
			if(a >> 24 == 0) a = (left[SIDE + i - 1] & 0xFFFFFF) | (i == 0 ? left[SIDE - 1] & 0xFF000000 : 0);
			if(b >> 24 == 0) b = (right[OVER - i] & 0xFFFFFF) | (i == 0 ? right[OVER] & 0xFF000000 : 0);
		}
	}
	memcpy(&(*out)[EDGES_HEIGHT * 2 * HALF], &(*out)[(EDGES_HEIGHT - 1) * 2 * HALF], 2 * HALF * 4);
	free(pixels);
	return true;
}

// The raster that holds them, nil: there are none, as of "". parts: left, right as they lie on the screen, then left, right, bottom in the raster; from 0 to 1. reach: something of them lies over the 4:3 picture
RslRaster *
GetLoadingEdges(const char *name, float parts[2][5], bool *reach)
{
	static std::string now;
	static gfx::Texture *raster;
	static bool over;
	if(now != name){
		now = name;
		if(raster) LaterDestroyTexture(raster);
		raster = nil;
		std::vector<std::string> places;
		if(const char *own = getenv(GAME_ENV "EDGES")) places.push_back(own);
#ifdef __vita__
		places.push_back("ux0:data/reVCS/loading");
		places.push_back("app0:loading");
#else
		places.push_back("loading");
#endif
		std::vector<uint32> pixels;
		if(!now.empty()) for(const std::string &place : places){
			if(!ReadEdges(place + "/" + name + ".png", &pixels, &over)) continue;
			const uint32 *level = pixels.data();
			raster = gfx::CreateTexture(2 * HALF, LINES, 1, &level);
			break;
		}
	}
	if(reach) *reach = over;
	for(int i = 0; i < 2; i++){
		parts[i][0] = i ? 1.0f - EDGE / float(WIDE) : 0.0f;
		parts[i][1] = i ? 1.0f : EDGE / float(WIDE);
		parts[i][2] = i * 0.5f;
		parts[i][3] = i * 0.5f + EDGE / float(2 * HALF);
		parts[i][4] = EDGES_HEIGHT / float(LINES);
	}
	return raster;
}
