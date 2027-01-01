// Short programs for the models and the city: colour * texture, the test, the fog, the
// reflection on cars. The long ones are gMeshVertexSource with gSimpleFragmentSource of
// shaders_vita.cpp; there vitaGL makes 32-bit numbers of everything, and all sums that
// are the same along a whole triangle are done again for each pixel.
//
// The place of a vertex has to come out the same to the last bit, whoever works it out:
// layers of one model lie at the same depth. So the vertex program is the long one, line
// by line, and only what it hands on is another:
//  - the fog comes as one factor and one colour to add, mix(fog, c, f) = c * f + fog * (1 - f),
//    and with S_NOFOG in it already;
//  - the place in the texture without the third number, which is always one here.
// gl3_vita.cpp draws a pattern with both programs and compares.
#pragma once
#include <string>

namespace revcs { namespace lean {

constexpr const char *worldTypes =
"#define vec2 float2\n"
"#define vec3 float3\n"
"#define vec4 float4\n"
"#define ivec4 int4\n"
"#define mix lerp\n"
"#define attribute varying in\n";

struct Exchange { const char *from, *to; };
constexpr Exchange worldExchanges[] = {
	{"varying vec3 v_stq;\n"
	 "varying vec4 v_colour;\n"
	 "varying float v_fog;\n",
	 "uniform vec4 u_simpleV[4];\n"
	 "varying out vec4 gl_Position : POSITION;\n"
	 "#ifdef TEXTURED\n"
	 "varying out vec2 v_uv : TEXCOORD0;\n"
	 "#endif\n"
	 "varying out vec4 v_colour : TEXCOORD1;\n"
	 "varying out vec4 v_fog : TEXCOORD2;\n"},
	{"varying vec2 v_shine;\n",
	 "varying out vec2 v_shine : TEXCOORD3;\n"
	 "varying out vec4 v_shineFog : TEXCOORD4;\n"},
	{"	v_stq = vec3(tc * u_place.xy + u_place.zw, 1.0);\n",
	 "#ifdef TEXTURED\n"
	 "	v_uv = tc * u_place.xy + u_place.zw;\n"
	 "#endif\n"},
	{"	v_fog = clamp(p.w * u_vertex[9].x + u_vertex[9].y, 0.0, 255.0) / 255.0;\n",
	 "	float seen = clamp(p.w * u_vertex[9].x + u_vertex[9].y, 0.0, 255.0) / 255.0;\n"
	 "	float own = max(seen, u_simpleV[1].z);\n"
	 "	v_fog = vec4(u_simpleV[3].xyz * (1.0 - own), own);\n"
	 "#ifdef SHINE\n"
	 "	own = max(seen, u_shineV[1].y);\n"
	 "	v_shineFog = vec4(u_simpleV[3].xyz * (1.0 - own), own) * u_shineV[1].x;\n"
	 "#endif\n"
	 "#ifdef LEAF\n"
	 "	v_colour.w *= u_simpleV[1].y;\n"
	 "#endif\n"},
};

// Nothing: the long program is not what this was written for
inline std::string worldVertex(std::string text)
{
	for(const Exchange &e : worldExchanges){
		const size_t at = text.find(e.from);
		if(at == std::string::npos || text.find(e.from, at + 1) != std::string::npos) return "";
		text.replace(at, std::char_traits<char>::length(e.from), e.to);
	}
	return worldTypes + text;
}

// Leaves and fences. Of the 14 instructions for a pixel 10 come before it is clear whether it stays, and in a bush that the camera stands in three of four do not. Where the
// alpha is the texture's times a number (u_simple[1].x is 0) that number goes into the colours of the corners, and there is one program for each side of the test.
// LEAF 1: what has at least that alpha stays, 2: what has at most that much. All ways are tried on the card, the shortest one that is right is taken
struct LeafWay { const char *name, *defines; };
constexpr LeafWay leafWays[] = {
	{"compare", "#define BELOW(a_, b_) if (a_ < b_) discard\n"},
	{"clip", "#define BELOW(a_, b_) clip(a_ - b_)\n"},
	{"float", "#define LEAFLONG\n#define BELOW(a_, b_) if (float(a_) < float(b_)) discard\n"},
};
constexpr int numLeafWays = sizeof(leafWays) / sizeof(leafWays[0]);
constexpr const char *leafKinds[] = { "#define LEAF 1\n", "#define LEAF 2\n" };

constexpr const char *worldFragment =
"#ifdef LEAFLONG\n"
"uniform float4 u_simple[4];\n"
"#else\n"
"uniform half4 u_simple[4];\n"
"#endif\n"
"varying in half4 v_colour : TEXCOORD1;\n"
"varying in half4 v_fog : TEXCOORD2;\n"
"varying out half4 gl_FragColor : COLOR;\n"
"#ifdef TEXTURED\n"
"varying in float2 v_uv : TEXCOORD0;\n"
"uniform sampler2D tex0;\n"
"#endif\n"
"#ifdef SHINE\n"
"uniform half4 u_shine[3];\n"
"varying in float2 v_shine : TEXCOORD3;\n"
"varying in half4 v_shineFog : TEXCOORD4;\n"
"uniform sampler2D tex1;\n"
"#endif\n"
"void main() {\n"
"	half3 one = half3(1.0, 1.0, 1.0);\n"
"#ifdef LEAF\n"
"	half4 c = READ(tex0, v_uv) * v_colour;\n"
"#if LEAF == 1\n"
"	BELOW(c.w, u_simple[1].w);\n"
"#else\n"
"	BELOW(u_simple[1].w, c.w);\n"
"#endif\n"
"#else\n"
"#ifdef TEXTURED\n"
"	half4 c = READ(tex0, v_uv);\n"
"	c.w = u_simple[1].x + u_simple[1].y * c.w;\n"
"	c = c * v_colour;\n"
"#else\n"
"	half4 c = v_colour * half4(0.50196078, 0.50196078, 0.50196078, 1.0);\n"
"#endif\n"
"#ifdef TEST\n"
"	if ((c.w - u_simple[1].w) * u_simple[2].w < 0.0) discard;\n"
"#endif\n"
"#endif\n"
"	c.xyz = min(c.xyz, one) * v_fog.w + v_fog.xyz;\n"
"#ifdef SHINE\n"
"	half4 r = READ(tex1, v_shine);\n"
"	half3 tint = r.xyz * lerp(v_colour.xyz, one, u_shine[1].z);\n"
"	c.xyz = c.xyz + min(tint, one) * v_shineFog.w + v_shineFog.xyz;\n"
"	c.w = (u_shine[2].x + u_shine[2].y * r.w) * v_colour.w;\n"
"#endif\n"
"#ifdef DIRECT\n"
"	gl_FragColor = c;\n"
"#else\n"
"	half alpha = min(c.w, 1.9921875);\n"
"	half factor = u_simple[0].x + u_simple[0].y * alpha;\n"
"	gl_FragColor = half4(min(c.xyz * factor, one), min(u_simple[0].z + u_simple[0].w * alpha, 1.0));\n"
"#endif\n"
"}\n";

} }
