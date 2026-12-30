#pragma once
#include "gfx.h"

namespace gfx {
// A black PSP additive sprite may still write destination alpha on the GS.
// Only skip quads where all fragments fail KEEP, or where both the RGB
// and alpha blend leave the target unchanged and no depth is written.
inline bool NothingWithoutAlpha(const State &s) // the part of it that is the same for all quads of a state
{
	if(s.textureSurface || (s.test & (1u << 14))) return false;
	if((s.prim & 0x10) && ((s.tex0 >> 35) & 3)) return false; // only MODULATE
	if((s.test & 1) && !(s.test & (3u << 12))){
		const Word test = (s.test >> 1) & 7, reference = (s.test >> 4) & 255;
		if(test == 6 || (test == 5 && reference)) return true; // GREATER or GEQUAL
	}
	if(!(s.prim & 0x40) || !(s.zbuf >> 32 & 1) || s.frame >> 56 != 255) return false;
	const Word blend = s.alpha & 255;
	return blend == 0x44 || blend == 0x48 || blend == 0x42; // source-alpha blends
}
inline bool IsWithoutAlpha(const ScreenVertex *v) { return !(v[0].colour[3] | v[1].colour[3] | v[2].colour[3] | v[3].colour[3]); }
inline bool InvisibleQuad(const State &s, const ScreenVertex *v, Word n)
{
	return n == 4 && IsWithoutAlpha(v) && NothingWithoutAlpha(s);
}
}
