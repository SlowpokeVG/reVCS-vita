// Exercise the real audio RPCs and the internal sector reader without Vita hardware.
#include <cassert>
#include <cstdarg>
#include <cstring>
#include <sys/resource.h>
#include "fps_overlay.h"
#include <cstdio>
#include <cstdlib>
#include "skel.h"
#include <cstddef>  // restore NULL for glibc pthread initializers after skel.h
#include "DiscFiles.cpp"
#include "audio/host.h"
#include "audio/audiolib.h"

void PlatformLog(const char *fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	vfprintf(stderr, fmt, args);
	va_end(args);
}

void PlatformFail(const char *fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	vfprintf(stderr, fmt, args);
	va_end(args);
	abort();
}

static int countOpen()
{
	int n = 0;
	for(int fd = 0; fd < 64; ++fd)
		if(fcntl(fd, F_GETFD) != -1) ++n;
	return n;
}

// Step the worker explicitly, including a signal arriving after a new post.
uint64 gNow;
bool gRealTime = true;
uint32 gNumPictures;
static int semaphores[2], nextSemaphore;
bool IsOurMemory(const void *, uint32) { return true; }
int VitaSemaphore() { return nextSemaphore++; }
bool VitaStartReader(void *(*)(void *)) { return true; }
void VitaSignal(int id) { ++semaphores[id]; }
void VitaDrain(int id) { if(semaphores[id]) --semaphores[id]; }
void VitaWait(int id, unsigned int) { assert(semaphores[id]); VitaDrain(id); }

static void runWorker()
{
	VitaWait(gReadStart, 0);
	ReadBackground();
	assert(ReaderDone(0));
}

static void checkDisc()
{
	rlimit limit{64, 64};
	assert(setrlimit(RLIMIT_NOFILE, &limit) == 0);
	DiscInit("disc", nullptr);
	tSoundHost host{nullptr, nullptr, nullptr, DiscPath};
	assert(SoundHostInit(&host));
	int32 arg = 1, out = 0;
	const int baseline = countOpen();
	AudioRpc(AUDIO_SERVER_MUSIC, 0x80000, &arg, &out);
	assert(out == 1);
	const int music = countOpen();
	assert(music == baseline);
	out = 0;
	AudioRpc(AUDIO_SERVER_SAMPLES, 0xA0000, &arg, &out);
	assert(out == 1);
	const int samples = countOpen();
	assert(samples <= baseline + 4);

	const int splash = DiscIndex("\\SPLASH\\LOADSC8.XTX;1");
	assert(splash >= 0);
	uint8 bytes[SECTOR], splashData[SECTOR];
	const int before = countOpen();
	gChannels[0] = {true, false, 1, {0, splashData, gFiles[splash].lsn, 1}};
	Begin();
	assert(DiscBusy() && !ReaderDone(0) && countOpen() == before);
	runWorker();
	assert(gReader.fd >= 0 && gFiles[splash].fd < 0);
	const int pending = gReader.fd;
	DiscUpdate();
	assert(!DiscBusy() && memcmp(splashData, "splash", 6) == 0 && splashData[6] == 0);
	// Immediate reads and audio use separate caches from the worker.
	uint32 size = 0;
	assert(VitaAudioOpen("\\missing;1", &size) == -1);
	for(int i = 0; i < 68; ++i){
		char name[64];
		snprintf(name, sizeof(name), "\\audio\\set%d\\sfx%d_ps.raw;1", i / 10, i);
		const int id = VitaAudioOpen(name, &size);
		assert(id >= 0 && size == 2);
		assert(VitaAudioRead(id, 1, bytes, 1) == 1 && bytes[0] == i);
		ReadSectors(gFiles[id].lsn, bytes, SECTOR);
		assert(bytes[0] == 0 && bytes[1] == i && bytes[2] == 0);
	}
	ReadFrom(pending, 0, bytes, SECTOR);
	assert(memcmp(bytes, "splash", 6) == 0 && bytes[6] == 0);
	for(int i = 0; i < gNumFiles; ++i){
		const auto &f = gFiles[i];
		if(f.directory || !f.size) continue;
		assert(&FindSector(f.lsn, SECTOR) == &f);
		const uint32 last = f.lsn + (f.size - 1) / SECTOR;
		assert(&FindSector(last, SECTOR) == &f);
		gChannels[1] = {true, false, 1, {1, bytes, last, 1}};
		Begin();
		assert(!semaphores[gReadEnd]);
		VitaSignal(gReadEnd);
		assert(!ReaderDone(2000));
		runWorker();
		DiscUpdate();
		assert(!DiscBusy());
	}
	assert(countOpen() <= baseline + 4 + 2 + 8);
	printf("64 FD limit: baseline %d, music %d, samples %d, splash OK, after streaming %d\n",
	       baseline, music, samples, countOpen());
	SoundHostClose();
}

static void checkFPS()
{
	namespace fps = revcs::fps;
	fps::Counter counter;
	for(unsigned i = 0; i < 300; ++i){
		unsigned n = counter.present(i * 1000000ull / 60);
		assert(n == (i < 60 ? i + 1 : 60));
	}
	assert(counter.present(7000000) == 1);

	std::uint32_t pixels[fps::width * fps::height];
	fps::makeAtlas(pixels);
	fps::Vertex quad[4];
	for(int i = 0; fps::characters[i]; ++i){
		fps::quad(quad, fps::characters[i], i, 960, 544);
		assert(quad[0].x < quad[3].x && quad[0].y > quad[3].y);
		assert(quad[0].u * fps::width == i * fps::cellWidth);
		bool ink = false;
		for(int y = 0; y < fps::cellHeight; ++y)
			for(int x = 0; x < fps::cellWidth; ++x)
				ink |= pixels[y * fps::width + i * fps::cellWidth + x] == 0xffffffff;
		assert(ink == (fps::characters[i] != ' '));
	}
	puts("FPS: 60 Hz, wrap, pause and glyphs OK");
}

int main()
{
	checkFPS();
	checkDisc();
}
