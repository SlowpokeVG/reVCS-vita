// Short programs for what comes after the scene: the glow, the colour filter with
// the trails, the copies. The ones in gl3_vita.cpp do the sums of the GS step by
// step, 50 instructions for every pixel of the screen. Here the layers are worked
// out as one sum of reads, and everything that is the same for all pixels is worked
// out by the CPU. All coordinates come from the vertex program: the card then reads
// the textures ahead.
//
// Where the GS cuts off after every layer, this takes off once what that comes to
// on average. Against the exact sums the picture is off by 1.2 of 255 (rms), the
// long programs by 5.8: they have no cutting off in the glow.
//
// In Cg for vitaShaRK, 16-bit floats: the translator of vitaGL makes 32-bit ones of
// everything. gl3_vita.cpp tries the ways below one after the other on the card
// itself and keeps the first one that is right, or else the long programs.
#pragma once

namespace revcs { namespace lean {

// The rows of u_leanFinal: factors for the picture, its three moved copies, the
// picture before, the glow, the glow in all copies together, and what is added.
enum { FinalRows = 8, FinalMoves = 2, BlurRows = 3, BlurMoves = 3 };

struct Way { const char *name, *defines; bool cg; };
constexpr Way ways[] = {
	{"Cg, half reads", "#define READ(texture_, at_) tex2D<half4>(texture_, at_)\n", true},
	{"Cg", "#define READ(texture_, at_) half4(tex2D(texture_, at_))\n", true},
	{"GLSL", "", false},
};
constexpr unsigned numWays = sizeof(ways) / sizeof(ways[0]);

enum Program { Final, FinalGlow, Blur, BlurLimit, Copy, CopySolid, NumPrograms };
struct Source { const char *name, *defines; int kind; }; // kind: 0 final, 1 blur, 2 copy
constexpr Source programs[NumPrograms] = {
	{"final", "", 0}, {"final + glow", "#define GLOW\n", 0},
	{"blur", "", 1}, {"blur - limit", "#define LIMIT\n", 1},
	{"copy", "", 2}, {"copy, solid", "#define SOLID\n", 2},
};

constexpr const char *cgVertex[] = {
"varying in float4 in_pos;\n"
"uniform float4 u_leanMoves[2];\n"
"uniform float u_flip;\n"
"varying out float4 gl_Position : POSITION;\n"
"varying out float2 v_uv : TEXCOORD0;\n"
"varying out float2 v_uv1 : TEXCOORD1;\n"
"varying out float2 v_uv2 : TEXCOORD2;\n"
"varying out float2 v_uv3 : TEXCOORD3;\n"
"#ifdef GLOW\n"
"varying out float2 v_uvGlow : TEXCOORD4;\n"
"#endif\n"
"void main() {\n"
"	gl_Position = float4(in_pos.x, in_pos.y * u_flip, 0.0, 1.0);\n"
"	v_uv = in_pos.zw;\n"
"	v_uv1 = in_pos.zw - u_leanMoves[0].xy;\n"
"	v_uv2 = in_pos.zw - u_leanMoves[0].zw;\n"
"	v_uv3 = in_pos.zw - u_leanMoves[1].xy;\n"
"#ifdef GLOW\n"
"	v_uvGlow = in_pos.zw + u_leanMoves[1].zw;\n"
"#endif\n"
"}\n",
"varying in float4 in_pos;\n"
"uniform float4 u_leanMoves[3];\n"
"uniform float u_flip;\n"
"varying out float4 gl_Position : POSITION;\n"
"varying out float2 v_uv : TEXCOORD0;\n"
"varying out float2 v_uv1 : TEXCOORD1;\n"
"varying out float2 v_uv2 : TEXCOORD2;\n"
"varying out float2 v_uv3 : TEXCOORD3;\n"
"varying out float2 v_uv4 : TEXCOORD4;\n"
"varying out float2 v_uv5 : TEXCOORD5;\n"
"varying out float2 v_uv6 : TEXCOORD6;\n"
"void main() {\n"
"	gl_Position = float4(in_pos.x, in_pos.y * u_flip, 0.0, 1.0);\n"
"	float along = in_pos.z - u_leanMoves[2].x;\n"
"	v_uv = in_pos.zw + u_leanMoves[0].xy;\n"
"	v_uv1 = in_pos.zw + lerp(u_leanMoves[0].zw, u_leanMoves[0].xy, along);\n"
"	v_uv2 = in_pos.zw + u_leanMoves[0].zw;\n"
"	v_uv3 = in_pos.zw + lerp(u_leanMoves[1].xy, u_leanMoves[0].zw, along);\n"
"	v_uv4 = in_pos.zw + u_leanMoves[1].xy;\n"
"	v_uv5 = in_pos.zw + lerp(u_leanMoves[1].zw, u_leanMoves[1].xy, along);\n"
"	v_uv6 = in_pos.zw + u_leanMoves[1].zw;\n"
"}\n",
"varying in float4 in_pos;\n"
"uniform float u_flip;\n"
"varying out float4 gl_Position : POSITION;\n"
"varying out float2 v_uv : TEXCOORD0;\n"
"void main() {\n"
"	gl_Position = float4(in_pos.x, in_pos.y * u_flip, 0.0, 1.0);\n"
"	v_uv = in_pos.zw;\n"
"}\n",
};

constexpr const char *cgFragment[] = {
"varying in float2 v_uv : TEXCOORD0;\n"
"varying in float2 v_uv1 : TEXCOORD1;\n"
"varying in float2 v_uv2 : TEXCOORD2;\n"
"varying in float2 v_uv3 : TEXCOORD3;\n"
"uniform sampler2D tex0;\n"
"uniform sampler2D tex1;\n"
"uniform half4 u_leanFinal[8];\n"
"varying out half4 gl_FragColor : COLOR;\n"
"#ifdef GLOW\n"
"varying in float2 v_uvGlow : TEXCOORD4;\n"
"uniform sampler2D tex2;\n"
"#endif\n"
"void main() {\n"
"#ifdef GLOW\n"
"	half4 glow = READ(tex2, v_uvGlow) * u_leanFinal[5];\n"
"	half4 room = half4(1.0, 1.0, 1.0, 1.0) - glow;\n"
"	half4 c = glow * u_leanFinal[6] + u_leanFinal[7];\n"
"	c += min(READ(tex0, v_uv), room) * u_leanFinal[0];\n"
"	c += min(READ(tex0, v_uv1), room) * u_leanFinal[1];\n"
"	c += min(READ(tex0, v_uv2), room) * u_leanFinal[2];\n"
"	c += min(READ(tex0, v_uv3), room) * u_leanFinal[3];\n"
"#else\n"
"	half4 c = READ(tex0, v_uv) * u_leanFinal[0] + u_leanFinal[7];\n"
"	c += READ(tex0, v_uv1) * u_leanFinal[1];\n"
"	c += READ(tex0, v_uv2) * u_leanFinal[2];\n"
"	c += READ(tex0, v_uv3) * u_leanFinal[3];\n"
"#endif\n"
"	c += READ(tex1, v_uv) * u_leanFinal[4];\n"
"	gl_FragColor = c;\n"
"}\n",
"varying in float2 v_uv : TEXCOORD0;\n"
"varying in float2 v_uv1 : TEXCOORD1;\n"
"varying in float2 v_uv2 : TEXCOORD2;\n"
"varying in float2 v_uv3 : TEXCOORD3;\n"
"varying in float2 v_uv4 : TEXCOORD4;\n"
"varying in float2 v_uv5 : TEXCOORD5;\n"
"varying in float2 v_uv6 : TEXCOORD6;\n"
"uniform sampler2D tex0;\n"
"uniform half4 u_leanBlur[3];\n"
"varying out half4 gl_FragColor : COLOR;\n"
"#ifdef LIMIT\n"
"#define TAP(at_) max(READ(tex0, at_), u_leanBlur[2])\n"
"#else\n"
"#define TAP(at_) READ(tex0, at_)\n"
"#endif\n"
"void main() {\n"
"	half4 c = TAP(v_uv);\n"
"	c += TAP(v_uv1);\n"
"	c += TAP(v_uv2);\n"
"	c += TAP(v_uv3);\n"
"	c += TAP(v_uv4);\n"
"	c += TAP(v_uv5);\n"
"	c += TAP(v_uv6);\n"
"	gl_FragColor = c * u_leanBlur[0] + u_leanBlur[1];\n"
"}\n",
"varying in float2 v_uv : TEXCOORD0;\n"
"uniform sampler2D tex0;\n"
"varying out half4 gl_FragColor : COLOR;\n"
"void main() {\n"
"	half4 c = READ(tex0, v_uv);\n"
"#ifdef SOLID\n"
"	c.a = 1.0;\n"
"#endif\n"
"	gl_FragColor = c;\n"
"}\n",
};

// Pictures in the scene: rain, smoke, lights, clouds. Many of them lie over each other,
// the rain alone up to five times the whole screen. Colour * texture without fog and
// test, that is all; but the long program for it (SIMPLE SCREEN TEXTURED DIRECT of
// shaders_vita.cpp) divides for every pixel, and only then can the card read the
// texture. Here the card divides while it reads ahead. gl3_vita.cpp draws the same
// with both and compares.
enum Picture { PictureFlat, PictureInSpace, NumPictures };
constexpr const char *pictureNames[NumPictures] = {"picture", "picture in space"};
constexpr const char *pictureDefines[NumPictures] = {"", "#define SPACE\n"};
constexpr const char *pictureWays[] = { // for the first two of the ways above
	"#define READ_AT(texture_, at_) tex2Dproj<half4>(texture_, at_)\n",
	"#define READ_AT(texture_, at_) half4(tex2Dproj(texture_, at_))\n",
};

constexpr const char *pictureVertex =
"varying in float4 in_pos;\n"
"varying in float3 in_uv;\n"
"varying in float4 in_colour;\n"
"uniform float4 u_place;\n"
"uniform float4 u_target;\n"
"uniform float u_flip;\n"
"varying out float4 gl_Position : POSITION;\n"
"#ifdef SPACE\n"
"varying out float3 v_stq : TEXCOORD0;\n"
"#else\n"
"varying out float2 v_uv : TEXCOORD0;\n"
"#endif\n"
"varying out float4 v_colour : TEXCOORD1;\n"
"void main() {\n"
"	float2 p = in_pos.xy + u_target.zw;\n"
"	float z = 1.0 - in_pos.z / 8388608.0;\n"
"	z = min((z + 1.0) * 1.0006254 - 1.0, 1.0);\n" // FARCUT of the long one, in the same steps
"	float y = 1.0 - p.y * u_target.y;\n"
"	gl_Position = float4(p.x * u_target.x - 1.0, y * u_flip, z, 1.0);\n"
"#ifdef SPACE\n"
"	v_stq = float3(in_uv.xy * u_place.xy + u_place.zw * in_uv.z, in_uv.z);\n"
"#else\n"
"	v_uv = in_uv.xy * u_place.xy + u_place.zw;\n"
"#endif\n"
"	v_colour = in_colour / 128.0;\n"
"}\n";

constexpr const char *pictureFragment =
"#ifdef SPACE\n"
"varying in float3 v_stq : TEXCOORD0;\n"
"#else\n"
"varying in float2 v_uv : TEXCOORD0;\n"
"#endif\n"
"varying in half4 v_colour : TEXCOORD1;\n"
"uniform sampler2D tex0;\n"
"uniform half4 u_simple[4];\n"
"varying out half4 gl_FragColor : COLOR;\n"
"void main() {\n"
"#ifdef SPACE\n"
"	half4 texel = READ_AT(tex0, v_stq);\n"
"#else\n"
"	half4 texel = READ(tex0, v_uv);\n"
"#endif\n"
"	texel.a = u_simple[1].x + u_simple[1].y * texel.a;\n"
"	gl_FragColor = texel * v_colour;\n"
"}\n";

// The same in the GLSL that vitaGL translates, for a compiler that refuses the above
constexpr const char *glslVertex[] = {
"attribute vec4 in_pos;\n"
"uniform vec4 u_leanMoves[2];\n"
"uniform float u_flip;\n"
"varying vec2 v_uv;\n"
"varying vec2 v_uv1;\n"
"varying vec2 v_uv2;\n"
"varying vec2 v_uv3;\n"
"#ifdef GLOW\n"
"varying vec2 v_uvGlow;\n"
"#endif\n"
"void main() {\n"
"	gl_Position = vec4(in_pos.x, in_pos.y * u_flip, 0.0, 1.0);\n"
"	v_uv = in_pos.zw;\n"
"	v_uv1 = in_pos.zw - u_leanMoves[0].xy;\n"
"	v_uv2 = in_pos.zw - u_leanMoves[0].zw;\n"
"	v_uv3 = in_pos.zw - u_leanMoves[1].xy;\n"
"#ifdef GLOW\n"
"	v_uvGlow = in_pos.zw + u_leanMoves[1].zw;\n"
"#endif\n"
"}\n",
"attribute vec4 in_pos;\n"
"uniform vec4 u_leanMoves[3];\n"
"uniform float u_flip;\n"
"varying vec2 v_uv;\n"
"varying vec2 v_uv1;\n"
"varying vec2 v_uv2;\n"
"varying vec2 v_uv3;\n"
"varying vec2 v_uv4;\n"
"varying vec2 v_uv5;\n"
"varying vec2 v_uv6;\n"
"void main() {\n"
"	gl_Position = vec4(in_pos.x, in_pos.y * u_flip, 0.0, 1.0);\n"
"	float along = in_pos.z - u_leanMoves[2].x;\n"
"	v_uv = in_pos.zw + u_leanMoves[0].xy;\n"
"	v_uv1 = in_pos.zw + mix(u_leanMoves[0].zw, u_leanMoves[0].xy, along);\n"
"	v_uv2 = in_pos.zw + u_leanMoves[0].zw;\n"
"	v_uv3 = in_pos.zw + mix(u_leanMoves[1].xy, u_leanMoves[0].zw, along);\n"
"	v_uv4 = in_pos.zw + u_leanMoves[1].xy;\n"
"	v_uv5 = in_pos.zw + mix(u_leanMoves[1].zw, u_leanMoves[1].xy, along);\n"
"	v_uv6 = in_pos.zw + u_leanMoves[1].zw;\n"
"}\n",
"attribute vec4 in_pos;\n"
"uniform float u_flip;\n"
"varying vec2 v_uv;\n"
"void main() {\n"
"	gl_Position = vec4(in_pos.x, in_pos.y * u_flip, 0.0, 1.0);\n"
"	v_uv = in_pos.zw;\n"
"}\n",
};

constexpr const char *glslFragment[] = {
"varying vec2 v_uv;\n"
"varying vec2 v_uv1;\n"
"varying vec2 v_uv2;\n"
"varying vec2 v_uv3;\n"
"uniform sampler2D tex0;\n"
"uniform sampler2D tex1;\n"
"uniform vec4 u_leanFinal[8];\n"
"#ifdef GLOW\n"
"varying vec2 v_uvGlow;\n"
"uniform sampler2D tex2;\n"
"#endif\n"
"void main() {\n"
"#ifdef GLOW\n"
"	vec4 glow = texture2D(tex2, v_uvGlow) * u_leanFinal[5];\n"
"	vec4 room = vec4(1.0, 1.0, 1.0, 1.0) - glow;\n"
"	vec4 c = glow * u_leanFinal[6] + u_leanFinal[7];\n"
"	c += min(texture2D(tex0, v_uv), room) * u_leanFinal[0];\n"
"	c += min(texture2D(tex0, v_uv1), room) * u_leanFinal[1];\n"
"	c += min(texture2D(tex0, v_uv2), room) * u_leanFinal[2];\n"
"	c += min(texture2D(tex0, v_uv3), room) * u_leanFinal[3];\n"
"#else\n"
"	vec4 c = texture2D(tex0, v_uv) * u_leanFinal[0] + u_leanFinal[7];\n"
"	c += texture2D(tex0, v_uv1) * u_leanFinal[1];\n"
"	c += texture2D(tex0, v_uv2) * u_leanFinal[2];\n"
"	c += texture2D(tex0, v_uv3) * u_leanFinal[3];\n"
"#endif\n"
"	c += texture2D(tex1, v_uv) * u_leanFinal[4];\n"
"	gl_FragColor = c;\n"
"}\n",
"varying vec2 v_uv;\n"
"varying vec2 v_uv1;\n"
"varying vec2 v_uv2;\n"
"varying vec2 v_uv3;\n"
"varying vec2 v_uv4;\n"
"varying vec2 v_uv5;\n"
"varying vec2 v_uv6;\n"
"uniform sampler2D tex0;\n"
"uniform vec4 u_leanBlur[3];\n"
"#ifdef LIMIT\n"
"#define TAP(at_) max(texture2D(tex0, at_), u_leanBlur[2])\n"
"#else\n"
"#define TAP(at_) texture2D(tex0, at_)\n"
"#endif\n"
"void main() {\n"
"	vec4 c = TAP(v_uv);\n"
"	c += TAP(v_uv1);\n"
"	c += TAP(v_uv2);\n"
"	c += TAP(v_uv3);\n"
"	c += TAP(v_uv4);\n"
"	c += TAP(v_uv5);\n"
"	c += TAP(v_uv6);\n"
"	gl_FragColor = c * u_leanBlur[0] + u_leanBlur[1];\n"
"}\n",
"varying vec2 v_uv;\n"
"uniform sampler2D tex0;\n"
"void main() {\n"
"	vec4 c = texture2D(tex0, v_uv);\n"
"#ifdef SOLID\n"
"	c.a = 1.0;\n"
"#endif\n"
"	gl_FragColor = c;\n"
"}\n",
};

// ----- the numbers for them
struct Layer { float x, y, factor; }; // moved by, in parts of the picture; how much of it, 0 to 1
struct FinalInput {
	Layer layers[3]; // factor 0: not there
	float colour[3], added[3]; // of the layers; of the picture added to itself after them
	float trail[3], trailFactor;
	float glow[3], glowX, glowY; // factor and place of the glow, 0: none
};

inline void finalValues(const FinalInput &in, float (*rows)[4], float (*moves)[4])
{
	const float a = in.layers[0].factor, b = in.layers[1].factor, c = in.layers[2].factor;
	const float parts[4] = { (1 - a) * (1 - b) * (1 - c), a * (1 - b) * (1 - c), b * (1 - c), c };
	const float left = 1 - in.trailFactor;
	// What the GS cuts off in these layers, all together
	const bool added = in.added[0] != 0 || in.added[1] != 0 || in.added[2] != 0;
	const float cut = added ? 2.45f : 2.0f;
	for(int i = 0; i < FinalRows; i++) rows[i][3] = 0;
	for(int k = 0; k < 3; k++){
		rows[0][k] = (parts[0] + in.added[k]) * left;
		for(int i = 1; i < 4; i++) rows[i][k] = parts[i] * in.colour[k] * left;
		rows[4][k] = in.trail[k] * in.trailFactor;
		rows[5][k] = in.glow[k];
		rows[6][k] = rows[0][k] + rows[1][k] + rows[2][k] + rows[3][k];
		rows[7][k] = -cut / 255;
	}
	moves[0][0] = in.layers[0].x; moves[0][1] = in.layers[0].y;
	moves[0][2] = in.layers[1].x; moves[0][3] = in.layers[1].y;
	moves[1][0] = in.layers[2].x; moves[1][1] = in.layers[2].y;
	moves[1][2] = in.glowX; moves[1][3] = in.glowY;
}

// taps: the four moves in parts of the source; halfPixel: of the target; limit: 0 to 255
inline void blurValues(const float (*taps)[2], float brightness, float limit, float halfPixel, float (*rows)[4], float (*moves)[4])
{
	const float cut = 2.9f; // of seven layers
	for(int k = 0; k < 4; k++){
		rows[0][k] = k < 3 ? brightness : 0;
		rows[1][k] = k < 3 ? -(7 * limit * brightness + cut) / 255 : 1;
		rows[2][k] = limit / 255;
		moves[2][k] = 0;
	}
	for(int i = 0; i < 4; i++){
		moves[i >> 1][(i & 1) * 2] = taps[i][0];
		moves[i >> 1][(i & 1) * 2 + 1] = taps[i][1];
	}
	moves[2][0] = halfPixel;
}

} }
