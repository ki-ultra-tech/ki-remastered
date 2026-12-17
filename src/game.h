// What differs between the games UltraCombo plays. Both run on the same
// board (MAME's kinst driver). The program holds both profiles (game_ki1.c,
// game_ki2.c) and picks one at startup; `game` is the one in use.
#pragma once
#include <stdbool.h>
#include <stdint.h>

// How a game's stage videos are made (sprites.c)
enum { BGVIDEO_NONE, BGVIDEO_BLOCKS, BGVIDEO_RUNS };

// Stage life (life.h): what one of the game's stages gets with it on.
enum { LIFE_NONE, LIFE_SNOW, LIFE_RAIN, LIFE_EMBERS, LIFE_DUST, LIFE_ASH, LIFE_SPARKS, LIFE_PETALS, LIFE_FIREFLIES };
typedef struct {
    int stage;                  // the game's number for it (profile stage)
    struct { int kind, amount; } p[2];  // up to two kinds of particles, amount 1-100
    int wind;                   // the air's drift across, picture pixels a second (-: leftwards)
    uint32_t mist;              // the colour of its haze and mist, 0xRRGGBB
    int haze, ground_mist;      // how thick, 0-100: haze round the far ground, mist on the floor
    int horizon;                // the picture row where the far ground meets the sky
    bool heat, storm;           // heat shimmer over the ground; lightning in the sky
    int fog;                    // 0-100: a bank of mist high over the stage, above the fighters' heads
} stage_life_t;

// A letter for spelling the names of combos the game has no picture of
// (words.h), cut from its pictures of the names it has: rectangles
// [x0, x1) x [y0, y1) of picture `picture` (as combo_word_names), each put
// at dx, dy in the letter, in order; the next letter starts `advance`
// pixels on.
typedef struct { uint8_t picture, x0, y0, x1, y1, dx, dy; } letter_piece_t;
typedef struct {
    char c;
    int advance;
    letter_piece_t piece[6];    // up to the first with x1 = 0
} combo_letter_t;

// The chrome the combo names are drawn in, in HD (chrome.h): for each band
// of the picture's brightness (the dark extrusion, shaded faces, faces,
// highlights), its colour (0xRRGGBB) at points from the top of the letters'
// faces (0) to the bottom (1), in order, up to the first with rgb 0.
typedef struct { float at; uint32_t rgb; } chrome_stop_t;
#define CHROME_BANDS 4
#define CHROME_STOPS 6
// A picture the game draws in chrome (profile chrome_sprites).
typedef struct { uint64_t hash; bool own; } chrome_sprite_t;

typedef struct {
    const char *label;          // as shown to the player, e.g. "1.5d"
    const char *rom;            // boot ROM file name
    uint32_t crc;               // CRC32 of the good dump (MAME's)
} game_version_t;

