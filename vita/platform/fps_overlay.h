#pragma once

#include <cstdint>
#include <cstring>
#include "font5x7.hpp"

namespace revcs::fps {

// Count displayed pictures over the last second, including interpolated frames.
class Counter {
	static constexpr unsigned capacity = 128;
	std::uint64_t stamps[capacity]{};
	unsigned next = 0, count = 0;
public:
	unsigned present(std::uint64_t now) {
		while(count && now - stamps[(next + capacity - count) % capacity] >= 1000000)
			--count;
		stamps[next] = now;
		next = (next + 1) % capacity;
		if(count < capacity) ++count;
		return count;
	}
};

// Same 2x, white-on-black cells as the main Vita overlay. Only store one row.
inline constexpr char characters[] = " FPS0123456789TDWM.EROKAIYN";
constexpr int width = 256, height = 16, cellWidth = 6, cellHeight = 9, scale = 2;
static_assert((sizeof(characters) - 1) * cellWidth <= width);

inline void makeAtlas(std::uint32_t *pixels)
{
	for(int i = 0; i < width * height; ++i) pixels[i] = 0xff000000;
	for(int i = 0; characters[i]; ++i){
		const auto *glyph = vcs::vita::font5x7::glyph_for(characters[i]);
		if(!glyph) continue;
		for(int y = 0; y < 7; ++y)
			for(int x = 0; x < 5; ++x)
				if(glyph->rows[y] & (0x10 >> x))
					pixels[(y + 1) * width + i * cellWidth + x + 1] = 0xffffffff;
	}
}

struct Vertex { float x, y, u, v; };

inline void quad(Vertex *out, char c, int column, int screenWidth, int screenHeight)
{
	const char *p = std::strchr(characters, c);
	const float u = float((p ? p - characters : 0) * cellWidth) / width;
	const float u1 = u + float(cellWidth) / width, v1 = float(cellHeight) / height;
	const float x = -1 + 2.0f * (8 + column * scale * cellWidth) / screenWidth;
	const float y = 1 - 2.0f * 8 / screenHeight;
	const float x1 = x + 2.0f * scale * cellWidth / screenWidth;
	const float y1 = y - 2.0f * scale * cellHeight / screenHeight;
	out[0] = {x, y, u, 0};    out[1] = {x1, y, u1, 0};
	out[2] = {x, y1, u, v1};  out[3] = {x1, y1, u1, v1};
}

}
