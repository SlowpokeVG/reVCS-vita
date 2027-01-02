// What plays the films at the start: a thread reads the files and decodes, the one of the game shows the pictures by the clock of the sound.
// Two files may be open: the pictures can come from the PSP (TITLES.PMF, made for 16:9), the sound always comes from the PS2, where it is plain samples
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "film.h"
#include "../window.h"
#include "../sdlinput.h"
#include "../sdlsound.h"
#include "../pspfiles.h"
#include "../../extras/settings.h"
const char *DiscPath(const char *name);	// DiscFiles.cpp

namespace gfx {	// gfx.cpp
bool ShowPixels(const unsigned *pixels, unsigned width, unsigned height, const float *place, const float *part);
void ForgetPixels();
void GetWindowSize(unsigned *width, unsigned *height);
}
#ifdef __vita__
bool VitaStartReader(void *(*)(void*), const char *name, bool counted);	// skel_vita.cpp
void VitaNextVblank();
#endif

namespace film {
enum { PICTURES = 6, RATE = 48000, SOUND_ROOM = 2 * RATE, SOUND_READY = RATE / 4, BLOCK = 256, CHUNK = 64 * 1024, LARGEST = 65536 + 64 };	// the sound: two seconds
enum { REFRESH = 16683 };	// of the screen, in microseconds
static inline unsigned Now() { return (unsigned)(WindowClock() * 1000 / CYCLES_PER_MS); }	// microseconds; goes round after 71 minutes, only differences count
static inline unsigned Get(const unsigned &x) { return __atomic_load_n(&x, __ATOMIC_SEQ_CST); }
static inline void Put(unsigned &x, unsigned to) { __atomic_store_n(&x, to, __ATOMIC_SEQ_CST); }
static void Rest(int us = 3000) { if(us > 0) usleep(us); }	// not WindowSleep: that one counts for the thread of the game

// One kind of data out of a program stream, packet by packet. All 0 at the beginning
struct Stream {
	int file, have, at;
	Byte *data;
	bool
	Want(int bytes)		// so many from `at` on
	{
		if(have - at >= bytes) return true;
		memmove(data, data + at, have - at);
		have -= at;
		at = 0;
		while(have < bytes){
			const int n = read(file, data + have, CHUNK);
			if(n <= 0) return false;
			have += n;
		}
		return true;
	}
	bool
	Open(const char *name)
	{
		file = open(name, O_RDONLY);
		data = (Byte*)malloc(LARGEST + CHUNK);
		if(file < 0 || data == 0 || !Want(64)) return false;
		if(memcmp(data, "PSMF", 4) == 0){	// PSP: its header says where the stream begins
			if(lseek(file, Big32(data + 8), SEEK_SET) < 0) return false;
			have = at = 0;
			if(!Want(64)) return false;
		}
		return Big32(data) == 0x1BA;
	}
	void Close() { if(data){ if(file >= 0) close(file); free(data); } data = 0; }
	bool
	Next(int kind, const Byte **payload, int *size)	// good until the next call. false: the end, or something that is no such stream
	{
		while(Want(21)){	// the longest header of a pack
			const Byte *p = data + at;
			if(p[0] || p[1] || p[2] != 1 || p[3] < 0xBA) return false;
			if(p[3] == 0xBA){ at += 14 + (p[13] & 7); continue; }
			const int bytes = 6 + (p[4] << 8 | p[5]);
			if(!Want(bytes)) return false;
			p = data + at;
			at += bytes;
			if(p[3] != kind) continue;
			const int head = 9 + p[8];
			if(head > bytes) return false;
			*payload = p + head;
			*size = bytes - head;
			return true;
		}
		return false;
	}
};

static struct Player {	// all 0 at the beginning
	const char *videoFile, *soundFile;
	char text[160];		// what went wrong
	Word *pictures[PICTURES];
	int width, height;	// known with the first one
	unsigned since, work, most;	// by the thread, in microseconds: the end of the last picture; all pictures; the longest one. Without waiting
	unsigned made, shown;	// pictures. made: by the thread; shown: those before it are free again
	short *sound;		// SOUND_ROOM frames
	unsigned soundMade, soundTaken;	// frames. taken: by the thread of the device
	unsigned quit, done, refused, soundOver;	// done: the thread touches nothing of this any more
	unsigned going, started, from, empty;	// going: the sound may begin; from: when it did, microseconds; empty: pieces for which there was none

	// ----- the thread that makes them
	Stream video, music;
	Byte head[40], block[BLOCK * 4];	// SShd and SSbd; BLOCK samples on the left, as many on the right
	int headHave, blockHave;

