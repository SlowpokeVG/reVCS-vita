// The sound chip. Written from the public description of the hardware (ADPCM, envelope, pitch); the interpolation table is our own, see notes/audio.md
#include <stdint.h>
#include "spu2.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#if defined(__vita__) && defined(__ARM_FEATURE_SIMD32)
#include <arm_acle.h>
#endif
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

tSpu gSpu;
static int16 gKernel[256][4];	// weights of four neighbours, sum 0x8000
static uint32 gActive[2];	// voices whose envelope is not off. Only SpuKeyOn switches one on

static inline int32 Max(int32 a, int32 b) { return a > b ? a : b; }
static inline int32 Clamp16(int32 x) { return x < -0x8000 ? -0x8000 : x > 0x7FFF ? 0x7FFF : x; }

void
AdpcmDecode(const uint8 *block, tAdpcmState &state, int16 *out)
{
	static const int32 filters[5][2] = { { 0, 0 }, { 60, 0 }, { 115, -52 }, { 98, -55 }, { 122, -60 } };	// 64ths
	int32 shift = block[0] & 15;
	int32 filter = block[0] >> 4;
	if(shift > 12)
		shift = 9;
	if(filter > 4)
		filter = 4;
#if defined(__vita__) && defined(__ARM_FEATURE_DSP)
	// A byte yields two consecutive samples. The second prediction must
	// use the first saturated sample, not the previous prediction.
	const int32 a = filters[filter][0], b = filters[filter][1];
	int32 last = state.last, last2 = state.last2;
	for(int32 i = 0; i < ADPCM_SAMPLES; i += 2){
		const uint8 pair = block[2 + i / 2];
		int32 lo = (int16)(pair << 12) >> shift;
		int32 hi = (int16)((pair & 0xF0) << 8) >> shift;
		last2 = __ssat(lo + ((last * a + last2 * b + 32) >> 6), 16);
		last = __ssat(hi + ((last2 * a + last * b + 32) >> 6), 16);
		out[i] = last2;
		out[i + 1] = last;
	}
	state.last = last;
	state.last2 = last2;
#else
	for(int32 i = 0; i < ADPCM_SAMPLES; i++){
		int32 nibble = i & 1 ? block[2 + i / 2] >> 4 : block[2 + i / 2] & 15;
		int32 x = (int16)(nibble << 12) >> shift;
		x = Clamp16(x + ((state.last * filters[filter][0] + state.last2 * filters[filter][1] + 32) >> 6));
		state.last2 = state.last;
		state.last = x;
		out[i] = x;
	}
#endif
}

void
SpuInit(uint32 more)
{
	uint8 *memory = gSpu.memory;
	const uint32 size = SPU_MEMORY + more;
	if(memory && gSpu.size != size){
		free(memory);
		memory = nil;
	}
	if(memory == nil && (memory = (uint8*)malloc(size)) == nil)
		return;
	memset(memory, 0, size);
	memset(&gSpu, 0, sizeof(gSpu));
	gActive[0] = gActive[1] = 0;
	gSpu.memory = memory;
	gSpu.size = size;
	// The hardware has a table of 512 numbers that follows a bell curve: a sample next to the wanted place weighs about a fifth of it
	// The result does not depend on the rounding mode, in which the game differs from the system. Do not change the mode here: fegetround sees only the x87 unit
	for(int32 i = 0; i < 256; i++){
		double w[4], sum = 0.0;
		for(int32 k = 0; k < 4; k++){
			double x = k - 1 - i / 256.0;
			w[k] = exp(-x * x * 1.56);
			sum += w[k];
		}
		for(int32 k = 0; k < 4; k++)
			gKernel[i][k] = (int16)floor(w[k] / sum * 32767.0 + 0.5);
	}
}

static void
NextBlock(int32 number, tSpuVoice &v)
{
	v.current = v.next;
	const uint8 *block = gSpu.memory + v.current;
	if(gSpu.irqOn && number >= SPU_CORE_VOICES && v.current == gSpu.irqAddress){
		gSpu.irqHappened = true;
		gSpu.irqOn = false;	// until the program switches it on again
	}
	if(block[1] & ADPCM_LOOP_START)
		v.loop = v.current;
	memcpy(v.line, v.line + ADPCM_SAMPLES, 4 * sizeof(int16));
	AdpcmDecode(block, v.state, v.line + 4);
	v.index = 0;
	v.next = SpuPlace(v.current + ADPCM_BLOCK);
}

