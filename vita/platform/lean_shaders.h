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
enum { SoftReads = 9, SoftMoves = 5, SoftParts = 3 };

struct Way { const char *name, *defines; bool cg; };
constexpr Way ways[] = {
	{"Cg, half reads", "#define READ(texture_, at_) tex2D<half4>(texture_, at_)\n", true},
	{"Cg", "#define READ(texture_, at_) half4(tex2D(texture_, at_))\n", true},
	{"GLSL", "", false},
};
constexpr unsigned numWays = sizeof(ways) / sizeof(ways[0]);

enum Program { Final, FinalGlow, Blur, BlurLimit, Copy, CopySolid, FinalRain, FinalSmoke, NumPrograms };
struct Source { const char *name, *defines; int kind; }; // kind: 0 final, 1 blur, 2 copy
constexpr Source programs[NumPrograms] = {
	{"final", "", 0}, {"final + glow", "#define GLOW\n", 0},
	{"blur", "", 1}, {"blur - limit", "#define LIMIT\n", 1},
	{"copy", "", 2}, {"copy, solid", "#define SOLID\n", 2},
	{"final + glow + rain", "#define GLOW\n#define RAIN\n", 0}, // the rain in a small picture, see sheetsVertex
	{"final + glow + smoke", "#define GLOW\n#define RAIN\n#define SMOKE\n", 0}, // and smoke: the alpha of the small picture is what of the scene shows through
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
"#ifdef RAIN\n"
"uniform sampler2D tex3;\n"
"#endif\n"
"#ifdef SMOKE\n"
"#define SCENE(at_) (READ(tex0, at_) * rain.a)\n"
"#else\n"
"#define SCENE(at_) READ(tex0, at_)\n"
"#endif\n"
"void main() {\n"
"#ifdef GLOW\n"
"	half4 glow = READ(tex2, v_uvGlow) * u_leanFinal[5];\n"
"#ifdef SMOKE\n"
"	half4 rain = READ(tex3, v_uv);\n"
"	glow += rain;\n"
"#elif defined(RAIN)\n"
"	glow += READ(tex3, v_uv);\n"
"#endif\n"
"	half4 room = half4(1.0, 1.0, 1.0, 1.0) - glow;\n"
"	half4 c = glow * u_leanFinal[6] + u_leanFinal[7];\n"
"	c += min(SCENE(v_uv), room) * u_leanFinal[0];\n"
"	c += min(SCENE(v_uv1), room) * u_leanFinal[1];\n"
"	c += min(SCENE(v_uv2), room) * u_leanFinal[2];\n"
"	c += min(SCENE(v_uv3), room) * u_leanFinal[3];\n"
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
// The third one takes a colour off, for the small copy of the glow; the fourth one adds
// the small picture of the rain before that, the fifth one that with smoke in it.
enum Picture { PictureFlat, PictureInSpace, PictureLess, PictureRainLess, PictureSmokeLess, NumPictures };
constexpr const char *pictureNames[NumPictures] = {"picture", "picture in space", "picture - limit", "picture + rain - limit", "picture + smoke - limit"};
constexpr const char *pictureDefines[NumPictures] = {"", "#define SPACE\n", "", "#define RAIN\n", "#define RAIN\n#define SMOKE\n"};
// The pictures of their test: the two of the program, a white one, and one that shows the
// alpha of the second one
enum { NumTestPictures = 4 };
constexpr int
TestPixel(int picture, int x, int y, int k)
{
	const int c = picture == 3 ? 3 : k, v = (x * (c + 3 + 2 * (picture > 0)) + y * (6 - c)) & 511;
	return picture == 2 ? 255 : v < 256 ? v : 511 - v;
}
constexpr unsigned char testCorners[4][4] = {{255, 128, 20, 128}, {40, 200, 90, 64}, {128, 128, 128, 0}, {70, 10, 250, 100}}; // their colours. 128: as the picture is
// What the last three have to show, worked out from pictures of the program that is known
// to be right: the first picture, the second one, a white one, all in the colours of the
// corners, and the alpha of the second one as it is. All 0 to 255. tests/soft_glow.cpp
// does by hand what the card does: in 0.36 the limit at white was missing here, and the
// console threw out a program that was right.
constexpr int
ExpectedPicture(Picture which, int first, int second, int white, int alpha, int less)
{
	int sum = which == PictureSmokeLess ? (first * alpha + 127) / 255 : first;
	if(which == PictureRainLess || which == PictureSmokeLess) sum += second;
	if(which == PictureSmokeLess && sum > white) sum = white; // that one stops at white before the colour
	sum -= less;
	return sum < 0 ? 0 : sum > 255 ? 255 : sum;
}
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
"	float z = min(max(1.0204082 - in_pos.z * 1.9462742e-6, min(16777215.0 - in_pos.z, 64.0) / 1048576.0 - 1.0), 1.0);\n" // FARCUT of the long one, in the same steps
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
// The rain, the pools of light, their reflections on a wet road, smoke: at night in the
// rain five such layers lie over every pixel, so here every instruction counts. The
// factor of the alpha goes into the colour of the corner already (only where the alpha
// is the one of the texture times something). In space the card gets the distance as the
// w of the corner: it finds the place in the texture itself and reads it ahead. That
// would bend the colour too, which the GS mixes along the screen: so it goes in times w
// and is multiplied with the 1 / w of the pixel again.
struct ShortWay { const char *name, *defines; bool flat; }; // flat: also for the other two
constexpr ShortWay shortWays[] = { // all are tried on the card: the shortest one that is right is taken
	{"half", "#define READ(texture_, at_) tex2D<half4>(texture_, at_)\n#define REAL4 half4\n#define OF_W(w_) half(w_)\n", true},
	{"float", "#define READ(texture_, at_) half4(tex2D(texture_, at_))\n#define REAL4 float4\n#define OF_W(w_) (w_)\n", true},
	{"projected", "#define PROJECTED\n#define READ(texture_, at_) tex2Dproj<half4>(texture_, at_)\n#define REAL4 half4\n", false},
};
enum Short { ShortFlat, ShortInSpace, ShortPlain, NumShort }; // plain: without a texture, the sky for one
constexpr const char *shortNames[NumShort] = {"sprite", "sprite in space", "sprite without texture"};
constexpr const char *shortDefines[NumShort] = {"", "#define SPACE\n", "#define PLAIN\n"};

constexpr const char *shortVertex =
"varying in float4 in_pos;\n"
"varying in float3 in_uv;\n"
"varying in float4 in_colour;\n"
"uniform float4 u_place;\n"
"uniform float4 u_target;\n"
"uniform float4 u_simple[4];\n"
"uniform float u_flip;\n"
"varying out float4 gl_Position : POSITION;\n"
"#ifdef PROJECTED\n"
"varying out float3 v_uv : TEXCOORD0;\n"
"#else\n"
"varying out float2 v_uv : TEXCOORD0;\n"
"#endif\n"
"varying out float4 v_colour : TEXCOORD1;\n"
"void main() {\n"
"	float2 p = in_pos.xy + u_target.zw;\n"
"	float z = min(max(1.0204082 - in_pos.z * 1.9462742e-6, min(16777215.0 - in_pos.z, 64.0) / 1048576.0 - 1.0), 1.0);\n" // as in pictureVertex
"	float y = 1.0 - p.y * u_target.y;\n"
"	gl_Position = float4(p.x * u_target.x - 1.0, y * u_flip, z, 1.0);\n"
"#ifdef PLAIN\n"
"	v_colour = in_colour * float4(1.0 / 255.0, 1.0 / 255.0, 1.0 / 255.0, 1.0 / 128.0);\n"	// no texture to brighten, so 255 is all of a colour
"#else\n"
"	v_colour = in_colour * float4(1.0 / 128.0, 1.0 / 128.0, 1.0 / 128.0, u_simple[1].y / 128.0);\n"
"#endif\n"
"#ifdef PROJECTED\n"
"	v_uv = float3(in_uv.xy * u_place.xy + u_place.zw * in_uv.z, in_uv.z);\n"	// with four numbers the compiler takes the read for one of a shadow
"#elif defined(SPACE)\n"
"	float w = 1.0 / in_uv.z;\n"
"	gl_Position = gl_Position * w;\n"
"	v_colour = v_colour * w;\n"
"	v_uv = in_uv.xy * w * u_place.xy + u_place.zw;\n"
"#else\n"
"	v_uv = in_uv.xy * u_place.xy + u_place.zw;\n"
"#endif\n"
"}\n";

constexpr const char *shortFragment =
"#ifdef PROJECTED\n"
"varying in float3 v_uv : TEXCOORD0;\n"
"varying in half4 v_colour : TEXCOORD1;\n"
"#else\n"
"varying in float2 v_uv : TEXCOORD0;\n"
"varying in REAL4 v_colour : TEXCOORD1;\n"
"#ifdef SPACE\n"
"varying in float4 v_at : WPOS;\n"
"#endif\n"
"#endif\n"
"uniform sampler2D tex0;\n"
"varying out half4 gl_FragColor : COLOR;\n"
"void main() {\n"
"#ifdef PLAIN\n"
"	gl_FragColor = half4(v_colour);\n"
"#elif defined(SPACE) && !defined(PROJECTED)\n"
"	gl_FragColor = READ(tex0, v_uv) * half4(v_colour * OF_W(v_at.w));\n"
"#else\n"
"	gl_FragColor = READ(tex0, v_uv) * half4(v_colour);\n"
"#endif\n"
"}\n";

constexpr const char *lessFragment = // nobody asks for the alpha of the small copy
"varying in float2 v_uv : TEXCOORD0;\n"
"varying in half4 v_colour : TEXCOORD1;\n"
"uniform sampler2D tex0;\n"
"#ifdef RAIN\n"
"uniform sampler2D tex1;\n"
"#endif\n"
"uniform half4 u_leanLess;\n"
"varying out half4 gl_FragColor : COLOR;\n"
"void main() {\n"
"#ifdef SMOKE\n"
"	half4 rain = READ(tex1, v_uv);\n"
"	gl_FragColor = min(READ(tex0, v_uv) * rain.a + rain, half4(1.0, 1.0, 1.0, 1.0)) * v_colour - u_leanLess;\n"	// flames add up to more than white
"#elif defined(RAIN)\n"
"	gl_FragColor = (READ(tex0, v_uv) + READ(tex1, v_uv)) * v_colour - u_leanLess;\n"
"#else\n"
"	gl_FragColor = READ(tex0, v_uv) * v_colour - u_leanLess;\n"
"#endif\n"
"}\n";

// The rain of the original is up to 35 sheets of 18 x 22 metres in front of the camera,
// ten of them over each other: that many times the card reads and writes the whole
// picture for them. They are soft and nothing but vertical streaks, so a picture of half
// the width and a quarter of the height holds them (off by 0.2 to 0.6 of 255 on average).
// They are added up in that one, and it is added by programs that run anyway: one read
// more. What stands in front of a sheet comes from the depth buffer of the scene; the card
// stores the depth with a mask in the sign. The factors are those of sprites in space.
constexpr const char *sheetsVertex =
"varying in float4 in_pos;\n"
"varying in float3 in_uv;\n"
"varying in float4 in_colour;\n"
"uniform float4 u_place;\n"
"uniform float4 u_target;\n"
"uniform float u_flip;\n"
"varying out float4 gl_Position : POSITION;\n"
"varying out float3 v_stq : TEXCOORD0;\n"
"varying out float3 v_at : TEXCOORD1;\n"
"varying out float4 v_colour : TEXCOORD2;\n"
"void main() {\n"
"	float2 p = in_pos.xy + u_target.zw;\n"
"	float z = min(max(1.0204082 - in_pos.z * 1.9462742e-6, min(16777215.0 - in_pos.z, 64.0) / 1048576.0 - 1.0), 1.0);\n" // as in pictureVertex
"	float2 at = p * u_target.xy;\n"
"	gl_Position = float4(at.x - 1.0, (1.0 - at.y) * u_flip, z, 1.0);\n"
"	v_stq = float3(in_uv.xy * u_place.xy + u_place.zw * in_uv.z, in_uv.z);\n"
"	v_at = float3(at * 0.5, z * 0.5 + 0.5);\n" // where it is in the picture, and how far
"	v_colour = in_colour / 128.0;\n"
"}\n";
constexpr const char *sheetsWays[] = { // for the first two of the ways above
	"#define READ_AT(texture_, at_) tex2Dproj<half4>(texture_, at_)\n#define READ_DEPTH(texture_, at_) tex2D<float>(texture_, at_)\n",
	"#define READ_AT(texture_, at_) half4(tex2Dproj(texture_, at_))\n#define READ_DEPTH(texture_, at_) tex2D(texture_, at_).x\n",
};
constexpr const char *sheetsFragment =
"varying in float3 v_stq : TEXCOORD0;\n"
"varying in float3 v_at : TEXCOORD1;\n"
"varying in half4 v_colour : TEXCOORD2;\n"
"uniform sampler2D tex0;\n"
"uniform sampler2D tex1;\n"
"varying out half4 gl_FragColor : COLOR;\n"
"void main() {\n"
"	float seen = v_at.z <= abs(READ_DEPTH(tex1, v_at.xy)) ? 1.0 : 0.0;\n"
"	gl_FragColor = READ_AT(tex0, v_stq) * v_colour * half(seen);\n"
"}\n";
// That is 9 instructions for each pixel of a sheet, and up to 20 of them are over each
// other while they pass the camera. So first one draw (cgVertex[2] goes with it) takes the
// depth of the scene over into the depth buffer of the small picture: then a sheet is a
// sprite in space like any other, with 4 instructions, and what is covered costs nothing.
constexpr const char *depthFragment =
"varying in float2 v_uv : TEXCOORD0;\n"
"uniform sampler2D tex1;\n"
"varying out half4 gl_FragColor : COLOR;\n"
"varying out float gl_FragDepth : DEPTH;\n"
"void main() {\n"
"	gl_FragColor = half4(0.0, 0.0, 0.0, 0.0);\n"
"	gl_FragDepth = abs(READ_DEPTH(tex1, v_uv));\n"
"}\n";

// The glow in two passes. The game blurs its small copy in four rounds of seven
// layers: moved to the sides, to the corners, and both once more. In any other order
// that comes to the same, so here one pass does both rounds to the sides and one both
// to the corners. The GS moves by whole pixels, and not everywhere by the same ones:
// the layers between two moves go from the one to the other along the picture. So the
// picture falls into parts. A read between pixels takes a share of each, and nine of
// them are both rounds: exactly, but for the middle of the corners (0.4 of 49).
struct SoftRead { float x, y, weight; }; // moved by, in pixels; of 49 = seven layers twice
struct SoftPart { int end; SoftRead reads[SoftReads]; }; // up to this column of the 256
constexpr SoftPart softSides[] = {
	{67, {{0, -2, 4}, {-1, -1, 4}, {1, -1, 8}, {-2, 0, 1}, {0, 0, 12}, {2, 0, 4}, {-1, 1, 4}, {1, 1, 8}, {0, 2, 4}}},
	{124, {{0, -2, 4}, {-.5f, -1, 8}, {.5f, -1, 8}, {-1.2f, 0, 5}, {0, 0, 10}, {1.2f, 0, 5}, {-.5f, 1, 4}, {.5f, 1, 4}, {0, 2, 1}}},
	{195, {{0, -2, 1}, {-.5f, -1, 4}, {2/3.f, -1, 6}, {-1.2f, 0, 5}, {0, 0, 10}, {4/3.f, 0, 12}, {-.5f, 1, 4}, {2/3.f, 1, 6}, {0, 2, 1}}},
	{256, {{0, -2, 4}, {-1, -1, 8}, {1, -1, 8}, {-2, 0, 4}, {0, 0, 12}, {2, 0, 4}, {-1, 1, 4}, {1, 1, 4}, {0, 2, 1}}},
};
constexpr SoftPart softCorners[] = {
	{65, {{-2, -2, 1}, {0, -2, 4}, {2, -2, 4}, {-2, 0, 4}, {0, 0, 12}, {2, 0, 8}, {-2, 2, 4}, {0, 2, 8}, {2, 2, 4}}},
	{193, {{-1.2f, -1.6f, 5}, {0, -1.6f, 5}, {1.2f, -1.6f, 5}, {-4/3.f, 0, 6}, {0, 0, 7}, {4/3.f, 0, 6}, {-1.2f, 1.6f, 5}, {0, 1.6f, 5}, {1.2f, 1.6f, 5}}},
	{256, {{-2, -2, 4}, {0, -2, 8}, {2, -2, 4}, {-2, 0, 8}, {0, 0, 12}, {2, 0, 4}, {-2, 2, 4}, {0, 2, 4}, {2, 2, 1}}},
};
constexpr float softCut = 5.9f; // what the GS cuts off in fourteen layers

constexpr const char *softVertex =
"varying in float4 in_pos;\n"
"uniform float4 u_softMoves[5];\n"
"uniform float u_flip;\n"
"varying out float4 gl_Position : POSITION;\n"
"varying out float2 v_uv : TEXCOORD0;\n"
"varying out float2 v_uv1 : TEXCOORD1;\n"
"varying out float2 v_uv2 : TEXCOORD2;\n"
"varying out float2 v_uv3 : TEXCOORD3;\n"
"varying out float2 v_uv4 : TEXCOORD4;\n"
"varying out float2 v_uv5 : TEXCOORD5;\n"
"varying out float2 v_uv6 : TEXCOORD6;\n"
"varying out float2 v_uv7 : TEXCOORD7;\n"
"varying out float2 v_uv8 : TEXCOORD8;\n"
"void main() {\n"
"	gl_Position = float4(in_pos.x, in_pos.y * u_flip, 0.0, 1.0);\n"
"	v_uv = in_pos.zw + u_softMoves[0].xy;\n"
"	v_uv1 = in_pos.zw + u_softMoves[0].zw;\n"
"	v_uv2 = in_pos.zw + u_softMoves[1].xy;\n"
"	v_uv3 = in_pos.zw + u_softMoves[1].zw;\n"
"	v_uv4 = in_pos.zw + u_softMoves[2].xy;\n"
"	v_uv5 = in_pos.zw + u_softMoves[2].zw;\n"
"	v_uv6 = in_pos.zw + u_softMoves[3].xy;\n"
"	v_uv7 = in_pos.zw + u_softMoves[3].zw;\n"
"	v_uv8 = in_pos.zw + u_softMoves[4].xy;\n"
"}\n";

constexpr const char *softFragment =
"varying in float2 v_uv : TEXCOORD0;\n"
"varying in float2 v_uv1 : TEXCOORD1;\n"
"varying in float2 v_uv2 : TEXCOORD2;\n"
"varying in float2 v_uv3 : TEXCOORD3;\n"
"varying in float2 v_uv4 : TEXCOORD4;\n"
"varying in float2 v_uv5 : TEXCOORD5;\n"
"varying in float2 v_uv6 : TEXCOORD6;\n"
"varying in float2 v_uv7 : TEXCOORD7;\n"
"varying in float2 v_uv8 : TEXCOORD8;\n"
"uniform sampler2D tex0;\n"
"uniform half4 u_softParts[3];\n"
"varying out half4 gl_FragColor : COLOR;\n"
"void main() {\n"
"	half3 c = READ(tex0, v_uv).rgb * u_softParts[0].x + u_softParts[2].yyy;\n"
"	c += READ(tex0, v_uv1).rgb * u_softParts[0].y;\n"
"	c += READ(tex0, v_uv2).rgb * u_softParts[0].z;\n"
"	c += READ(tex0, v_uv3).rgb * u_softParts[0].w;\n"
"	c += READ(tex0, v_uv4).rgb * u_softParts[1].x;\n"
"	c += READ(tex0, v_uv5).rgb * u_softParts[1].y;\n"
"	c += READ(tex0, v_uv6).rgb * u_softParts[1].z;\n"
"	c += READ(tex0, v_uv7).rgb * u_softParts[1].w;\n"
"	c += READ(tex0, v_uv8).rgb * u_softParts[2].x;\n"
"	gl_FragColor = half4(c, 1.0);\n"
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
"#ifdef RAIN\n"
"uniform sampler2D tex3;\n"
"#endif\n"
"#ifdef SMOKE\n"
"#define SCENE(at_) (texture2D(tex0, at_) * rain.a)\n"
"#else\n"
"#define SCENE(at_) texture2D(tex0, at_)\n"
"#endif\n"
"void main() {\n"
"#ifdef GLOW\n"
"	vec4 glow = texture2D(tex2, v_uvGlow) * u_leanFinal[5];\n"
"#ifdef SMOKE\n"
"	vec4 rain = texture2D(tex3, v_uv);\n"
"	glow += rain;\n"
"#elif defined(RAIN)\n"
"	glow += texture2D(tex3, v_uv);\n"
"#endif\n"
"	vec4 room = vec4(1.0, 1.0, 1.0, 1.0) - glow;\n"
"	vec4 c = glow * u_leanFinal[6] + u_leanFinal[7];\n"
"	c += min(SCENE(v_uv), room) * u_leanFinal[0];\n"
"	c += min(SCENE(v_uv1), room) * u_leanFinal[1];\n"
"	c += min(SCENE(v_uv2), room) * u_leanFinal[2];\n"
"	c += min(SCENE(v_uv3), room) * u_leanFinal[3];\n"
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

// size: of the picture in pixels; brightness: of one layer
inline void softValues(const SoftPart &part, float size, float brightness, float (*moves)[4], float (*parts)[4])
{
	moves[4][2] = moves[4][3] = parts[2][2] = parts[2][3] = 0;
	for(int i = 0; i < SoftReads; i++){
		moves[i >> 1][(i & 1) * 2] = part.reads[i].x / size;
		moves[i >> 1][(i & 1) * 2 + 1] = part.reads[i].y / size;
		parts[i >> 2][i & 3] = part.reads[i].weight * brightness * brightness;
	}
	parts[2][1] = -softCut / 255;
}

} }
