// CNoise (0x3027c0-0x302fc8): noise for the waves, in two fields of random values that are blended with time.
// All names except SetPersistence, Update and the constructor are ours
#include "types.h"
#include "waterlevel.h"

#include "vumath.h"
#ifdef REVCS_TRACE
#include "window.h"
static const unsigned waveSide = SURFACE_POINTS - 1;
static struct {
	const CNoise *owner;
	unsigned dirty, floatMode;
	tNoise sums[2][waveSide * waveSide], blended[waveSide * waveSide];
} waveTile;
#endif
float Truncate(float f);	// 0x302E28

CNoise::CNoise(int32 logWidth, int32 logHeight, float (*random)(), float period)
{
	m_period = period;
	m_maskX = (1 << logWidth) - 1;
	m_maskY = (1 << logHeight) - 1;
	m_random = random;
	m_logWidth = logWidth;
	m_logHeight = logHeight;
	for(uint32 i = 0; i < 2; i++){
		m_fields[i] = new tNoise*[(1 << m_logWidth) + 1];
		uint32 x = 0;
		do{
			m_fields[i][x] = new tNoise[(1 << m_logHeight) + 1];
			x++;
		}while(!(x >> m_logWidth));
		m_fields[i][x] = m_fields[i][0];
	}
	Generate();
}

tNoise CNoise::Get(float x, float y)
{
	tNoise weights;
	tNoise values[2];
	tNoise current[4];
	tNoise next[4];
	for(uint32 i = 0; i < 3; i++)
		GetOctave(&current[i], &next[i], i, x, y);
	weights.x = 1.0f;
	weights.y = 0.5f;
	weights.z = 0.25f;
	weights.w = 0.0f;	// the fourth value is not set
	values[0] = *(const cVuMatrix*)current * weights;
	values[1] = *(const cVuMatrix*)next * weights;
	return values[m_current] * (1.0f - m_blend) + values[m_next] * m_blend;
}

void CNoise::Update(float timeStep)
{
	uint32 changed = 0;
	m_timeNext -= timeStep;
	m_timeCurrent -= timeStep;
	while(m_timeNext < 0.0f){
		m_timeCurrent = m_timeNext;
		m_timeNext += m_period;
		m_current ^= 1;
		m_next ^= 1;
		changed |= 1 << m_next;
	}
	m_blend = -m_timeCurrent / (m_timeNext - m_timeCurrent);
	if(changed & 1)
		Generate(0);
	if(changed & 2)
		Generate(1);
}

void CNoise::SetPersistence(float period)
{
	if(m_period != period){
		m_period = period;
		Generate();
	}
}

void CNoise::GetOctave(tNoise *current, tNoise *next, uint32 octave, float x, float y)
{
	tNoise weights;
	float u = x * (1 << (m_logWidth + octave));
	float v = y * (1 << (m_logHeight + octave));
	float floorX = Truncate(u);
	float floorY = Truncate(v);
	uint32 ix = (uint32)(floorX) & m_maskX;
	uint32 iy = (uint32)(floorY) & m_maskY;
	u -= floorX;
	v -= floorY;
	tNoise corners[4];
	weights.x = (1.0f - u) * (1.0f - v);
	weights.y = u * (1.0f - v);
	weights.z = u * v;	// should be (1 - u) * v: a mistake of the original
	weights.w = u * v;
	corners[0] = m_fields[0][ix][iy];
	corners[1] = m_fields[0][ix + 1][iy];
	corners[2] = m_fields[0][ix][iy + 1];
	corners[3] = m_fields[0][ix + 1][iy + 1];
	*current = *(const cVuMatrix*)corners * weights;
	corners[0] = m_fields[1][ix][iy];
	corners[1] = m_fields[1][ix + 1][iy];
	corners[2] = m_fields[1][ix][iy + 1];
	corners[3] = m_fields[1][ix + 1][iy + 1];
	*next = *(const cVuMatrix*)corners * weights;
}

#ifdef REVCS_TRACE
// The renderer samples this periodic tile at exact multiples of 1/16. Each
// random field stays fixed until Generate(field); only the time blend changes.
const tNoise *
CNoise::SampleWaveTile()
{
	const unsigned mode = FloatMode() & (FLOATS_NORMAL ^ FLOATS_PS2);
	if(waveTile.owner != this || waveTile.floatMode != mode){
		waveTile.owner = this;
		waveTile.floatMode = mode;
		waveTile.dirty = 3;
	}
	if(waveTile.dirty){
		const tNoise weights(1.0f, 0.5f, 0.25f, 0.0f);
		for(unsigned x = 0; x < waveSide; ++x)
			for(unsigned y = 0; y < waveSide; ++y){
				tNoise octaves[2][3];
				// GetOctave reads the two fields together, sharing cell weights.
				for(unsigned k = 0; k < 3; ++k)
					GetOctave(&octaves[0][k], &octaves[1][k], k, x / (float)waveSide, y / (float)waveSide);
				for(unsigned field = 0; field < 2; ++field){
					if(!(waveTile.dirty & (1u << field))) continue;
					cVuMatrix sum;
					sum.right = octaves[field][0];
					sum.up = octaves[field][1];
					sum.at = octaves[field][2];
					sum.pos = CVuVector(0.0f, 0.0f, 0.0f, 0.0f);
					waveTile.sums[field][x * waveSide + y] = sum * weights;
				}
			}
		waveTile.dirty = 0;
	}
	const float currentWeight = 1.0f - m_blend;
	for(unsigned i = 0; i < waveSide * waveSide; ++i)
		waveTile.blended[i] = waveTile.sums[m_current][i] * currentWeight + waveTile.sums[m_next][i] * m_blend;
	return waveTile.blended;
}
#endif

float Truncate(float f)
{
	uint32 i = *(uint32*)&f;
	if(f < 1.0f)
		return 0.0f;
	i &= ~(0x7FFFFF >> ((i >> 23) + 1));	// the sign is known to be 0
	return *(float*)&i;
}

void CNoise::Generate()
{
	for(uint32 i = 0; i < 2; i++)
		Generate(i);
	m_timeCurrent = 0.0f;
	m_timeNext = m_period;
	m_current = 0;
	m_next = 1;
}

void CNoise::Generate(uint32 field)
{
#ifdef REVCS_TRACE
	if(waveTile.owner == this) waveTile.dirty |= 1u << field;
#endif
	uint32 x = 0;
	do{
		tNoise *column = m_fields[field][x];
		uint32 y = 0;
		do{
			column[y].x = m_random();
			column[y].y = m_random();
			column[y].z = m_random();
			column[y].w = m_random();
			y++;
		}while(!(y >> m_logHeight));
		column[y] = column[0];
		x++;
	}while(!(x >> m_logWidth));
}