static void
Envelope(tSpuVoice &v)
{
	int32 rate = 0, target = 0;
	bool exponential = false, down = true;
	switch(v.phase){
	case ENV_ATTACK: rate = v.adsr1 >> 8 & 0x7F; exponential = v.adsr1 >> 15; down = false; break;
	case ENV_DECAY: rate = (v.adsr1 >> 4 & 15) << 2; exponential = true; target = ((v.adsr1 & 15) + 1) * 0x800; break;
	case ENV_SUSTAIN: rate = v.adsr2 >> 6 & 0x7F; exponential = v.adsr2 >> 15; down = v.adsr2 >> 14 & 1; break;
	case ENV_RELEASE: rate = (v.adsr2 & 31) << 2; exponential = v.adsr2 >> 5 & 1; break;
	}
	if(v.phase == ENV_DECAY && v.envelope <= target){
		v.phase = ENV_SUSTAIN;
		return;
	}
	if(rate == 0x7F || --v.wait > 0)
		return;
	int32 shift = rate >> 2;
	int32 step = down ? (rate & 3) - 8 : 7 - (rate & 3);
	v.wait = shift > 11 ? 1 << (shift - 11) : 1;
	if(shift < 11)
		step *= 1 << (11 - shift);
	if(exponential){
		if(down)
			step = step * v.envelope >> 15;
		else if(v.envelope > 0x6000)
			v.wait *= 4;
	}
	v.envelope += step;
	if(v.envelope >= 0x7FFF){
		v.envelope = 0x7FFF;
		if(v.phase == ENV_ATTACK){
			v.phase = ENV_DECAY;
			v.wait = 0;
		}
	}
	if(v.envelope <= 0){
		v.envelope = 0;
		if(v.phase == ENV_RELEASE)
			v.phase = ENV_OFF;
	}
}

// Until 0.30 every frame went through all the voices, and through everything that the second processor could be waiting for. A frame of a voice is a few
// multiplications, but its state was read and written each time: 2100 cycles a frame, a quarter of a core of the Vita. Now a voice runs through its frames
// alone, and the program (iop.cpp) says how many go by before anything else happens. The numbers are the same, vita/tests/audio_arm.py
static int32
Interpolate(const tSpuVoice &v, uint32 at)
{
	const int16 *s = v.line + (at >> 12), *w = gKernel[at >> 4 & 0xFF];
#if defined(__vita__) && defined(__ARM_FEATURE_SIMD32)
	int16x2_t s01, s23, w01, w23;
	memcpy(&s01, s, sizeof(s01));
	memcpy(&s23, s + 2, sizeof(s23));
	memcpy(&w01, w, sizeof(w01));
	memcpy(&w23, w + 2, sizeof(w23));
	return __smlad(s23, w23, __smuad(s01, w01)) >> 15;
#else
	return (s[0] * w[0] + s[1] * w[1] + s[2] * w[2] + s[3] * w[3]) >> 15;
#endif
}

enum { BLOCK_END = (ADPCM_SAMPLES + 1) << 12 };	// in 4096ths of a sample from line[0]: from here on a sample of the next block is needed

