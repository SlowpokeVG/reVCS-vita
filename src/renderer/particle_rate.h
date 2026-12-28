// Only for continuous emitters. Discrete events keep calling AddParticle.
#pragma once
#include "particle.h"
#include "timer.h"
#include "../skel/phase.h"

struct ParticleEmitter {
	uint32 count;

	static uint32 ticks() {
#ifdef REVCS_TRACE
		if(revcs::trace::enabled(revcs::trace::ParticleRate) && CTimer::IsFrameRateFixEnabled() &&
		   !CTimer::GetIsPaused())
			return CTimer::GetTickCount();
#endif
		return 1;
	}
	ParticleEmitter() : count(ticks()) {}

	// One creation test per emitter update, retaining the remainder even
	// if a long frame crosses the object's interval part way through.
	ParticleEmitter(uint16 &counter, uint8 interval) : count(0) {
		const uint32 n = ticks();
		for(uint32 i = 0; i < n; ++i)
			if(++counter >= interval){
				counter = 0;
				++count;
			}
#ifdef REVCS_TRACE
		if(n != 1 && interval > 1) revcs::trace::hit(revcs::trace::ParticleRate);
#endif
	}

	void add(tParticleType type, const CVector &pos, const CVector &dir, CEntity *entity = nil,
	         float size = 0.0f, int32 speed = 0, int32 rotation = 0, int32 frame = 0, int32 life = 0) const {
		const RslRGBA color = {0,0,0,0};
		add(type, pos, dir, entity, size, color, speed, rotation, frame, life);
	}
	void add(tParticleType type, const CVector &pos, const CVector &dir, CEntity *entity, float size,
	         const RslRGBA &color, int32 speed = 0, int32 rotation = 0, int32 frame = 0, int32 life = 0) const {
#ifdef REVCS_TRACE
		if(!count){
			revcs::trace::hit(revcs::trace::ParticleRate);
			return;
		}
#endif
		CParticle *p = CParticle::AddParticle(type, pos, dir, entity, size, color, speed, rotation, frame, life);
#ifdef REVCS_TRACE
		if(count > 1 && p && CParticle::m_pUnusedListHead)
			copyPreviousTick(*p, mod_ParticleSystemManager.m_aParticles[type]);
#endif
	}

#ifdef REVCS_TRACE
	// The clock caps updates at two ticks. Reuse the initialized record for
	// the earlier tick, with no second random draw, ground test or recursion.
	static void copyPreviousTick(const CParticle &p, tParticleSystemData &system) {
		const uint32 now = CTimer::GetTimeInMilliseconds();
		const uint32 ageMs = (uint32)(CTimer::GetTimeStepInMillisecondsF() * 0.5f);
		const int32 alpha = p.m_nAlpha - p.m_nFadeAlphaTimer;
		const float size = p.m_fSize + ((system.Flags & SCREEN_TRAIL) ? 0.0f : p.m_fExpansionRate);
		if(alpha <= 0 || size < 0.0f || (int32)(p.m_nTimeWhenWillBeDestroyed - now) <= (int32)ageMs)
			return;
		CParticle *q = CParticle::m_pUnusedListHead;
		CParticle::m_pUnusedListHead = q->m_pNext;
		*q = p;
		q->m_vecPosition += p.m_vecVelocity * (CTimer::GetTimeStep() * 0.5f);
		q->m_nTimeWhenWillBeDestroyed -= ageMs;
		if(p.m_nTimeWhenColorWillBeChanged)
			q->m_nTimeWhenColorWillBeChanged -= ageMs;
		q->m_nAlpha = Min(alpha, system.m_Type == PARTICLE_FIREBALL_SMOKE && p.m_nFadeAlphaTimer ? 100 : 255);
		q->m_nColorIntensity = Min(255, Max(0, p.m_nColorIntensity - p.m_nFadeToBlackTimer));
		q->m_fSize = size;
		q->m_nRotation += p.m_nRotationStep;
		q->m_pNext = system.m_pParticles;
		system.m_pParticles = q;
		revcs::trace::hit(revcs::trace::ParticleRate);
	}
#endif
};
