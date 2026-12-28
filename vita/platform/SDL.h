// The few names of SDL2 that reVCS's gfx.cpp and librw's headers ask for. There is no SDL on the Vita: the screen is 960 x 544, the rest does nothing.
#pragma once
struct SDL_Window;
typedef struct { int w, h, refresh_rate; } SDL_DisplayMode;
#define SDL_INIT_VIDEO 0
#define SDL_WINDOW_FULLSCREEN 1
#define SDL_WINDOW_FULLSCREEN_DESKTOP 1
static inline int SDL_InitSubSystem(unsigned) { return 0; }
static inline const char *SDL_GetCurrentVideoDriver() { return "KMSDRM"; }	// "the program has the screen for itself"
static inline int SDL_GetCurrentDisplayMode(int, SDL_DisplayMode *m) { m->w = 960; m->h = 544; m->refresh_rate = 60; return 0; }
static inline const char *SDL_GetError() { return "the Vita's renderer did not start, see the log"; }
static inline int SDL_GetWindowDisplayIndex(SDL_Window *) { return 0; }
static inline void SDL_GetWindowSizeInPixels(SDL_Window *, int *w, int *h) { *w = 960; *h = 544; }
static inline void SDL_SetWindowFullscreen(SDL_Window *, unsigned) {}
static inline unsigned SDL_GetWindowFlags(SDL_Window *) { return SDL_WINDOW_FULLSCREEN; }
