// Cheats at any speed of the thumbs. The game looks at the pad once for each of its ticks, 30 times a second, and asks for the buttons in a fixed order. A button that
// goes down and up between two looks is lost, and of two that go down between the same two looks the one that is asked for first counts first, whichever was pressed
// first. On a PS2 both were rare; on a Vita, where a heavy tick may be longer, a code typed quickly could miss a button or have two in the wrong order.
// The system keeps the last second of the pad, 60 states a second. From those come the presses, each one once and in the order of the thumbs. Nothing else of the game
// sees this: what a button does stays as it was.
#pragma once
#ifndef CHEATPRESSES_H
#define CHEATPRESSES_H

struct sPadSample { unsigned long long time; unsigned short buttons; };	// time in microseconds, buttons as SKELPAD_...

class cPadPresses
{
	enum { LONGEST_GAP = 300000 };	// the game did not ask for longer than that (menu, loading): what was pressed meanwhile was not meant for it
	unsigned long long m_seen;	// the last state that was read
	unsigned short m_buttons;
	bool m_started;
	int m_still;	// calls in a row without a new state
public:
	cPadPresses() : m_seen(0), m_buttons(0), m_started(false), m_still(0) {}
	// samples in any order; presses: room for max characters as CPad::AddToCheatString takes them. Gives their number, or -1 when
	// the times stand still: then there is no history to read, and the caller looks at the pad as the game did
	int Read(const sPadSample *samples, int num, char *presses, int max);
};
#endif