typedef struct {
    const char *id;             // "ki1" / "ki2"
    const char *title;          // the game it plays, e.g. "Killer Instinct 2"
    const char *product;        // window and dialog titles, e.g. "UltraCombo 2"
    const char *icon_text;      // up to 3 characters; a final digit is drawn glowing

    game_version_t versions[4]; // [0] is the default; label NULL ends the list
    const char *sound_roms[8];  // U10-U13, U33-U36
    uint32_t sound_crc[8];
    // Sound DSP program images to translate (adsprec.c): where U10 holds them
    // (byte offset, 4 bytes per word), the program address they run at and
    // their length; boot: a boot page, its length in its header. Found by
    // logging what the DSP runs; anything else it runs is interpreted.
    struct { uint32_t rom; uint16_t pm, words; bool boot; } sound_code[6];   // words 0, !boot: end
    const char *set;            // MAME's name for the game (its CHD sits in a folder of that name)
    const char *disk;           // raw disk image file name
    const char *chd;            // or the MAME CHD itself
    const char *chd_sha1;       // the CHD's SHA1 as chdman shows it (MAME's)

    // drive geometry (from the CHD metadata) and the identify word where the
    // game checks the drive model
    uint32_t cyls, heads, secs;
    int serial_offset;

    // I/O ports (physical addresses). Each write port is paired with a read
    // port the same way on both boards: P1/video control, P2/sound reset,
    // volume/sound control, "unused"/sound data.
    struct { uint32_t p1, p2, volume, unused, dsw, coin, nop; } io;   // nop: written, ignored

    int snapshot_frames;        // the game has loaded all of its code by then
    int input_lag;              // frames the game itself waits before acting on input
    bool has_blood_colour;      // DIP switch 6: red or white blood (KI1)

    // Game RAM locations, as offsets into ram2; 0 = not known for this game,
    // and the features using them are off.
    uint32_t credits;           // credit count (32-bit)
    int credits_needed;         // credits to start with the default coinage
    uint32_t health_p1;         // current health bar, one byte per player: the whole part of
                                // an 8.8 value, its fraction in the byte before...
    uint32_t health_step;       // ...this far apart
    int health_max;
    uint32_t bars_p1;           // bars a fighter has lost (0, or 1 on the last), same step as health
    uint32_t fighter_p1;        // a fighter's block, same step as health: +0x01 bit 7 is set
                                // while the fighter is in a fight (the game clears the block
                                // after it), +0x03 is nonzero while the computer controls it
                                // (a 1-player fight's opponent, attract mode demos)
    uint32_t timer_tick, timer_ones, timer_tens;   // round clock
    // The announcer's combo calls (announcer.c). combo_display: each
    // player's combo display, 2 bytes apart: a countdown, then the hit count
    // (99: a combo breaker). The game calls the combo's name in the frame
    // the countdown reaches combo_call_at, unless the byte at combo_quiet is
    // set; combo_hits then holds that combo's hit count. combo_ultra: a
    // 16-bit flag set during an Ultra. sound_mute: bytes that, when set, stop
    // the game's sound calls. combo_sounds: the sound board's numbers for its
    // calls for 3, 4... 11, 12+ hits, an Ultra and a combo breaker; 0 where
    // it says nothing. Found by setting the countdown and hit count with
    // KI2_POKE and logging the calls (KI2_HOOK_LOG, KI2_LOG_SOUND).
    uint32_t combo_display, combo_hits, combo_quiet, combo_ultra, sound_mute[2];
    int combo_call_at;
    uint16_t combo_sounds[12];
    // The sound board's number for the announcer's "Danger", called as a
    // fighter's last bar runs out (not the first) and they are left in
    // danger; the pack's Show no mercy replaces it. 0: not known.
    uint16_t danger_sound;
    // How loud the game's own line for each of those calls, and for Danger
    // (the last), is at the factory
    // volume, in LUFS (ITU-R BS.1770, full scale being the sound board's
    // 16-bit output), measured as announcer.c measures the pack's, on a run
    // with the line taken out subtracted from one with it. The pack's line
    // for a call is levelled to it; calls with no line of the game's get
    // the mean of the others. All 0 leaves the pack's lines as they are.
    double announcer_loudness[13];
    // The names of combos on screen (words.h): the game draws each as one
    // picture from a bank, which starts combo_words_off bytes on from where
    // the RAM word at combo_words points, with the word combo_words_head,
    // then a 32-bit offset from it per picture, the first not one's.
    // combo_word_names: the announcer's line (announcer.h) each picture
    // shows, up to the first NULL. combo_letters: an alphabet cut from them.
    // combo_chrome: their colours in HD.
    uint32_t combo_words, combo_words_off, combo_words_head;
    const char *combo_word_names[16];
    const combo_letter_t *combo_letters;
    int combo_letters_n;
    chrome_stop_t combo_chrome[CHROME_BANDS][CHROME_STOPS];
    // The game's other chrome pictures, by their hash (sprite_hash), drawn
    // in HD the same way as the names: in chrome made from their pixels
    // (own: in their own colours, else in combo_chrome's).
    const chrome_sprite_t *chrome_sprites;
    int chrome_sprites_n;
    // What a combo breaker earns (KI1: the spark on the life bar, KI2: the
    // super meter), same step as health: training mode keeps it at least at
    // power_full. power_name names the menu row.
    uint32_t power_p1;
    int power_full;
    const char *power_name;
    uint32_t vars, vars_len;    // range of game variables for netplay's quick check
    // The sprite blitter (sprites.c): the code address the game jumps to to
    // draw one compressed sprite, its first instruction (checked before
    // hooking it), and where the 128-colour palette it draws with is copied
    // before each draw (an offset into ram2). blit_dest: what says which
    // framebuffer it draws into, a pointer to it, or (!blit_dest_ptr) a byte
    // whose bit 0 picks the one at 0x58000. blit 0 = not known.
    uint32_t blit, blit_op, blit_palette, blit_dest;
    // Glow sprites' colours (sprites.c): a word list of 32-colour tables,
    // and the bytes that pick one and how far back in it to start.
    uint32_t glow_tables, glow_select;
    bool blit_dest_ptr;
    // The backdrop blitter (sprites.c): copies rows of a wide 15-bit picture
    // to the screen, scrolled; backdrop_op is the instruction 16 bytes in.
    uint32_t backdrop, backdrop_op;
    // Billboards the game redraws inside a backdrop picture every frame or
    // so (KI1's night rooftop; sprites.c): the routine that redraws them
    // (its address and the instruction 16 bytes in), a word holding the
    // address of their list (a count, then a pointer to each: a word for
    // its type, then x and y, where it goes: header + y * stride + 2x), and
    // a pointer to a word holding the picture's address. Type 1 shows a
    // picture of its own (width and rows the next two words), type 0 the
    // framebuffer made smaller: inset_copy = { width, rows, the framebuffer
    // pixel its first comes from (x, y), the steps across and down }, each
    // the mean of that pixel and the one 2 to its right.
    uint32_t insets, insets_op, insets_list, insets_pic;
    int inset_copy[6];
    // Clouds added to the framebuffer, colour by colour as far as full
    // (sprites.c): where the routine that adds one goes on once it knows
    // where (a1 its block: width and rows at +0x30 and +0x34; s7 x and t8 y,
    // in 24.8, of its middle across and its top), the instruction 16 bytes
    // on, a pointer to its table of the picture shifted right 0 to 3 pixels
    // (one for each x % 4, for 8-byte writes; each with a header of width,
    // rows and two zeros), and where the framebuffer's address is.
    uint32_t clouds, clouds_op, clouds_tab, clouds_fb;
    // The same routine's adding loop where a stage jumps straight into it
    // (KI1's canyon, its haze over the river): there v1 is the table, v0 the
    // framebuffer, s7 and t8 whole pixels. Its address and the instruction
    // there.
    uint32_t clouds_at, clouds_at_op;
    // The decoder of the stages' background videos (sprites.c), which fills
    // a whole framebuffer: its address, the instruction 16 bytes in, where it
    // returns to, how the videos are made (BGVIDEO_*) and where the
    // decoder's variables are (sprites.c says which). It is called with k0 =
    // the framebuffer and k1 = the position: frame k1 / 8, and k1 % 8
    // eighths of the way on.
    uint32_t bgvideo, bgvideo_op, bgvideo_ret, bgvideo_vars[3];
    int bgvideo_format;
    // The movie decoders (sprites.c): a frame straight into a framebuffer,
    // in 16x16 blocks, two movies at once; the instruction 16 bytes in, the
    // routine that ends a frame and where each calls it from.
    uint32_t movie[2], movie_op[2], movie_done, movie_back[2];
    // The routine that adds a 15-bit picture to the framebuffer, brightening
    // it (the Rare logo over the movies; sprites.c): its address, the
    // instruction 16 bytes in, and where the framebuffer's address is.
    uint32_t addpic, addpic_op, addpic_fb;
    // The routine that copies a whole picture into the framebuffer (the
    // intros' clouds; sprites.c): its address, the instruction 16 bytes in,
    // the picture, and its variables (sprites.c says which).
    uint32_t piccopy, piccopy_op, piccopy_src, piccopy_vars[3];
    // The routine that draws a whole picture from a run-length code (the
    // title screen; sprites.c): its address, the instruction 16 bytes in,
    // and the byte that sends it to the second framebuffer when not 0 (0:
    // the routine never does).
    uint32_t rlepic, rlepic_op, rlepic_flip;
    // The routine that copies one of the whole pictures decoded into RAM
    // earlier into the framebuffer (the high scores' background; sprites.c):
    // its address, the instruction 16 bytes in, where the pictures are, and
    // the framebuffer's address.
    uint32_t picbank, picbank_op, picbank_src, picbank_fb;
    // The routine that copies a whole screen from v0 to v1 (KI2's still
    // screens, kept in RAM; sprites.c): its address and the instruction 16
    // bytes in.
    uint32_t screencopy, screencopy_op;
    // The routine called once a picture has been drawn into a fixed place
    // (KI2's bios' box; sprites.c): its address, the instruction 16 bytes in,
    // where it's called from then, and the place: x, y, width, rows.
    uint32_t framepic, framepic_op, framepic_back;
    int framepic_rect[4];
    // The routine that draws a picture at twice its size over the whole
    // framebuffer (KI2's animations behind its logo; sprites.c): its address,
    // the instruction 16 bytes in and where the palette is.
    uint32_t halfpic, halfpic_op, halfpic_pal;
    // The routine that draws a letter of text into the framebuffer, blending
    // its edges (the attract mode's bios; sprites.c): its address, the
    // instruction 16 bytes in, and its variables (sprites.c says which).
    uint32_t glyph, glyph_op, glyph_vars[11];
    // The routine that copies a small 15-bit picture into the framebuffer,
    // whole or half over what is there (KI1's character select portraits;
    // sprites.c): its address, the instruction 16 bytes in, the table of
    // pictures it draws from (a word each: the picture, int16 width and
    // rows and two zeros, then its pixels) and where the framebuffer's
    // address is.
    uint32_t portrait, portrait_op, portrait_tab, portrait_fb;
    // Routines that darken a rectangle of the framebuffer through a table
    // (a0 .. a1 - 1 across, a2 .. a3 - 1 down: the bios' panel), and that
    // copy a picture smaller (a0 = where in piccopy_src, a1 x a2 of it, by
    // 65536 / t3, to t2): their addresses and the instructions 16 bytes in.
    uint32_t darken, darken_op, shrink, shrink_op;
    // A routine called once a frame, after the framebuffer may have been
    // copied whole from a saved picture in code that can't be hooked (the
    // bios' clouds): its address and the instruction 16 bytes in, and the
    // picture.
    uint32_t piccheck, piccheck_op, piccheck_src;
    // A routine that takes a colour from every pixel of the framebuffer,
    // each channel as far as 0 (KI1's danger flash): its address, the
    // instruction 16 bytes in, the mask of the channels it takes from
    // (16 bits) and the byte whose bit 0 says which framebuffer.
    uint32_t fbsub, fbsub_op, fbsub_mask, fbsub_flip;
    // A routine that copies a saved picture over the whole framebuffer
    // (KI1's Game over, Continue and Winner screens: the fight's last frame,
    // darker, under their text): its address, the instruction 16 bytes in,
    // the picture and where the framebuffer's address is.
    uint32_t fbcopy, fbcopy_op, fbcopy_src, fbcopy_fb;
    // A routine that fades a movie's first frames in from a saved picture
    // (KI1's dissolve from one attract screen to the next), blending the
    // framebuffer with it: a0 = 1 takes half of each colour from the
    // picture, 2 a quarter, anything else three quarters. Its address, the
    // instruction 16 bytes in, the picture and where the framebuffer's
    // address is.
    uint32_t fade, fade_op, fade_src, fade_fb;
    // The routines that soften the edges of the floor's polygons once they're
    // drawn, blending the pixels along a line with their neighbours (KI1's
    // castle roof: the red roof, the wall): their addresses, and the
    // instruction both have 12 bytes in.
    uint32_t edges[2], edges_op;
    // a stage drawn in layers (sprites.c): a sky, a scrolling picture of
    // walls with a rim the sky shows over; KI1's canyon and the like
    uint32_t layers, layers_op, layers_sky, layers_ret, layers_vars[2];
    // The routines that draw the floor a polygon at a time (sprites.c):
    // filled with a texture tiled over the ground in perspective (floor;
    // floor_op is the instruction 16 bytes in) or with a colour
    // (floor_flat), where both return to, and their variables (sprites.c
    // says which).
    uint32_t floor, floor_op, floor_flat, floor_ret, floor_vars[3];
    // Or the routines that fill the floor's shaded triangles half a triangle
    // at a time (sprites.c), rightwards (shade) and leftwards (shade_rev);
    // shade_op is the instruction both have 0x98 bytes in.
    uint32_t shade, shade_rev, shade_op;
    // Or with a texture, half a triangle at a time (sprites.c), the same two
    // ways (tex, tex_rev); tex_op is the instruction both have 16 bytes in.
    uint32_t tex, tex_rev, tex_op;
    // The scoreboard's rows at the top of the picture: the effects (fx.h)
    // take no glow from what is drawn only there.
    int hud_rows;
    // Stage life (life.h): the stage being fought on (a byte holding the
    // game's number for it, set for every fight, one- or two-player) and the
    // camera's position across (a word, 24.8 picture pixels), and what each
    // stage gets; stages not listed get nothing. stage_alt: a byte that, when
    // set, says stage stage_alt_of is drawn as stage stage_alt_is instead
    // (KI1 loads its lava ring as stage 5, the canyon, with a flag).
    // camera_reversed: the word shrinks as the view moves right (KI1).
    // fighter_x, _y, _air: offsets in a fighter's block (fighter_p1) of
    // where its feet are on the picture (16-bit, whole pixels across and
    // down) and how high it is off the floor (32-bit, 8.8; 0 on it), for
    // the dust (snow, splash) it kicks up landing; 0 = not known.
    uint32_t stage, camera_x;
    bool camera_reversed;
    uint32_t fighter_x, fighter_y, fighter_air;
    uint32_t stage_alt;
    int stage_alt_of, stage_alt_is;
    const stage_life_t *stage_life;
    int stage_life_n;

    // Operator adjustments on the disk: adj_len bytes at adj_data, the first
    // set once they were edited, with the game's checksum of them at adj_sum.
    // adj_len 0 = not known. KI1 keeps that checksum in two header sectors
    // instead (at +4), each with a generation count (+0, +0x1fc) and a
    // checksum of its own first 0x1f8 bytes (+0x1f8).
    uint32_t adj_sum, adj_data, adj_len, adj_difficulty;
    uint32_t adj_headers[2];
} game_t;

// The program as a whole: its name and its data folder.
#define PRODUCT "UltraCombo"

extern game_t game;                          // the profile in use (game_select)
extern const game_t game_ki1, game_ki2;
extern const game_t *const game_profiles[]; // NULL-terminated
void game_select(const game_t *g);
const game_t *game_find(const char *id);    // by id ("ki1", "ki2"), NULL if unknown
