// The production helpers and particle records, with a two-node pool instead
// of the original emitter's camera, RNG, ground and material dependencies.
#include "fps_experiments.h"
#include "particle_rate.h"
#include "scan_ticks.h"
#include <assert.h>
extern "C" int puts(const char *);

uint32 CTimer::m_FrameCounter, CTimer::ms_nTickOffset;
bool CTimer::ms_bFrameRateFixEnabled = true;
bool CTimer::m_UserPause, CTimer::m_CodePause;
float CTimer::ms_fTickScale, CTimer::ms_fTimeStep;
uint32 CTimer::ms_nTickCount, CTimer::m_snTimeInMilliseconds = 1000;
namespace revcs { namespace trace {
bool experiments[ExperimentCount];
unsigned hits[Sides][ExperimentCount];
}
namespace draw { StackRange stack; } }
using namespace revcs::trace;

CParticle::CParticle() {}
cParticleSystemMgr::cParticleSystemMgr() {}
cParticleSystemMgr mod_ParticleSystemManager;
CParticle *CParticle::m_pUnusedListHead;
static CParticle pool[2];
static tParticleSystemData systemData[NUM_PARTICLE_SYSTEMS];
static int initializations;
static void resetPool()
{
	mod_ParticleSystemManager.m_aParticles = systemData;
	CParticle::m_pUnusedListHead = pool;
	pool[0].m_pNext = pool+1;
	pool[1].m_pNext = nil;
	systemData[PARTICLE_ENGINE_SMOKE].m_pParticles = nil;
	initializations = 0;
}
CParticle *CParticle::AddParticle(tParticleType type, const CVector &pos, const CVector &dir, CEntity *,
                                float size, const RslRGBA &, int32, int32, int32, int32 life)
{
	CParticle *p = m_pUnusedListHead;
	if(!p || CTimer::GetIsPaused()) return nil;
	++initializations;
	m_pUnusedListHead = p->m_pNext;
	p->m_pNext = systemData[type].m_pParticles;
	systemData[type].m_pParticles = p;
	p->m_vecPosition = pos;
	p->m_vecVelocity = dir;
	p->m_fSize = size;
	p->m_fExpansionRate = 0.25f;
	p->m_nTimeWhenWillBeDestroyed = CTimer::GetTimeInMilliseconds() + life;
	p->m_nAlpha = 40;
	p->m_nFadeAlphaTimer = 6;
	p->m_nColorIntensity = 250;
	p->m_nFadeToBlackTimer = -8;
	p->m_nRotationStep = -15;
	p->m_nRotation = 4;
	return p;
}

static void step(float amount, uint32 ticks)
{
	CTimer::ms_fTickScale = amount;
	CTimer::ms_fTimeStep = amount * 1.668327f;
	CTimer::ms_nTickCount = ticks;
}
static void emit(int life)
{
	ParticleEmitter().add(PARTICLE_ENGINE_SMOKE, CVector(2,0,0), CVector(1,0,0), nil, 1.0f, 0,0,0,life);
}

static void unchanged()
{
	assert(FrameTrials::threshold(512) == 512);
	assert(FrameTrials::chance(0.005f) == 0.005f);
	const FrameTrials::CrimeRoll odds;
	for(uint32 i = 0; i < 65536; ++i){
		assert(FrameTrials::masked(i, 32, 10) == ((i & 31) == 10));
		assert(odds.car(i) == (i%100 < 10));
		assert(odds.mug(i) == ((i&7) == 0));
	}
	CVector force(2,4,8);
	FrameTrials::pedPush(force);
	assert(force == CVector(2,4,8));
	assert(ParticleEmitter().count == 1);
	assert(!hits[0][RandomRate] && !hits[0][ParticleRate] && !hits[0][PedPush]);
}

