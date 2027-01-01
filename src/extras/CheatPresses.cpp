#include "cheatpresses.h"

// bits as SKELPAD_..., characters as the codes in Pad.cpp have them: 1 and 2 are L and R
static const struct { unsigned short button; char code; } aCodes[] = {
	{ 0x10, 'T' }, { 0x20, 'C' }, { 0x40, 'X' }, { 0x80, 'S' }, { 0x1000, 'U' }, { 0x4000, 'D' }, { 0x8000, 'L' }, { 0x2000, 'R' }, { 4, '1' }, { 8, '2' } };
static const unsigned short SELECT = 0x100;	// with it R is the trace's

int cPadPresses::Read(const sPadSample *samples, int num, char *presses, int max)
{
	int n = 0;
	unsigned long long newest = m_seen;
	for(int i = 0; i < num; i++)
		if(samples[i].time > newest) newest = samples[i].time;
	const bool fresh = !m_started || newest - m_seen > LONGEST_GAP;
	m_still = m_started && newest == m_seen ? m_still + 1 : 0;
	if(m_still >= 30) return -1;
	for(;;){
		const sPadSample *next = 0;	// the oldest that has not been read
		for(int i = 0; i < num; i++)
			if((!m_started || samples[i].time > m_seen) && (!next || samples[i].time < next->time)) next = &samples[i];
		if(!next) break;
		const unsigned short down = next->buttons & ~m_buttons;
		if(!fresh && !(next->buttons & SELECT))
			for(unsigned k = 0; k < sizeof(aCodes) / sizeof(aCodes[0]); k++)
				if(down & aCodes[k].button && n < max) presses[n++] = aCodes[k].code;
		m_seen = next->time; m_buttons = next->buttons; m_started = true;
	}
	return n;
}
