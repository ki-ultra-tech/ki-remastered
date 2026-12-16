// UltraCombo 2: Killer Instinct 2 (MAME kinst2). RAM locations are for the
// L1.4 code and were found by diffing deterministic runs.
#include "game.h"

// Stage life (life.h), by the game's stage number: what each looks like
// it would have in the air. Rows were picked from fight frames.
static const stage_life_t ki2_life[] = {
    // stage particles                                      wind  mist      haze  ground  horizon  heat   storm  fog
    {   0, { { LIFE_DUST, 50 } },                             3, 0x9c7450,  20,  35, 150, false, false,  0 }, // the castle's hall, by the fire
    {   1, { { LIFE_RAIN, 80 } },                           -20, 0x7b9384,  35,  40, 130, false, true,   0 }, // the jungle swamp
    {   3, { { LIFE_SNOW, 90 } },                            18, 0xe4ecf8,  35,  30, 140, false, false,  0 }, // the wreck in the snow
    {   4, { { LIFE_FIREFLIES, 50 }, { LIFE_DUST, 40 } },     3, 0x6c9360,  30,  35, 140, false, false,  0 }, // the wreck in the jungle
    {   5, { { LIFE_PETALS, 50 } },                          14, 0xe8f0f4,  35,  30, 150, false, false,  0 }, // the waterfall
    {   6, { { LIFE_DUST, 50 } },                             2, 0x7b6348,  20,  40, 150, false, false,  0 }, // the dungeon
    {   7, { { LIFE_EMBERS, 80 }, { LIFE_ASH, 50 } },        10, 0xcc543c,  30,  20, 130, false, false,  0 }, // the burning city
    {   8, { { LIFE_SNOW, 25 } },                            22, 0xe8eef8,  40,   0, 130, false, false,  0 }, // the temple's roof
    {  11, { { LIFE_EMBERS, 60 }, { LIFE_ASH, 25 } },         6, 0xfc6c3c,  30,  25, 150, true,  false,  0 }, // the stones at sunset
    {  12, { { LIFE_RAIN, 100 } },                          -40, 0x636c84,  30,  30, 140, false, true,   0 }, // the ship in a storm
    {  15, { { LIFE_SPARKS, 50 }, { LIFE_DUST, 30 } },        0, 0x6c6084,  25,  25, 140, false, false,  0 }, // the laboratory
};

const game_t game_ki2 = {
    .id = "ki2",
    .title = "Killer Instinct 2",
    .product = "UltraCombo 2",
    .icon_text = "UC2",

    .versions = { { "1.4", "ki2-l14.u98", 0x27d0285e } },
    .sound_roms = { "ki2_l1.u10", "ki2_l1.u11", "ki2_l1.u12", "ki2_l1.u13",
                    "ki2_l1.u33", "ki2_l1.u34", "ki2_l1.u35", "ki2_l1.u36" },
    .sound_crc = { 0xfdf6ed51, 0xf9e70024, 0x2994c199, 0x3fe6327b,
                   0x6f4dcdcf, 0x5db48206, 0x7245ce69, 0x8920acbb },
    // the boot loader page, the sound OS it reboots into (bank 1), and the
    // two programs the OS copies into external RAM
    .sound_code = { { 0x0000, 0x0000, 0, true }, { 0x1000, 0x0000, 0, true },
                    { 0x0800, 0x0800, 0x300 }, { 0x2000, 0x0800, 0x400 } },
    .set = "kinst2",
    .disk = "kinst2.raw",
    .chd = "kinst2.chd",
    .chd_sha1 = "e7c9291b4648eae0012ea0cc230731ed4987d1d5",
    .cyls = 1463, .heads = 13, .secs = 47,
    .serial_offset = 11,
    .io = { .p1 = 0x10000098, .p2 = 0x10000090, .volume = 0x10000080,
            .unused = 0x100000a0, .dsw = 0x10000088, .coin = 0x100000b8, .nop = 0x100000b0 },

    .snapshot_frames = 900,
    .input_lag = 1,

    .credits = 0x7ff124, .credits_needed = 2,
    .health_p1 = 0x7fc105, .health_step = 0x100, .health_max = 120,
    .fighter_p1 = 0x7fc0b0,
    .bars_p1 = 0x7fc13f,        // found with KI2_POKE: preset to 1, emptying the bar ends the match
    .power_p1 = 0x7fbeb5, .power_full = 192, .power_name = "Super meter full",   // the game caps it at 192; 0x7fbeb4 is the bar shown, catching up
    .timer_tick = 0x7f7a10, .timer_ones = 0x7f7a11, .timer_tens = 0x7f7a12,
    // the combo announcer: the game shows the names of combos but says only
    // Ultra and combo breaker (its table of them has no sound for the rest)
    .combo_display = 0x7f7070, .combo_hits = 0x7f7049, .combo_quiet = 0x7f7a3c, .combo_ultra = 0x7f982a,
    .sound_mute = { 0x7ff3d4, 0x7f5710 }, .combo_call_at = 136,
    .danger = 0x7f7a39,             // found by comparing fights ended on the first and the last bar
    .combo_sounds = { [10] = 0x14ea, [11] = 0x14ee }, .announcer_loudness = { [10] = -29.8, [11] = -30.3 },
    .vars = 0x7f0000, .vars_len = 0x10000,
    // found by recording which code wrote each pixel of a fight frame (v1.4)
    .blit = 0x88017bc8, .blit_op = 0x0003cc02, .blit_palette = 0x90000,
    .glow_tables = 0x88030dcc, .glow_select = 0x887f56bc,
    .blit_dest = 0x37d18, .blit_dest_ptr = true,
    .backdrop = 0x8801e8f8, .backdrop_op = 0x04a1000d,
    .bgvideo = 0x8802d4c0, .bgvideo_op = 0x241b0310, .bgvideo_ret = 0x880151d0,
    .bgvideo_vars = { 0x88618000, 0x887ff5c0, 0x8803d170 }, .bgvideo_format = BGVIDEO_RUNS,
    .floor = 0x8801dda4, .floor_op = 0x24845000, .floor_flat = 0x8801dfc4, .floor_ret = 0x8801cfb4,
    .floor_vars = { 0x887d5000, 0x887feb38, 121 },
    .movie = { 0x8802dff0, 0x8802e19c }, .movie_op = { 0x1840002a, 0x1840002c },
    .movie_done = 0x8802ef44, .movie_back = { 0x8802e0a4, 0x8802e258 },
    .rlepic = 0x8801501c, .rlepic_op = 0x00000000,
    .screencopy = 0x8802bdfc, .screencopy_op = 0x24420020,
    .framepic = 0x88027678, .framepic_op = 0x8c427d18, .framepic_back = 0x88027440,
    .framepic_rect = { 23, 28, 160, 120 },
    .halfpic = 0x8802c5f8, .halfpic_op = 0x00043080, .halfpic_pal = 0x88090000,
    .hud_rows = 32,                     // the clock glows: rows 0-31
    // found by comparing fights on each stage, and walking; the stage is
    // the one the game picks for every fight, one- or two-player
    .stage = 0x7f5706, .camera_x = 0x7f5680,
    .fighter_x = 0x6a, .fighter_y = 0x6e, .fighter_air = 0x0c,   // as KI1's, checked by jumping and walking
    .stage_life = ki2_life, .stage_life_n = sizeof ki2_life / sizeof ki2_life[0],

    // checksum of the 88 bytes after it, computed by the game at 0x8802d400;
    // +4 is set once the adjustments were edited
    .adj_sum = 0xa00, .adj_data = 0xa04, .adj_len = 88, .adj_difficulty = 0xa1c,
};
