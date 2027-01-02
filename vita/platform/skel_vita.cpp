// The platform of the Vita in the place of SdlWindow.cpp, SdlInput.cpp, SdlSound.cpp and DeviceState.cpp of reVCS: start of the program, screen and clock, pad, sound, a line about the machine.
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/io/stat.h>
#include <psp2/io/fcntl.h>
#include <psp2/power.h>
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/touch.h>
#include <psp2/audioout.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <errno.h>
#include "window.h"
#include "device.h"
#include "situation.h"
#include "sdlinput.h"
#include "sdlsound.h"
#include "audio/audiolib.h"
#include "audio/host.h"
#include "audio/spu2.h"
#include "gl3_vita.h"
#include "paths.h"
#include "trace_menu.h"
#include "trace_vita.h"
#include "draw_thread.h"
#include "render_threads.h"
#ifndef REVCS_RELEASE
#include "hud_input.h"
#endif
#include "../../src/extras/cheatpresses.h"
#include "../../src/extras/touchtaps.h"
#ifndef REVCS_VITA_VERSION
#define REVCS_VITA_VERSION "?"
#endif

extern "C" { int _newlib_heap_size_user = 128 * 1024 * 1024; unsigned int sceUserMainThreadStackSize = 4 * 1024 * 1024; }

extern "C" int *__errno_location() { return &errno; }	// src/libm asks for it under the name of Linux

// ----- start: before the constructors of the game, which may already say something
static void
ReadEnvironment()	// lines NAME=VALUE in env.txt: every switch of reVCS (VCS_...) without a new build
{
	FILE *f = fopen(REVCS_ROOT "/env.txt", "r");
	char line[256];
	if(f == nullptr) return;
	while(fgets(line, sizeof(line), f)){
		line[strcspn(line, "\r\n")] = 0;
		char *value = strchr(line, '=');
		if(value == nullptr || strncmp(line, "VCS_", 4) != 0) continue;
		*value++ = 0;
#ifdef REVCS_RELEASE
		if(strcmp(line, "VCS_FRAMERATE") == 0 || strcmp(line, "VCS_HIFPS") == 0){	// left from the trace build, which has the same folder: the menu would be 30 again after every start
			fprintf(stderr, "env.txt: %s is not used, the menu of the game has it: FRAME RATE\n", line);
			continue;
		}
#endif
		setenv(line, value, 1);
		fprintf(stderr, "env.txt: %s=%s\n", line, value);
	}
	fclose(f);
}

__attribute__((constructor(101))) static void
FirstOfAll()
{
	const unsigned int mode = FloatMode();
	SetFloatMode(FLOATS_NORMAL);
	sceIoMkdir(REVCS_ROOT, 0777);
	sceIoMkdir(REVCS_ROOT "/saves", 0777);
	revcs::trace::openLogs();
	scePowerSetArmClockFrequency(444);
	scePowerSetBusClockFrequency(222);
	scePowerSetGpuClockFrequency(222);
	scePowerSetGpuXbarClockFrequency(166);
	sceKernelChangeThreadCpuAffinityMask(0, SCE_KERNEL_CPU_MASK_USER_0);
	fprintf(stderr, "reVCS for the Vita " REVCS_VITA_VERSION ", built " __DATE__ " " __TIME__ "\n");
	static const char *const settings[][2] = {
		{ "VCS_DATA", REVCS_ROOT "/disc" }, { "VCS_SAVE", REVCS_ROOT "/saves" }, { "VCS_CARDNAMES", "1" },
		{ "VCS_SIMPLE", "1" }, { "VCS_SOFTEDGES", "0" },
#ifdef REVCS_RELEASE
		{ "VCS_MOVIES", "1" }, { "VCS_STATE", "100000000" },	// no line about the machine every few seconds
#else
		{ "VCS_RATE", "1" }, { "VCS_STATE", "300" },
#endif
	};
	for(auto &s : settings) setenv(s[0], s[1], 0);
	ReadEnvironment();
	SceIoStat st;
	char name[300];
	snprintf(name, sizeof(name), "%s/SYSTEM.CNF", getenv("VCS_DATA"));
	if(sceIoGetstat(name, &st) < 0) fprintf(stderr, "THE FILES OF THE DISC ARE MISSING: there is no %s\n", name);
	SetFloatMode(mode);
}

int GameMain(int argc, char **argv);	// Program.cpp: its main has this name here
int
main(int argc, char **argv)
{
	SetFloatMode(FLOATS_NORMAL);
	revcs::trace::Options options;
#ifndef REVCS_RELEASE
	revcs::trace::launchMenu(options);
#endif
	revcs::trace::start(options);
	revcs::render::start();
	revcs::background::start();
	SetFloatMode(FLOATS_PS2);
	char *none[] = { (char*)"reVCS", nullptr };
	const int status = GameMain(1, none);
	revcs::background::stop();
	revcs::render::stop();
	revcs::trace::stop();
	return status;
}

