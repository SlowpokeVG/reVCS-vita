// Native launcher in the style of LanceVanceDance's launcher_vita.cpp.
// No GL context or input threads are needed while choosing a capture.
#include "trace_menu.h"
#include "font5x7.hpp"
#include "paths.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef __vita__
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/kernel/sysmem.h>
#endif

namespace revcs::trace {
namespace {

struct Row {
	bool Options::*field;
	const char *key, *variable, *label, *hint;
	bool needsTiming = false;
};

constexpr Row core[] = {
	{&Options::direct, "direct", "VCS_GL_DIRECT", "DIRECT GL", "TURN OFF TO TEST THE STANDARD GL DRAW PATH"},
	{&Options::timing, "timing", "VCS_FPS_FIX", "FPS FIX", "KEEP GAME TIME IN SYNC WHEN FRAME RATE CHANGES"},
	{&Options::city, "city", "VCS_TRACE_CITY", "CITY BATCHING", "GROUP CITY MESHES TO REDUCE DRAW CALLS"},
	{&Options::overlay, "overlay", "VCS_FPS", "OVERLAY", "SHOW FPS, FRAME NUMBER, TIME AND TOUCH MARKS"},
	{&Options::scriptArgs, "scriptArgs", nullptr, "SCRIPT ARGUMENTS", "READ SIMPLE SCRIPT VARIABLES DIRECTLY. TEST MISSIONS"},
	{&Options::sample, "sample", "VCS_TRACE_SAMPLE", "CPU SAMPLING", "SAMPLE GAME PHASES TO LOCATE CPU HOT SPOTS"},
};
constexpr Row gameplay[] = {
	{&Options::lazyBones, "lazyBones", nullptr, "LAZY BONES", "DEFER UNUSED POSES. CHECK FOR STIFF OR TWISTED LIMBS"},
	{&Options::animCache, "animCache", nullptr, "ANIMATION CACHE", "WALK ANIMATIONS DIRECTLY. CHECK BLENDING AND CUTSCENES"},
	{&Options::randomRate, "randomRate", nullptr, "RANDOM EVENT RATE", "TIME RANDOM EVENTS BY GAME CLOCK. WATCH THE WEATHER", true},
	{&Options::particleRate, "particleRate", nullptr, "PARTICLE RATE", "EMIT PARTICLES BY GAME TIME. CHECK SMOKE AND SPRAY", true},
	{&Options::pedPush, "pedPush", nullptr, "PED PUSH", "ADJUST VEHICLE PUSH FORCE AT HIGH TICK RATES", true},
	{&Options::aiTicks, "aiTicks", nullptr, "AI TICKS", "SCHEDULE TRAFFIC, PEDESTRIANS AND ROADBLOCKS BY TICK", true},
};
constexpr Row graphics[] = {
	{&Options::softAlpha, "softAlpha", nullptr, "SOFT ALPHA", "KEEP FAINT 2D PIXELS. CHECK TEXT EDGES AND THE HUD"},
	{&Options::trimSprites, "trimSprites", nullptr, "TRIM SPRITES", "CROP EMPTY SPRITE EDGES. WATCH FOR CLIPPED ICONS"},
	{&Options::scale75, "scale75", nullptr, "3/4 RESOLUTION", "GPU TEST ONLY. A SMALLER IMAGE MAY LOOK BLURRY"},
	{&Options::drawTimers, "drawTimers", nullptr, "GL DRAW TIMERS", "TIME INDIVIDUAL MESH DRAWS. THIS LOWERS FPS"},
};
constexpr Row threads[] = {
	{&Options::audioFlex, "audioFlex", nullptr, "FLEXIBLE AUDIO", "ALLOW AUDIO ON CORE 1 OR 2. CANCELS THE CORE 1 LOCK"},
	{&Options::traceFlex, "traceFlex", nullptr, "TRACE ON CORES 1 + 2", "ALLOW THE TRACE WORKER ON EITHER CORE INSTEAD OF 1"},
	{&Options::syncDisc, "syncDisc", nullptr, "SYNCHRONOUS DISC", "READ ON THE GAME THREAD. MAY STALL DURING STREAMING"},
	{&Options::audioOne, "audioOne", nullptr, "LOCK AUDIO TO CORE 1", "MOVE AUDIO FROM CORE 2 TO 1. DISABLES FLEXIBLE AUDIO"},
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
	{"CORE", core}, {"GAMEPLAY", gameplay}, {"GRAPHICS", graphics}, {"THREADS", threads}
};
constexpr unsigned sectionsCount = sizeof(sections) / sizeof(sections[0]);
constexpr char path[] = REVCS_ROOT "/launch.txt";

void normalize(Options &options)
{
	if(!options.timing)
		for(auto &row : gameplay)
			if(row.needsTiming) options.*row.field = false;
	if(options.audioOne) options.audioFlex = false;
}

void toggle(Options &options, const Row &row)
{
	if(row.needsTiming && !options.timing) return;
	bool &value = options.*row.field;
	value = !value;
	if(row.field == &Options::audioFlex && value) options.audioOne = false;
	normalize(options);
}

void load(Options &options)
{
	// An existing choice takes precedence for that row only. Missing or
	// malformed rows retain the env.txt value or the caller's default.
	for(auto &row : core) if(row.variable)
		if(const char *s = getenv(row.variable))
			if(!strcmp(s, "0") || !strcmp(s, "1")) options.*row.field = (*s == '1');
	FILE *f = fopen(path, "r");
	if(!f) return normalize(options);
	char line[80];
	while(fgets(line, sizeof(line), f)){
		line[strcspn(line, "\r\n")] = 0;
		char *value = strchr(line, '=');
		if(!value) continue;
		*value++ = 0;
		if(strcmp(value, "0") && strcmp(value, "1")) continue;
		for(auto &section : sections) for(auto &row : section)
			if(!strcmp(line, row.key)) options.*row.field = (*value == '1');
	}
	fclose(f);
	normalize(options);
}

bool save(const Options &options)
{
	FILE *f = fopen(path, "w");
	if(!f) return false;
	for(auto &section : sections) for(auto &row : section)
		fprintf(f, "%s=%d\n", row.key, options.*row.field);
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
		unsigned changes = 0;
		constexpr int tabWidth = 768 / sectionsCount;
		for(unsigned i = 0; i < sectionsCount; i++){
			const int x = 96 + tabWidth * i;
			const bool active = i == selected;
			char tab[24];
			const int n = snprintf(tab, sizeof(tab), "%u. %s", i+1, sections[i].title);
			if(active){
				rect(x, 60, tabWidth, 38, highlight);
				rect(x, 95, tabWidth, 3, mint);
			}
			text(x + (tabWidth - 12*n)/2, 72, tab, active ? mint : dim);
			const unsigned before = changes;
			for(auto &row : sections[i]) changes += options.*row.field != defaults.*row.field;
			if(changes != before) rect(x + tabWidth - 14, 75, 7, 7, amber);
		}

		auto &section = sections[selected];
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
			if(row.needsTiming && !options.timing)
				text(88, y + step/2 + 6, "NEEDS FPS FIX ON THE CORE PAGE", amber);
			else text(88, y + step/2 + 6, row.hint, dim);
			if(on != defaults.*row.field) rect(786, y + step/2 - 4, 8, 8, amber);
			const Color state = on ? mint : dim;
			text(808, y + step/2 - 11, "[    ]", state, 3);
			text(on ? 844 : 835, y + step/2 - 11, on ? "ON" : "OFF", state, 3);
		}

