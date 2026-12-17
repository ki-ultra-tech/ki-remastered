// Display output: OpenGL with filter shaders, or plain SDL rendering as a fallback.
#pragma once
#include <SDL2/SDL.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { FILTER_SHARP, FILTER_SMOOTH, FILTER_SCANLINES, FILTER_CRT, NFILTERS };

// Create the window. Uses OpenGL when available.
SDL_Window *video_open(const char *title, int w, int h);
void video_set_vsync(bool on);
// game: 320x240 0x00RRGGBB. overlay: 320x240 0xAARRGGBB drawn on top, unfiltered.
void video_present(const uint32_t *game, const uint32_t *overlay, int filter, int scale_mode);
// The next video_present shows the game's own picture (not a menu or
// progress screen): HD sprites (hd.h) may be drawn over it.
void video_hd_frame(void);
// Keep a copy of each frame shown, so video_repeat can show it again.
void video_keep_frames(bool on);
// Show the last frame again, on a display refresh with no new game frame.
// False when there is none to show (then present the frame anew).
bool video_repeat(void);
const char *video_backend(void);
// Tests: a hidden window with an OpenGL context, for offscreen drawing.
bool video_open_offscreen(void);
// Load a libretro .glslp preset (NULL or "" = back to the built-in filter).
bool video_set_shader(const char *path, char *err, size_t errlen);
bool video_shaders_supported(void);
void video_close(void);
