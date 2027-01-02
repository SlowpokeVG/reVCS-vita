// memcmp and memset in the place of newlib's. Those are plain C, a word a
// step, and the renderer compares constants and clears tables all the time:
// 10.6% of the instructions of the game thread on Little Haiti (direct mode).
// The linker takes a library member only for a name no object defines.
#include <arm_neon.h>
#include <stddef.h>
#include <stdint.h>

// Otherwise GCC turns the loops below into calls of the functions themselves.
#pragma GCC optimize("no-tree-loop-distribute-patterns")

// One word says whether any bit of the eight bytes is set.
static inline uint32_t any(uint8x8_t bits)
{
	const uint32x2_t words = vreinterpret_u32_u8(bits);
	return vget_lane_u32(vpmax_u32(words, words), 0);
}

extern "C" int memcmp(const void *a, const void *b, size_t n)
{
	const uint8_t *x = (const uint8_t*)a, *y = (const uint8_t*)b;
	while(n >= 64){
		const uint8x16x2_t p = vld1q_u8_x2(x), q = vld1q_u8_x2(y), r = vld1q_u8_x2(x + 32), s = vld1q_u8_x2(y + 32);
		const uint8x16_t d = vorrq_u8(vorrq_u8(veorq_u8(p.val[0], q.val[0]), veorq_u8(p.val[1], q.val[1])),
		                              vorrq_u8(veorq_u8(r.val[0], s.val[0]), veorq_u8(r.val[1], s.val[1])));
		if(any(vorr_u8(vget_low_u8(d), vget_high_u8(d)))) break;
		x += 64; y += 64; n -= 64;
	}
	while(n >= 8){
		if(any(veor_u8(vld1_u8(x), vld1_u8(y)))) break;
		x += 8; y += 8; n -= 8;
	}
	for(; n; n--, x++, y++) if(*x != *y) return (int)*x - (int)*y;
	return 0;
}

extern "C" void *memset(void *out, int value, size_t n)
{
	uint8_t *p = (uint8_t*)out;
	const uint8x16_t v = vdupq_n_u8((uint8_t)value);
	const uint8x16x2_t w = {{ v, v }};
	for(; n >= 64; n -= 64, p += 64){ vst1q_u8_x2(p, w); vst1q_u8_x2(p + 32, w); }
	if(n >= 32){ vst1q_u8_x2(p, w); p += 32; n -= 32; }
	if(n >= 16){ vst1q_u8(p, v); p += 16; n -= 16; }
	if(n >= 8){ vst1_u8(p, vget_low_u8(v)); p += 8; n -= 8; }
	for(; n; n--) *p++ = (uint8_t)value;
	return out;
}
