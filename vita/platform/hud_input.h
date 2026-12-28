#pragma once
#include "sdlinput.h"

namespace revcs::trace {

// Use SELECT as a modifier. Feed a solo SELECT back on release for long
// enough to cross interpolated pictures. START + SELECT always wins.
struct HudInput {
	bool pending = false, chord = false, exiting = false, touching = false;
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

	// Call only after a successful read, even for a release. Never interpret
	// a slide from a shoulder button or a second finger as a center tap.
	bool tap(unsigned contacts, bool center)
	{
		const bool start = !touching && contacts == 1 && center;
		touching = contacts != 0;
		return start;
	}
};
}
