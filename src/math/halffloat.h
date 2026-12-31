// The half floats of the game (HalfToFloat, 0x1459D8), inline. Not those of the ARM: here the smallest exponent is an ordinary one, with its hidden 1, and so is the largest
#pragma once
#include "types.h"
#include <string.h>
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

inline float
UnpackHalf(uint16 half)
{
	const uint32 bits = half & 0x7FFF ? ((uint32)(half & 0x7FFF) << 13) + (0x70u << 23) | (uint32)(half & 0x8000) << 16 : (uint32)half << 16;
	float f;
	memcpy(&f, &bits, sizeof(f));
	return f;
}

inline void
UnpackHalves4(float *out, const uint16 *halves)
{
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
	const uint32x4_t all = vmovl_u16(vld1_u16(halves));
	const uint32x4_t number = vandq_u32(all, vdupq_n_u32(0x7FFF));
	const uint32x4_t bits = vaddq_u32(vshlq_n_u32(number, 13), vandq_u32(vdupq_n_u32(0x70u << 23), vtstq_u32(number, number)));
	vst1q_u32((uint32_t*)out, vsliq_n_u32(bits, vshrq_n_u32(all, 15), 31));
#else
	for(int32 i = 0; i < 4; i++)
		out[i] = UnpackHalf(halves[i]);
#endif
}