	bool
	AddSound(const Byte *p, int n)
	{
		while(n > 0){
			const bool inHead = headHave < (int)sizeof(head);
			int &have = inHead ? headHave : blockHave;
			const int room = (inHead ? (int)sizeof(head) : (int)sizeof(block)) - have, m = n < room ? n : room;
			memcpy((inHead ? head : block) + have, p, m);
			have += m; p += m; n -= m;
			if(m < room) break;
			if(inHead){
				int f[4];	// 1: samples of 16 bits; a second, channels, bytes of one channel in a row
				memcpy(f, head + 8, sizeof(f));
				if(memcmp(head, "SShd", 4) || memcmp(head + 32, "SSbd", 4) || f[0] != 1 || f[1] != RATE || f[2] != 2 || f[3] != BLOCK * 2){
					snprintf(text, sizeof(text), "sound of another kind: %d, %d Hz, %d channels", f[0], f[1], f[2]);
					return false;
				}
			}else{
				short both[2][BLOCK], *out = sound + 2 * (soundMade % SOUND_ROOM);	// SOUND_ROOM is a multiple of BLOCK
				memcpy(both, block, sizeof(block));
				for(int i = 0; i < BLOCK; i++){ out[2 * i] = both[0][i]; out[2 * i + 1] = both[1][i]; }
				Put(soundMade, soundMade + BLOCK);
				blockHave = 0;
			}
		}
		return true;
	}
	void
	FillSound()
	{
		while(!soundOver && SOUND_ROOM - (soundMade - Get(soundTaken)) >= LARGEST / 4){
			const Byte *p;
			int n = 0;
			if(!music.Next(0xBD, &p, &n) || n < 4 || !AddSound(p + 4, n - 4)) Put(soundOver, 1);	// 4: number of the sound
		}
	}
	static void
	Made(void *who, const Picture &p)
	{
		Player &a = *(Player*)who;
		if(a.refused) return;
		if(a.width == 0){
			for(int i = 0; i < PICTURES; i++)
				if((a.pictures[i] = (Word*)malloc(p.width * p.height * 4)) == 0){ a.refused = 1; snprintf(a.text, sizeof(a.text), "no memory"); return; }
			a.width = p.width;
			a.height = p.height;
		}else if(p.width != a.width || p.height != a.height){ a.refused = 1; snprintf(a.text, sizeof(a.text), "the size changes"); return; }
		const unsigned full = Now();
		while(a.made - Get(a.shown) >= PICTURES){
			if(Get(a.quit)) return;
			a.FillSound();
			Rest();
		}
		const unsigned waited = Now() - full;
		ToColours(p, a.pictures[a.made % PICTURES], p.width);
		const unsigned now = Now(), took = now - a.since - waited;
		a.since = now;
		Put(a.work, a.work + took);
		if(took > a.most) Put(a.most, took);
		Put(a.made, a.made + 1);
	}
	void
	Work()
	{
		{
			const char *dot = strrchr(videoFile, '.');
			Units units;
			Decoder *decoder = dot && strcasecmp(dot, ".PMF") == 0 ? NewH264(Made, this) : NewMpeg2(Made, this);
			if(decoder && video.Open(videoFile)){
				if(!music.Open(soundFile)) Put(soundOver, 1);
				const Byte *p;
				int n = 0;
				bool good = true;
				since = Now();
				while(good && !Get(quit) && !refused && video.Next(0xE0, &p, &n)){
					FillSound();
					good = units.Add(decoder, p, n);
				}
				if(good && !Get(quit) && !refused) good = units.End(decoder);
				if(!good && !text[0]) snprintf(text, sizeof(text), "the decoder does not take what comes after picture %u", made);
			}else if(!text[0]) snprintf(text, sizeof(text), "cannot be read");
			while(!Get(quit) && !soundOver && music.data){ FillSound(); Rest(); }
			video.Close();
			music.Close();
			delete decoder;
		}
		Put(done, 1);
	}
	static void *Thread(void *);