static void
MixVoice(int32 number, tSpuVoice &v, int32 *left, int32 *right, int32 num)	// adds to them
{
	const uint32 step = v.pitch < 0x3FFF ? v.pitch : 0x3FFF;
	const int32 toLeft = (int16)(v.volumeLeft << 1), toRight = (int16)(v.volumeRight << 1);
	uint32 at = v.index << 12 | v.fraction;
	for(int32 i = 0; i < num; i++){
		// Both presets of the program sustain at rate 0x7F: nothing changes then
		const bool steady = v.phase == ENV_SUSTAIN && (v.adsr2 & 0x1FC0) == 0x1FC0;
		if(steady && !toLeft && !toRight){
			while(i < num && at + step < BLOCK_END){
				at += step;
				i++;
			}
			if(i == num)
				break;
		}
#ifdef __ARM_NEON
		else if(steady && at + 4 * step < BLOCK_END && i + 4 <= num){
			const int16x4_t ofLeft = vdup_n_s16(toLeft), ofRight = vdup_n_s16(toRight);
			do{
				int32x2_t pairs[4];
				for(int32 k = 0; k < 4; k++){
					at += step;
					const int32x4_t products = vmull_s16(vld1_s16(v.line + (at >> 12)), vld1_s16(gKernel[at >> 4 & 0xFF]));
					pairs[k] = vpadd_s32(vget_low_s32(products), vget_high_s32(products));
				}
				int32x4_t x = vshrq_n_s32(vcombine_s32(vpadd_s32(pairs[0], pairs[1]), vpadd_s32(pairs[2], pairs[3])), 15);
				const int16x4_t y = vshrn_n_s32(vmulq_n_s32(x, v.envelope), 15);	// 16 bits hold it, the envelope is less than 1
				vst1q_s32(left + i, vsraq_n_s32(vld1q_s32(left + i), vmull_s16(y, ofLeft), 15));
				vst1q_s32(right + i, vsraq_n_s32(vld1q_s32(right + i), vmull_s16(y, ofRight), 15));
				i += 4;
			}while(at + 4 * step < BLOCK_END && i + 4 <= num);
			if(i == num)
				break;
		}
#endif
		at += step;
		if(at >= BLOCK_END){
			const uint8 flags = gSpu.memory[v.current + 1];
			if(flags & ADPCM_END){
				v.next = v.loop;
				if(!(flags & ADPCM_REPEAT)){	// the sound is over
					v.phase = ENV_OFF;
					v.envelope = 0;
				}
			}
			if(v.phase != ENV_OFF){
				NextBlock(number, v);
				at -= ADPCM_SAMPLES << 12;
			}
		}
		if(v.phase != ENV_OFF && !steady)
			Envelope(v);
		if(v.phase == ENV_OFF){
			gActive[number / SPU_CORE_VOICES] &= ~(1u << number % SPU_CORE_VOICES);
			return;
		}
		const int32 x = Interpolate(v, at) * v.envelope >> 15;
		left[i] += x * toLeft >> 15;
		right[i] += x * toRight >> 15;
	}
	v.index = at >> 12;
	v.fraction = at & 0xFFF;
}

int32
SpuUntilIrq(int32 frames)
{
	if(!gSpu.irqOn)
		return frames;
	for(uint32 pending = gActive[1]; pending; pending &= pending - 1){	// the blocks that each voice will come to
		const tSpuVoice &v = gSpu.voices[SPU_CORE_VOICES + __builtin_ctz(pending)];
		const uint32 step = v.pitch < 0x3FFF ? v.pitch : 0x3FFF, at = v.index << 12 | v.fraction;
		uint32 current = v.current, next = v.next, loop = v.loop;
		for(uint32 end = BLOCK_END; end <= at + frames * step; end += ADPCM_SAMPLES << 12){
			const uint8 flags = gSpu.memory[current + 1];
			if(flags & ADPCM_END){
				if(!(flags & ADPCM_REPEAT))
					break;
				next = loop;
			}
			current = next;
			if(gSpu.memory[current + 1] & ADPCM_LOOP_START)
				loop = current;
			next = SpuPlace(current + ADPCM_BLOCK);
			if(current == gSpu.irqAddress){
				frames = (end - at + step - 1) / step;
				break;
			}
		}
	}
	return frames;
}

void
SpuKeyOn(int32 core, uint32 voices)
{
	gActive[core] |= voices & ((1u << SPU_CORE_VOICES) - 1);
	for(int32 i = 0; i < SPU_CORE_VOICES; i++){
		if(!(voices & 1 << i))
			continue;
		int32 number = core * SPU_CORE_VOICES + i;
		tSpuVoice &v = gSpu.voices[number];
		v.next = v.loop = v.start;
		v.state.last = v.state.last2 = 0;
		memset(v.line, 0, sizeof(v.line));
		v.fraction = 0;
		v.envelope = 0;
		v.phase = ENV_ATTACK;
		v.wait = 0;
		NextBlock(number, v);
	}
}

