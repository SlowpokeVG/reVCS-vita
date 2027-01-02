// The films at the start: decoders of our own for the two kinds of video that lie on the discs, and what plays them (Film.cpp).
//   PS2, MOVIES/*.PSS: MPEG-2, 512x448. PSP, TITLES.PMF: H.264, 480x272.
// Only what those files use is there: whole pictures (no fields). Anything else is refused, then there is no film.
// No header of the game in here: the decoders are also built alone, for the test (vita/tests/film.cpp)
#pragma once
#include <stdlib.h>
namespace film {
typedef unsigned char Byte;
typedef signed char SByte;
typedef unsigned short Half;
typedef unsigned int Word;

struct Picture {	// 4:2:0
	const Byte *plane[3];
	int width, height, stride[2];	// stride: of the first one, of the other two
	bool full;		// 0 to 255, and not 16 to 235 as on television
};

struct Decoder {
	typedef void Show(void *who, const Picture &picture);	// in the order in which they are to be seen; the planes are only good until it returns
	Show *show;
	void *who;
	Decoder(Show *s, void *w) : show(s), who(w) {}
	virtual ~Decoder() {}
	static void *operator new(size_t size) { return malloc(size); }	// not that of the game
	static void operator delete(void *p) { free(p); }
	// What lies between two start codes, without them: data[0] is the kind. At least UNIT_ROOM bytes behind it are 0. false: not a video for this decoder
	virtual bool Unit(const Byte *data, int size) = 0;
	virtual void End() = 0;		// the last pictures
};
enum { UNIT_ROOM = 64 };
Decoder *NewMpeg2(Decoder::Show *show, void *who);
Decoder *NewH264(Decoder::Show *show, void *who);

// Cuts a stream into the units of a decoder. Data comes in pieces of any size
class Units {
	Byte *m_data;
	int m_size, m_room, m_looked;	// m_looked: no start code begins before it
	bool m_inside;			// m_data begins behind a start code
public:
	Units() : m_data(0), m_size(0), m_room(0), m_looked(0), m_inside(false) {}
	~Units();
	bool Add(Decoder *decoder, const Byte *data, int size);	// false: the decoder did not want one, or no memory
	bool End(Decoder *decoder);
};

// out: 0xAABBGGRR, width x height; ITU-R 601
void ToColours(const Picture &picture, Word *out, int stride);

// Film.cpp. Plays a film of the disc (a PSS) until its end or until a button is pressed. wide: 16:9 is wanted. false: nothing was seen
bool Play(const char *file, bool wide);
// For the thread of the sound device: the sound of a film in place of that of the game. false: there is none
bool MixSound(short *out, int frames);

inline int Clamp(int x, int low, int high) { return x < low ? low : x > high ? high : x; }
inline Byte ToByte(int x) { return (x & ~255) ? (x < 0 ? 0 : 255) : x; }
inline Word Big32(const Byte *p) { Word x; __builtin_memcpy(&x, p, 4); return __builtin_bswap32(x); }

// Bits from the highest one on. After Fill at least 24 of them are there
struct Bits {
	const Byte *p, *end;
	Word cache;
	int have;
	void Open(const Byte *data, int size) { p = data; end = data + size; cache = 0; have = 0; Fill(); }
	void Fill() { if(p > end) p = end; cache |= Big32(p) >> have; p += (31 - have) >> 3; have |= 24; }	// behind the end there are zeros
	Word Peek(int n) const { return cache >> (32 - n); }
	void Skip(int n) { cache <<= n; have -= n; }
	Word Get(int n) { if(n == 0) return 0; Fill(); const Word x = Peek(n); Skip(n); return x; }	// up to 24
	bool Over() const { return p - (have >> 3) > end; }
};
}
