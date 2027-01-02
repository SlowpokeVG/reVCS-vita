#!/usr/bin/env python3
"""The card of the Vita draws in scenes. When it goes from the large picture to another one and comes back, the depth of the large one is there only if the scene before was
told to write it and this one to read it. TickNeeds and StoresDepth (gfx.h, gfx.cpp) decide that from the recorded draws of a tick.

Here the two go through random ticks, as they stand in the source: world, the inside of boats (alpha alone), water (looks at that alpha: the card makes a copy of the picture for
it, so it goes away in the middle), the mirror of the cars, the glow. A model of the card follows all three ways of drawing a tick: the mirror in its place, the mirror apart and
before the rest, no mirror. No draw may look at a depth that is not there. Releases up to 1.0.1 fail: with the mirror apart nothing was written, and the sea in front of the
camera and the people on the yacht flickered in the first mission. Needs a C++ compiler, no game data."""
import subprocess
import sys
import tempfile
from pathlib import Path

tree = Path(__file__).resolve().parents[2]
header, source = (tree / 'src/rw/gfx.h').read_text(), (tree / 'src/rw/gfx.cpp').read_text()


def cut(text, first, last):
    start = text.index(first)
    return text[start:text.index(last, start) + len(last)]


functions = [cut(source, name, '\n}\n') for name in ('bool\nIsAllOne(', 'bool\nCanCoverTarget(', 'bool\nCoversTarget(')]
begin = source.index('TickNeeds::TickNeeds()')
program = r'''
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <vector>
typedef uint32_t Word; typedef uint64_t Long; typedef uint8_t Byte; typedef uint16_t Half; typedef uint32_t uint32;
typedef uint32_t Mesh;
struct Texture;
struct Surface { Word width, height; };
#define nil nullptr
#define BITS(r, at, n) ((Word)((r) >> (at)) & ((1u << (n)) - 1))
''' + cut(header, 'struct State {', '\n};\n') + 'enum { PRIM_SHEETS = 0x1000000 };\n' + cut(header, 'struct ScreenVertex {', '};') + '\n' + cut(header, 'struct TickNeeds {', '\n};\n') + r'''
static bool gSimple = true, gReadsOldReflection, gReflected, gHulls;
static bool HullsToStencil() { return gHulls; }
static int gWay;
struct Look { State state; };
static Look &GetLook(int) { static Look l; return l; }
''' + cut(source, 'static bool\nIsAlphaAlone(', '\n}\n') + cut(source, 'template<class V> static bool\nTakesAlphaAway(', '\n}\n') + cut(source, 'static bool IsTestOff(', '}\n') + ''.join('static ' + f for f in functions) + source[begin:source.index('\nvoid\nStartTick(')] + r'''
#ifdef PLANT
static bool StoresDepth(bool keep, bool again) { return keep && (again || !gReflected); }	// as it was up to 1.0.1
#else
''' + cut(source, 'static inline bool StoresDepth(', '}\n') + r'''
#endif

enum Kind { CLEAR, SOLID, INSIDE, WATER, ONE, SQUEEZE, ADDED, GLOW, SPRITE };
struct Command { Kind kind; bool depth; };
static Surface world = { 640, 448 }, mirror = { 128, 128 }, glow = { 256, 256 };
static const Surface *Target(const Command &c) { return c.kind == SQUEEZE || c.kind == ADDED ? &mirror : c.kind == GLOW ? &glow : &world; }

static State
StateOf(const Command &c)
{
	State st = {};
	st.target = (Surface*)Target(c);
	st.test = c.depth ? 1ull << 16 | 2ull << 17 : 1ull << 16 | 1ull << 17;
	st.zbuf = c.kind == SOLID ? 0 : 1ull << 32;
	st.frame = 0xFFull << 56;
	st.scissor = (Long)(st.target->width - 1) << 16 | (Long)(st.target->height - 1) << 48;
	if(c.kind == INSIDE || c.kind == ONE) st.frame = 0xFFFFFFull << 32;
	if(c.kind == WATER) st.test |= 1ull << 14;
	if(c.kind == SQUEEZE){ st.textureSurface = &world; st.frame = 0; st.tex0 = 10ull << 26 | 9ull << 30; }
	if(c.kind == GLOW) st.textureSurface = &world;
	return st;
}

static void
Record(TickNeeds &needs, const Command &c)
{
	if(c.kind == CLEAR){ needs.Clear(&world, true); return; }
	const State st = StateOf(c);
	ScreenVertex v[4] = {};
	for(int i = 0; i < 4; i++){
		v[i].x = i & 1 ? st.target->width : 0; v[i].y = i & 2 ? st.target->height : 0;
		for(Byte &b : v[i].colour) b = 0x80;
	}
	v[3].s = 640.0f / 1024; v[3].t = 448.0f / 512;
	if(c.kind == ONE || c.kind == SQUEEZE || c.kind == ADDED || c.kind == GLOW) needs.Draw(st, v, 4, nullptr);
	else needs.Draw(st, nullptr, 0, nullptr, c.kind == INSIDE);
}

// What the card does. The world, when it is drawn into the mirror, is the picture of the mirror
struct Memory { bool stored; } gMemories[3];	// of the world, the mirror, the glow: is the depth of the last scene there, with all that was drawn since the last clear
static int gNow; static bool gValid, gStore, gApart, gWithDepth;
static int gFaults;
static Word gAlpha, gStencil, gSame; static bool gOnlyStencil; static int gCopies;
static const TickNeeds *gNeeds;

static void
GoTo(int where, const Surface *s, bool clears)
{
	if(where == gNow){ gReflected |= s->width == 128; return; }	// what is added to the mirror that was drawn apart: ComeTo knows the surface, the card stays
	if(gNow >= 0) gMemories[gNow].stored = gStore && gValid;
	bool again = true;
	bool keep = gNeeds->HasDepth(s, gWay, &again), store = StoresDepth(keep, again);
	if(!keep && s == &world) gStencil = 0;
	if(where != 0 && !(where == 1 && gWithDepth)) keep = store = false;	// VitaNoDepth
	gReflected |= s->width == 128;
	gNow = where; gStore = store;
	gValid = clears || (keep && gMemories[where].stored);
}

static void
Card(const Command &c)
{
	const Surface *s = Target(c);
	const int where = s == &world ? gApart ? 1 : 0 : s == &mirror ? 1 : 2;
	GoTo(where, s, c.kind == CLEAR);
	if(c.kind == CLEAR){ gValid = true; gStencil = 0; gAlpha++; gOnlyStencil = false; return; }
	if(s != &world) return;
	if(c.kind == WATER && gOnlyStencil && gStencil != gAlpha && gSame != gAlpha) gFaults++;	// the picture does not have it
	if(c.kind == WATER && gSame != gAlpha && gStencil == gAlpha && !gValid) gFaults++;	// it is a part of the depth
	if(c.kind == WATER && gSame != gAlpha && gStencil != gAlpha){	// MarkAlpha: the picture goes to its copy, and from there to the stencil
		gCopies++;
		GoTo(2, &glow, true);
		GoTo(where, s, false);
		gStencil = gAlpha;
	}
	if(c.depth && !gValid) gFaults++;
	if(c.kind == INSIDE && gHulls && (gSame == gAlpha || gStencil == gAlpha)){ gStencil = ++gAlpha; gOnlyStencil = true; return; }	// see HullsToStencil
	if(c.kind == INSIDE || c.kind == ONE) gAlpha++;
	if(c.kind == ONE){ gSame = gAlpha; gOnlyStencil = false; }
}

int
main(int, char **argv)
{
	int faults[3] = {}, apart = 0;
	srand(atoi(argv[1]));
	gHulls = atoi(argv[2]) != 0;
	for(int tick = 0; tick < 20000; tick++){
		std::vector<Command> list = { { CLEAR, false }, { ONE, false } };
		const bool boats = rand() % 2, cars = rand() % 4 != 0;
		auto some = [&](int most){
			for(int n = rand() % most; n > 0; n--){
				const int what = rand() % 10;
				if(boats && what == 0){ if(rand() % 3 == 0) list.push_back({ ONE, false }); list.push_back({ INSIDE, true }); }
				else if(boats && what < 3) list.push_back({ WATER, true });
				else list.push_back({ what < 8 ? SOLID : SPRITE, rand() % 4 != 0 });
			}
		};
		some(12);
		if(cars){
			list.push_back({ SQUEEZE, false });
			for(int n = rand() % 3; n > 0; n--) list.push_back({ ADDED, false });
			some(12);
		}
		for(int n = rand() % 3; n > 0; n--) list.push_back({ GLOW, false });
		if(rand() % 3 == 0) some(4);
		list.push_back({ SPRITE, false });
		TickNeeds needs;
		for(const Command &c : list) Record(needs, c);
		if(cars && (!needs.squeezed || needs.at[0] < 0 || needs.at[1] <= 0)){ printf("the mirror is not recognised\n"); return 1; }
		gNeeds = &needs;
		for(int how = 0; how < 3; how++){	// the mirror in its place, apart, none
			if(how && !cars) continue;
			gWay = how ? TickNeeds::LATER : TickNeeds::FIRST;
			gReflected = false; gNow = -1; gApart = gWithDepth = false;
			gOnlyStencil = false; gAlpha = 1; gStencil = gSame = 0; gMemories[0] = gMemories[1] = gMemories[2] = {};
			const int before = gFaults;
			const int num = list.size(), left = how == 1 ? needs.at[0] : num, next = how == 1 ? needs.at[1] : num;
			if(how == 1){
				bool again;
				gApart = true; gWithDepth = needs.HasDepth(&world, TickNeeds::LATER, &again);
				for(int i = 0; i < left; i++) Card(list[i]);
				gApart = gWithDepth = gOnlyStencil = false; gAlpha++; gStencil = gSame = 0;
				for(int i = left + 1; i < next; i++) Card(list[i]);
			}
			for(int i = 0; i < left; i++) if(how != 2 || Target(list[i]) != &mirror) Card(list[i]);
			for(int i = next; i < num; i++) Card(list[i]);
			faults[how] += gFaults != before;
			apart += how == 1;
		}
	}
	printf("%d ticks with the mirror, draws without their depth in: %d with it in its place, %d apart, %d without it\n",
	       apart, faults[0], faults[1], faults[2]);
	if(gHulls ? gCopies != 0 : gCopies == 0){ printf("%d copies for the boats\n", gCopies); return 1; }
	return faults[0] || faults[1] || faults[2];
}
'''
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory)
    (path / 'scenes.cpp').write_text(program)
    for planted in (False, True):
        subprocess.run(['g++', '-std=c++17', '-O2', *(['-DPLANT'] if planted else []), '-o', path / 'scenes', path / 'scenes.cpp'], check=True)
        for hulls in '0' if planted else '01':	# the insides of the boats by a copy of the picture, or straight into the stencil
            result = subprocess.run([path / 'scenes', '1', hulls], capture_output=True, text=True)
            if planted:
                assert result.returncode, 'the rule of 1.0 is not found wrong: ' + result.stdout
            elif result.returncode:
                sys.exit('depth scenes: FAILED: ' + result.stdout)
            else:
                print('depth scenes: ok: ' + result.stdout.strip())
