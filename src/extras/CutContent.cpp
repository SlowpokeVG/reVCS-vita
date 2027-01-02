// What lies on the disc and is never used: lines that were recorded and a car of the FBI. All of it is an option of the menu, except for what the PS2 version alone has lost
#include "cutcontent.h"
#include "audiomanager.h"
#include "ped.h"
#include "timer.h"
#include "vehicle.h"
#include "world.h"

bool HasPspSound() { return (AudioPspParts() & PSP_SOUNDS) != 0; }
bool HasPspEngines() { return (AudioPspParts() & PSP_ENGINES) != 0; }
uint32 PspSound(uint32 sample, uint32 psp) { return HasPspSound() ? psp : sample; }

// The player says something when he picks up money: the game asks for it (Pickups.cpp, event 121), but none of his twelve tables has an answer. The samples are there, called PUCASH,
// for each part of the story and each mood except one
uint32
MoneyPhrase(CPed *player, int32 act, int32 mood)
{
	static const struct { uint16 first, num; } phrases[3][MAX_PLAYER_MOODS] = {	// calm, pissed off, angry, wisecracking
		{ { 3450, 8 }, { 3524, 8 }, { 3370, 8 }, { 3582, 5 } },
		{ { 4598, 17 }, { 0, 0 }, { 4392, 16 }, { 4882, 12 } },
		{ { 3931, 17 }, { 0, 0 }, { 3711, 22 }, { 4243, 15 } },
	};
	if((uint32)act >= 3 || (uint32)mood >= MAX_PLAYER_MOODS || phrases[act][mood].num == 0)
		return 0;
	uint32 sfx;
	AudioManager.GetPhrase(sfx, player->m_lastComment, phrases[act][mood].first, phrases[act][mood].num);
	return sfx;
}

// 48 voices have lines for a jump with the car ("Put this thing down!"), event 159. Nothing in either version ever asks for them
void
CutContentTick()
{
	enum { IN_THE_AIR = 700, PAUSE = 8000 };
	static uint32 since, last;
	CVehicle *v = FindPlayerVehicle();
	const uint32 now = CTimer::GetTimeInMilliseconds();
	const bool wheels = v && (v->IsCar() || v->IsBikeType());
	if(!CutContent() || !wheels || (v->IsCar() ? ((CAutomobile*)v)->m_nWheelsOnGround : ((CBike*)v)->m_nWheelsOnGround) != 0 || v->GetUp().z < 0.3f || v->m_vecMoveSpeed.Magnitude() < 0.3f || since > now){
		since = now;
		return;
	}
	if(now - since < IN_THE_AIR || (last && now - last < PAUSE && now >= last))
		return;
	for(int32 i = 0; i < v->m_nNumMaxPassengers; i++){
		CPed *p = v->GetPassenger(i);
		if(p == nil || p->IsPlayer() || p->DyingOrDead() || p->m_speech.m_queuedSound != SOUND_NO_SOUND)
			continue;
		p->m_speech.m_queuedSound = SOUND_PED_159;	// not with Say: the camera is too fast for it then
		last = now;
		return;
	}
}
