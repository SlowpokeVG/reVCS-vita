#pragma once
#include "sdlinput.h"

namespace revcs::trace {

// Use SELECT as a modifier. Feed a solo SELECT back on release for long
// enough to cross interpolated pictures. START + SELECT always wins.
struct HudInput {
	bool pending = false, chord = false, exiting = false;
	unsigned release = 0;

	bool buttons(unsigned short &pad, unsigned vb)
	{
		constexpr unsigned both = SKELPAD_SELECT | SKELPAD_R1;
		if((pad & SKELPAD_START) && (pad & SKELPAD_SELECT)) exiting = true;
		if(exiting){
			pending = chord = false;
			if(!(pad & (SKELPAD_START | SKELPAD_SELECT))) exiting = false;
			return false;
		}
		if(chord){
			if(!(pad & both)) chord = false;
			pad &= ~both;
			return false;
		}
		if(pad & SKELPAD_SELECT){
			pending = !(pad & SKELPAD_R1);
			chord = !pending;
			release = vb - 5;
			pad &= ~both;
			return chord;
		}
		if(pending){
			release = vb;
			pending = false;
		}
		if(release && vb - release < 4) pad |= SKELPAD_SELECT;
		return false;
	}

	enum Tap { NoTap, NextPage, TogglePage };

	// Touch controls the HUD only. A slide into the center or a second
	// finger added to an existing gesture cannot start a new tap.
	Tap touch(unsigned count, int x, int y)
	{
		const bool started = !touching && count == 1;
		touching = count != 0;
		if(!started || x < 640 || x >= 1280 || y < 0 || y >= 1088) return NoTap;
		return y >= 816 ? TogglePage : NextPage;
	}

private:
	bool touching = false;
};
}
