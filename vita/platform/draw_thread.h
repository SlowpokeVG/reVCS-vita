// A tick is shown on CPU1 while the game works out the next one. The game
// thread hands over what Replay.cpp has recorded, and from then on the GL queue
// and everything that drawing changes belong to the other thread. Where the
// game has to draw, or to ask the card itself, it takes all of that back first.
// Included from GNU C++98 game code too.
#pragma once
namespace revcs { namespace draw {
struct StackRange { unsigned long low, size; };
extern StackRange stack; // of that thread, empty without one
inline bool here()
{
#ifdef __arm__
	unsigned long at;
	__asm__("mov %0, sp" : "=r"(at));
#else
	const unsigned long at = reinterpret_cast<unsigned long>(__builtin_frame_address(0));
#endif
	return at - stack.low < stack.size;
}
extern bool lent; // set and cleared by the game thread, while the other one has nothing to do
void takeBack(); // waits until everything is shown
inline void own() { if(lent && !here()) takeBack(); }

bool start(); // needs the GL worker
void stop();
bool active(); // game thread: is there such a thread, and is it wanted at the moment
int id();
// Textures and buffers that were made since the last call go with it, they are
// filled before run() is called. Only after released().
void hand(void (*run)(void *), void *data);
// Is the last one that was handed over drawn, or even shown? They wait for a
// change, up to `us` microseconds
bool released(unsigned us);
bool finished(unsigned us);
void release(); // on the thread: the tick is drawn, only showing its last picture is left
// Before the first picture the thread may have to look at what belongs to the
// game and may change with the next tick.
void prepare(); // on the thread: that is over
bool prepared(unsigned us); // game thread: for the last one that was handed over. 0: only asks

// Each picture for a certain refresh of the screen (src/fakersl/replayclock.h).
// They are counted like sceDisplayGetVcount() does. All times are microseconds
// of the process. Only for whoever draws.
unsigned aim(unsigned refresh); // the next picture is not to be seen before that one. Returns the number of the picture
struct Seen {
	unsigned picture, refresh; // it is on the screen from that one on
	unsigned ready; // since then: the card was done with it, and the one before it on the screen. The low half of the time
	bool waited; // for the one before it, most likely
};
bool seen(Seen *picture); // the next one since the last call
bool refresh(unsigned *number, unsigned long long *began); // one of the last. false: none has been seen yet
extern unsigned waited; // with the last picture, for the GL owner and the card
extern unsigned ahead; // so many pictures may be under way to the screen when the thread begins the next one: 1 or 2
} }
