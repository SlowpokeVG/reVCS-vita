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
extern bool running; // game thread only
inline bool active() { return running; }
void *reserve(void (*execute)(const void *), unsigned bytes);
void flush();
void wait();
void signal();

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

template<class Task>
void postCopy(Task task, const void *data, unsigned bytes)
{
	static_assert(std::is_trivially_copyable_v<Task> && alignof(Task) <= 8);
	constexpr unsigned offset = (sizeof(Task) + 7u) & ~7u;
	if(!active()){
		task(data);
		return;
	}
	const auto execute = [](const void *memory){
		(*static_cast<const Task *>(memory))(static_cast<const char *>(memory) + offset);
	};
	void *memory = reserve(execute, offset + bytes);
	new (memory) Task(task);
	std::memcpy(static_cast<char *>(memory) + offset, data, bytes);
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
