// Run the launcher itself against a mock display and a stream of pad samples.
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <filesystem>
#include <vector>

using SceUID = int;
enum { SCE_CTRL_START=1, SCE_CTRL_TRIANGLE=2, SCE_CTRL_UP=4, SCE_CTRL_DOWN=8,
       SCE_CTRL_CROSS=16, SCE_CTRL_CIRCLE=32, SCE_CTRL_LEFT=64, SCE_CTRL_RIGHT=128,
       SCE_CTRL_LTRIGGER=256, SCE_CTRL_RTRIGGER=512, SCE_CTRL_SQUARE=1024 };
enum { SCE_CTRL_MODE_DIGITAL, SCE_DISPLAY_PIXELFORMAT_A8B8G8R8,
       SCE_DISPLAY_SETBUF_NEXTFRAME, SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW };
struct SceDisplayFrameBuf { unsigned size, pitch, width, height, pixelformat; void *base; };
struct SceCtrlData { unsigned buttons; };

static std::vector<unsigned> input;
static std::vector<std::uint32_t> memory;
static void *displayed;
static unsigned shown;
static int fail;
static unsigned powerTicks;
enum { SCE_KERNEL_POWER_TICK_DEFAULT = 0 };
static int sceKernelPowerTick(int type)
{
	assert(type == SCE_KERNEL_POWER_TICK_DEFAULT);
	++powerTicks;
	return 0;
}

static int sceKernelAllocMemBlock(const char *, int, unsigned bytes, void *)
{
	assert(memory.empty());
	if(fail == 1) return -1;
	memory.resize(bytes / 4);
	return 9;
}

static int sceKernelGetMemBlockBase(int id, void **base)
{
	assert(id == 9);
	*base = memory.data();
	return fail == 2 ? -1 : 0;
}

static void sceKernelFreeMemBlock(int id)
{
	assert(id == 9 && !displayed && !memory.empty());
	memory.clear();
}

static int sceDisplaySetFrameBuf(SceDisplayFrameBuf *frame, int)
{
	if(frame){
		if(fail == 3) return -1;
		assert(frame->base != displayed && frame->pitch == 960 && frame->height == 544);
		assert(static_cast<std::uint32_t *>(frame->base) + 960*544 <= memory.data() + memory.size());
		shown++;
	}
	displayed = frame ? frame->base : nullptr;
	return 0;
}

static int sceDisplayWaitVblankStart() { return 0; }
static void sceCtrlSetSamplingMode(int) {}
static int sceCtrlPeekBufferPositive(int, SceCtrlData *pad, int)
{
	if(input.empty()) return -1;
	pad->buttons = input.front();
	input.erase(input.begin());
	return 1;
}

#define REVCS_VITA_VERSION "0.16-trace"
#include "../platform/trace_menu.cpp"

