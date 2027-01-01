// The decoders of the films alone: film FILE.m2v|FILE.h264 [OUT.yuv] [PIECE]. Writes the pictures as 4:2:0 and says how long it took; film.py runs it
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <vector>
#include "../../src/skel/film/film.h"

static FILE *gOut;
static int gPictures;
static unsigned gHash = 2166136261u;
static void
Show(void *, const film::Picture &p)
{
	gPictures++;
	if(gOut) for(int i = 0; i < 3; i++)
		for(int y = 0; y < p.height >> (i > 0); y++) fwrite(p.plane[i] + y * p.stride[i > 0], 1, p.width >> (i > 0), gOut);
	static std::vector<film::Word> colours;
	colours.resize(p.width * p.height);
	film::ToColours(p, colours.data(), p.width);
	for(size_t i = 0; i < colours.size(); i += 101) gHash = (gHash ^ colours[i]) * 16777619u;
}

int
main(int argc, char **argv)
{
	FILE *f = fopen(argv[1], "rb");
	std::vector<film::Byte> data;
	char buffer[65536];
	for(size_t n; (n = fread(buffer, 1, sizeof(buffer), f)) > 0; ) data.insert(data.end(), buffer, buffer + n);
	if(argc > 2 && *argv[2]) gOut = fopen(argv[2], "wb");
	const size_t piece = argc > 3 ? atoi(argv[3]) : 2048;
	film::Decoder *d = strstr(argv[1], ".h264") ? film::NewH264(Show, nullptr) : film::NewMpeg2(Show, nullptr);
	film::Units units;
	const clock_t from = clock();
	bool ok = true;
	for(size_t i = 0; i < data.size() && ok; i += piece) ok = units.Add(d, &data[i], data.size() - i < piece ? data.size() - i : piece);
	ok = units.End(d) && ok;
	printf("%s: %d pictures, %s, colours %08x, %.2f s\n", argv[1], gPictures, ok ? "ok" : "REFUSED", gHash, (double)(clock() - from) / CLOCKS_PER_SEC);
	delete d;
	return !ok;
}
