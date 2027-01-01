// The text of the program through memory: nothing lost, nothing twice, the order kept, and no write to the card by the threads that print.
#include <chrono>
#include <thread>
extern "C" int sceKernelDelayThread(unsigned us) { std::this_thread::sleep_for(std::chrono::microseconds(us)); return 0; }
#include "../platform/program_log.cpp"
#include <cassert>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

static std::string text(const char *path)
{
	std::ifstream file(path);
	std::ostringstream all;
	all << file.rdbuf();
	return all.str();
}

static int screenFile;
static std::string name(const char *end) { return "/tmp/program_log_" + std::to_string(getpid()) + end; }
// As in the program: before the constructors of everything else, those of the log itself too
struct Early { Early() { screenFile = dup(1); std::ofstream(name("_all")) << "an older run\n"; revcs::log::open(name("_out").c_str(), name("_errors").c_str(), name("_all").c_str(), "0002_now"); } } early __attribute__((init_priority(101)));

int main()
{
	FILE *screen = fdopen(screenFile, "w");
	const std::string out = name("_out"), errors = name("_errors");
	printf("before the writer\n");
	fflush(stdout);
	fprintf(stderr, "an error before it\n");
	assert(text(out.c_str()) == "before the writer\n" && text(errors.c_str()) == "an error before it\n"); // at once

	std::string expected = text(out.c_str()), wrong = text(errors.c_str());
	std::atomic<bool> quit{};
	std::thread card([&]{
		revcs::log::later();
		while(!quit) {
			revcs::log::write();
			std::this_thread::sleep_for(std::chrono::milliseconds(3));
		}
		revcs::log::now();
	});
	std::this_thread::sleep_for(std::chrono::milliseconds(20));
	std::vector<std::thread> threads;
	const auto from = std::chrono::steady_clock::now();
	for(int t = 0; t < 3; ++t) threads.emplace_back([t]{
		for(int i = 0; i < 4000; ++i){
			fprintf(stderr, "thread %d line %d %s\n", t, i, std::string(i % 90, 'a' + t).c_str()); // more than fits into the memory at once
			if(i % 50 == 0) printf("thread %d says %d\n", t, i);
			if(i % 500 == 0) fflush(stdout);
		}
	});
	for(auto &t : threads) t.join();
	const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
	quit = true;
	card.join();
	printf("after the writer\n");
	fflush(stdout);
	fprintf(stderr, "an error after it\n");

	int next[3] = {}, said[3] = {}, lines = 0;
	std::istringstream all(text(errors.c_str()));
	std::string line;
	std::getline(all, line);
	assert(line == "an error before it");
	while(std::getline(all, line)){
		int t, i;
		if(sscanf(line.c_str(), "thread %d line %d", &t, &i) != 2) break;
		assert(i == next[t]++ && line == "thread " + std::to_string(t) + " line " + std::to_string(i) + " " + std::string(i % 90, 'a' + t));
		++lines;
	}
	assert(line == "an error after it" && lines == 12000 && !std::getline(all, line));
	std::istringstream prints(text(out.c_str()));
	std::getline(prints, line);
	assert(line == "before the writer");
	while(std::getline(prints, line)){
		int t, i;
		if(sscanf(line.c_str(), "thread %d says %d", &t, &i) != 2) break;
		assert(i == 50 * said[t]++);
	}
	assert(line == "after the writer" && said[0] == 80 && said[1] == 80 && said[2] == 80);

	revcs::log::later(); // the program fails: what is in the memory goes to the card
	fprintf(stderr, "the last words\n");
	assert(text(errors.c_str()).find("the last words") == std::string::npos);
	revcs::log::now();
	assert(text(errors.c_str()).find("the last words") != std::string::npos);
	assert(text(name("_all").c_str()) == "an older run\n\n==== 0002_now\n" + text(errors.c_str())); // the older ones stay, and nothing is missing
	unlink(name("_all").c_str());
	unlink(out.c_str());
	unlink(errors.c_str());
	fprintf(screen, "Program log: 12000 lines of three threads in order, %.0f ms; nothing lost at the end, the file of all runs has them too OK\n", ms);
	return 0;
}
