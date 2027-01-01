// Native launcher in the style of LanceVanceDance's launcher_vita.cpp.
// No GL context or input threads are needed while choosing a capture.
#include "trace_menu.h"
#include "font5x7.hpp"
#include "paths.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef __vita__
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/processmgr.h>
#endif

namespace revcs::trace {
namespace {

struct Row {
	bool Options::*field;
	const char *key, *variable, *label, *hint;
	bool Options::*prerequisite = nullptr;
	bool available(const Options &options) const { return !prerequisite || options.*prerequisite; }
};

constexpr Row core[] = {
	{&Options::direct, "direct", "VCS_GL_DIRECT", "DIRECT GL", "TURN OFF TO TEST THE STANDARD GL DRAW PATH"},
	{&Options::timing, "timing", "VCS_FPS_FIX", "FPS FIX", "KEEP GAME TIME IN SYNC WHEN FRAME RATE CHANGES"},
	{&Options::city, "city", "VCS_TRACE_CITY", "CITY BATCHING", "GROUP CITY MESHES TO REDUCE DRAW CALLS"},
	{&Options::overlay, "overlay", "VCS_FPS", "OVERLAY", "START WITH HUD / CENTER NEXT / LOWER CENTER HIDE"},
	{&Options::scriptArgs, "scriptArgs", nullptr, "SCRIPT ARGUMENTS", "READ SIMPLE SCRIPT VARIABLES DIRECTLY. TEST MISSIONS"},
	{&Options::sample, "sample", "VCS_TRACE_SAMPLE", "CPU SAMPLING", "SAMPLE GAME PHASES TO LOCATE CPU HOT SPOTS"},
};
constexpr Row gameplay[] = {
	{&Options::lazyBones, "lazyBones", nullptr, "LAZY BONES", "DEFER UNUSED POSES. CHECK FOR STIFF OR TWISTED LIMBS"},
	{&Options::animCache, "animCache", nullptr, "ANIMATION CACHE", "WALK ANIMATIONS DIRECTLY. CHECK BLENDING AND CUTSCENES"},
	{&Options::randomRate, "randomRate", nullptr, "RANDOM EVENT RATE", "TIME RANDOM EVENTS BY GAME CLOCK. WATCH THE WEATHER", &Options::timing},
	{&Options::particleRate, "particleRate", nullptr, "PARTICLE RATE", "EMIT PARTICLES BY GAME TIME. CHECK SMOKE AND SPRAY", &Options::timing},
	{&Options::pedPush, "pedPush", nullptr, "PED PUSH", "ADJUST VEHICLE PUSH FORCE AT HIGH TICK RATES", &Options::timing},
	{&Options::aiTicks, "aiTicks", nullptr, "AI TICKS", "SCHEDULE TRAFFIC, PEDESTRIANS AND ROADBLOCKS BY TICK", &Options::timing},
};
constexpr Row graphics[] = {
	{&Options::softAlpha, "softAlpha", nullptr, "SOFT ALPHA", "KEEP FAINT 2D PIXELS. CHECK TEXT EDGES AND THE HUD"},
	{&Options::trimSprites, "trimSprites", nullptr, "TRIM SPRITES", "SMOKE, FIRE, LIGHTS: THE EMPTY EDGES COST NOTHING"},
	{&Options::scale75, "scale75", nullptr, "3/4 RESOLUTION", "GPU TEST ONLY. A SMALLER IMAGE MAY LOOK BLURRY"},
	{&Options::drawTimers, "drawTimers", nullptr, "GL DRAW TIMERS", "TIME INDIVIDUAL MESH DRAWS. THIS LOWERS FPS"},
	{&Options::waterMeshes, "waterMeshes", nullptr, "WATER MESH CACHE", "REUSE WATER BUFFERS. CHECK WAVES AND SHORELINES"},
	{&Options::cityMerge, "cityMerge", nullptr, "MERGE CITY DRAWS", "GROUP COMPATIBLE CITY GEOMETRY. TEST IN LITTLE HAITI", &Options::city},
};
constexpr Row caches[] = {
	{&Options::skipReplaySetup, "skipReplaySetup", nullptr, "SKIP REPLAY SETUP", "SKIP UNUSED REPLAY PREPARATION ON DIRECT CITY DRAWS"},
	{&Options::uniformMatrixCache, "uniformMatrixCache", nullptr, "MATRIX CACHE", "REUSE UNCHANGED CAMERA AND MODEL TRANSFORMS"},
	{&Options::waveNoiseCache, "waveNoiseCache", nullptr, "WAVE NOISE CACHE", "REUSE WAVE NOISE SAMPLES UNTIL THEIR FIELD UPDATES"},
	{&Options::parallelWater, "parallelWater", nullptr, "FAR WATER ON CORE 1", "PREPARE FAR WATER VISIBILITY WHILE DRAWING NEAR WATER"},
	{&Options::parallelCity, "parallelCity", nullptr, "CITY CULL ON CORE 1", "TEST STATIC CITY SPHERES BEFORE DRAWING THE CITY"},
	{&Options::backgroundPrep, "backgroundPrep", nullptr, "SECTORS IN BACKGROUND", "UNPACK THE NEXT SECTOR ON A FREE CORE BEFORE IT IS DUE"},
};
constexpr Row threads[] = {
	{&Options::audioFlex, "audioFlex", nullptr, "FLEXIBLE AUDIO", "ALLOW AUDIO ON CORE 1 OR 2. CANCELS THE CORE 1 LOCK"},
	{&Options::traceFlex, "traceFlex", nullptr, "TRACE ON CORES 1 + 2", "ALLOW THE TRACE WORKER ON EITHER CORE INSTEAD OF 1"},
	{&Options::syncDisc, "syncDisc", nullptr, "SYNCHRONOUS DISC", "READ ON THE GAME THREAD. MAY STALL DURING STREAMING"},
	{&Options::audioOne, "audioOne", nullptr, "LOCK AUDIO TO CORE 1", "MOVE AUDIO FROM CORE 2 TO 1. DISABLES FLEXIBLE AUDIO"},
	{&Options::renderWorker, "renderWorker", nullptr, "RENDER ON CORE 2", "SEND ORDERED GRAPHICS COMMANDS TO A SEPARATE THREAD"},
	{&Options::drawThread, "drawThread", nullptr, "DRAW ON CORE 1", "SHOW A TICK OF THE GAME WHILE THE NEXT ONE IS WORKED OUT", &Options::renderWorker},
};

constexpr Row render[] = {
	{&Options::meshPassCache, "meshPassCache", nullptr, "MESH PASS CACHE", "REUSE BLEND AND DEPTH SETTINGS FOR MATCHING MATERIALS"},
	{&Options::fastBoxCull, "fastBoxCull", nullptr, "FAST BOX CULL", "STOP BOX TESTS EARLY WHEN VISIBILITY IS KNOWN"},
	{&Options::deepQueue, "deepQueue", nullptr, "DEEP QUEUE", "WITH RENDER ON CORE 2. ROOM FOR MOST OF A PICTURE"},
	{&Options::boneUploads, "boneUploads", nullptr, "BONE UPLOADS", "SEND ONLY THE CHANGED BONE RANGE TO A CURRENT SHADER"},
	{&Options::asyncSwap, "asyncSwap", nullptr, "ASYNC SWAP", "WITH RENDER ON CORE 2. START A FRAME DURING THE SWAP"},
	{&Options::asyncUploads, "asyncUploads", nullptr, "ASYNC UPLOADS", "WITH RENDER ON CORE 2. LARGE UPLOADS WITHOUT WAITING"},
};

constexpr Row pipeline[] = {
	{&Options::precompiledMaterials, "precompiledMaterials", nullptr, "PRECOMPILED MATERIALS", "PREPARE STATIC CITY MATERIALS WHEN LOADING MODELS"},
	{&Options::nativeCity, "nativeCity", nullptr, "NATIVE CITY PATH", "SKIP REPEATED GS SETUP WITH PRECOMPILED MATERIALS"},
	{&Options::staticUniforms, "staticUniforms", nullptr, "STATIC UNIFORMS", "UPDATE FOG SEPARATELY WITH MESH PASS CACHE"},
	{&Options::gxmVariants, "gxmVariants", nullptr, "GXM PIPELINE CACHE", "REUSE GXM PROGRAMS WHEN BLENDING OR TARGETS CHANGE"},
	{&Options::prebuiltCommands, "prebuiltCommands", nullptr, "PREBUILT COMMANDS", "REUSE DRAW SETTINGS FOR EACH CITY MODEL PART"},
	{&Options::sectorPrewarm, "sectorPrewarm", nullptr, "SECTOR PREWARM", "BUILD PRECOMPILED MATERIALS FOR THE NEXT SECTOR"},
};

constexpr Row card[] = {
	{&Options::leanEffects, "leanEffects", nullptr, "SHORT FILTER SHADERS", "GLOW, COLOUR FILTER AND TRAILS WITH A THIRD OF THE WORK"},
	{&Options::glowInFilter, "glowInFilter", nullptr, "GLOW IN THE FILTER", "ADD THE GLOW IN THE LAST PASS, NOT IN ONE OF ITS OWN", &Options::leanEffects},
	{&Options::softGlow, "softGlow", nullptr, "GLOW IN TWO PASSES", "BLUR THE GLOW IN TWO PASSES OF THE CARD INSTEAD OF FOUR", &Options::leanEffects},
	{&Options::leanDepth, "leanDepth", nullptr, "LEAN DEPTH", "DO NOT LOAD AND STORE A DEPTH BUFFER THAT NOBODY READS"},
	{&Options::tickMirror, "tickMirror", nullptr, "MIRROR ONCE PER TICK", "UNLOCKED ONLY: CARS REFLECT THE FIRST PICTURE OF A TICK"},
	{&Options::ownMirror, "ownMirror", nullptr, "MIRROR ASIDE", "DRAW WHAT CARS REFLECT STRAIGHT INTO ITS SMALL PICTURE"},
};
constexpr Row screen[] = {
	{&Options::leanWorld, "leanWorld", nullptr, "SHORT WORLD SHADERS", "CITY, CARS AND PEOPLE WITH LESS WORK FOR EACH PIXEL"},
	{&Options::thinMirror, "thinMirror", nullptr, "MIRROR WITHOUT SPECKS", "LEAVE OUT WHAT IS UNDER 6*6 PIXELS IN WHAT CARS REFLECT", &Options::ownMirror},
	{&Options::leanSprites, "leanSprites", nullptr, "LEAN SPRITES", "SHORTER PROGRAMS FOR RAIN AND LIGHTS, NO BLACK ONES"},
	{&Options::smallRain, "smallRain", nullptr, "RAIN IN A SMALL PICTURE", "THE SHEETS OF THE OLD RAIN COST THE CARD AN EIGHTH", &Options::softGlow},
	{&Options::softenPicture, "softenPicture", nullptr, "SOFTEN THE SKYLINE", "PS2 EFFECT: EDGES AGAINST THE SKY MOVE BY A PIXEL"},
	{&Options::gpuTimers, "gpuTimers", nullptr, "GPU TIMERS", "WRITE TO TRACE.BIN HOW LONG THE CARD NEEDS FOR EACH PASS"},
};
constexpr Row pace[] = {
	{&Options::pacing, "pacing", nullptr, "PICTURES ON TIME", "EACH PICTURE IS MADE FOR ITS OWN REFRESH OF THE SCREEN", &Options::drawThread},
	{&Options::steadyThirty, "steadyThirty", nullptr, "30 FPS ON TWO CORES", "AT 30, TOO, A TICK IS RECORDED AND DRAWN ON CORE 1", &Options::drawThread},
	{&Options::lateJoin, "lateJoin", nullptr, "JOIN THE CITY ON CORE 1", "THE GAME GOES ON WHILE ITS LAST TICK IS PUT TOGETHER", &Options::drawThread},
	{&Options::screenPass, "screenPass", nullptr, "LAST PASS ON THE SCREEN", "EFFECTS AND HUD WHERE THEY ARE SHOWN, WITHOUT A COPY"},
	{&Options::cardVertices, "cardVertices", nullptr, "VERTICES TO THE CARD", "SHADOWS, LIGHTS AND LETTERS WITHOUT COPIES ON THE WAY"},
	{&Options::drawAhead, "drawAhead", nullptr, "CORE 1 GOES ON DRAWING", "IT DOES NOT WAIT FOR THE CARD WITH THE PICTURE BEFORE", &Options::pacing},
};
constexpr Row tick[] = {
	{&Options::nimbleClock, "nimbleClock", nullptr, "QUICK AGAIN AT ONCE", "AFTER A HEAVY SPELL PICTURES ARE NOT PLANNED TOO LATE", &Options::pacing},
	{&Options::roomyTicks, "roomyTicks", nullptr, "ROOM FOR TWO PICTURES", "A LATE TICK WAITS A MOMENT, SO THAT TWO ARE SEEN OF IT", &Options::pacing},
	{&Options::keptGround, "keptGround", nullptr, "GROUND KEPT AS WELL", "THE FIRST MODELS OF A PASS ARE NOT TAKEN APART EACH TICK"},
	{&Options::keptFade, "keptFade", nullptr, "FADING HOUSES KEPT", "WHEN THE SECTOR CHANGES ONLY THE ALPHA IS WORKED OUT ANEW", &Options::keptGround},
	{&Options::leanTick, "leanTick", nullptr, "LEAN GAME TICK", "CARS, PEOPLE, RAYS AND SCRIPTS WITHOUT REPEATED WORK"},
	{&Options::sharedJoin, "sharedJoin", nullptr, "WAITING CORE 0 HELPS", "IT JOINS THE CITY OF ITS TICK UNTIL CORE 1 IS READY", &Options::lateJoin},
};
constexpr Row packets[] = {
	{&Options::warmQueue, "warmQueue", nullptr, "WARM PACKETS", "THE NEXT PACKET GOES WHERE CORE 2 HAS JUST READ ONE", &Options::renderWorker},
	{&Options::keptPackets, "keptPackets", nullptr, "PACKETS ONCE PER TICK", "THE SECOND PICTURE SENDS THOSE OF THE FIRST AGAIN", &Options::drawThread},
	{&Options::sortedLight, "sortedLight", nullptr, "FIRE BY ITS TEXTURES", "LIGHT ADDS UP IN ANY ORDER: ONE DRAW FOR EACH TEXTURE"},
	{&Options::sheetDepth, "sheetDepth", nullptr, "RAIN WITH A DEPTH TEST", "THE CARD LEAVES OUT WHAT IS COVERED, NOT A PROGRAM", &Options::smallRain},
	{&Options::softSprites, "softSprites", nullptr, "FLAMES IN A SMALL PICTURE", "BIG SOFT FIRE, SMOKE AND DROPS COST THE CARD AN EIGHTH", &Options::sheetDepth},
};

constexpr Row leaves[] = {
	{&Options::leafTest, "leafTest", nullptr, "SHORT LEAF SHADERS", "LEAVES AND FENCES WITH LESS WORK FOR EACH PIXEL", &Options::leanWorld},
	{&Options::leafCores, "leafCores", nullptr, "LEAVES HIDE LEAVES", "THE SOLID MIDDLES FIRST: WHAT IS BEHIND COSTS NOTHING"},
	{&Options::cutLeaves, "cutLeaves", nullptr, "CUT PALM LEAVES", "NO WORK FOR THE EMPTY HALF OF THEIR TEXTURES", &Options::leafCores},
};

struct Section {
	const char *title;
	const Row *items;
	unsigned count;
	template<unsigned N>
	constexpr Section(const char *name, const Row (&rows)[N]) : title(name), items(rows), count(N)
	{
		static_assert(N >= 1 && N <= 6, "One to six switches fit on a page");
	}
	const Row *begin() const { return items; }
	const Row *end() const { return items + count; }
};
constexpr Section sections[] = {
	{"CORE", core}, {"GAME", gameplay}, {"GRAPHICS", graphics},
	{"CACHES", caches}, {"THREADS", threads}, {"RENDER", render}, {"PIPELINE", pipeline}, {"GPU", card},
	{"SCREEN", screen}, {"PACE", pace}, {"PACKETS", packets}, {"TICK", tick}, {"LEAVES", leaves}
};
// The launcher opens on RUN: all that a normal run needs is on it.
constexpr unsigned switchPages = sizeof(sections) / sizeof(sections[0]);
constexpr unsigned runPage = 0, testsPage = switchPages + 1, pageCount = switchPages + 2;
constexpr const char *title(unsigned page)
{
	return page == runPage ? "RUN" : page == testsPage ? "TESTS" : sections[page - 1].title;
}
constexpr char path[] = REVCS_ROOT "/launch.txt";
// Counts up when the defaults change: older files must not bring back the old ones.
constexpr char profile[] = "settings=3";
// This one is still read, but for the rows that have another default since then
constexpr char formerProfile[] = "settings=2";
constexpr const char *newSince[] = { "trimSprites" };
constexpr char pointPath[] = REVCS_ROOT "/last-mark.bin";
constexpr char rateVariable[] = "VCS_FRAMERATE"; // 30: every tick is drawn directly, 0: as many pictures as fit

struct Point {
	unsigned version;
	float x, y, z;
	int heading;
	bool valid() const
	{
		// Same XY limits as CWorld::IsInWorld. Exclude script Z sentinels,
		// infinities and NaNs before the coordinates reach streaming.
		return version == 1 && x > -2400 && x < 1600 && y > -2000 && y < 2000 &&
		       z > -100 && z < 1000 && heading >= 0 && heading < 360;
	}
};
static_assert(sizeof(Point) == 20);

// Single game producer, single worker consumer. They exchange their own
// slot with a third one. Rapid marks replace the pending point without
// waiting for a write or modifying the worker's copy.
Point points[3];
constexpr unsigned dirtyPoint = 4;
std::atomic<unsigned> sharedSlot{0};

void loadPoint()
{
	lastMark = places[LastMark];
	FILE *f = fopen(pointPath, "rb");
	if(!f) return;
	Point p;
	if(fread(&p, sizeof(p), 1, f) == 1 && fgetc(f) == EOF && !ferror(f) && p.valid())
		lastMark = {lastMark.key, lastMark.label, p.x, p.y, p.z, p.heading};
	fclose(f);
}

template<class T, unsigned N>
void readChoice(unsigned char &index, const T (&items)[N], const char *value)
{
	for(unsigned i = 0; i < N; ++i)
		if(!strcmp(value, items[i].key)) index = i;
}

enum RunRow { ModeRow, SceneRow, RateRow, FilmRow, SettingsRow, RunRows };
constexpr const char *kinds[] = {"street", "scene", "scenes", "stress"}; // launch.txt, in the order of TestSetup::Kind
enum TestRow { PresetRow, PlaceRow, HeadingRow, TriggerRow, LengthRow, TestRows };

template<class T, unsigned N>
constexpr unsigned char find(const T (&items)[N], const char *key)
{
	for(unsigned i = 0; i < N; ++i){
		const char *a = items[i].key, *b = key;
		while(*a && *a == *b) ++a, ++b;
		if(*a == *b) return i;
	}
	return 0xff;
}

constexpr TestSetup street(const char *delay, bool series)
{
	return {find(presets, "noon"), find(places, "haiti"), find(directions, "135"), find(triggers, delay), series};
}
constexpr TestSetup kind(TestSetup::Kind kind)
{
	TestSetup test;
	test.kind = kind;
	return test;
}
struct Mode { const char *label, *hint; TestSetup test; };
constexpr Mode modes[] = {
	{"PLAY", "NORMAL START / LOAD MOST RECENT SAVE IF AVAILABLE", {}},
	{"STREET TEST", "LITTLE HAITI AT NOON. STAND STILL UNTIL DONE / 1 MINUTE", street("10s", false)},
	{"STREET SERIES", "SAME PLACE, EACH SWITCH OFF IN TURN. STAND STILL / 4 MINUTES", street("30s", true)},
	{"CUTSCENE", "PLAY THE ONE CHOSEN BELOW, AT ITS PLACE AND HOUR", kind(TestSetup::Scene)},
	{"ALL CUTSCENES", "FROM THE START OF A NEW GAME TO THE END / ABOUT AN HOUR", kind(TestSetup::AllScenes)},
	{"STRESS TEST", "NIGHT, RAIN, CROWDS AND EXPLOSIONS / 4 MINUTES", kind(TestSetup::Stress)},
};
constexpr unsigned modeCount = sizeof(modes) / sizeof(modes[0]);
static_assert(modes[1].test.preset != 0xff && modes[1].test.place == Haiti && modes[1].test.heading != 0xff &&
              modes[1].test.trigger != 0xff && modes[2].test.trigger != 0xff);

unsigned modeOf(const TestSetup &t) // modeCount: something else from the tests page
{
	unsigned i = 0;
	while(i < modeCount && !(modes[i].test == t)) ++i;
	return i;
}

unsigned changes(const Options &options)
{
	const Options defaults{};
	unsigned n = 0;
	for(auto &section : sections) for(auto &row : section) n += options.*row.field != defaults.*row.field;
	return n;
}

void changeRun(Options &options, unsigned row, bool left)
{
	switch(row){
	case ModeRow: {
		const unsigned now = modeOf(options.test);
		const unsigned char scene = options.test.scene;
		options.test = modes[now == modeCount ? 0 : (now + (left ? modeCount - 1 : 1)) % modeCount].test;
		options.test.scene = scene;
		break;
	}
	case SceneRow: {
		// The first press only turns to them
		const unsigned scene = options.test.kind == TestSetup::Scene ? options.test.scene + (left ? cutsceneCount - 1 : 1) : options.test.scene;
		options.test = kind(TestSetup::Scene);
		options.test.scene = scene % cutsceneCount;
		break;
	}
	case RateRow: options.unlock = !options.unlock; break;
	case FilmRow: options.films = !options.films; break;
	case SettingsRow: {
		Options defaults;
		defaults.test = options.test;
		defaults.unlock = options.unlock;
		defaults.films = options.films;
		options = defaults;
		break;
	}
	}
}

void changeTest(TestSetup &t, unsigned row, bool left)
{
	if(t.kind != TestSetup::Street){
		const unsigned char scene = t.scene;
		t = {};
		t.scene = scene;
	}
	auto cycle = [left](unsigned char &i, const auto &items, unsigned first = 0){
		const unsigned size = sizeof(items) / sizeof(items[0]);
		i = left ? (i <= first ? size - 1 : i - 1) : (i + 1 == size ? first : i + 1);
	};
	switch(row){
	case PresetRow: cycle(t.preset, presets); break;
	case PlaceRow:
		if(presets[t.preset].fixedPlace) break;
		// A weather preset with no explicit place starts at Little Haiti.
		if(t.preset && !t.place) t.place = Haiti;
		cycle(t.place, places, t.preset ? 1 : 0);
		if(t.place == LastMark && lastMark.heading < 0) cycle(t.place, places, t.preset ? 1 : 0);
		break;
	case HeadingRow: if(t.active()) cycle(t.heading, directions); break;
	case TriggerRow: if(t.active()) cycle(t.trigger, triggers); break;
	case LengthRow: if(t.active()) t.series = !t.series; break;
	}
	if(!t.active()) t.series = false;
}

void normalize(Options &options)
{
	for(auto &section : sections)
		for(auto &row : section)
			if(!row.available(options)) options.*row.field = false;
	if(options.audioOne) options.audioFlex = false;
}

void toggle(Options &options, const Row &row)
{
	if(!row.available(options)) return;
	bool &value = options.*row.field;
	value = !value;
	if(row.field == &Options::audioFlex && value) options.audioOne = false;
	normalize(options);
}

void load(Options &options)
{
	loadPoint();
	// An existing choice takes precedence for that row only. Missing or
	// malformed rows retain the env.txt value or the caller's default.
	for(auto &row : core) if(row.variable)
		if(const char *s = getenv(row.variable))
			if(!strcmp(s, "0") || !strcmp(s, "1")) options.*row.field = (*s == '1');
	if(const char *s = getenv(rateVariable)) options.unlock = atoi(s) != 30;
	FILE *f = fopen(path, "r");
	if(!f) return normalize(options);
	char line[80];
	bool first = true, former = false;
	while(fgets(line, sizeof(line), f)){
		line[strcspn(line, "\r\n")] = 0;
		if(first) former = !strcmp(line, formerProfile);
		if(first && !former && strcmp(line, profile)){
			fprintf(stderr, "trace: launch.txt is from an older version, starting with the defaults\n");
			break;
		}
		first = false;
		char *value = strchr(line, '=');
		if(!value) continue;
		*value++ = 0;
		if(!strcmp(line, "preset")) readChoice(options.test.preset, presets, value);
		if(!strcmp(line, "place")) readChoice(options.test.place, places, value);
		if(!strcmp(line, "heading")) readChoice(options.test.heading, directions, value);
		if(!strcmp(line, "trigger")) readChoice(options.test.trigger, triggers, value);
		if(!strcmp(line, "run"))
			for(unsigned i = 0; i < sizeof(kinds) / sizeof(kinds[0]); ++i)
				if(!strcmp(value, kinds[i])) options.test.kind = TestSetup::Kind(i);
		if(!strcmp(line, "scene"))
			for(unsigned i = 0; i < cutsceneCount; ++i)
				if(!strcmp(value, cutscenes[i].name)) options.test.scene = i;
		if(strcmp(value, "0") && strcmp(value, "1")) continue;
		if(former && std::any_of(std::begin(newSince), std::end(newSince), [&](const char *key){ return !strcmp(key, line); })) continue;
		if(!strcmp(line, "series")) options.test.series = *value == '1';
		if(!strcmp(line, "unlock")) options.unlock = *value == '1';
		if(!strcmp(line, "films")) options.films = *value == '1';
		for(auto &section : sections) for(auto &row : section)
			if(!strcmp(line, row.key)) options.*row.field = (*value == '1');
	}
	fclose(f);
	auto &t = options.test;
	if(t.kind != TestSetup::Street){
		const TestSetup read = t;
		t = kind(read.kind);
		t.scene = read.scene;
	}else if(!t.active() || (t.place == LastMark && lastMark.heading < 0)){
		const unsigned char scene = t.scene;
		t = {};
		t.scene = scene;
	}
	normalize(options);
}

bool save(const Options &options)
{
	FILE *f = fopen(path, "w");
	if(!f) return false;
	fprintf(f, "%s\nunlock=%d\nfilms=%d\n", profile, options.unlock, options.films);
	for(auto &section : sections) for(auto &row : section)
		fprintf(f, "%s=%d\n", row.key, options.*row.field);
	const auto &t = options.test;
	fprintf(f, "preset=%s\nplace=%s\nheading=%s\ntrigger=%s\nseries=%d\n", presets[t.preset].key,
	        places[t.place].key, directions[t.heading].key, triggers[t.trigger].key, t.series);
	fprintf(f, "run=%s\nscene=%s\n", kinds[t.kind], cutscenes[t.scene].name);
	const bool ok = !ferror(f);
	return fclose(f) == 0 && ok;
}

constexpr int width = 960, height = 544;
using Color = std::uint32_t; // A8B8G8R8
constexpr Color background = 0xff21160e, highlight = 0xff483325;
constexpr Color white = 0xfffbf6ef, dim = 0xffcdb39c, mint = 0xffcaea54, amber = 0xff5cc4ff;
constexpr unsigned page = 2 * 1024 * 1024 / sizeof(Color); // 256 KiB CDRAM alignment
static_assert(width * height <= page);

struct Canvas {
	Color *pixels;

