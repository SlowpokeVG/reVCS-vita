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

	struct Touch { unsigned id; int x, y; };
	enum Tap { NoTap, NextPage, TogglePage };
	static constexpr unsigned MaxTouches = 8;

	// A contact can hold the virtual button it started on. Leaving that
	// zone releases it until lift, and a HUD contact never presses a button.
	Tap touch(const Touch *points, unsigned count, unsigned short &pad)
	{
		Contact next[MaxTouches];
		Tap tap = NoTap;
		for(unsigned i = 0; i < count; ++i){
			const auto &point = points[i];
			const bool valid = point.x >= 0 && point.x < 1920 && point.y >= 0 && point.y < 1088;
			unsigned short zone = 0;
			if(valid && point.x < 640) zone = point.y < 544 ? SKELPAD_L2 : SKELPAD_L3;
			if(valid && point.x >= 1280) zone = point.y < 544 ? SKELPAD_R2 : SKELPAD_R3;
			unsigned previous = 0;
			while(previous < touches && contacts[previous].id != point.id) ++previous;
			const unsigned short button = previous == touches || contacts[previous].button == zone ? zone : 0;
			next[i] = {point.id, button};
			pad |= button;
			if(!touches && count == 1 && valid && !zone) tap = point.y >= 816 ? TogglePage : NextPage;
		}
		for(unsigned i = 0; i < count; ++i) contacts[i] = next[i];
		touches = count;
		return tap;
	}

private:
	struct Contact { unsigned id; unsigned short button; };
	Contact contacts[MaxTouches];
	unsigned touches = 0;
};
}