	// ----- the one that shows them
	void
	End()
	{
		Put(quit, 1);
		while(!Get(done)) Rest();
		for(int i = 0; i < PICTURES; i++) free(pictures[i]);
		free(sound);
		free(this);
	}
} *gPlayer, *gHeard;	// gHeard: for the thread of the device
void *Player::Thread(void *) { gPlayer->Work(); return 0; }

// ----- the thread of the device
static unsigned gMixing;
static unsigned Microseconds(unsigned frames) { return frames / 6 * 125 + frames % 6 * 125 / 6; }

bool
MixSound(short *out, int frames)
{
	Put(gMixing, 1);	// Play waits for it before the player goes
	Player *p = __atomic_load_n(&gHeard, __ATOMIC_SEQ_CST);
	if(p){
		const unsigned there = Get(p->going) ? Get(p->soundMade) - p->soundTaken : 0, n = there < (unsigned)frames ? there : frames, now = Now();
		for(unsigned i = 0; i < n; i++) memcpy(out + 2 * i, p->sound + 2 * ((p->soundTaken + i) % SOUND_ROOM), 4);
		memset(out + 2 * n, 0, (frames - n) * 4);
		if(n){
			// The films go by the clock of the program, which begins with the first sound. When the sound has stood still (the program was put aside, the card was late) it waits as well
			if(!Get(p->started)){ Put(p->from, now); Put(p->started, 1); }
			const int late = now - p->from - Microseconds(p->soundTaken);
			Put(p->from, p->from + (late > 150000 || late < -150000 ? late : late / 256));	// otherwise slowly: the device takes several pieces at once, and has a clock of its own
			Put(p->soundTaken, p->soundTaken + n);
		}
		if(n < (unsigned)frames && Get(p->started) && !Get(p->soundOver)) p->empty++;
	}
	Put(gMixing, 0);
	return p != 0;
}

// ----- what is seen
// The film of the PS2 is made for 4:3, a 16:9 picture with all its columns has 336 of its 448 rows. What is drawn lies on black, and between two scenes there is nothing else.
// So each one has its own rows, and where they are more the picture goes on beside it, in black. side: -1 and 1: what is drawn ends at this edge
static const struct Scene { int from, top, rows, side; } gScenes[] = {
	{ 0, 56, 336, 0 }, { 972, 14, 336, 0 }, { 1122, 66, 366, 1 }, { 1256, 64, 368, -1 }, { 1408, 52, 336, 0 }, { 1560, 20, 374, 0 }, { 1718, 90, 342, 0 }, { 1866, 17, 374, 0 }, { 2020, 56, 336, 0 } };
const float WIDE = 16.0f / 9.0f, OLD = 4.0f / 3.0f;

static void
Part(int picture, int height, float *part)	// left, top, right, bottom, of 1
{
	int i = 0;
	while(i + 1 < (int)(sizeof(gScenes) / sizeof(gScenes[0])) && gScenes[i + 1].from <= picture) i++;
	const Scene &s = gScenes[i];
	const float width = WIDE / OLD * s.rows / height, more = width - 1.0f;
	part[0] = s.side < 0 ? 0.0f : s.side > 0 ? -more : -more / 2;
	part[1] = (s.top + 0.5f) / height;
	part[2] = part[0] + width;
	part[3] = (s.top + s.rows - 0.5f) / height;
}

static void
Place(float aspect, float *place)	// the largest one in the window
{
	unsigned w = 0, h = 0;
	gfx::GetWindowSize(&w, &h);
	const float window = w && h ? (float)w / h : WIDE, x = window > aspect * 1.02f ? aspect / window : 1.0f, y = window < aspect / 1.02f ? window / aspect : 1.0f;	// 960x544 is not quite 16:9
	place[0] = 0.5f - x / 2; place[1] = 0.5f - y / 2; place[2] = 0.5f + x / 2; place[3] = 0.5f + y / 2;
}

static bool
Pressed()
{
	static unsigned short before;
	sPadState pad;
	const unsigned short now = WindowPad(0, &pad) ? pad.buttons & (SKELPAD_CROSS | SKELPAD_CIRCLE | SKELPAD_SQUARE | SKELPAD_TRIANGLE | SKELPAD_START) : 0, fresh = now & ~before;
	before = now;
	return fresh != 0;
}

// The titles of the PSP are taken when somebody has put them there: beside those of the PS2, or where the game of the PSP lies
static const char *
PspTitles(const char *file, int directory)
{
	static char beside[512];
	snprintf(beside, sizeof(beside), "%.*sTITLES.PMF", directory, file);
	const char *places[] = { getenv(GAME_ENV "TITLES"), beside,
#ifdef __vita__
		"ux0:data/reVCS/TITLES.PMF", "ux0:data/reVCS/MOVIES/TITLES.PMF", "ux0:data/reVCS/PSP/TITLES.PMF", "ux0:data/reVCS/PSP/MOVIES/TITLES.PMF",
		"ux0:data/reVCS/PSP_GAME/USRDIR/RUNDATA/PSP/MOVIES/TITLES.PMF", "ux0:data/VCS/PSP_GAME/USRDIR/RUNDATA/PSP/MOVIES/TITLES.PMF",
#endif
	};
	for(const char *p : places) if(p && access(p, R_OK) == 0) return p;
	return PspFile("RUNDATA/PSP/MOVIES/", "TITLES.PMF");
}

bool
HasPspTitles()	// for the menu, which asks with every picture
{
	static int there = -1;
	if(there < 0){
		const char *file = DiscPath("\\MOVIES\\INTRO.PSS;1"), *slash = file ? strrchr(file, '/') : 0;
		there = PspTitles(file ? file : "", slash ? slash + 1 - file : 0) != 0;
	}
	return there != 0;
}

bool
Play(const char *file, bool wide)
{
	const char *slash = strrchr(file, '/'), *name = slash ? slash + 1 : file;
	const bool titles = strncasecmp(name, "INTRO", 5) == 0;
	const char *psp = titles && wide && GetSetting(SETTING_PSPTITLES) ? PspTitles(file, name - file) : 0;
	const bool scenes = titles && wide && !psp;
	Player *p = (Player*)calloc(1, sizeof(Player));
	if(p == 0) return false;
	p->videoFile = psp ? psp : file;
	p->soundFile = file;
	p->sound = (short*)malloc(SOUND_ROOM * 4);
	gPlayer = p;
	bool thread = p->sound != 0;
#ifdef __vita__
	thread = thread && VitaStartReader(Player::Thread, "reVCS film", false);
#else
	pthread_t id;
	if(thread && (thread = pthread_create(&id, 0, Player::Thread, 0) == 0)) pthread_detach(id);
#endif
	if(!thread){ PlatformLog("film %s: no thread for it\n", name); p->done = 1; p->End(); return false; }
	const unsigned begin = Now();
	while(!Get(p->done) && (Get(p->made) < PICTURES || (Get(p->soundMade) < SOUND_READY && !Get(p->soundOver))) && Now() - begin < 5000000) Rest();
	if(Get(p->made) == 0){ PlatformLog("film %s: %s\n", p->videoFile, p->text[0] ? p->text : "nothing came"); p->End(); return false; }
	const unsigned ready = Now() - begin;

	float place[4], part[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
	Place(psp || scenes ? WIDE : OLD, place);
	const bool device = SkelAudioHasDevice() && !Get(p->soundOver);
	if(device){
		__atomic_store_n(&gHeard, p, __ATOMIC_SEQ_CST);
		Put(p->going, 1);
		for(const unsigned from = Now(); !Get(p->started) && Now() - from < 1000000; ) Rest(1000);
	}
#ifdef __vita__
	VitaNextVblank();	// the pictures come at the same moment between two refreshes then, all through the film
	Rest(3000);
#endif
	if(!Get(p->started)){ Put(p->from, Now()); Put(p->started, 1); }
	// 30 pictures a second on the PS2, 30000 / 1001 on the PSP, whose film begins 20 ms later (measured at its two cuts). Each one stays for two refreshes of the screen;
	// for one or three only when it is off by most of one
	unsigned last = Now() - 2 * REFRESH, next = 0, left = 0, longest = 0, before = Now();
	Pressed();
	bool stopped = false;
	while(!stopped){
		const unsigned made = Get(p->made);
		if(next == made){
			if(Get(p->done) && next == Get(p->made)) break;
			Rest();
			continue;
		}
		const auto due = [&](unsigned n){ return Get(p->from) + (psp ? (unsigned)(n * 1001000ull / 30) + 20000 : (unsigned)(n * 1000000ull / 30)); };
		while(next + 1 < made && (int)(Now() - due(next + 1)) > REFRESH){ next++; left++; Put(p->shown, next); }	// too late for it
		const int wait = due(next) - last, off = wait - 2 * REFRESH;
		unsigned at = last + (off > -REFRESH * 3 / 4 && off < REFRESH * 3 / 4 ? 2 * REFRESH : wait > REFRESH ? (wait + REFRESH / 2) / REFRESH * REFRESH : REFRESH);
		while((int)(Now() - at) > REFRESH / 2) at += REFRESH;
		while((int)(at - Now()) > 200000){ Rest(50000); if(Pressed()) stopped = true; if((int)(due(next) - Now()) < 100000 || stopped) break; }
		Rest(at - Now());
		last = at;
		if(scenes) Part(next, p->height, part);
		if(!gfx::ShowPixels(p->pictures[next % PICTURES], p->width, p->height, place, part)) break;
		const unsigned now = Now();
		if(next && now - before > longest) longest = now - before;
		before = now;
		Put(p->shown, ++next);
		WindowPicture();
		if(Pressed()) stopped = true;
	}
	while(!stopped && device && Get(p->soundMade) - Get(p->soundTaken) >= BLOCK && Now() - before < 500000) Rest();	// its last moment
	__atomic_store_n(&gHeard, (Player*)0, __ATOMIC_SEQ_CST);
	while(Get(gMixing)) Rest(1000);
	gfx::ForgetPixels();
	PlatformLog("film %s: %u pictures%s, %u left out, longest time between two %.1f ms, sound missing %u times, %.1f ms of work for each, %.1f at most, ready in %.0f ms%s%s\n", p->videoFile, next, stopped ? " until a button" : "", left,
	            longest / 1000.0, p->empty, Get(p->work) / 1000.0 / (Get(p->made) ? Get(p->made) : 1), Get(p->most) / 1000.0, ready / 1000.0, p->text[0] ? "; " : "", p->text);
	p->End();
	return true;
}
}
