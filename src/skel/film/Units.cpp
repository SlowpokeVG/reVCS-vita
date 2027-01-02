// What both kinds of video share: the cutting into units, and the colours
#include <stdlib.h>
#include <string.h>
#include "film.h"

namespace film {

Units::~Units() { free(m_data); }

bool
Units::Add(Decoder *decoder, const Byte *data, int size)
{
	if(m_size + size + UNIT_ROOM > m_room){
		const int room = (m_size + size + UNIT_ROOM) * 3 / 2;
		Byte *p = (Byte*)realloc(m_data, room);
		if(p == 0) return false;
		m_data = p;
		m_room = room;
	}
	memcpy(m_data + m_size, data, size);
	m_size += size;
	int begin = 0, i = m_looked;
	while(i + 3 <= m_size){
		const Byte *p = (const Byte*)memchr(m_data + i, 1, m_size - i);	// the 1 of 0, 0, 1
		if(p == 0){ i = m_size - 2; break; }
		const int at = p - m_data;
		if(at < begin + 2 || p[-1] || p[-2]){ i = at + 1; continue; }
		if(m_inside){
			Byte keep[UNIT_ROOM];	// the units behind it begin there
			const int end = at - 2;
			memcpy(keep, m_data + end, UNIT_ROOM);	// there is room for that behind the data
			memset(m_data + end, 0, UNIT_ROOM);
			const bool ok = end <= begin || decoder->Unit(m_data + begin, end - begin);
			memcpy(m_data + end, keep, UNIT_ROOM);
			if(!ok) return false;
		}
		m_inside = true;
		begin = i = at + 1;
	}
	if(i < begin) i = begin;
	memmove(m_data, m_data + begin, m_size - begin);
	m_size -= begin;
	m_looked = i - begin;
	return true;
}

bool
Units::End(Decoder *decoder)
{
	bool ok = true;
	if(m_inside && m_size > 0){
		memset(m_data + m_size, 0, UNIT_ROOM);
		ok = decoder->Unit(m_data, m_size);
	}
	m_size = m_looked = 0;
	m_inside = false;
	decoder->End();
	return ok;
}

// ITU-R 601. Six bits behind the point are enough for 8 bits of colour and let eight pixels go at once
typedef short Eight __attribute__((vector_size(16)));
typedef unsigned short UEight __attribute__((vector_size(16)));
static inline Eight Limit(Eight x) { const Eight top = { 255, 255, 255, 255, 255, 255, 255, 255 }; x &= x > 0; const Eight more = x > top; return (x & ~more) | (top & more); }

template<bool FULL> static void
Colours(const Picture &p, Word *out, int stride)
{
	const short BLACK = FULL ? 0 : 16, LIGHT = FULL ? 128 : 149, RED = FULL ? 90 : 102, GREEN_BLUE = FULL ? 22 : 25, GREEN_RED = FULL ? 46 : 52, BLUE = FULL ? 113 : 129;	// LIGHT: 7 bits behind the point
	for(int y = 0; y < p.height; y++, out += stride){
		const Byte *l = p.plane[0] + y * p.stride[0], *u = p.plane[1] + (y >> 1) * p.stride[1], *v = p.plane[2] + (y >> 1) * p.stride[1];
		int x = 0;
		for(; x + 8 <= p.width; x += 8){
			Eight a, b, r;
			for(int i = 0; i < 8; i++) a[i] = l[x + i];
			for(int i = 0; i < 4; i++){ b[2 * i] = b[2 * i + 1] = u[x / 2 + i]; r[2 * i] = r[2 * i + 1] = v[x / 2 + i]; }
			a -= BLACK;
			a = a * (short)(LIGHT >> 1) + (LIGHT & 1 ? a >> 1 : a & 0) + 32;
			b -= 128; r -= 128;
			const Eight red = Limit((Eight)(a + r * RED) >> 6), green = Limit((Eight)(a - b * GREEN_BLUE - r * GREEN_RED) >> 6);
			const Eight blueHalf = (a >> 1) + (b * BLUE >> 1);	// 2.017 * 64: would not fit into 16 bits
			const Eight blue = Limit(blueHalf >> 5);
			const Eight low = red | green << 8, high = blue | (Eight)((UEight){ 0xFF00, 0xFF00, 0xFF00, 0xFF00, 0xFF00, 0xFF00, 0xFF00, 0xFF00 });
			const Eight first = __builtin_shuffle(low, high, (Eight){ 0, 8, 1, 9, 2, 10, 3, 11 }), second = __builtin_shuffle(low, high, (Eight){ 4, 12, 5, 13, 6, 14, 7, 15 });
			memcpy(out + x, &first, 16);
			memcpy(out + x + 4, &second, 16);
		}
		for(; x < p.width; x++){
			const int a = ((l[x] - BLACK) * LIGHT >> 1) + 32, b = u[x / 2] - 128, r = v[x / 2] - 128;
			out[x] = 0xFF000000 | ToByte((a + b * BLUE) >> 6) << 16 | ToByte((a - b * GREEN_BLUE - r * GREEN_RED) >> 6) << 8 | ToByte((a + r * RED) >> 6);
		}
	}
}
void ToColours(const Picture &p, Word *out, int stride) { if(p.full) Colours<true>(p, out, stride); else Colours<false>(p, out, stride); }
}
