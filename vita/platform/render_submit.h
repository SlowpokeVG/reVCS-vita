// Only the game thread submits. Commands execute in order on a single GL
// owner. Pointer arguments to post() must be handles/offsets. Copy input data
// with postCopy(), or use call() for operations borrowing caller memory.
#pragma once
#include <cstring>
#include <new>
#include <type_traits>

namespace revcs::gpu {
bool start();
void stop();
// Who makes the GL calls from now on, the worker or the game thread itself.
// Between two pictures only. Nothing happens if there is no worker.
void use(bool worker);
extern bool running; // game thread only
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

template<class Task>
auto call(Task task) -> decltype(task())
{
	if(!active()) return task();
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