	void rect(int x, int y, int w, int h, Color color)
	{
		for(int i = y; i < y+h; i++) std::fill_n(pixels + width*i + x, w, color);
	}

	void text(int x, int y, const char *s, Color color, int scale = 2)
	{
		for(; *s && x + 5*scale <= width; s++, x += 6*scale){
			const auto *glyph = vcs::vita::font5x7::glyph_for(*s);
			if(!glyph) continue;
			for(int i = 0; i < 7; i++)
				for(int j = 0; j < 5; j++)
					if(glyph->rows[i] & (0x10 >> j)) rect(x+j*scale, y+i*scale, scale, scale, color);
		}
	}

	// A page of choices: name and hint on the left, what is chosen on the right.
	struct Value { const char *name, *value, *hint; bool editable; };
	template<unsigned N>
	void drawValues(const Value (&rows)[N], unsigned cursor)
	{
		constexpr int step = N > 3 ? 294 / N : 90;
		for(unsigned i = 0; i < N; ++i){
			const Value &row = rows[i];
			const int y = 110 + step*i, line = y + step/2 - 22;
			if(i == cursor){
				rect(32, y, 896, step-3, highlight);
				rect(32, y, 5, step-3, amber);
				text(52, line, ">", amber, 3);
			}
			text(88, line, row.name, i == cursor ? amber : white, 3);
			text(888 - 18*int(strlen(row.value)), line, row.value, row.editable ? mint : dim, 3);
			text(88, line+28, row.hint, dim);
		}
	}