// ----- the screen: librw's device shows the picture (gl3_vita.cpp)
static bool gOpen;
static sPadState gPad;	// as it was at the last picture, without what the trace UI takes from it
static bool gPadTaken;	// it took something

void
WindowInit()
{
	gOpen = true;
	sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
	sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
	gPad.leftX = gPad.leftY = gPad.rightX = gPad.rightY = 128;
}

static const struct { unsigned int vita; unsigned short pad; } gButtons[] = {
	{ SCE_CTRL_LTRIGGER, SKELPAD_L1 }, { SCE_CTRL_RTRIGGER, SKELPAD_R1 }, { SCE_CTRL_TRIANGLE, SKELPAD_TRIANGLE }, { SCE_CTRL_CIRCLE, SKELPAD_CIRCLE },
	{ SCE_CTRL_CROSS, SKELPAD_CROSS }, { SCE_CTRL_SQUARE, SKELPAD_SQUARE }, { SCE_CTRL_SELECT, SKELPAD_SELECT }, { SCE_CTRL_START, SKELPAD_START },
	{ SCE_CTRL_UP, SKELPAD_UP }, { SCE_CTRL_RIGHT, SKELPAD_RIGHT }, { SCE_CTRL_DOWN, SKELPAD_DOWN }, { SCE_CTRL_LEFT, SKELPAD_LEFT } };
static unsigned short
PadButtons(unsigned int vita)
{
	unsigned short pad = 0;
	for(auto &b : gButtons) if(vita & b.vita) pad |= b.pad;
	return pad;
}

static sPadState
PeekPad()
{
	SceCtrlData c;
	memset(&c, 0, sizeof(c));
	sPadState pad = { 0, 128, 128, 128, 128 };
	if(sceCtrlPeekBufferPositive(0, &c, 1) > 0){
		pad = { PadButtons(c.buttons), c.lx, c.ly, c.rx, c.ry };
	}
	return pad;
}

// The glass has 1920 x 1088 points. Taps on the radar and on the weapon are for the game (extras/TouchTaps.cpp), which are at the left and at the right
static SceTouchData
ReadTouch()
{
	SceTouchData touch;
	memset(&touch, 0, sizeof(touch));
	if(sceTouchPeek(SCE_TOUCH_PORT_FRONT, &touch, 1) <= 0) touch.reportNum = 0;
	TouchState(touch.reportNum, touch.report[0].x / 1920.0f, touch.report[0].y / 1088.0f);
	return touch;
}

#ifdef REVCS_RELEASE
static void
ReadPad(unsigned)
{
	gPad = PeekPad();
	ReadTouch();
}
#else
// Once for each refresh of the screen: what the trace UI wants to see of it
static void
ReadPad(unsigned vblank)
{
	static revcs::trace::HudInput hud;
	sPadState pad = PeekPad();
	const unsigned short buttons = pad.buttons;
	if(hud.buttons(pad.buttons, vblank)) revcs::trace::mark();
	// The third in the middle is for the trace UI
	const SceTouchData touch = ReadTouch();
	using Input = revcs::trace::HudInput;
	switch(hud.touch(touch.reportNum, touch.report[0].x, touch.report[0].y)){
	case Input::NextPage: revcs::trace::tap(); break;
	case Input::TogglePage: revcs::trace::toggleHud(); break;
	case Input::NoTap: break;
	}
	gPadTaken = pad.buttons != buttons;
	gPad = pad;
}
#endif

void
WindowPicture()
{
	sNormalFloats normal;
	static unsigned int lastVblank, lastPowerTick, pictures;
	const unsigned int vblank = sceDisplayGetVcount();
	if(!pictures || vblank != lastVblank){
		ReadPad(vblank);
		lastVblank = vblank;
	}
	if(!pictures || vblank - lastPowerTick >= 60){
		// Reset screen dim/off and automatic suspend while the game presents.
		sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
		lastPowerTick = vblank;
	}
	if(++pictures % 300 == 0) fflush(stdout);
}

