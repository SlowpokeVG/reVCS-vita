// Only for continuous emitters. Discrete events keep calling AddParticle.
#pragma once
#include "particle.h"
#include "timer.h"
#include "../skel/phase.h"

struct ParticleEmitter {
	uint32 count;

	static bool active() {
#ifdef REVCS_TRACE
		if(!revcs::trace::enabled(revcs::trace::ParticleRate)) return false;
#endif
		return CTimer::IsFrameRateFixEnabled() && !CTimer::GetIsPaused();
	}
	static uint32 ticks() { return active() ? CTimer::GetTickCount() : 1; }
	static uint32 eventTick() { return active() ? CTimer::GetEventTick() : CTimer::GetFrameCounter(); }

	// Rocket trails cover the distance moved this update. Round the
	// original per-tick count before scaling and carry the fractional
	// particle between segments of the same trail.
	static int32 lineCount(float ratio, float &carry) {
		const float k = CTimer::GetTickScale();
		if(!active() || k <= 0.0f || k == 1.0f)
			return (int32)Max(1.0f, ratio);
		const int32 perTick = (int32)Clamp(ratio / k, 1.0f, 65536.0f);
		const float amount = MinF(1024.0f, perTick * k + carry);
		const int32 count = (int32)amount;
		carry = amount - count;
		return count;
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
		if(!count){
#ifdef REVCS_TRACE
			revcs::trace::hit(revcs::trace::ParticleRate);
#endif
			return;
		}
		CParticle *p = CParticle::AddParticle(type, pos, dir, entity, size, color, speed, rotation, frame, life);
		if(count > 1 && p && CParticle::m_pUnusedListHead)
			copyPreviousTick(*p, mod_ParticleSystemManager.m_aParticles[type]);
	}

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
#ifdef REVCS_TRACE
		revcs::trace::hit(revcs::trace::ParticleRate);
#endif
	}
};