	void drawRun(const Options &options, unsigned changed, unsigned cursor)
	{
		const unsigned mode = modeOf(options.test);
		char count[16];
		snprintf(count, sizeof(count), "%u CHANGED", changed);
		const Cutscene &scene = cutscenes[options.test.scene];
		char about[64];
		snprintf(about, sizeof(about), "%s / %02d:%02d / %u OF %u", scene.name, scene.hour, scene.minute, options.test.scene + 1, cutsceneCount);
		const Value rows[RunRows] = {
			{"RUN", mode < modeCount ? modes[mode].label : "OWN TEST",
			 mode < modeCount ? modes[mode].hint : "AS SET ON THE TESTS PAGE", true},
			{"CUTSCENE", options.test.kind == TestSetup::Scene ? scene.mission : "-", options.test.kind == TestSetup::Scene ? about :
			 "LEFT/RIGHT CHOOSES ONE OF THEM", true},
			{"FRAME RATE", options.unlock ? "UNLOCKED" : "30", options.unlock ?
			 "UP TO 60 PICTURES A SECOND: MORE THAN ONE FOR EACH TICK" : "ONE PICTURE FOR EACH TICK OF THE GAME, AS ON THE PS2", true},
			{"INTRO MOVIES", options.films ? "ON" : "OFF", options.test.active() ? "NOT BEFORE A TEST" : options.films ?
			 "X SKIPS ONE" : "STRAIGHT TO THE GAME", true},
			{"SETTINGS", changed ? count : "FASTEST", changed ?
			 "X PUTS THE FASTEST KNOWN SET BACK" : "THE FASTEST KNOWN SET. OTHER PAGES ARE FOR EXPERIMENTS", changed != 0},
		};
		drawValues(rows, cursor);
	}