void WindowExit()
{
	revcs::draw::stop();
	revcs::background::stop();
	revcs::render::stop();
	revcs::trace::stop();
	if(gOpen){
		gOpen = false;
		sNormalFloats normal;
		gfx::Shutdown();
		fflush(stderr);
	}
}
bool
WindowPad(int port, sPadState *state)	// not gPad: that is as old as the last picture
{
	if(!gOpen || port != 0) return false;
	*state = PeekPad();
#ifndef REVCS_RELEASE
	const unsigned short taken = SKELPAD_SELECT | (gPadTaken || (state->buttons & SKELPAD_SELECT) ? SKELPAD_R1 : 0);
	state->buttons = (state->buttons & ~taken) | (gPad.buttons & taken);
#endif
	return true;
}
bool
WindowStick(unsigned char *x, unsigned char *y)
{
	SceCtrlData c;
	if(!gOpen || sceCtrlPeekBufferPositive(0, &c, 1) <= 0) return false;
	*x = c.rx;
	*y = c.ry;
	return true;
}
int
WindowPadHistory(sPadSample *samples, int max)	// the system keeps the last 64 states, one for each refresh of the screen
{
	static SceCtrlData c[64];
	if(!gOpen) return -1;
	const int num = sceCtrlPeekBufferPositive(0, c, max < 64 ? max : 64);
	for(int i = 0; i < num; i++) samples[i] = { c[i].timeStamp, PadButtons(c[i].buttons) };
	return num;
}
unsigned short WindowControllers() { return gOpen ? gPad.buttons : 0; }
void WindowShake(int, bool, unsigned char) {}
unsigned long long WindowClock() { return sceKernelGetProcessTimeWide() * CYCLES_PER_MS / 1000; }
void WindowSleep(unsigned long long cycles)
{
	const unsigned int us = cycles * 1000 / CYCLES_PER_MS;
	if(!us) return;
	REVCS_PHASE(Sleep);
	const auto before = sceKernelGetProcessTimeWide();
	sceKernelDelayThread(us);
	revcs::trace::slept(sceKernelGetProcessTimeWide() - before);
}

// ----- DeviceState.cpp
double ThreadTime() { return sceKernelGetProcessTimeWide() * 1e-3; }	// the whole time, not only the one that the thread had: there is one thread for each core
void DeviceLook() {}
const char *
DeviceState()
{
	static char text[320];
	static unsigned int pictures, draws, direct, indices, targets;
	static float swapMs;
	rw::gl3::sVitaCounters &v = rw::gl3::gVita;
	const unsigned int n = v.pictures > pictures ? v.pictures - pictures : 1;
	SceKernelFreeMemorySizeInfo free;
	memset(&free, 0, sizeof(free));
	free.size = sizeof(free);
	sceKernelGetFreeMemorySize(&free);
	const struct mallinfo m = mallinfo();
	snprintf(text, sizeof(text), "GL a picture: %u draws (%u direct), %u indices, %u targets, swap %.1f ms; %u textures %.1f MB, %u meshes %.1f MB, %u shaders %.0f ms; heap %.1f MB used, free user %d cdram %d KB",
		(v.draws - draws) / n, (v.direct - direct) / n, (v.indices - indices) / n, (v.targets - targets) / n, (v.swapMs - swapMs) / n, v.textures, v.textureBytes / 1048576.0f, v.meshes, v.meshBytes / 1048576.0f, v.shaders, v.shaderMs,
		m.uordblks / 1048576.0f, free.size_user / 1024, free.size_cdram / 1024);
	pictures = v.pictures; draws = v.draws; direct = v.direct; indices = v.indices; targets = v.targets; swapMs = v.swapMs;
	return text;
}

// ----- sound: as SdlSound.cpp, the device gives the time. The library knows no threads, so it stands under a lock
enum { DEVICE_FRAMES = 1024, PIECE = 256 };
namespace film { bool MixSound(short *out, int frames); }
static int gPort = -1;
static SceUID gLock = -1, gThread = -1;
static volatile bool gQuit, gPaused;
static volatile int gVolume = 256;
static uint64 gDeviceTime;	// frames given to the device, under gLock
static unsigned int gBlocks, gLate;

static int
SoundThread(SceSize, void *)
{
	static int16 blocks[2][2 * DEVICE_FRAMES] __attribute__((aligned(64)));
	SetFloatMode(FLOATS_NORMAL);
	for(unsigned int n = 0; !gQuit; n ^= 1){
		int16 *out = blocks[n];
		const SceUInt64 from = sceKernelGetProcessTimeWide();
		if(gPaused) memset(out, 0, sizeof(blocks[n]));
		else for(int i = 0; i < DEVICE_FRAMES; i += PIECE){
			if(film::MixSound(out + 2 * i, PIECE)) continue;	// the game stands still meanwhile, and the time of its sound
			sceKernelWaitSema(gLock, 1, nullptr);
			gDeviceTime += PIECE;
			SoundHostMix(gDeviceTime, out + 2 * i);
			sceKernelSignalSema(gLock, 1);
		}
		const int volume = gVolume;
		if(volume != 256) for(int i = 0; i < 2 * DEVICE_FRAMES; i++) out[i] = out[i] * volume >> 8;
		gBlocks++;
		const bool late = sceKernelGetProcessTimeWide() - from > DEVICE_FRAMES * 1000000ull / 48000;
		gLate += late;
		revcs::trace::audioBlock(late);
		sceAudioOutOutput(gPort, out);
	}
	return 0;
}

