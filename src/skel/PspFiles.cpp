// Files of the PSP version that somebody has put beside those of the PS2: samples that the PS2 version has shorter, with fewer values a second or not at all.
// Either the whole directory PSP_GAME, or only the files themselves in one directory "PSP". Each part works without the others, and without any of them nothing changes
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "skel.h"
#include "inflate.h"
#include "pspfiles.h"
#include "audio/audiolib.h"

bool DiscAdd(const char *name, const char *path);	// DiscFiles.cpp
const char *DiscPath(const char *name);

static tPspSample *gTable;
const tPspSample *PspSampleTable() { return gTable; }

const char*
PspFile(const char *inPackage, const char *name)
{
	static char path[600];
	const char *const places[] = { getenv(GAME_ENV "PSP"),
#ifdef __vita__
		"ux0:data/reVCS/PSP", "ux0:data/reVCS", "ux0:data/VCS",
#endif
	};
	static const char *const inside[] = { "", "PSP_GAME/USRDIR/", "USRDIR/" };
	for(const char *place : places){
		if(place == nil || *place == '\0')
			continue;
		snprintf(path, sizeof(path), "%s/%s", place, name);
		if(access(path, R_OK) == 0)
			return path;
		for(const char *i : inside){
			snprintf(path, sizeof(path), "%s/%s%s%s", place, i, inPackage, name);
			if(access(path, R_OK) == 0)
				return path;
		}
	}
	return nil;
}

// The PSP has no files for the tables of its samples: they are in the packed image of its memory, GAME.DTZ. The samples of the second bank, all that people say in the streets, are the
// same in both versions, so the first numbers of this bank show the place
enum { FIRST_OF_BANK_2 = 350, NUM_TABLE = 7779, NUM_KNOWN = 16, PIECE = 0x40000, KEPT = 0x20000 };	// the whole table has 91 KB
static void *Get(void *, uint32 items, uint32 size) { return malloc(items * size); }
static void GiveBack(void *, void *p) { free(p); }

static bool
ReadKnown(tPspSample *known)
{
	const char *path = DiscPath("\\AUDIO\\SET0\\SFX2_PS.SDT;1");
	FILE *f = path ? fopen(path, "rb") : nil;
	const bool ok = f && fread(known, sizeof(tPspSample), NUM_KNOWN, f) == NUM_KNOWN;
	if(f)
		fclose(f);
	return ok;
}

// The tables of the colours lie where the head of the image says; the head has the same form as on the PS2 (leeds/ResourceImage.cpp)
enum { ROOT = 0x20, ROOT_TIMECYCLE = ROOT + 0x94, ROOT_PARTICLES = ROOT + 0x9C, HEAD = 0x100 };
static uint8 gTimeCycle[PSP_TIMECYCLE_SIZE], gParticles[PSP_PARTICLES_SIZE];
static bool gHasTimeCycle, gHasParticles;
const unsigned char *PspTimeCycle() { return gHasTimeCycle ? gTimeCycle : nil; }
const unsigned char *PspParticles() { return gHasParticles ? gParticles : nil; }

static bool	// what of the table at `place` lies in this piece, which begins at `from`. True: that was its end
TakePart(const uint8 *piece, uint32 from, uint32 size, uint8 *table, uint32 place, uint32 tableSize)
{
	const uint32 first = place > from ? place : from, end = place + tableSize < from + size ? place + tableSize : from + size;
	if(first >= end)
		return false;
	memcpy(table + (first - place), piece + (first - from), end - first);
	return end == place + tableSize;
}

static tPspSample*
ReadTable(const char *path)
{
	tPspSample known[NUM_KNOWN];
	const bool samples = ReadKnown(known);
	FILE *f = fopen(path, "rb");
	if(f == nil)
		return nil;
	tPspSample *table = nil;
	uint8 *in = (uint8*)malloc(PIECE), *out = (uint8*)malloc(KEPT + PIECE);
	z_stream z;
	memset(&z, 0, sizeof(z));
	z.zalloc = (void*)Get;
	z.zfree = (void*)GiveBack;
	if(in && out && inflateInit_(&z, "1.1.4", sizeof(z)) == 0){
		uint32 kept = 0;	// the end of the last piece stays in front of the next one: the table may lie across
		bool more = true;
		uint32 from = 0, timeCycle = 0, particles = 0;
		while(more && (samples && table == nil || !gHasParticles)){
			z.next_out = out + kept;
			z.avail_out = PIECE;
			while(z.avail_out && more){
				if(z.avail_in == 0){
					z.next_in = in;
					z.avail_in = fread(in, 1, PIECE, f);
				}
				more = z.avail_in != 0 && inflate(&z, 0) == 0;
			}
			const uint32 there = kept + PIECE - z.avail_out, before = FIRST_OF_BANK_2 * sizeof(tPspSample), behind = (NUM_TABLE - FIRST_OF_BANK_2) * sizeof(tPspSample);
			if(from == 0){
				if(there < HEAD || memcmp(out, "GATG", 4) != 0)
					break;
				memcpy(&timeCycle, out + ROOT_TIMECYCLE, 4);
				memcpy(&particles, out + ROOT_PARTICLES, 4);
			}
			if(TakePart(out + kept, from, there - kept, gTimeCycle, timeCycle, sizeof(gTimeCycle)))
				gHasTimeCycle = true;
			if(TakePart(out + kept, from, there - kept, gParticles, particles, sizeof(gParticles)))
				gHasParticles = true;
			from += there - kept;
			for(uint32 i = 0; samples && table == nil && i + sizeof(known) <= there; i += 4){
				if(memcmp(out + i, known, sizeof(known)) != 0)
					continue;
				if(i < before || i + behind > there)
					break;	// seen again with the next piece, unless the file is another one
				if((table = (tPspSample*)malloc(NUM_TABLE * sizeof(tPspSample))))
					memcpy(table, out + i - before, NUM_TABLE * sizeof(tPspSample));
				break;
			}
			kept = there < KEPT ? there : KEPT;
			memmove(out, out + there - kept, kept);
		}
		inflateEnd(&z);
	}
	free(in);
	free(out);
	fclose(f);
	return table;
}

void
PspFilesInit()
{
	const char *image = PspFile("RUNDATA/PSP/", "GAME.DTZ");
	if(image == nil)
		return;
	gTable = ReadTable(image);
	PlatformLog("PSP: %s%s\n", image, gTable ? "" : ": no table of samples in it that fits this disc");
	if(gTable == nil)
		return;
	static const uint8 banks[] = { 0, 13, 14, 16, 17, 20, 25, 30, 35, 67 };
	for(uint8 b : banks){
		char name[32], directory[32], onDisc[32];
		snprintf(name, sizeof(name), "SFX%d_PSP.RAW", b);
		snprintf(directory, sizeof(directory), "AUDIO/SET%d/", b / 10);
		snprintf(onDisc, sizeof(onDisc), "\\PSP\\SFX%d.RAW;1", b);
		const char *path = PspFile(directory, name);
		if(path == nil || !DiscAdd(onDisc, path))
			PlatformLog("PSP: %s is not there\n", name);
	}
}