	void drawTests(const TestSetup &t, unsigned cursor)
	{
		const auto &preset = presets[t.preset];
		const auto &place = t.destination();
		const bool active = t.street();
		char direction[24] = "PSP / KEEP";
		if(t.degrees() >= 0)
			snprintf(direction, sizeof(direction), "%s / %d DEG", t.marked() ? "MARK" : "PSP", t.degrees());
		char coords[64];
		if(t.marked()) snprintf(coords, sizeof(coords), "X %.2f  Y %.2f  Z %.2f / NEW GAME", place.x, place.y, place.z);
		const char *inactive = "SELECT A PLACE OR PRESET FIRST";
		const Value rows[TestRows] = {
			{"PRESET", preset.label, preset.hint, true},
			{"START AT", place.label, preset.fixedPlace ?
			 "FIXED BY EXPLOSION COORDINATES / CHANGE PRESET TO UNLOCK" :
			 t.marked() ? coords :
			 active ? "NEW GAME / SKIP INTRO / KEEP SAVE FILES" : "NORMAL START / LOAD MOST RECENT SAVE IF AVAILABLE",
			 !preset.fixedPlace},
			{"HEADING", !active ? "-" : t.heading ? directions[t.heading].label : direction,
			 t.marked() ? "SAVED HEADING OR A FIXED TURN IN STEPS OF 45 DEGREES" :
			 active ? "PSP DEFAULT OR A FIXED TURN IN STEPS OF 45 DEGREES" : inactive, active},
			{"START TEST", active ? triggers[t.trigger].label : "-",
			 active ? triggers[t.trigger].hint : inactive, active},
			{"LENGTH", !active ? "-" : t.series ? "3 MIN SERIES" : "20 S", !active ? inactive : t.series ?
			 "EACH SWITCH OFF FOR A MOMENT, IN TURN. MEASURES THEM ALL" : "ONE SET OF SWITCHES", active},
		};
		drawValues(rows, cursor);
	}

