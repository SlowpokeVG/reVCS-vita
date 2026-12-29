// Enumerate slice numbers, never run an entire script or physics frame twice.
#pragma once
#include "timer.h"

class ScanTicks {
	unsigned last, count;
public:
	static bool active() {
		return CTimer::IsFrameRateFixEnabled();
	}
	ScanTicks() : last(CTimer::GetFrameCounter()), count(1) {
		if(active()){
			last = CTimer::GetTickCounter();
			count = CTimer::GetTickCount();
		}
	}
	bool any() const { return count != 0; }
	unsigned current() const { return last - count + 1; }
	void next() { --count; }
	bool matches(unsigned period, unsigned slot) const {
		for(unsigned ago = 0; ago < count; ++ago)
			if((last - ago) % period == slot) return true;
		return false;
	}
};