static void checkScans()
{
	CTimer::m_FrameCounter = 15;
	CTimer::ms_nTickOffset = 1;
	CTimer::ms_nTickCount = 2;
	assert(ScanTicks().matches(16, 15) && !ScanTicks().matches(16, 0));
	experiments[AiTicks] = true;
	assert(ScanTicks().matches(16, 15) && ScanTicks().matches(16, 0));
	assert(!ScanTicks().matches(16, 1));
	CTimer::ms_nTickOffset = 0;
	CTimer::m_FrameCounter = 0;
	ScanTicks pair;
	assert(pair.current() == ~0u);
	pair.next();
	assert(pair.current() == 0);
	pair.next();
	assert(!pair.any());
	CTimer::ms_nTickCount = 0;
	assert(!ScanTicks().matches(3, 0));
	experiments[AiTicks] = false;
	CTimer::ms_nTickCount = 1;
}

int main()
{
	checkScans();
	step(0.5f, 0);
	unchanged(); // trace experiment toggles off
	experiments[RandomRate] = experiments[ParticleRate] = experiments[PedPush] = true;
	CTimer::ms_bFrameRateFixEnabled = false;
	unchanged();
	CTimer::ms_bFrameRateFixEnabled = true;
	CTimer::m_UserPause = true;
	unchanged();
	CTimer::m_UserPause = false;
	step(1.0f, 1);
	unchanged();

	step(0.5f, 0);
	CVector force(2,4,8);
	FrameTrials::pedPush(force);
	assert(force == CVector(1,2,4) && hits[0][PedPush] == 1);
	resetPool();
	emit(1000);
	assert(initializations == 0 && hits[0][ParticleRate] == 1);
	const float p = FrameTrials::chance(0.125f);
	assert(Abs(1.0f - (1.0f-p)*(1.0f-p) - 0.125f) < 0.000001f);

	step(2.0f, 2);
	FrameTrials::pedPush(force);
	assert(force == CVector(1,2,4) && hits[0][PedPush] == 1);
	assert(FrameTrials::threshold(512) == 1020);
	assert(hits[0][RandomRate] > 0);
	const FrameTrials::CrimeRoll odds;
	uint32 cars = 0, mugs = 0, objects = 0;
	for(uint32 i = 0; i < 65536; ++i){
		cars += odds.car(i);
		mugs += odds.mug(i);
		objects += FrameTrials::masked(i,32,10);
	}
	assert(objects == 4032);
	const float first = 6560.0f/65536, any = first + (1.0f-first)/8;
	assert(Abs(cars/65536.0f - first*(2.0f-any)) < 0.00001f);
	assert(Abs((cars + (1.0f - cars/65536.0f)*mugs)/65536.0f - any*(2.0f-any)) < 0.00002f);

	emit(1000);
	assert(initializations == 1 && hits[0][ParticleRate] == 2);
	assert(!CParticle::m_pUnusedListHead && systemData[PARTICLE_ENGINE_SMOKE].m_pParticles == &pool[1]);
	assert(pool[1].m_pNext == &pool[0] && pool[0].m_pNext == nil);
	assert(pool[1].m_nAlpha == 34 && pool[1].m_nColorIntensity == 255 && pool[1].m_fSize == 1.25f);
	assert(pool[1].m_nTimeWhenWillBeDestroyed == 1967 && pool[1].m_nRotation == -11);
	assert(Abs(pool[1].m_vecPosition.x - 3.668327f) < 0.00001f);
	emit(1000); // full pool
	assert(initializations == 1 && hits[0][ParticleRate] == 2);
	resetPool();
	emit(20); // copy would expire before this frame
	assert(initializations == 1 && CParticle::m_pUnusedListHead == &pool[1]);
	emit(1000); // only one slot
	assert(initializations == 2 && !CParticle::m_pUnusedListHead && hits[0][ParticleRate] == 2);

	uint16 counter = 2;
	assert(ParticleEmitter(counter, 3).count == 1 && counter == 1);
	assert(ParticleEmitter(counter, 3).count == 1 && counter == 0);
	assert(ParticleEmitter(counter, 0).count == 2 && counter == 0);
	puts("Trace experiments: reference rolls, paired odds, push cap, particle pool and cadence OK");
}
