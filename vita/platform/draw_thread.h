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
} }