int main()
{
	using namespace revcs::trace;
	namespace fs = std::filesystem;
	char root[] = "/tmp/revcs-launch-XXXXXX";
	auto old = fs::current_path();
	assert(mkdtemp(root));
	fs::current_path(root);
	fs::create_directories(REVCS_ROOT);
	for(auto &row : core) if(row.variable) unsetenv(row.variable);
	unsetenv(rateVariable);
	for(auto &section : sections) for(auto &row : section){
		assert(strlen(row.label) <= 38 && strlen(row.hint) <= 57);
	}
	for(auto &mode : modes) assert(strlen(mode.label) <= 22 && strlen(mode.hint) <= 69);
	for(unsigned i = 0; i < cutsceneCount; ++i){
		const Cutscene &scene = cutscenes[i];
		assert(strlen(scene.mission) <= 28 && strlen(scene.name) < 9 && scene.hour < 24 && scene.minute < 60 && scene.weather < 7);
		assert(!i || scene.entry); // INTRO alone is not in the game's list
		for(const char *c = scene.mission; *c; ++c) assert(*c == ' ' || vcs::vita::font5x7::glyph_for(*c));
	}
	assert(cutsceneCount == 49 && cutsceneCount + stressCount < 256);
	for(auto &place : stressPlaces) assert(strlen(place.key) < 11 && place.heading >= 0 && place.heading < 360);

	const Options defaults{};
	const char *expected = "direct:1 timing:1 city:1 overlay:1 scriptArgs:1 sample:1 lazyBones:1 animCache:1 "
		"randomRate:1 particleRate:1 pedPush:1 aiTicks:1 softAlpha:0 trimSprites:1 scale75:0 "
		"drawTimers:0 waterMeshes:1 cityMerge:0 skipReplaySetup:1 uniformMatrixCache:1 waveNoiseCache:1 "
		"parallelWater:1 parallelCity:1 backgroundPrep:1 audioFlex:0 traceFlex:0 syncDisc:0 audioOne:0 renderWorker:1 drawThread:1 "
		"meshPassCache:1 fastBoxCull:1 deepQueue:1 boneUploads:1 asyncSwap:1 asyncUploads:1 "
		"precompiledMaterials:1 nativeCity:1 staticUniforms:1 gxmVariants:1 prebuiltCommands:1 sectorPrewarm:1 "
		"leanEffects:1 glowInFilter:1 softGlow:1 leanDepth:1 tickMirror:1 ownMirror:1 leanWorld:1 thinMirror:1 leanSprites:1 smallRain:1 softenPicture:0 gpuTimers:1 pacing:1 steadyThirty:1 lateJoin:1 screenPass:1 cardVertices:1 drawAhead:1 "
		"warmQueue:1 keptPackets:1 sortedLight:1 sheetDepth:1 softSprites:1 nimbleClock:1 roomyTicks:1 keptGround:1 keptFade:1 leanTick:1 sharedJoin:1 leafTest:1 leafCores:1 cutLeaves:1 unlock:0 films:1";
	char text[1536], shortText[8];	// as large as in trace_vita.cpp
	const int size = describeOptions(text, sizeof(text), defaults);
	assert(size == (int)strlen(expected) && !strcmp(text, expected));
	assert(describeOptions(nullptr, 0, defaults) == size);
	assert(describeOptions(shortText, sizeof(shortText), defaults) == size && !strcmp(shortText, "direct:"));

	// Ignore the first button held from LiveArea, wrap and toggle once per press.
	setenv("VCS_GL_DIRECT", "0", 1);
	Options current;
	current.timing = false;
	input = {SCE_CTRL_CROSS, SCE_CTRL_CROSS, 0, SCE_CTRL_RTRIGGER, SCE_CTRL_UP, SCE_CTRL_CROSS,
	         SCE_CTRL_CROSS, SCE_CTRL_DOWN, 0, SCE_CTRL_DOWN, 0, SCE_CTRL_DOWN,
	         SCE_CTRL_RIGHT, SCE_CTRL_START};
	launchMenu(current);
	assert(input.empty() && shown == 8 && memory.empty());
	assert(!current.unlock && !strcmp(getenv(rateVariable), "30"));
	assert(!current.direct && !current.timing && !current.city && current.overlay && !current.sample);
	for(auto &row : core){
		if(!row.variable) continue;
		assert(!strcmp(getenv(row.variable), current.*row.field ? "1" : "0"));
		setenv(row.variable, "1", 1);
	}
	assert(fs::exists(path));

	// A failed launcher must leave stored values intact and release its display.
	for(fail = 1; fail <= 4; fail++){
		Options restored;
		launchMenu(restored);
		assert(memory.empty() && !displayed);
		for(auto &section : sections) for(auto &row : section)
			assert(restored.*row.field == current.*row.field);
	}
	fail = 0;
	// Switch pages, wrap through gameplay's sixth option and try to turn
	// on a disabled experiment. Each page retains its own cursor.
	const unsigned L = SCE_CTRL_LTRIGGER, R = SCE_CTRL_RTRIGGER, X = SCE_CTRL_CROSS;
	const unsigned up = SCE_CTRL_UP, down = SCE_CTRL_DOWN, left = SCE_CTRL_LEFT, right = SCE_CTRL_RIGHT;
	input = {0, R, 0, R, up, X, R, down, X, L, X, SCE_CTRL_START};
	launchMenu(current);
	assert(!current.timing && !current.aiTicks && !current.trimSprites);
	input = {0, R, down, X, R, up, X, up, X, up, X, up, X, SCE_CTRL_START};
	launchMenu(current);
	assert(current.timing && current.aiTicks && current.randomRate && current.particleRate && current.pedPush);
	input = {0, R, down, X, SCE_CTRL_START};
	launchMenu(current);
	assert(!current.aiTicks && !current.randomRate && !current.particleRate && !current.pedPush);

	// Switching audio affinity in either direction clears the other choice.
	input = {0, L, 0, L, 0, L, 0, L, 0, L, 0, L, 0, L, 0, L, 0, L, 0, L, X, up, 0, up, 0, up, X, SCE_CTRL_START};
	launchMenu(current);
	assert(!current.audioFlex && current.audioOne && !current.trimSprites);
	input = {0, L, 0, L, 0, L, 0, L, 0, L, 0, L, 0, L, 0, L, 0, L, 0, L, X, SCE_CTRL_START};
	launchMenu(current);
	assert(current.audioFlex && !current.audioOne);
	input = {0, L, SCE_CTRL_TRIANGLE, SCE_CTRL_START};
	launchMenu(current);
	for(auto &section : sections) for(auto &row : section)
		assert(current.*row.field == defaults.*row.field);
	for(auto &row : core) if(row.variable) assert(!strcmp(getenv(row.variable), "1"));

	// Change graphics and cache options, relaunch with saved options, then
	// restore the baseline before selecting an automatic test.
	input = {0, R, 0, R, 0, R, up, X, R, X, down, X, down, X, SCE_CTRL_START};
	launchMenu(current);
	assert(current.cityMerge && !current.skipReplaySetup && !current.uniformMatrixCache && !current.waveNoiseCache);
	Options saved;
	input = {0, SCE_CTRL_START};
	launchMenu(saved);
	assert(saved.cityMerge && !saved.skipReplaySetup && !saved.uniformMatrixCache && !saved.waveNoiseCache);
	input = {0, R, down, 0, down, X, R, 0, R, up, X, SCE_CTRL_START};
	launchMenu(current);
	assert(!current.city && !current.cityMerge);
	input = {0, SCE_CTRL_TRIANGLE, SCE_CTRL_START};
	launchMenu(current);
	assert(!current.cityMerge && current.skipReplaySetup && current.uniformMatrixCache && current.waveNoiseCache);

	// The new switches can be combined and their saved profile survives a launch.
	// Both rows of the glow need the short shaders: without them they do nothing. The fading houses need the ground that is kept in the same way.
	input = {0, L, 0, L, X, down, X, 0, L, X, down, X, down, X, down, 0, down, X, L, X, down, X, down, X, L, X, down, X, down, X, down, X, down, X, 0, L, X, down, X, down, X, down, X, down, X, down, X, 0, L, down, X, down, X, up, 0, up, X, down, X, down, X, down, X, down, X, down, X,
	         L, X, down, X, down, X, down, X, down, X, down, X,
	         L, X, down, X, down, X, down, X, down, X, down, X, L, up, X, up, X, L, up, X, up, X, up, X, SCE_CTRL_START};
	launchMenu(current);
	assert(!current.parallelWater && !current.parallelCity && !current.backgroundPrep && !current.renderWorker && !current.drawThread);
	input = {0, SCE_CTRL_START};
	launchMenu(saved);
	assert(!saved.parallelWater && !saved.parallelCity && !saved.backgroundPrep && !saved.renderWorker && !saved.drawThread);
	assert(!saved.meshPassCache && !saved.fastBoxCull && !saved.deepQueue && !saved.boneUploads &&
	       !saved.asyncSwap && !saved.asyncUploads);
	for(auto &row : pipeline) assert(saved.*row.field != defaults.*row.field);
	for(auto &row : card) assert(saved.*row.field != defaults.*row.field);
	for(auto &row : screen) assert(saved.*row.field != defaults.*row.field);
	for(auto &row : pace) assert(saved.*row.field != defaults.*row.field);
	for(auto &row : packets) assert(saved.*row.field != defaults.*row.field);
	for(auto &row : tick) assert(saved.*row.field != defaults.*row.field);
	for(auto &row : leaves) assert(saved.*row.field != defaults.*row.field);
	input = {0, SCE_CTRL_TRIANGLE, SCE_CTRL_START};
	launchMenu(current);
	assert(current.parallelWater && current.parallelCity && current.backgroundPrep && current.renderWorker && current.drawThread);
	assert(current.meshPassCache && current.fastBoxCull && current.deepQueue && current.boneUploads &&
	       current.asyncSwap && current.asyncUploads);
	for(auto &row : pipeline) assert(current.*row.field == defaults.*row.field);
	for(auto &row : card) assert(current.*row.field == defaults.*row.field);
	for(auto &row : screen) assert(current.*row.field == defaults.*row.field);
	for(auto &row : pace) assert(current.*row.field == defaults.*row.field);
	for(auto &row : packets) assert(current.*row.field == defaults.*row.field);
	for(auto &row : tick) assert(current.*row.field == defaults.*row.field);
	for(auto &row : leaves) assert(current.*row.field == defaults.*row.field);

	// RUN is the page the launcher opens on. The street test and the series
	// are two presses away and survive a relaunch, as does the frame rate.
	assert(modeOf(current.test) == 0 && !changes(current));
	input = {0, X, SCE_CTRL_START};
	launchMenu(current);
	assert(modeOf(current.test) == 1 && current.test.active() && !current.test.series);
	assert(current.test.degrees() == 135 && &current.test.destination() == &places[Haiti]);
	assert(presets[current.test.preset].hour == 12 && triggers[current.test.trigger].delayMs == 10000);
	input = {0, X, 0, down, 0, down, X, SCE_CTRL_START};
	launchMenu(saved);
	assert(modeOf(saved.test) == 2 && saved.test.series && triggers[saved.test.trigger].delayMs == 30000);
	assert(saved.unlock && !strcmp(getenv(rateVariable), "0"));
	describeOptions(text, sizeof(text), saved);
	assert(strstr(text, " softenPicture:0 gpuTimers:1 pacing:1 steadyThirty:1 lateJoin:1 screenPass:1 cardVertices:1 drawAhead:1 warmQueue:1 keptPackets:1 sortedLight:1 sheetDepth:1 softSprites:1 nimbleClock:1 roomyTicks:1 keptGround:1 keptFade:1 leanTick:1 sharedJoin:1 leafTest:1 leafCores:1 cutLeaves:1 unlock:1 films:1 place:haiti heading:135 preset:noon trigger:30s series:1"));
	// Changing the length on the tests page makes it a test of one's own.
	// SETTINGS returns only the switches to the defaults.
	input = {0, L, up, X, SCE_CTRL_START};
	launchMenu(saved);
	assert(modeOf(saved.test) == modeCount && !saved.test.series && saved.unlock);
	input = {0, R, X, SCE_CTRL_START};
	launchMenu(saved);
	assert(!saved.direct && changes(saved) == 1);
	input = {0, up, X, SCE_CTRL_START};
	launchMenu(saved);
	assert(saved.direct && !changes(saved) && saved.unlock && saved.test.place == Haiti);
	input = {0, X, 0, down, 0, down, X, SCE_CTRL_START};
	launchMenu(saved);
	assert(modeOf(saved.test) == 0 && !saved.test.active() && !saved.unlock);
	// The films of the start: a row of their own, kept, and never before a test
	assert(saved.films && !strcmp(getenv("VCS_MOVIES"), "1"));
	input = {0, down, 0, down, 0, down, X, SCE_CTRL_START};
	launchMenu(saved);
	assert(!saved.films && !strcmp(getenv("VCS_MOVIES"), "0") && !changes(saved));
	{ Options again; input = {0, SCE_CTRL_START}; launchMenu(again); assert(!again.films); }
	input = {0, down, 0, down, 0, down, X, SCE_CTRL_START};
	launchMenu(saved);
	assert(saved.films && !strcmp(getenv("VCS_MOVIES"), "1"));
	input = {0, right, 0, right, 0, right, SCE_CTRL_START};
	launchMenu(saved);
	assert(saved.test.kind == TestSetup::Scene && saved.test.scene == 1 && !saved.test.street() && !saved.unlock);
	assert(saved.films && !strcmp(getenv("VCS_MOVIES"), "0"));
	// The row below chooses. In another mode its first press only turns to
	// the cutscenes. The choice survives a relaunch and the other modes.
	input = {0, down, right, 0, right, SCE_CTRL_START};
	launchMenu(saved);
	assert(saved.test.kind == TestSetup::Scene && saved.test.scene == 3);
	describeOptions(text, sizeof(text), saved);
	assert(strstr(text, " unlock:0 films:1 run:scene scene:JERA3") && !strstr(text, "place:"));
	input = {0, right, SCE_CTRL_START};
	launchMenu(saved);
	assert(saved.test.kind == TestSetup::AllScenes && saved.test.scenes() && modeOf(saved.test) == 4);
	describeOptions(text, sizeof(text), saved);
	assert(strstr(text, " run:scenes") && !strstr(text, "place:"));
	input = {0, right, SCE_CTRL_START};
	launchMenu(saved);
	assert(saved.test.kind == TestSetup::Stress && saved.test.active() && !saved.test.scenes());
	Options reread;
	input = {0, down, right, 0, left, 0, left, 0, left, 0, left, SCE_CTRL_START};
	launchMenu(reread);
	assert(reread.test.kind == TestSetup::Scene && reread.test.scene == cutsceneCount - 1);
	// A choice on the tests page is a street test again
	input = {0, L, down, X, SCE_CTRL_START};
	launchMenu(reread);
	assert(reread.test.street() && reread.test.place == 1 && reread.test.scene == cutsceneCount - 1);
	input = {0, L, SCE_CTRL_SQUARE, SCE_CTRL_START};
	launchMenu(saved);
	assert(!saved.test.active() && modeOf(saved.test) == 0 && !saved.unlock);
	input = {0, SCE_CTRL_LEFT, SCE_CTRL_TRIANGLE, SCE_CTRL_START};
	launchMenu(current);
	assert(modeOf(current.test) == 0 && !changes(current));

	// Tests is one L press from there. Choose Rain, then select an independent
	// place, heading and trigger. Explosions pin the correct location.
	input = {0, L, X, down, right, down, left, down, left, SCE_CTRL_START};
	launchMenu(current);
	assert(current.test.place == 3 && current.test.preset == 1);
	assert(current.test.degrees() == 315 && triggers[current.test.trigger].delayMs == 0);
	Options pinned;
	input = {0, L, right, down, left, down, right, SCE_CTRL_START};
	launchMenu(pinned);
	assert(pinned.test.place == 3 && pinned.test.preset == 2 && pinned.test.degrees() == 135);
	assert(&pinned.test.destination() == &places[Haiti]);
	const auto actual = describeOptions(text, sizeof(text), pinned);
	assert(actual == int(strlen(text)) && actual == describeOptions(nullptr, 0, pinned));
	assert(strstr(text, " place:haiti heading:135 preset:explosion trigger:tap series:0"));
	assert(describeOptions(shortText, sizeof(shortText), pinned) == actual);
	fail = 3;
	Options fallback;
	launchMenu(fallback);
	assert(!fallback.test.active());
	fail = 0;
	input = {0, L, left, SCE_CTRL_START};
	Options resumed;
	launchMenu(resumed);
	assert(resumed.test.place == 3 && resumed.test.preset == 1 && resumed.test.degrees() == -1);
	input = {0, R, X, L, 0, L, SCE_CTRL_SQUARE, SCE_CTRL_START};
	launchMenu(resumed);
	assert(!resumed.direct && !resumed.test.active() && !resumed.test.trigger && !resumed.test.heading);
	input = {0, L, SCE_CTRL_TRIANGLE, SCE_CTRL_START};
	launchMenu(current);
	assert(!current.test.active() && !current.test.trigger && !current.test.heading);
	TestSetup t;
	for(unsigned i = 0; i < LastMark; ++i){
		const auto &p = places[i];
		assert(&t.destination() == &p && t.degrees() == p.heading);
		assert(strlen(p.label) <= 22);
		changeTest(t, PlaceRow, false);
	}
	assert(!t.active());
	// Without a valid point LEFT skips LAST MARK. The worker coalesces
	// rapid presses and doesn't change a destination mid-game.
	changeTest(t, PlaceRow, true);
	assert(t.place == LastMark - 1);
	queuePoint(1, 2, 3, 4);
	queuePoint(-710.25f, 26.5f, 11.75f, 297);
	assert(!fs::exists(pointPath));
	flushPoint();
	assert(fs::file_size(pointPath) == 20 && lastMark.heading == -1);
	input = {0, L, down, left, SCE_CTRL_START};
	launchMenu(current);
	assert(current.test.marked() && current.test.degrees() == 297);
	assert(current.test.destination().x == -710.25f && lastMark.y == 26.5f && lastMark.z == 11.75f);
	queuePoint(10, 20, 30, 12);
	flushPoint();
	assert(current.test.degrees() == 297);
	input = {0, SCE_CTRL_START};
	Options again;
	launchMenu(again);
	assert(again.test.marked() && again.test.degrees() == 12 && again.test.destination().x == 10);
	changeTest(again.test, HeadingRow, false);
	assert(again.test.degrees() == 0);
	again.test.preset = 2;
	assert(!again.test.marked() && &again.test.destination() == &places[Haiti]);
	fs::resize_file(pointPath, 8);
	input = {0, SCE_CTRL_START};
	launchMenu(current);
	assert(!current.test.active() && lastMark.heading == -1);
	assert(!(Point{1, 1600, 2, 3, 90}.valid()));
	assert(!(Point{1, 1, 2, -100, 90}.valid()));
	assert(!(Point{1, 1, 2, 3, 360}.valid()));
	assert(!(Point{1, 1, __builtin_nanf(""), 3, 90}.valid()));
	t = {};
	for(auto &preset : presets){
		assert(&presets[t.preset] == &preset);
		assert(strlen(preset.hint) <= 68 && strlen(preset.label) <= 22);
		if(preset.cars) assert(preset.cars <= 3 && preset.fixedPlace);
		changeTest(t, PresetRow, false);
	}
	assert(!t.active());
	FILE *f = fopen(path, "w");
	assert(f);
	fputs("settings=3\r\ndirect=0\r\nsample=1x\ncity=\nunknown=0\ntiming=0\naiTicks=1\naudioOne=1\naudioFlex=1\n"
	      "animCache=0\nskipReplaySetup=0\n", f);
	fputs("place=not_a_key\npreset=999\ntrigger=5s5\nheading=-45\n", f);
	fclose(f);
	setenv("VCS_TRACE_SAMPLE", "0", 1);
	input = {0, SCE_CTRL_START};
	launchMenu(current);
	assert(!current.direct && current.city && !current.sample);
	assert(!current.test.active() && !current.test.heading && !current.test.trigger);
	assert(!current.aiTicks && current.audioOne && !current.audioFlex);
	assert(current.lazyBones && current.scriptArgs && current.uniformMatrixCache && current.waveNoiseCache);
	assert(!current.animCache && !current.skipReplaySetup);
	// The settings before these have nothing to say about a row that was off by default then. What was chosen stays. From then on the row is his
	for(int round = 0; round < 2; ++round){
		f = fopen(path, "w");
		assert(f);
		fprintf(f, "%s\nunlock=1\nanimCache=0\ntrimSprites=0\nrun=stress\n", round ? profile : formerProfile);
		fclose(f);
		unsetenv("VCS_TRACE_SAMPLE");
		input = {0, SCE_CTRL_START};
		Options kept;
		launchMenu(kept);
		assert(kept.trimSprites == !round && !kept.animCache && kept.unlock && kept.test.kind == TestSetup::Stress);
	}
	for(const char *key : newSince){
		bool known = false;
		for(auto &section : sections) for(auto &row : section) known |= !strcmp(row.key, key);
		assert(known);
	}
	setenv("VCS_TRACE_SAMPLE", "0", 1);
	// A file of an older version must not bring its defaults back.
	f = fopen(path, "w");
	assert(f);
	fputs("direct=0\nrenderWorker=0\nnativeCity=0\npreset=noon\nplace=haiti\n", f);
	fclose(f);
	unsetenv("VCS_TRACE_SAMPLE");
	setenv(rateVariable, "60", 1);
	input = {0, SCE_CTRL_START};
	Options fresh;
	for(auto &row : core) if(row.variable) unsetenv(row.variable);
	launchMenu(fresh);
	assert(!changes(fresh) && !fresh.test.active() && fresh.unlock && !strcmp(getenv(rateVariable), "0"));
	current = fresh;
	// Keep an unchanged launcher awake on vblanks 1, 61 and 121.
	const unsigned ticksBefore = powerTicks, shownBefore = shown;
	input.assign(120, 0u);
	input.push_back(SCE_CTRL_START);
	launchMenu(current);
	assert(shown == shownBefore + 1 && powerTicks == ticksBefore + 3);
	fs::current_path(old);
	fs::remove_all(root);
	puts("Trace menu: fourteen pages, run modes, frame rate, test presets, overrides, dependencies, header, persistence, env, reset, display and fallback OK");
	return 0;
}