	void draw(const Options &options, unsigned selected, unsigned cursor)
	{
		std::fill_n(pixels, width*height, background);
		text(44, 19, "REVCS", white, 4);
		text(188, 19, "TRACE", mint, 4);
#ifdef REVCS_VITA_VERSION
		constexpr char version[] = REVCS_VITA_VERSION;
		text(328, 32, version, dim);
#endif
		rect(642, 32, 10, 10, mint);
		text(664, 30, "FRAME LOG ALWAYS ON", mint);

		// Dots identify sections with non-default settings, including those
		// hidden on another page when the next capture is started.
		text(44, 72, "[L]", amber);
		text(880, 72, "[R]", amber);
		const Options defaults{};
		// Give each title the same padding on both sides, including the
		// eight-letter tabs that would touch in a fixed-width strip.
		int pad = 768;
		for(unsigned i = 0; i < pageCount; ++i) pad -= 12 * int(strlen(title(i)));
		pad /= int(pageCount);
		int nextX = 96;
		for(unsigned i = 0; i < pageCount; i++){
			const int x = nextX;
			const bool active = i == selected;
			const int tabWidth = pad + 12 * int(strlen(title(i)));
			nextX += tabWidth;
			if(active){
				rect(x, 60, tabWidth, 38, highlight);
				rect(x, 95, tabWidth, 3, mint);
			}
			text(x + pad/2, 72, title(i), active ? mint : dim);
			bool changed = i == testsPage && options.test.street();
			if(i != runPage && i != testsPage)
				for(auto &row : sections[i-1]) changed |= options.*row.field != defaults.*row.field;
			if(changed) rect(x + tabWidth - 10, 63, 7, 7, amber);
		}

		const unsigned changed = changes(options);
		if(selected == runPage) drawRun(options, changed, cursor);
		else if(selected == testsPage) drawTests(options.test, cursor);
		else drawSwitches(options, sections[selected-1], cursor);

		const auto &t = options.test;
		char status[80];
		snprintf(status, sizeof(status), "A/B  %u CHANGED", changed);
		text(44, 420, status, changed ? amber : mint);
		text(262, 420, !t.active() ? "TEST ONE CHANGE AT A TIME" : !t.street() ? "AUTO TEST / DO NOT TOUCH" : t.series ? "SERIES / 180 GAME SECONDS" :
		     "AUTO TEST / 20 GAME SECONDS", white);
		text(676, 420, "UX0:DATA/REVCS/LOGS/", dim);
		if(t.street()){
			char angle[12] = "KEEP";
			if(t.degrees() >= 0) snprintf(angle, sizeof(angle), "%d DEG", t.degrees());
			snprintf(status, sizeof(status), "%s / %s / %s / %s", t.destination().label, angle,
			         t.preset ? presets[t.preset].label : "NO EFFECTS", triggers[t.trigger].label);
			text(44, 447, status, mint);
		}else text(44, 447, "TAP CENTER TO CYCLE HUD / SELECT+R SAVES AN OUTDOOR MARK FOR TESTS", dim);
		rect(44, 476, 872, 2, highlight);
		text(44, 503, "UP/DOWN", amber);
		text(140, 503, "MOVE", white);
		if(selected == runPage || selected == testsPage){
			text(210, 503, "LEFT/RIGHT", amber);
			text(342, 503, "SET", white);
		}else{
			text(210, 503, "X", amber);
			text(234, 503, "TOGGLE", white);
		}
		text(408, 503, selected == testsPage ? "SQUARE" : "TRIANGLE", amber);
		if(selected == testsPage) text(492, 503, "CLEAR TEST", white);
		else text(516, 503, "RESET ALL", white);
		rect(640, 487, 276, 46, mint);
		text(652, 503, "START   SAVE AND PLAY", background);
	}