		char status[42];
		snprintf(status, sizeof(status), "A/B  %u CHANGED", changes);
		text(44, 420, status, changes ? amber : mint);
		text(262, 420, "TEST ONE CHANGE AT A TIME", white);
		text(676, 420, "UX0:DATA/REVCS/LOGS/", dim);
		text(44, 447, "TAP THE CENTER OF THE SCREEN IN GAME TO ADD A TRACE MARK", dim);
		rect(44, 476, 872, 2, highlight);
		text(44, 503, "UP/DOWN", amber);
		text(140, 503, "MOVE", white);
		text(210, 503, "X", amber);
		text(234, 503, "TOGGLE", white);
		text(328, 503, "TRIANGLE", amber);
		text(436, 503, "RESET ALL PAGES", white);
		rect(640, 487, 276, 46, mint);
		text(652, 503, "START   SAVE AND PLAY", background);
	}
};

// Alternate the displayed page only when a setting or selection changes.
bool choose(Options &options, Color *pixels)
{
	sceCtrlSetSamplingMode(SCE_CTRL_MODE_DIGITAL);
	SceCtrlData pad{};
	unsigned previous = ~0u; // ignore buttons held while leaving LiveArea
	unsigned selected = 0, cursors[sectionsCount]{}, missed = 0, back = 0;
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
		if(sceCtrlPeekBufferPositive(0, &pad, 1) <= 0){
			if(++missed >= 120) return false;
			continue;
		}
		missed = 0;
		const unsigned pressed = pad.buttons & ~previous;
		previous = pad.buttons;
		if(!pressed) continue;
		if(pressed & SCE_CTRL_START) return true;
		const unsigned count = sections[selected].count;
		unsigned &cursor = cursors[selected];
		if(pressed & SCE_CTRL_TRIANGLE) options = Options{};
		else if(pressed & SCE_CTRL_LTRIGGER) selected = (selected + sectionsCount-1) % sectionsCount;
		else if(pressed & SCE_CTRL_RTRIGGER) selected = (selected + 1) % sectionsCount;
		else if(pressed & SCE_CTRL_UP) cursor = (cursor + count-1) % count;
		else if(pressed & SCE_CTRL_DOWN) cursor = (cursor + 1) % count;
		else if(pressed & (SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_LEFT | SCE_CTRL_RIGHT))
			toggle(options, sections[selected].items[cursor]);
		else continue;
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
	return length;
}

void launchMenu(Options &options)
{
	load(options);
	Options edited = options;
	const bool confirmed = show(edited);
	if(confirmed) options = edited;
	else fprintf(stderr, "trace: menu unavailable, using last settings\n");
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
	normalize(options);
	if(confirmed && !save(options)) fprintf(stderr, "trace: could not save " REVCS_ROOT "/launch.txt\n");
}

}
