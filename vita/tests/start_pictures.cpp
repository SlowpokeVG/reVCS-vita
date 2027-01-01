// The test at the start of the programs that take a limit off (TestPicture in gl3_vita.cpp): what it expects against the programs done by hand. In 0.36 a right
// program failed it on the console, and all smoke that mixes was drawn in full size in that version. So: the right ones must pass, and a wrong one must not
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include "../platform/lean_shaders.h"

using namespace revcs::lean;
constexpr int N = 64, LESS = 60;

static int rounded(double v) { return std::clamp((int)std::floor(v * 255.0 + 0.5), 0, 255); }

// The colour of a corner mixed over the two triangles 0 1 2 and 2 1 3; half of it, as the test has it
static double colour(int x, int y, int k)
{
	const double u = (x + 0.5) / N, v = (y + 0.5) / N;
	double c[4];
	for(int i = 0; i < 4; i++) c[i] = (testCorners[i][k] / 2) / 128.0;
	return u + v <= 1.0 ? c[0] * (1.0 - u - v) + c[1] * u + c[2] * v : c[1] * (1.0 - v) + c[2] * (1.0 - u) + c[3] * (u + v - 1.0);
}

static double pixel(int picture, int x, int y, int k) { return TestPixel(picture, x, y, k) / 255.0; }

// The fragment programs (lessFragment), by their lines
enum Wrong { RIGHT, NO_LIMIT, NO_ALPHA, NO_SECOND, TWICE_LESS };
static int drawn(Picture which, int x, int y, int k, Wrong wrong)
{
	const double c = colour(x, y, k), less = LESS / 255.0 * (wrong == TWICE_LESS ? 2.0 : 1.0), first = pixel(0, x, y, k), second = wrong == NO_SECOND ? 0.0 : pixel(1, x, y, k);
	if(which == PictureLess) return rounded(first * c - less);
	if(which == PictureRainLess) return rounded((first + second) * c - less);
	const double sum = first * (wrong == NO_ALPHA ? 1.0 : pixel(1, x, y, 3)) + second;
	return rounded((wrong == NO_LIMIT ? sum : std::min(sum, 1.0)) * c - less);
}

static int tooFar(Picture which, Wrong wrong, int *most)
{
	int far = 0;
	*most = 0;
	for(int y = 0; y < N; y++) for(int x = 0; x < N; x++) for(int k = 0; k < 3; k++){
		const double c = colour(x, y, k);
		const int expected = ExpectedPicture(which, rounded(pixel(0, x, y, k) * c), rounded(pixel(1, x, y, k) * c), rounded(c), rounded(pixel(3, x, y, k)), LESS);
		const int off = std::abs(expected - drawn(which, x, y, k, wrong));
		far += off > 2;
		*most = std::max(*most, off);
	}
	return far;
}

int main()
{
	const int allowed = N * N * 4 / 64;	// as in TestPicture
	for(Picture which : {PictureLess, PictureRainLess, PictureSmokeLess}){
		int most;
		const int far = tooFar(which, RIGHT, &most);
		printf("%s: off by %d at most, by more than 2 at %d\n", pictureNames[which], most, far);
		assert(far == 0);
		assert(tooFar(which, TWICE_LESS, &most) > allowed);
		if(which != PictureLess) assert(tooFar(which, NO_SECOND, &most) > allowed);
		if(which == PictureSmokeLess) assert(tooFar(which, NO_LIMIT, &most) > allowed && tooFar(which, NO_ALPHA, &most) > allowed);
	}
	puts("start pictures: ok");
}