	void drawSwitches(const Options &options, const Section &section, unsigned cursor)
	{
		const Options defaults{};
		const int step = 294 / section.count;
		for(unsigned i = 0; i < section.count; i++){
			const int y = 108 + step*i;
			const auto &row = section.items[i];
			const bool on = options.*row.field;
			if(i == cursor){
				rect(32, y, 896, step-2, highlight);
				rect(32, y, 5, step-2, amber);
				text(52, y + step/2 - 11, ">", amber, 3);
			}
			text(88, y + step/2 - 22, row.label, i == cursor ? amber : white, 3);
			if(!row.available(options)){
				char needs[80] = "";
				for(auto &page : sections) for(auto &other : page)
					if(other.field == row.prerequisite)
						snprintf(needs, sizeof(needs), "NEEDS %s ON THE %s PAGE", other.label, page.title);
				text(88, y + step/2 + 6, needs, amber);
			}else text(88, y + step/2 + 6, row.hint, dim);
			if(on != defaults.*row.field) rect(786, y + step/2 - 4, 8, 8, amber);
			const Color state = on ? mint : dim;
			text(808, y + step/2 - 11, "[    ]", state, 3);
			text(on ? 844 : 835, y + step/2 - 11, on ? "ON" : "OFF", state, 3);
		}
	}
};

// Alternate the displayed page only when a setting or selection changes.
bool choose(Options &options, Color *pixels)
{
	sceCtrlSetSamplingMode(SCE_CTRL_MODE_DIGITAL);
	SceCtrlData pad{};
	unsigned previous = ~0u; // ignore buttons held while leaving LiveArea
	unsigned selected = runPage, cursors[pageCount]{}, missed = 0, back = 0;
	unsigned powerTickIn = 0;
	bool dirty = true;
	for(;;){
		if(dirty){
			Canvas canvas{pixels + back};
			canvas.draw(options, selected, cursors[selected]);
			SceDisplayFrameBuf frame{};
			frame.size = sizeof(frame);
			frame.base = canvas.pixels;
			frame.pitch = frame.width = width;
			frame.height = height;
			frame.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
			if(sceDisplaySetFrameBuf(&frame, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0) return false;
			back ^= page;
			dirty = false;
		}
		if(sceDisplayWaitVblankStart() < 0) return false;
		// The idle launcher redraws only on input. This loop runs every vblank.
		if(powerTickIn == 0){
			sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
			powerTickIn = 60;
		}
		--powerTickIn;
		if(sceCtrlPeekBufferPositive(0, &pad, 1) <= 0){
			if(++missed >= 120) return false;
			continue;
		}
		missed = 0;
		const unsigned pressed = pad.buttons & ~previous;
		previous = pad.buttons;
		if(!pressed) continue;
		if(pressed & SCE_CTRL_START) return true;
		const unsigned count = selected == runPage ? unsigned(RunRows) : selected == testsPage ? unsigned(TestRows) : sections[selected-1].count;
		unsigned &cursor = cursors[selected];
		if(pressed & SCE_CTRL_TRIANGLE) options = Options{};
		else if(selected == testsPage && (pressed & SCE_CTRL_SQUARE)) options.test = {};
		else if(pressed & SCE_CTRL_LTRIGGER) selected = (selected + pageCount-1) % pageCount;
		else if(pressed & SCE_CTRL_RTRIGGER) selected = (selected + 1) % pageCount;
		else if(pressed & SCE_CTRL_UP) cursor = (cursor + count-1) % count;
		else if(pressed & SCE_CTRL_DOWN) cursor = (cursor + 1) % count;
		else if(pressed & (SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_LEFT | SCE_CTRL_RIGHT)){
			if(selected == runPage) changeRun(options, cursor, pressed & SCE_CTRL_LEFT);
			else if(selected == testsPage) changeTest(options.test, cursor, pressed & SCE_CTRL_LEFT);
			else toggle(options, sections[selected-1].items[cursor]);
		}else continue;
		dirty = true;
	}
}

bool show(Options &options)
{
	const SceUID block = sceKernelAllocMemBlock("reVCS menu", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW,
	                                           2 * page * sizeof(Color), nullptr);
	if(block < 0) return false;
	void *base = nullptr;
	bool confirmed = false;
	if(sceKernelGetMemBlockBase(block, &base) >= 0 && base){
		confirmed = choose(options, static_cast<Color *>(base));
		// Stop scanout before returning CDRAM to the game's graphics allocator.
		sceDisplaySetFrameBuf(nullptr, SCE_DISPLAY_SETBUF_NEXTFRAME);
		sceDisplayWaitVblankStart();
		sceDisplayWaitVblankStart();
	}
	sceKernelFreeMemBlock(block);
	return confirmed;
}

} // namespace

void queuePoint(float x, float y, float z, int heading)
{
	static unsigned slot = 1;
	const Point p{1, x, y, z, heading};
	if(!p.valid()) return;
	points[slot] = p;
	slot = sharedSlot.exchange(slot | dirtyPoint) & ~dirtyPoint;
}

void flushPoint()
{
	static unsigned slot = 2;
	if(!(sharedSlot.load() & dirtyPoint)) return;
	slot = sharedSlot.exchange(slot) & ~dirtyPoint;
	FILE *f = fopen(pointPath, "wb");
	if(f){
		const bool ok = fwrite(&points[slot], sizeof(Point), 1, f) == 1;
		if(fclose(f) == 0 && ok) return;
	}
	fprintf(stderr, "trace: could not save %s\n", pointPath);
}

int describeOptions(char *out, unsigned capacity, const Options &options)
{
	int length = 0;
	for(auto &section : sections) for(auto &row : section){
		const unsigned room = unsigned(length) < capacity ? capacity - length : 0;
		const int n = snprintf(room ? out + length : nullptr, room, "%s%s:%d", length ? " " : "",
		                       row.key, options.*row.field);
		if(n < 0) return -1;
		length += n;
	}
	const auto &t = options.test;
	char last[160];
	int n = snprintf(last, sizeof(last), " unlock:%d films:%d", options.unlock, options.films);
	if(t.kind == TestSetup::Scene) n += snprintf(last + n, sizeof(last) - n, " run:scene scene:%s", cutscenes[t.scene].name);
	else if(t.kind != TestSetup::Street) n += snprintf(last + n, sizeof(last) - n, " run:%s", kinds[t.kind]);
	if(t.street())
		n += snprintf(last + n, sizeof(last) - n, " place:%s heading:%d preset:%s trigger:%s series:%d",
		              t.destination().key, t.degrees(), presets[t.preset].key, triggers[t.trigger].key, t.series);
	const unsigned room = unsigned(length) < capacity ? capacity - length : 0;
	n = snprintf(room ? out + length : nullptr, room, "%s", last);
	return n < 0 ? -1 : length + n;
}

void launchMenu(Options &options)
{
	load(options);
	Options edited = options;
	const bool confirmed = show(edited);
	if(confirmed) options = edited;
	else {
		options.test = {};
		fprintf(stderr, "trace: menu unavailable, using last switches without automatic tests\n");
	}
	for(auto &row : core){
		if(!row.variable) continue;
		if(!setenv(row.variable, options.*row.field ? "1" : "0", 1)) continue;
		// If newlib could not grow the environment, describe what the engine
		// will actually read in the trace header, using its default of ON.
		const char *s = getenv(row.variable);
		options.*row.field = !s || (row.field == &Options::direct ? atoi(s) != 0 :
		                            row.field == &Options::overlay ? strcmp(s, "0") != 0 : *s != '0');
		fprintf(stderr, "trace: could not set %s, using %d\n", row.variable, options.*row.field);
	}
	setenv("VCS_MOVIES", options.films && !options.test.active() ? "1" : "0", 1);	// Kernel.cpp
	if(setenv(rateVariable, options.unlock ? "0" : "30", 1)){
		const char *s = getenv(rateVariable);
		options.unlock = !s || atoi(s) != 30;
		fprintf(stderr, "trace: could not set %s, unlock is %d\n", rateVariable, options.unlock);
	}
	normalize(options);
	if(confirmed && !save(options)) fprintf(stderr, "trace: could not save " REVCS_ROOT "/launch.txt\n");
}

}
