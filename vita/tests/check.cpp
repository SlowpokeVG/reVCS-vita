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
static int semaphores[4], nextSemaphore;
bool IsOurMemory(const void *, uint32) { return true; }
int VitaSemaphore() { return nextSemaphore++; }
bool VitaStartReader(void *(*)(void *), const char *, bool) { return true; }
void VitaSignal(int id) { ++semaphores[id]; }
void VitaDrain(int id) { if(semaphores[id]) --semaphores[id]; }
static unsigned late; // the sound came for its data before the card had read them
void VitaWait(int id, unsigned int)
{
	if(id == gAhead.end && !semaphores[id]){
		++late;
		ReadAhead();
	}
	assert(semaphores[id]);
	VitaDrain(id);
}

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

// The files of the sound are read before it asks for them. What is heard must not depend on it.
static void checkAhead()
{
	uint8 bytes[4] = {};
	uint32 size;
	const int one = VitaAudioOpen("\\audio\\set0\\sfx1_ps.raw;1", &size), two = VitaAudioOpen("\\audio\\set0\\sfx2_ps.raw;1", &size);
	gAhead.state = AHEAD_OFF;
	VitaAudioWillRead(one, 0, 2);
	assert(gAhead.state == AHEAD_WANTED);
	ReadAhead();
	assert(gAhead.state == AHEAD_DONE && VitaAudioRead(one, 0, bytes, 2) == 2 && bytes[1] == 1 && gAhead.state == AHEAD_FREE && !late);
	VitaAudioWillRead(two, 0, 2); // not finished in time: it waits for the rest
	assert(VitaAudioRead(two, 0, bytes, 2) == 2 && bytes[1] == 2 && late == 1);
	VitaAudioWillRead(one, 0, 2); // nobody comes for this one
	VitaAudioWillRead(two, 0, 2);
	assert(gAhead.file == one && VitaAudioRead(two, 0, bytes, 2) == 2 && bytes[1] == 2 && gAhead.state == AHEAD_WANTED);
	ReadAhead();
	VitaAudioWillRead(two, 0, 4); // over the end of the file
	assert(gAhead.file == two && gAhead.state == AHEAD_WANTED);
	assert(VitaAudioRead(two, 0, bytes, 4) == 2 && gAhead.state == AHEAD_FREE);
	VitaAudioWillRead(one, 0, AHEAD_BYTES + 1); // too much for it
	assert(gAhead.state == AHEAD_FREE);

	static int16 sound[2][2 * 48000 * 12];
	tSoundHost host{nullptr, nullptr, nullptr, DiscPath};
	for(int with = 0; with < 2; ++with){
		assert(SoundHostInit(&host));
		gAhead.state = with ? AHEAD_FREE : AHEAD_OFF;
		gRealTime = with;
		late = 0;
		unsigned reads = 0;
		int32 arg = 1, out = 0;
		AudioRpc(AUDIO_SERVER_MUSIC, 0x80000, &arg, &out);
		arg = 0;
		AudioRpc(AUDIO_SERVER_MUSIC, 0x80200 | 7, &arg, &out);
		arg = 0x3FFF3FFF;
		AudioRpc(AUDIO_SERVER_MUSIC, 0xC00, &arg, &out);
		for(int i = 0; i < 48000 * 12; i += 256){
			AudioMix(sound[with] + 2 * i, 256);
			if(gAhead.state == AHEAD_WANTED && i / 256 % 3 == 0 && reads++ % 2 == 0) ReadAhead(); // now and then in time
		}
		assert(!with || (late && reads > late));
		SoundHostClose();
	}
	gRealTime = true;
	bool heard = false;
	for(int16 s : sound[0]) heard |= s != 0;
	assert(heard && memcmp(sound[0], sound[1], sizeof(sound[0])) == 0);

	// The mixer takes as many frames at once as go by before something happens. One after the other must sound the same
	static int16 single[2 * 48000 * 12];
	assert(SoundHostInit(&host));
	gAhead.state = AHEAD_OFF;
	int32 arg = 1, out = 0;
	AudioRpc(AUDIO_SERVER_MUSIC, 0x80000, &arg, &out);
	arg = 0;
	AudioRpc(AUDIO_SERVER_MUSIC, 0x80200 | 7, &arg, &out);
	arg = 0x3FFF3FFF;
	AudioRpc(AUDIO_SERVER_MUSIC, 0xC00, &arg, &out);
	for(int i = 0; i < 48000 * 12; ++i) AudioMix(single + 2 * i, 1);
	assert(memcmp(sound[0], single, sizeof(single)) == 0 && AudioTime() == 48000 * 12);
	SoundHostClose();
	printf("sound in pieces and one frame after the other: the same\n");
	printf("sound with files read ahead: the same, %u times too late\n", late);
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
	for(auto &g : vcs::vita::font5x7::kFont){
		bool ink = false;
		for(int y = 0; y < fps::cellHeight; ++y)
			for(int x = 0; x < fps::cellWidth; ++x)
				ink |= pixels[(fps::row(g.character, fps::Mint) + y) * fps::width +
				              fps::column(g.character) + x] == fps::palette[fps::Mint];
		assert(ink);
	}
	puts("FPS: 60 Hz, wrap, pause and glyphs OK");
}

int main()
{
	checkFPS();
	checkDisc();
	checkAhead();
}
