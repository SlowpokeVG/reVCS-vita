// See psplook.h. Everything comes from GAME.DTZ of the PSP version, which somebody has put beside the files of the PS2 (skel/PspFiles.cpp); without it nothing changes
#include "timecycle.h"
#include "particle.h"
#include "psplook.h"
#include "settings.h"
#include "../skel/pspfiles.h"
#include <string.h>

// Each kind of value has 192 bytes, or 384 if it has two bytes: 24 hours with 8 weathers. Without the tables of the glow, which are in the middle and at the end on the PS2
// and are not there at all on the PSP, both versions have them in the same order. `same`: the directions of the sun and the shadows, which are equal
#define OFFSET(member) ((uint32)((uint8*)&((CTimeCycle*)64)->member - (uint8*)64))
struct sTable { uint32 ps2, psp, size; };
static const uint32 SAME = OFFSET(m_nAmbientRed), GLOW = OFFSET(m_nBloomLimit), LIGHTS = OFFSET(m_fLightsOnGroundBrightness), END = OFFSET(unk_2C80);
static const sTable gTables[] = { { SAME, SAME, GLOW - SAME }, { LIGHTS, GLOW, END - LIGHTS } };
enum { TABLES_SIZE = 0x3280 };

static uint8 gPs2[TABLES_SIZE];
static bool gFits, gNow;
static struct { uint32 kind; RslRGBA ps2, psp; } gParticles[MAX_PARTICLES];	// those whose colour is another one
static int32 gNumParticles;

bool HasPspLook() { return gFits; }
bool IsPspLook() { return gNow; }

void
PspLookInit(const CTimeCycle *ps2)
{
	const uint8 *psp = PspTimeCycle(), *particles = PspParticles();
	gNow = gFits = false;
	gNumParticles = 0;
	if(psp == nil || memcmp(ps2, psp, SAME) != 0 || GLOW + END - LIGHTS != PSP_TIMECYCLE_SIZE)
		return;
	gFits = true;
	memcpy(gPs2, ps2, sizeof(gPs2));
	enum { ON_DISC = 132, COLOUR = 0x60 };	// the form of the disc: the program for the PC has longer pointers
	for(uint32 i = 0; particles && i < MAX_PARTICLES && (i + 1) * ON_DISC <= PSP_PARTICLES_SIZE; i++){
		const RslRGBA ours = mod_ParticleSystemManager.m_aParticles[i].m_RenderColouring;
		RslRGBA theirs;
		memcpy(&theirs, particles + i * ON_DISC + COLOUR, 4);
		if(memcmp(&ours, &theirs, 4) != 0)
			gParticles[gNumParticles++] = { i, ours, theirs };
	}
}

bool
PspLookUpdate()
{
	const bool wanted = gFits && GetSetting(SETTING_PSPLOOK);
	if(wanted == gNow)
		return false;
	gNow = wanted;
	for(const sTable &t : gTables)
		memcpy((uint8*)pTimeCycle + t.ps2, wanted ? PspTimeCycle() + t.psp : gPs2 + t.ps2, t.size);
	for(int32 i = 0; i < gNumParticles; i++)
		mod_ParticleSystemManager.m_aParticles[gParticles[i].kind].m_RenderColouring = wanted ? gParticles[i].psp : gParticles[i].ps2;
	return true;
}
