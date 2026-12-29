// Exercise the camera ticks without constructing a world or drawing anything.
#include "cameraticks.h"
#include <assert.h>

uint32 CTimer::ms_nTickCount, CTimer::m_FrameCounter, CTimer::ms_nTickOffset;
bool CTimer::ms_bFrameRateFixEnabled = true;

int main()
{
	const int rates[] = {15, 20, 30, 40, 50, 60};
	for(unsigned i = 0; i < ARRAY_SIZE(rates); ++i){
		int32 phase = 0, budget = 100;
		uint32 previous = 0, probes = 0, water = 0, jitter = 0;
		CTimer::ms_nTickCount = 1;
		CameraTicks::Shake(0);
		for(int32 frame = 1; frame <= 6*rates[i]; ++frame){
			const uint32 elapsed = frame*30/rates[i];
			CTimer::ms_nTickCount = elapsed-previous;
			CTimer::m_FrameCounter = frame;
			CTimer::ms_nTickOffset = elapsed-frame;
			if(CameraTicks::CheckCollision(phase,9)) ++probes;
			if(CTimer::TickMatches(15,0u-3u)) ++water;
			if(CTimer::ms_nTickCount) jitter = frame;
			assert(CameraTicks::Shake(frame) == jitter);
			if(previous <= 100)
				assert(CameraTicks::LostSight(budget,100,false) == (elapsed > 100));
			previous = elapsed;
		}
		assert(probes == 20 && water == 12 && phase == 9);
	}
	// Compare short and long updates against the original post-increment
	// and post-decrement, including the boundary tick and a fully clear shot.
	for(int start=0; start<=31; ++start)
		for(unsigned ticks=0; ticks<=2; ++ticks)
			for(int clear=0; clear<=1; ++clear){
				CTimer::ms_nTickCount = ticks;
				int actual = start, expected = start;
				bool lost = false;
				for(unsigned j=0; j<ticks; ++j){
					if(!clear){
						if(expected-- == 0){ lost=true; break; }
					}else if(expected++ > 30) expected = 30;
				}
				assert(CameraTicks::LostSight(actual,30,clear) == lost && actual == expected);
			}
}
