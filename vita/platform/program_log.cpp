// program_log.cpp : printf without waiting for the memory card
#ifndef _GNU_SOURCE
#define _GNU_SOURCE	// fopencookie
#endif
#include "program_log.h"
#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#endif
#include <atomic>
#include <cstdio>
#include <cstring>
#include <unistd.h>

namespace revcs::log {
namespace {
std::atomic<bool> buffered{}; // is there a writer
std::atomic_flag taking = ATOMIC_FLAG_INIT; // one at a time takes text out: the writer, or whoever ends the program

// One thread puts text in, the one that has the lock of the FILE. All zeros at the start and no constructor: open() is called before those of the program
struct Text {
	int file;
	int all; // the file of all runs, 0: none
	std::atomic<unsigned> put{}, taken{};
	char bytes[32768];

	void toCard(const char *data, unsigned n)
	{
		toFile(file, data, n);
		if(all) toFile(all, data, n);
	}
	static void toFile(int to, const char *data, unsigned n)
	{
		while(n){
			const ssize_t written = ::write(to, data, n);
			if(written <= 0) return; // the card is full or gone: the game goes on
			data += written;
			n -= written;
		}
	}
	void add(const char *data, unsigned n)
	{
		while(n){
			if(!buffered.load(std::memory_order_acquire)){
				take();
				toCard(data, n);
				return;
			}
			const unsigned to = put.load(std::memory_order_acquire), at = to % sizeof(bytes); // of the thread that had the lock before
			const unsigned room = sizeof(bytes) - (to - taken.load(std::memory_order_acquire));
			unsigned part = n < room ? n : room;
			if(part > sizeof(bytes) - at) part = sizeof(bytes) - at;
			if(!part){ // more at once than there is room for: as without the thread
				take();
				continue;
			}
			memcpy(bytes + at, data, part);
			put.store(to + part, std::memory_order_release);
			data += part;
			n -= part;
		}
		if(!buffered.load(std::memory_order_acquire)) take(); // the writer has just gone
	}
	void take()
	{
		if(taken.load(std::memory_order_relaxed) == put.load(std::memory_order_acquire)) return;
		for(unsigned tries = 0; taking.test_and_set(std::memory_order_acquire) && tries < 500; ++tries) sceKernelDelayThread(1000);
		while(true){
			const unsigned from = taken.load(std::memory_order_relaxed), n = put.load(std::memory_order_acquire) - from, at = from % sizeof(bytes);
			if(!n) break;
			const unsigned part = n < sizeof(bytes) - at ? n : sizeof(bytes) - at;
			toCard(bytes + at, part);
			taken.store(from + part, std::memory_order_release);
		}
		taking.clear(std::memory_order_release);
	}
};
__constinit Text texts[2]{};

#ifdef __NEWLIB__
_READ_WRITE_RETURN_TYPE add(struct _reent *, void *text, const char *data, _READ_WRITE_BUFSIZE_TYPE n)
{
	static_cast<Text*>(text)->add(data, n);
	return n;
}
void take(FILE *stream, Text &text) // the FILE stays, the threads all have the same one
{
	text.file = fileno(stream);
	fflush(stream);
	stream->_cookie = &text;
	stream->_write = add;
}
#else // the test bench: the C library of Linux
ssize_t add(void *text, const char *data, size_t n)
{
	static_cast<Text*>(text)->add(data, n);
	return n;
}
void take(FILE *&stream, Text &text)
{
	text.file = fileno(stream);
	fflush(stream);
	if(FILE *other = fopencookie(&text, "w", {nullptr, add, nullptr, nullptr})) stream = other;
}
#endif
}

void open(const char *out, const char *errors, const char *all, const char *run)
{
	if(FILE *every = all ? fopen(all, "a") : nullptr){
		fprintf(every, "\n==== %s\n", run ? run : "");
		fflush(every);
		if(errors) texts[1].all = fileno(every); // stays open to the end
		else fclose(every);
	}
	if(freopen(out, "w", stdout)) take(stdout, texts[0]);
	setvbuf(stdout, nullptr, _IOFBF, 16384);
	if(errors ? freopen(errors, "w", stderr) : freopen(all, "a", stderr)) take(stderr, texts[1]);
	setvbuf(stderr, nullptr, _IOLBF, 1024);
}

void later() { buffered.store(true, std::memory_order_release); }

void write() { for(Text &t : texts) t.take(); }

void now()
{
	buffered.store(false, std::memory_order_release);
	write();
}
}
