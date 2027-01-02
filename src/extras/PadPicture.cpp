// The picture of the Vita on the page "CONTROLS": the disc has only that of the pad of the PS2. It is drawn here from its measures, in the same style: grey lines, dark inside, and a line from
// each button to its text (ControlPadMenuItem.cpp writes those). In millimetres from the upper left corner of the machine, which is 182 x 83.5
#include "padpicture.h"
#include "../rw/gfx.h"
#include <math.h>
#include <stdlib.h>

namespace {
const float MM = PADPICTURE_PIXELS_PER_MM, LEFT = PADPICTURE_LEFT * 2.0f, TOP = PADPICTURE_TOP * 2.0f;	// two pixels to a unit of the menu
enum { WIDTH = PADPICTURE_WIDTH * 2, HEIGHT = PADPICTURE_HEIGHT * 2 };

struct sColour { float r, g, b, a; };
const sColour GREY = { 104, 104, 104, 1 }, LINE = { 92, 92, 92, 1 }, INSIDE = { 6, 5, 8, 1 }, SCREEN = { 14, 10, 20, 1 }, BUTTON = { 24, 23, 26, 1 }, NOTHING = { 0, 0, 0, 0 };
struct sLimits { float left, top, right, bottom; };
const sLimits EVERYWHERE = { -1000, -1000, 1000, 1000 };

float *gPixels;	// red, green, blue, all times alpha, and alpha

inline float Clamp1(float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }

inline void
Over(float *p, const sColour &c, float part)
{
	const float a = c.a * part;
	p[0] = c.r * a + p[0] * (1.0f - a);
	p[1] = c.g * a + p[1] * (1.0f - a);
	p[2] = c.b * a + p[2] * (1.0f - a);
	p[3] = a + p[3] * (1.0f - a);
}

// distance(x, y): in pixels, negative inside. The edge is a pixel wide
template<class T> void
Shape(float left, float top, float right, float bottom, const sColour &inside, const sColour &edge, float line, const sLimits &limits, T distance)
{
	left = fmaxf(left, limits.left) * MM + LEFT; right = fminf(right, limits.right) * MM + LEFT;
	top = fmaxf(top, limits.top) * MM + TOP; bottom = fminf(bottom, limits.bottom) * MM + TOP;
	const int x0 = (int)fmaxf(left - 3.0f, 0.0f), x1 = (int)fminf(right + 3.0f, WIDTH - 1.0f), y0 = (int)fmaxf(top - 3.0f, 0.0f), y1 = (int)fminf(bottom + 3.0f, HEIGHT - 1.0f);
	for(int y = y0; y <= y1; y++)
		for(int x = x0; x <= x1; x++){
			const float px = x + 0.5f, py = y + 0.5f, d = distance((px - LEFT) / MM, (py - TOP) / MM) * MM;
			if(d > line)
				continue;
			const float cut = Clamp1(px - left + 0.5f) * Clamp1(right - px + 0.5f) * Clamp1(py - top + 0.5f) * Clamp1(bottom - py + 0.5f);
			float *p = gPixels + 4 * (y * WIDTH + x);
			Over(p, inside, Clamp1(0.5f - d) * cut);
			Over(p, edge, Clamp1(0.5f + 0.5f * line - fabsf(d)) * cut);
		}
}

float
BoxDistance(float x, float y, float halfWidth, float halfHeight, float radius)
{
	const float dx = fabsf(x) - halfWidth + radius, dy = fabsf(y) - halfHeight + radius;
	return hypotf(fmaxf(dx, 0.0f), fmaxf(dy, 0.0f)) + fminf(fmaxf(dx, dy), 0.0f) - radius;
}

void
Box(float x, float y, float halfWidth, float halfHeight, float radius, const sColour &inside, const sColour &edge, float line, const sLimits &limits = EVERYWHERE)
{
	Shape(x - halfWidth, y - halfHeight, x + halfWidth, y + halfHeight, inside, edge, line, limits, [=](float px, float py) { return BoxDistance(px - x, py - y, halfWidth, halfHeight, radius); });
}

void Circle(float x, float y, float radius, const sColour &inside, const sColour &edge, float line) { Box(x, y, radius, radius, radius, inside, edge, line); }

void
Stroke(float x0, float y0, float x1, float y1, float width, const sColour &colour)	// width: in pixels
{
	const float half = 0.5f * width / MM, dx = x1 - x0, dy = y1 - y0, length = dx * dx + dy * dy;
	Shape(fminf(x0, x1) - half, fminf(y0, y1) - half, fmaxf(x0, x1) + half, fmaxf(y0, y1) + half, colour, NOTHING, 0.5f, EVERYWHERE, [=](float px, float py) {
		const float t = Clamp1(((px - x0) * dx + (py - y0) * dy) / length);
		return hypotf(px - x0 - t * dx, py - y0 - t * dy) - half;
	});
}

void
DrawVita()
{
	const float W = PADPICTURE_MACHINE_WIDTH, H = PADPICTURE_MACHINE_HEIGHT, EDGE = 2.6f;
	// L and R: what stands out of the body at the two upper corners
	const sLimits l = { 5.5f, -4, 45, 13 }, r = { W - 45, -4, W - 5.5f, 13 };
	Box(W / 2, H / 2, W / 2 + 2.2f, H / 2 + 2.2f, 40, BUTTON, GREY, EDGE, l);
	Box(W / 2, H / 2, W / 2 + 2.2f, H / 2 + 2.2f, 40, BUTTON, GREY, EDGE, r);
	Box(W / 2, H / 2, W / 2, H / 2, 38, INSIDE, GREY, EDGE);
	Box(W / 2, H / 2 - 1, 55.4f, 31.2f, 1, SCREEN, LINE, 1.5f);
	// the letters of L and R
	Stroke(28, 3.2f, 28, 7.2f, 1.8f, GREY); Stroke(28, 7.2f, 30.4f, 7.2f, 1.8f, GREY);
	Stroke(W - 30, 3.2f, W - 30, 7.2f, 1.8f, GREY); Stroke(W - 30, 3.2f, W - 28.4f, 3.2f, 1.8f, GREY); Stroke(W - 28.4f, 3.2f, W - 28.4f, 5.2f, 1.8f, GREY); Stroke(W - 28.4f, 5.2f, W - 30, 5.2f, 1.8f, GREY);
	Stroke(W - 29.6f, 5.2f, W - 28.2f, 7.2f, 1.8f, GREY);
	// directional buttons
	const float DX = 17.5f, DY = PADPICTURE_DPAD_Y, ARM = 8.6f, THICK = 2.9f;
	Shape(DX - ARM, DY - ARM, DX + ARM, DY + ARM, BUTTON, GREY, 2.0f, EVERYWHERE, [=](float x, float y) {
		return fminf(BoxDistance(x - DX, y - DY, ARM, THICK, 0.9f), BoxDistance(x - DX, y - DY, THICK, ARM, 0.9f)); });
	// sticks
	for(int i = 0; i < 2; i++){
		const float x = i ? W - PADPICTURE_STICK_X : PADPICTURE_STICK_X;
		Circle(x, PADPICTURE_STICK_Y, 7, BUTTON, GREY, 2);
		Circle(x, PADPICTURE_STICK_Y, 4.6f, INSIDE, LINE, 1.4f);
	}
	// the four buttons with their signs, in the colours of the pad
	const float BX = W - 17.5f, BY = PADPICTURE_DPAD_Y, STEP = PADPICTURE_BUTTON_STEP, R = 3.9f;
	const sColour green = { 40, 128, 96, 1 }, red = { 150, 62, 74, 1 }, blue = { 72, 88, 160, 1 }, pink = { 142, 86, 124, 1 };
	Circle(BX, BY - STEP, R, BUTTON, GREY, 1.8f); Circle(BX + STEP, BY, R, BUTTON, GREY, 1.8f); Circle(BX, BY + STEP, R, BUTTON, GREY, 1.8f); Circle(BX - STEP, BY, R, BUTTON, GREY, 1.8f);
	const float ty = BY - STEP - 0.3f;
	Stroke(BX, ty - 1.9f, BX + 2, ty + 1.5f, 1.8f, green); Stroke(BX + 2, ty + 1.5f, BX - 2, ty + 1.5f, 1.8f, green); Stroke(BX - 2, ty + 1.5f, BX, ty - 1.9f, 1.8f, green);
	Circle(BX + STEP, BY, 1.9f, NOTHING, red, 1.8f);
	Stroke(BX - 1.6f, BY + STEP - 1.6f, BX + 1.6f, BY + STEP + 1.6f, 1.8f, blue); Stroke(BX - 1.6f, BY + STEP + 1.6f, BX + 1.6f, BY + STEP - 1.6f, 1.8f, blue);
	Box(BX - STEP, BY, 1.7f, 1.7f, 0, NOTHING, pink, 1.8f);
	// the button that leaves the game, Select and Start
	Circle(19, 68.5f, 2.6f, BUTTON, LINE, 1.4f);
	Box(PADPICTURE_SELECT_X, PADPICTURE_START_Y, 2.4f, 1.5f, 1.5f, BUTTON, GREY, 1.4f);
	Box(PADPICTURE_START_X, PADPICTURE_START_Y, 2.4f, 1.5f, 1.5f, BUTTON, GREY, 1.4f);
	// the lines to the texts
	const float FIRST = -PADPICTURE_LEFT * 2.0f / MM, LAST = (WIDTH - LEFT) / MM, THIN = 1.6f;
	Stroke(FIRST, PADPICTURE_L_Y, 9.5f, PADPICTURE_L_Y, THIN, LINE);
	Stroke(FIRST, DY - 6.8f, DX - 0.5f, DY - 6.8f, THIN, LINE);
	Stroke(FIRST, DY, DX - 6, DY, THIN, LINE);
	Stroke(FIRST, DY + 6.8f, DX - 0.5f, DY + 6.8f, THIN, LINE);
	Stroke(FIRST, PADPICTURE_STICK_Y, PADPICTURE_STICK_X - 7, PADPICTURE_STICK_Y, THIN, LINE);
	Stroke(W - 9.5f, PADPICTURE_L_Y, LAST, PADPICTURE_L_Y, THIN, LINE);
	Stroke(BX - STEP, BY - R, BX - STEP, PADPICTURE_SQUARE_Y, THIN, LINE); Stroke(BX - STEP, PADPICTURE_SQUARE_Y, LAST, PADPICTURE_SQUARE_Y, THIN, LINE);
	Stroke(BX + R, BY - STEP, LAST, BY - STEP, THIN, LINE);
	Stroke(BX + STEP + R, BY, LAST, BY, THIN, LINE);
	Stroke(BX + R, BY + STEP, LAST, BY + STEP, THIN, LINE);
	Stroke(W - PADPICTURE_STICK_X + 7, PADPICTURE_STICK_Y, LAST, PADPICTURE_STICK_Y, THIN, LINE);
	Stroke(PADPICTURE_START_X + 2.4f, PADPICTURE_START_Y, LAST, PADPICTURE_START_Y, THIN, LINE);
	Stroke(PADPICTURE_SELECT_X, PADPICTURE_START_Y + 1.5f, PADPICTURE_SELECT_X, PADPICTURE_SELECT_Y, THIN, LINE); Stroke(PADPICTURE_SELECT_X, PADPICTURE_SELECT_Y, LAST, PADPICTURE_SELECT_Y, THIN, LINE);
}
}

gfx::Texture *
MakePadPicture()
{
	gPixels = (float*)calloc(WIDTH * HEIGHT * 4, sizeof(float));
	if(gPixels == NULL)
		return NULL;
	DrawVita();
	gfx::Word *pixels = (gfx::Word*)gPixels;	// in place: they get smaller
	for(int i = 0; i < WIDTH * HEIGHT; i++){
		const float a = gPixels[4 * i + 3], k = a > 0.0f ? 1.0f / a : 0.0f;
		const float r = gPixels[4 * i] * k, g = gPixels[4 * i + 1] * k, b = gPixels[4 * i + 2] * k;
		pixels[i] = (gfx::Word)(r + 0.5f) | (gfx::Word)(g + 0.5f) << 8 | (gfx::Word)(b + 0.5f) << 16 | (gfx::Word)(a * 128.0f + 0.5f) << 24;	// 0x80 is all, as in the memory of the PS2
	}
	const gfx::Word *level = pixels;
	gfx::Texture *texture = gfx::CreateTexture(WIDTH, HEIGHT, 1, &level);
	gfx::TextureInfo *info = gfx::GetTextureInfo(texture);
	info->depth = 32;
	info->wrapU = info->wrapV = 1;
	free(gPixels);
	return texture;
}
