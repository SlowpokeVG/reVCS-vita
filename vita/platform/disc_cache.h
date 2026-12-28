#pragma once

#include <fcntl.h>
#include <unistd.h>

// One owner per cache. Keys are pointers into the immutable disc index.
// Only borrow a descriptor until the next lookup in the same cache.
template<unsigned Capacity>
class VitaReadCache {
	struct Slot {
		const char *path = nullptr;
		int fd = -1;
	};
	Slot slots[Capacity];
	unsigned next = 0;
public:
	VitaReadCache() = default;
	VitaReadCache(const VitaReadCache &) = delete;
	VitaReadCache &operator=(const VitaReadCache &) = delete;
	~VitaReadCache() {
		for(auto &s : slots)
			if(s.fd >= 0) close(s.fd);
	}

	int get(const char *path) {
		for(const auto &s : slots)
			if(s.path == path) return s.fd;

		Slot &s = slots[next];
		if(s.fd >= 0) close(s.fd);
		s.path = nullptr;
		s.fd = open(path, O_RDONLY);
		if(s.fd < 0) return -1;
		s.path = path;
		next = (next + 1) % Capacity;
		return s.fd;
	}
};