void
SpuKeyOff(int32 core, uint32 voices)
{
	for(int32 i = 0; i < SPU_CORE_VOICES; i++){
		tSpuVoice &v = gSpu.voices[core * SPU_CORE_VOICES + i];
		if(voices & 1 << i && v.phase != ENV_OFF && v.phase != ENV_RELEASE){
			v.phase = ENV_RELEASE;
			v.wait = 0;
		}
	}
}

bool gSpuLimiter;

static void
Limit(int32 *rows[2], int32 num)	// the sound comes AHEAD frames later, so the volume is down when the loud place arrives
{
	enum { AHEAD = 64 };
	const float MOST = 32000.0f, RELEASE = 1.0f / 9600.0f;	// back in some 0.2 seconds
	static int32 kept[AHEAD][2];
	static float gain = 1.0f, goal = 1.0f, step;
	static uint32 at, hold;
	if(gain == 1.0f && goal == 1.0f && hold == 0){	// nearly always: nothing loud in the whole piece, it only comes later
		int32 most = 0;
		for(int32 i = 0; i < num; i++){
			most = Max(most, Max(rows[0][i], -rows[0][i]));
			most = Max(most, Max(rows[1][i], -rows[1][i]));
		}
		if((float)most <= MOST * 0.98f){
			for(int32 i = 0; i < num; i++){
				int32 *place = kept[at++ % AHEAD];
				const int32 outLeft = place[0], outRight = place[1];
				place[0] = rows[0][i];
				place[1] = rows[1][i];
				rows[0][i] = Clamp16(outLeft);
				rows[1][i] = Clamp16(outRight);
			}
			return;
		}
	}
	for(int32 i = 0; i < num; i++){
		int32 *const left = rows[0] + i, *const right = rows[1] + i;
		const int32 l = *left < 0 ? -*left : *left, r = *right < 0 ? -*right : *right;
		const float loud = l > r ? l : r;
		if(loud * goal > MOST){
			goal = MOST / loud;
			const float needed = (goal - gain) / AHEAD;
			if(needed < step) step = needed;
			hold = AHEAD + 1;
		}else if(loud * goal > MOST * 0.98f)
			hold = AHEAD + 1;
		if(gain > goal){
			gain += step;
			if(gain <= goal){ gain = goal; step = 0.0f; }
		}
		if(hold > 0)
			hold--;
		else if(gain < 1.0f){
			gain += (1.0f - gain) * RELEASE + 1e-7f;
			if(gain > 1.0f) gain = 1.0f;
			goal = gain;
			step = 0.0f;
		}
		int32 *place = kept[at++ % AHEAD];
		const int32 outLeft = (int32)(place[0] * gain), outRight = (int32)(place[1] * gain);
		place[0] = *left;
		place[1] = *right;
		*left = Clamp16(outLeft);
		*right = Clamp16(outRight);
	}
}

void
SpuMix(int16 *out, int32 frames)
{
	alignas(16) static int32 left[SPU_PIECE], right[SPU_PIECE];
	int32 *rows[2] = { left, right };
	memset(left, 0, frames * sizeof(int32));
	memset(right, 0, frames * sizeof(int32));
	for(int32 core = 0; core < 2; core++){	// what the first core gives goes into the second one
		for(uint32 pending = gActive[core]; pending; pending &= pending - 1){
			const int32 number = core * SPU_CORE_VOICES + __builtin_ctz(pending);
			MixVoice(number, gSpu.voices[number], left, right, frames);
		}
		const int32 master[2] = { (int16)(gSpu.masterLeft[core] << 1), (int16)(gSpu.masterRight[core] << 1) };
		for(int32 side = 0; side < 2; side++)
			if(gSpuLimiter)
				for(int32 i = 0; i < frames; i++)
					rows[side][i] = (int64)rows[side][i] * master[side] >> 15;
			else
				for(int32 i = 0; i < frames; i++)
					rows[side][i] = Clamp16(rows[side][i]) * master[side] >> 15;
	}
	if(gSpuLimiter)
		Limit(rows, frames);
	if(out)
		for(int32 i = 0; i < frames; i++){
			out[2 * i] = left[i];
			out[2 * i + 1] = right[i];
		}
}
