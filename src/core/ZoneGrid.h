#pragma once
#include "zones.h"

// RST-1. GAME.DTZ supplies the fixed zone bounds. Scripts change the density
// tables, not these bounds. Rebuild on every load, even at the same address.
// Keep auxiliary storage outside CTheZones and CZone (disc layouts).
namespace {
struct ZoneGrid {
	enum { Side = 32, Capacity = 8192 };
	const CZone *zones;
	unsigned count;
	float x0, y0, dx, dy;
	uint16 offset[Side * Side];
	uint8 indices[Capacity];	// zone zero is the default and terminates each list

	static int Cell(float v, float origin, float scale)
	{
		float t = (v - origin) * scale;
		if(!(t > 0.0f)) return 0;
		return t >= Side - 1 ? Side - 1 : (int)t;
	}

	void Build(const CZone *array, unsigned n)
	{
		zones = nil;
		if(!array || n < 2 || n > 256) return;
		x0 = array[0].minx;
		y0 = array[0].miny;
		float w = array[0].maxx - x0, h = array[0].maxy - y0;
		if(!(w >= 1 && w <= 1e6f && h >= 1 && h <= 1e6f)) return;
		dx = Side / w;
		dy = Side / h;

		// Cell is monotone, including at clamped map edges. All points
		// contained in a box must therefore fall in its inclusive cell range.
		struct Bounds { uint8 x1, y1, x2, y2; } bounds[256];
		for(unsigned i = 1; i < n; i++){
			bounds[i].x1 = Cell(array[i].minx, x0, dx);
			bounds[i].y1 = Cell(array[i].miny, y0, dy);
			bounds[i].x2 = Cell(array[i].maxx, x0, dx);
			bounds[i].y2 = Cell(array[i].maxy, y0, dy);
		}
		unsigned used = 0;
		for(int y = 0; y < Side; y++){
			uint8 row[256];
			unsigned m = 0;
			for(unsigned i = 1; i < n; i++)
				if(bounds[i].y1 <= y && y <= bounds[i].y2) row[m++] = i;
			for(int x = 0; x < Side; x++){
				offset[y * Side + x] = used;
				for(unsigned j = 0; j < m; j++){
					unsigned i = row[j];
					if(bounds[i].x1 <= x && x <= bounds[i].x2){
						if(used >= Capacity) return;
						indices[used++] = i;
					}
				}
				if(used >= Capacity) return;
				indices[used++] = 0;
			}
		}
		count = n;
		zones = array;
	}

	// Retain array order for overlapping zones, bridge levels and m_lastMapZone.
	// An unavailable, too dense or replaced table uses the original full scan.
	struct Candidates {
		const uint8 *list;
		unsigned i, end;
		unsigned Next() { return list ? *list++ : i < end ? i++ : 0; }
	};
	Candidates At(const CZone *array, unsigned n, const CVector &v) const
	{
		Candidates result = { nil, 1, n };
		if(zones && array == zones && count == n)
			result.list = indices + offset[Cell(v.y, y0, dy) * Side + Cell(v.x, x0, dx)];
		return result;
	}
};
}
