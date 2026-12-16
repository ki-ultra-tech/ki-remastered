// Announcer voice pack: the announcer's combo calls from WAV files the
// player supplies, such as the lines of the 2013 game from their own copy
// (docs/announcer-voice-pack.md). Off by default. It only reads the game's
// RAM and the sound board's commands, so the emulation is the same with it
// on or off; dcs.c keeps the replaced lines out of what is heard.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define ANNOUNCER_KEEP (-2)     // announcer_call: the line playing now is this one

// Read the pack from the folder the settings name (announcer/ in the data
// folder by default), or drop it when the setting is off. Again whenever
// the settings change. False: the pack is off or has none of the lines.
bool announcer_load(void);
bool announcer_on(void);

// The sound board was just sent `sound` (dcs.c). -1: not one of the
// announcer's combo calls the pack replaces; ANNOUNCER_KEEP: it is, and the
// pack's line for it is already playing; else the line to play instead.
int announcer_call(uint16_t sound);

// After each frame: combo names the game shows but doesn't say (KI2), and
// Show no mercy as a fighter goes into danger.
void announcer_frame(void);
// After a state is loaded (sound_state): whether a fighter was in danger
// then, so going into danger is told from being in it.
void announcer_loaded(void);

// For the names shown on screen (words.h). A line by its file name without
// .wav ("killer"), -1 if there is none; and a line's name.
int announcer_line(const char *name);
const char *announcer_line_name(int line);
// The line the voice says for a combo the game names with its line `own`
// (one of its own ten names, for 3 to 12+ hits), `hits` long, when that is
// another name; -1 when it is the game's own.
int announcer_says_instead(int own, int hits);

// A line's sound: mono, at `rate` Hz, NULL if the pack doesn't have it.
const int16_t *announcer_clip(int line, uint32_t *len, uint32_t *rate);
int announcer_gain(void);       // percent