bool
SkelAudioInit(const tSkelAudio *config)
{
	gSpuLimiter = config->device;
	tSoundHost host = { config->data, config->wav, config->calls, config->path, config->pspSamples };
	if(!SoundHostInit(&host)) return false;
	if(const char *volume = getenv(GAME_ENV "VOLUME")) SkelAudioSetVolume(atoi(volume));
	if(!config->device) return true;
	gPort = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN, DEVICE_FRAMES, 48000, SCE_AUDIO_OUT_MODE_STEREO);
	gLock = sceKernelCreateSema("reVCS sound", 0, 1, 1, nullptr);
	const unsigned cores = revcs::trace::enabled(revcs::trace::AudioOne) ? SCE_KERNEL_CPU_MASK_USER_1 :
		SCE_KERNEL_CPU_MASK_USER_2 | (revcs::trace::enabled(revcs::trace::AudioFlex) ? SCE_KERNEL_CPU_MASK_USER_1 : 0);
	gThread = gPort < 0 || gLock < 0 ? -1 : sceKernelCreateThread("reVCS sound", SoundThread, 68, 256 * 1024, 0, cores, nullptr);
	if(gThread < 0 || sceKernelStartThread(gThread, 0, nullptr) < 0){
		if(config->log) config->log("sound: no device");
		gThread = -1;
	}
	revcs::trace::audioThread(gThread);
	if(gThread >= 0){
		if(revcs::trace::enabled(revcs::trace::AudioOne)) revcs::trace::hit(revcs::trace::AudioOne);
		if(revcs::trace::enabled(revcs::trace::AudioFlex)) revcs::trace::hit(revcs::trace::AudioFlex);
	}
	return true;
}
bool SkelAudioHasDevice() { return gThread >= 0; }

int32
SkelAudioCall(uint64 now, uint32 picture, uint32 server, uint32 command, const void *send, void *receive)
{
	REVCS_PHASE(SoundRPC);
	if(!SkelAudioHasDevice()) return SoundHostCall(now, picture, server, command, send, receive);
	sceKernelWaitSema(gLock, 1, nullptr);
	const uint64 start = gDeviceTime;
	const int32 frames = SoundHostCall(start, picture, server, command, send, receive);
	sceKernelSignalSema(gLock, 1);
	const SceUInt64 begin = sceKernelGetProcessTimeWide();
	for(bool wait = frames > 0; wait; ){	// the library is ahead by so much; the game goes on when the device has taken it
		sceKernelDelayThread(1000);
		sceKernelWaitSema(gLock, 1, nullptr);
		wait = gDeviceTime < start + frames;
		sceKernelSignalSema(gLock, 1);
		if(sceKernelGetProcessTimeWide() - begin > (SceUInt64)frames * 2000 / 48 + 100000) break;
	}
	return 0;
}
void SkelAudioPause(bool pause) { gPaused = pause; }
void SkelAudioSetVolume(int32 volume) { gVolume = volume < 0 ? 0 : volume > 256 ? 256 : volume; }

void
SkelAudioShutdown()
{
	if(SkelAudioHasDevice()){
		gQuit = true;
		sceKernelWaitThreadEnd(gThread, nullptr, nullptr);
		gThread = -1;
		sceAudioOutReleasePort(gPort);
		fprintf(stderr, "sound: %u blocks, %u too late\n", gBlocks, gLate);
	}
	SoundHostClose();
}

// ----- the thread of DiscFiles.cpp waits on these: the conditions of the Vita's pthread have lost a wake-up before (port of the PSP version, 0.31)
void VitaLowThread() { sceKernelChangeThreadCpuAffinityMask(0, SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2); sceKernelChangeThreadPriority(0, 181); }	// the calling one: below all others
void VitaNextVblank() { sceDisplayWaitVblankStart(); }
int VitaSemaphore() { return sceKernelCreateSema("reVCS files", 0, 0, 1000, nullptr); }
void VitaSignal(int s) { sceKernelSignalSema(s, 1); }
void VitaDrain(int s) { sceKernelPollSema(s, 1); }
void VitaWait(int s, unsigned int us) { sceKernelWaitSema(s, 1, us ? &us : nullptr); }
static int Started(SceSize, void *function) { SetFloatMode(FLOATS_NORMAL); (*(void *(**)(void*))function)(nullptr); return 0; }
bool
VitaStartReader(void *(*function)(void*), const char *name, bool counted)	// core 1, above everything there: it mostly waits for the card
{
	const SceUID t = sceKernelCreateThread(name, Started, 100, 64 * 1024, 0, SCE_KERNEL_CPU_MASK_USER_1, nullptr);
	if(t < 0 || sceKernelStartThread(t, sizeof(function), &function) < 0) return false;
	if(counted) revcs::trace::readerThread(t);
	return true;
}
