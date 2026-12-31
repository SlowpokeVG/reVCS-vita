// The glow in two passes (lean_shaders.h) against the four rounds of the GS: which pixels the reads of a part take, and how much of each.
#include <cassert>
#include <cmath>
#include <cstdio>
#include <map>
#include <utility>
#include "../platform/lean_shaders.h"

using namespace revcs::lean;
typedef std::map<std::pair<int, int>, double> Kernel;	// pixels beside the own one -> how much

// Seven layers for four moves (PictureEffects.cpp, Blur): those between two moves go from the one to the other along the picture. The GS takes whole pixels
static Kernel round(const int (*moves)[2], int column)
{
	Kernel k;
	for(int i = 0; i < 7; i++){
		const int *to = moves[(i + 1) >> 1], *from = moves[i >> 1];
		const double along = column / 256.0;
		k[{(int)std::floor(0.5 + 1 / 64.0 + to[0] + (from[0] - to[0]) * along), (int)std::floor(0.5 + 1 / 64.0 + to[1] + (from[1] - to[1]) * along)}]++;
	}
	return k;
}

static Kernel twice(const Kernel &a)
{
	Kernel k;
	for(auto &p : a) for(auto &q : a) k[{p.first.first + q.first.first, p.first.second + q.first.second}] += p.second * q.second;
	return k;
}

static Kernel taken(const SoftPart &part)	// the card's filter: a share of four pixels
{
	Kernel k;
	for(const SoftRead &r : part.reads){
		const double x = std::floor(r.x), y = std::floor(r.y), right = r.x - x, down = r.y - y;
		for(int i = 0; i < 4; i++){
			const double share = (i & 1 ? right : 1 - right) * (i >> 1 ? down : 1 - down);
			if(share > 0) k[{(int)x + (i & 1), (int)y + (i >> 1)}] += r.weight * share;
		}
	}
	return k;
}

template<unsigned N> static void check(const char *name, const SoftPart (&parts)[N], const int (*moves)[2], int seam, double most)
{
	int begin = 0, columns = 0;
	double worst = 0;
	for(const SoftPart &part : parts){
		double sum = 0;
		for(const SoftRead &r : part.reads){ sum += r.weight; assert(r.weight > 0 && std::fabs(r.x) <= 2 && std::fabs(r.y) <= 2); }
		assert(part.end > begin && std::fabs(sum - 49) < 0.001);
		const Kernel here = taken(part);
		for(int column = begin; column < part.end; column++){
			const bool same = round(moves, column) == round(moves, (begin + part.end) / 2);	// not in the few columns beside another part
			assert(same || column < begin + seam || column >= part.end - seam);
			if(!same) continue;
			columns++;
			Kernel difference = twice(round(moves, column));
			for(auto &p : here) difference[p.first] -= p.second;
			for(auto &p : difference) worst = std::fmax(worst, std::fabs(p.second));
		}
		begin = part.end;
	}
	printf("Glow in two passes, %s: %d of 256 columns are both rounds of the GS, off by %.2f of 49 at most\n", name, columns, worst);
	assert(begin == 256 && columns >= 256 - 2 * seam * (int)N && worst < most);
}

int main()
{
	static const int sides[4][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } }, corners[4][2] = { { -1, -1 }, { 1, -1 }, { -1, 1 }, { 1, 1 } };
	check("sides", softSides, sides, 0, 0.001);
	check("corners", softCorners, corners, 3, 0.41);
	float moves[SoftMoves][4], parts[SoftParts][4], sum = 0;
	softValues(softSides[1], 256, 0x13 / 128.0f, moves, parts);
	for(int i = 0; i < SoftReads; i++) sum += parts[i >> 2][i & 3];
	assert(std::fabs(sum - 49 * 0x13 * 0x13 / 16384.0f) < 1e-5f && parts[2][1] < 0 && moves[0][2] == -0.5f / 256 && moves[4][1] == 2.0f / 256);
}
