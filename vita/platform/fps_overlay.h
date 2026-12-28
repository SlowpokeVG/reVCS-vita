#pragma once

#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdarg>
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

// DrawCopy forces alpha to one. A single atlas holds six rows of coloured
// text and the solid swatches for panels, bars and graph grid lines.
enum Ink { Paper, Muted, Mint, Sky, Gold, Red, Night, Grid };
inline constexpr std::uint32_t palette[] = { // RGBA in memory
	0xfff9f6ef, 0xffc4aa90, 0xffc6f557, 0xffffc15b,
	0xff69caff, 0xff8080ff, 0xff21150d, 0xff453424
};
constexpr int width = 256, height = 128, cellWidth = 6, cellHeight = 9;
constexpr int dx = 12, dy = 18;
constexpr int column(int c) { return (c - 32) % 32 * cellWidth; }
constexpr int row(int c, Ink ink) { return (ink * 2 + (c - 32) / 32) * cellHeight; }

inline void makeAtlas(std::uint32_t *pixels)
{
	for(int i = 0; i < width * height; ++i) pixels[i] = palette[Night];
	for(int i = 0; i <= Grid; ++i) pixels[i * width + 220] = palette[i];
	for(int c = 33; c <= 95; ++c){
		const auto *glyph = vcs::vita::font5x7::glyph_for(c);
		if(!glyph) continue;
		for(int i = 0; i <= Red; ++i)
			for(int y = 0; y < 7; ++y)
				for(int x = 0; x < 5; ++x)
					if(glyph->rows[y] & (0x10 >> x))
						pixels[(row(c, Ink(i)) + y + 1) * width + column(c) + x + 1] = palette[i];
	}
}

struct Vertex { float x, y, u, v; };

struct Batch {
	static constexpr unsigned limit = 512;
	Vertex vertices[limit * 4];
	std::uint16_t indices[limit * 6];
	unsigned count = 0;

	void quad(int x, int y, int w, int h, float u, float v, float u1, float v1)
	{
		if(count >= limit || w <= 0 || h <= 0) return;
		const float l = x / 480.f - 1, r = (x+w) / 480.f - 1;
		const float t = 1 - y / 272.f, b = 1 - (y+h) / 272.f;
		auto *out = vertices + 4 * count;
		out[0] = {l,t,u,v};  out[1] = {r,t,u1,v};
		out[2] = {l,b,u,v1}; out[3] = {r,b,u1,v1};
		constexpr unsigned order[] = {0,1,2,2,1,3};
		for(unsigned j = 0; j < 6; ++j) indices[6*count+j] = 4*count + order[j];
		++count;
	}

	void rect(int x, int y, int w, int h, Ink ink)
	{
		const float u = 220.5f / width, v = (ink + 0.5f) / height;
		quad(x,y,w,h,u,v,u,v);
	}

	void text(int x, int y, Ink ink, const char *s)
	{
		for(; *s; ++s, x += dx){
			int c = *s;
			if(c >= 'a' && c <= 'z') c -= 32;
			if(c < 33 || c > 95) continue;
			const float u = float(column(c)) / width, v = float(row(c, ink)) / height;
			quad(x,y,dx,dy,u,v,u+float(cellWidth)/width,v+float(cellHeight)/height);
		}
	}

	void print(int x, int y, Ink ink, const char *fmt, ...) __attribute__((format(printf,5,6)))
	{
		char s[72];
		va_list args;
		va_start(args, fmt);
		vsnprintf(s, sizeof(s), fmt, args);
		va_end(args);
		text(x, y, ink, s);
	}
};
}
