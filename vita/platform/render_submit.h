// Only the game thread submits. Commands execute in order on a single GL
// owner. Pointer arguments to post() must be handles/offsets. Copy input data
// with postCopy(), or use call() for operations borrowing caller memory.
// While the drawing thread has the queue (draw_thread.h) it is the one that
// submits, and the game thread can only make textures and buffers: with
// resource(), whose commands are kept until the tick that they belong to.
#pragma once
#include "draw_thread.h"
#include <cstring>
#include <new>
#include <type_traits>

namespace revcs::gpu {
bool start();
void stop();
// Who makes the GL calls from now on, the worker or the game thread itself.
// Between two pictures only. Nothing happens if there is no worker.
void use(bool worker);
extern bool running; // changes only while the drawing thread has nothing to do
inline bool active() { return running; }
void *reserve(void (*execute)(const void *), unsigned bytes);
void flush();
void wait();
void signal();
void countImmediate(bool queued);
// The swap is a command like any other. swapped() is its last statement; the
// game thread then waits until at most `ahead` of its swaps are outstanding.
void swapped();
void awaitSwaps(unsigned ahead);
// From its swap a picture goes on by itself. A thread of vitaGL calls goes()
// when the card is done with it and the one before it is on the screen, and
// shows() when it is on the screen itself. Pictures are counted from 1, others
// than ours have no number. goes() returns when the next refresh of the screen
// is the one that the picture was drawn for (draw::aim). awaitGoing() waits for
// goes(). goneIn() tells the refresh that showed the picture first (0: not
// known), and the one that it was drawn for (0: none in particular).
void goes(unsigned picture);
void shows(unsigned picture);
void awaitGoing(unsigned picture);
unsigned goneIn(unsigned picture, unsigned *meant = nullptr);

// What the game thread keeps. Whoever has the queue submits it with run().
struct Chunk;
extern bool keeping;
inline bool keeps() { return keeping && !draw::here(); }
void *keep(void (*execute)(const void *), unsigned bytes);
Chunk *takeKept();
void run(Chunk *first);

template<class Task>
void post(Task task)
{
	static_assert(std::is_trivially_copyable_v<Task> && alignof(Task) <= 8);
	if(!active()){
		task();
		return;
	}
	const auto execute = [](const void *data){ (*static_cast<const Task *>(data))(); };
	new (reserve(execute, sizeof(Task))) Task(task);
}

// When active, fill the packet's private payload before it can be published.
template<class Task, class Fill>
void postWithData(Task task, unsigned bytes, Fill fill)
{
	static_assert(std::is_trivially_copyable_v<Task> && alignof(Task) <= 8);
	constexpr unsigned offset = (sizeof(Task) + 7u) & ~7u;
	const auto execute = [](const void *memory){
		(*static_cast<const Task *>(memory))(static_cast<const char *>(memory) + offset);
	};
	void *memory = reserve(execute, offset + bytes);
	new (memory) Task(task);
	fill(static_cast<char *>(memory) + offset);
}

template<class Task>
void postCopy(Task task, const void *data, unsigned bytes)
{
	if(!active()){
		task(data);
		return;
	}
	postWithData(task, bytes, [&](void *dest){ std::memcpy(dest, data, bytes); });
}

// Commands that only fill new textures and buffers.
template<class Task>
void resource(Task task)
{
	static_assert(std::is_trivially_copyable_v<Task> && alignof(Task) <= 8);
	if(!keeps()){
		post(task);
		return;
	}
	const auto execute = [](const void *data){ (*static_cast<const Task *>(data))(); };
	new (keep(execute, sizeof(Task))) Task(task);
}

template<class Task>
void resourceCopy(Task task, const void *data, unsigned bytes)
{
	static_assert(std::is_trivially_copyable_v<Task> && alignof(Task) <= 8);
	if(!keeps()){
		postCopy(task, data, bytes);
		return;
	}
	constexpr unsigned offset = (sizeof(Task) + 7u) & ~7u;
	const auto execute = [](const void *memory){
		(*static_cast<const Task *>(memory))(static_cast<const char *>(memory) + offset);
	};
	void *memory = keep(execute, offset + bytes);
	new (memory) Task(task);
	std::memcpy(static_cast<char *>(memory) + offset, data, bytes);
}

template<class Task>
auto call(Task task) -> decltype(task())
{
	if(!active()) return task();
	draw::own();
	if constexpr(std::is_void_v<decltype(task())>){
		post([&]{ task(); signal(); });
		wait();
	}else{
		decltype(task()) result{};
		post([&]{ result = task(); signal(); });
		wait();
		return result;
	}
}
}
