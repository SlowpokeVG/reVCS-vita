// The series of a test: which switches are turned, for how long, and that
// everything is as chosen in the menu before, between and after the windows.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include "../platform/trace_series.cpp"

using namespace revcs::trace;
bool revcs::trace::experiments[ExperimentCount];
unsigned revcs::trace::hits[Sides][ExperimentCount];
revcs::draw::StackRange revcs::draw::stack;
bool revcs::draw::lent;
static bool worker, variants;
static int rate, files, taken;
void revcs::draw::takeBack() { assert(lent); lent = false; ++taken; }
void revcs::gpu::use(bool on) { assert(worker != on); worker = on; }
void rw::gl3::VitaFragmentVariants(bool on) { assert(variants != on); variants = on; }
int GetSetting(eSetting which) { assert(which == SETTING_FRAMERATE); return rate; }
void SetSettingForNow(eSetting which, int value) { assert(which == SETTING_FRAMERATE && rate != value); rate = value; }
void SetSetting(eSetting, int) { ++files; }

static void begin(const Options &options)
{
	prepareSeries(options);
#define REVCS_CONFIG(id, field) experiments[id] = options.field;
	REVCS_EXPERIMENTS(REVCS_CONFIG)
	worker = options.renderWorker;
	variants = options.gxmVariants;
	rate = options.unlock ? 0 : 30;
}

static std::vector<std::string> split(const char *text)
{
	std::vector<std::string> parts(1);
	for(; *text; ++text)
		if(*text == ',') parts.emplace_back();
		else parts.back() += *text;
	return parts;
}

static void check(const Options &options)
{
	begin(options);
	const auto names = split(seriesNames());
	assert(names.size() > 3 && names[0] == "base" && names.back() == "-all");
	bool before[ExperimentCount];
	memcpy(before, experiments, sizeof(before));
	const int rateBefore = rate;
	for(unsigned i = 0; i < 50; ++i){
		nextTick();
		assert(!seriesNow() && !memcmp(before, experiments, sizeof(before)));
	}
	runSeries(true); // in the middle of a tick: nothing may change yet
	assert(!seriesNow());
	std::map<unsigned, unsigned> windows;
	const unsigned rounds = 3, count = 2 * (names.size() - 1) * rounds;
	for(unsigned w = 0; w < count; ++w){
		for(unsigned tick = 0; tick < seriesTicks; ++tick){
			nextTick();
			const unsigned id = seriesNow();
			assert(id == (w % 2 ? 2 + w / 2 % (names.size() - 1) : 1));
			if(!tick) ++windows[id];
			unsigned turned = 0;
			std::string which;
#define REVCS_TURNED(id, field) if(experiments[id] != before[id]){ ++turned; which = (before[id] ? "-" : "+") + std::string(#field); }
			REVCS_EXPERIMENTS(REVCS_TURNED)
			const std::string &name = names[id - 1];
			if(rate != rateBefore) assert(name == (rateBefore == 30 ? "+unlock" : "-unlock") && !turned);
			else if(name == "base") assert(!turned);
			else if(name == "-all") assert(turned > 10 && !experiments[CityMerge] && !experiments[LazyBones]);
			else assert(turned == 1 && which == name);
			assert(worker == experiments[RenderWorker] && variants == experiments[GxmVariants]);
		}
	}
	assert(windows.size() == names.size() && windows[1] == count / 2);
	for(unsigned id = 2; id <= names.size(); ++id) assert(windows[id] == rounds);
	for(unsigned i = 0; i < seriesTicks * 2; ++i) nextTick(); // the end falls into a turned window
	assert(seriesNow() != 1);
	runSeries(false);
	assert(seriesNow());
	nextTick();
	assert(!seriesNow() && rate == rateBefore && !memcmp(before, experiments, sizeof(before)));
	nextTick();
	assert(!seriesNow() && !files);
}

int main()
{
	Options options;
	begin(options);
	runSeries(true);
	for(unsigned i = 0; i < 100; ++i) nextTick();
	assert(!*seriesNames() && !seriesNow());
	options.test.series = true; // without a place there is no test
	begin(options);
	assert(!*seriesNames());

	options.test.place = Haiti;
	check(options);
	assert(!strcmp(seriesNames(), "base,-drawThread,-pacing,-steadyThirty,-renderWorker,-asyncSwap,-deepQueue,-asyncUploads,-precompiledMaterials,-nativeCity,"
	               "-prebuiltCommands,-gxmVariants,-meshPassCache,-staticUniforms,-uniformMatrixCache,-boneUploads,"
	               "-parallelWater,-parallelCity,-lazyBones,-animCache,-scriptArgs,-fastBoxCull,-waveNoiseCache,"
	               "-waterMeshes,-skipReplaySetup,-leanEffects,-glowInFilter,-leanDepth,-ownMirror,-thinMirror,-leanWorld,-leanSprites,-trimSprites,-smallRain,-sheetDepth,-softSprites,-leafTest,-leafCores,-cutLeaves,-cardVertices,-drawAhead,-nimbleClock,-roomyTicks,-lateJoin,-screenPass,-warmQueue,-keptGround,-keptFade,-leanTick,-sharedJoin,-sortedLight,+cityMerge,+unlock,-all"));
	assert(strlen(seriesNames()) < sizeof(names) - 32);

	// What the menu switched off has no thread and no storage: it stays off.
	options.unlock = true;
	options.renderWorker = options.parallelWater = options.gxmVariants = options.lazyBones = false;
	options.cityMerge = true;
	check(options);
	assert(!strstr(seriesNames(), "renderWorker") && !strstr(seriesNames(), "async") && !strstr(seriesNames(), "drawThread") &&
	       !strstr(seriesNames(), "parallelWater") && !strstr(seriesNames(), "gxmVariants"));
	assert(strstr(seriesNames(), ",-leanDepth,-tickMirror,-ownMirror,-thinMirror,-leanWorld,-leanSprites,-trimSprites,-smallRain,-sheetDepth,-softSprites,-leafTest,-leafCores,-cutLeaves,-cardVertices,-drawAhead,-nimbleClock,-roomyTicks,-screenPass,-keptGround,-keptFade,-leanTick,-sharedJoin,-sortedLight,-cityMerge,-unlock,-all") && !strstr(seriesNames(), "pacing"));
	options.renderWorker = true;
	check(options);
	assert(strstr(seriesNames(), "base,-drawThread,-pacing,-renderWorker,") && strstr(seriesNames(), ",-cardVertices,-drawAhead,-nimbleClock,-roomyTicks,-lateJoin,-screenPass,-warmQueue,-keptPackets,-keptGround,-keptFade,-leanTick,-sharedJoin,-sortedLight,-cityMerge,"));
	options.unlock = options.drawThread = false; // 30 in the old way: nothing is recorded
	check(options);
	assert(!strstr(seriesNames(), "pacing") && !strstr(seriesNames(), "steadyThirty") && !strstr(seriesNames(), "Mirror"));
	options.unlock = options.drawThread = true;
	options.renderWorker = false;
	options.city = options.cityMerge = false;
	begin(options);
	assert(!strstr(seriesNames(), "cityMerge"));

	// A tick that is still being drawn is finished with the switches as they were
	revcs::draw::lent = true;
	set(CityMerge, false);
	assert(taken == 0 && revcs::draw::lent); // nothing to change
	set(CityMerge, true);
	assert(taken == 1 && !revcs::draw::lent && experiments[CityMerge]);
	puts("Trace series: turns, windows, owner of the GL calls, frame rate, options off in the menu and the end OK");
}
