// The build for playing, in the place of trace_menu.cpp, trace_series.cpp and trace_vita.cpp: no launcher, no recorder, no tests, no clocks.
// What is left is a counter of pictures in the corner for whoever wants it (pause menu, DISPLAY), and two small files for reports:
// log.txt of the last start and errors.txt of all of them.
#include "trace_vita.h"
#include "trace_menu.h"
#include "fps_overlay.h"
#include "paths.h"
#include "program_log.h"
#include "window.h"
#include "../../src/extras/settings.h"
#include <psp2/kernel/threadmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <atomic>
#include <cstdio>

namespace revcs::trace {
// trace_marks.h has the switches as constants: they are the defaults of the launcher, except for the clocks of the card
constexpr bool asInLauncher()
{
	constexpr Options o{};
#define REVCS_SAME(id, field) if(id != GpuTimers && enabled(id) != o.field) return false;
	REVCS_EXPERIMENTS(REVCS_SAME)
#undef REVCS_SAME
	return true;
}
static_assert(asInLauncher(), "trace_marks.h: enabled() and trace_menu.h: Options differ");

namespace {
SceUID worker = -1;
std::atomic<bool> quit{};
fps::Counter counter;
unsigned pictures;	// in the last second, by the thread that shows them
bool counting;

// A line of text costs the thread that prints it 5 to 20 ms on the memory card. This one waits for the card instead
int writer(SceSize, void *)
{
	SetFloatMode(FLOATS_NORMAL);
	log::later();
	while(!quit.load(std::memory_order_acquire)){
		log::write();
		sceKernelDelayThread(250000);
	}
	log::now();
	return 0;
}
}

void openLogs()
{
	constexpr char errors[] = REVCS_ROOT "/errors.txt";
	SceIoStat st;
	if(sceIoGetstat(errors, &st) >= 0 && st.st_size > 256 * 1024) sceIoRemove(errors);
	log::open(REVCS_ROOT "/log.txt", nullptr, errors, REVCS_VITA_VERSION);
}

void start(const Options &)
{
	printf("reVCS " REVCS_VITA_VERSION " " REVCS_REVISION "\n");
	worker = sceKernelCreateThread("reVCS log", writer, 181, 32 * 1024, 0, SCE_KERNEL_CPU_MASK_USER_1, nullptr);
	if(worker >= 0 && sceKernelStartThread(worker, 0, nullptr) < 0){
		sceKernelDeleteThread(worker);
		worker = -1;
	}
}

void stop()
{
	if(worker < 0) return;
	quit.store(true, std::memory_order_release);
	sceKernelWaitThreadEnd(worker, nullptr, nullptr);
	sceKernelDeleteThread(worker);
	worker = -1;
}

void readerThread(int) {}
void audioThread(int) {}
void audioBlock(bool) {}
void slept(unsigned) {}
void drawCost(unsigned, unsigned, bool) {}
void hudCost(unsigned) {}

void presented(unsigned long long end, unsigned, unsigned, unsigned, unsigned)
{
	const bool wanted = GetSetting(SETTING_FPSCOUNTER) != 0;
	if(wanted) pictures = counter.present(end);
	counting = wanted;
}

bool hudVisible() { return counting; }

// Two or three letters, one draw. The number changes twice a second, so that it can be read
fps::Batch &overlay(unsigned long long now)
{
	static fps::Batch batch;
	static unsigned long long next;
	if(now >= next){
		next = now + 500000;
		batch.count = 0;
		batch.print(8, 6, fps::Paper, "%u", pictures);
	}
	return batch;
}
}
