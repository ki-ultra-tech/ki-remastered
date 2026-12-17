// UltraCombo: Killer Instinct (MAME kinst). RAM locations not found yet are
// 0, which turns the features using them off.
#include "game.h"

// Stage life (life.h), by the game's stage number: what each looks like
// it would have in the air. Rows were picked from fight frames.
static const stage_life_t ki1_life[] = {
    // stage particles                                   wind  mist      haze  ground  horizon  heat   storm  fog
    {   0, { { LIFE_NONE, 0 } },                           2, 0xa4a88c,  15,  10, 110, false, false,  0 }, // the boxing gym (Combo's): no specks in the air
    {   1, { { LIFE_DUST, 60 } },                          3, 0xab7b54,  25,  15, 120, false, false,  0 }, // the castle's library
    {   2, { { LIFE_RAIN, 70 } },                        -25, 0xb4c0d2,   0,   0, 130, false, false,  0 }, // the street: rain only
    {   3, { { LIFE_SNOW, 220 } },                        12, 0xe4ecf8,  35,  30, 120, false, false,  0 }, // the temple in the snow (Glacius's): heavy snow
    {   4, { { LIFE_DUST, 35 } },                          4, 0x8c947c,  30,  30, 140, false, false,  0 }, // the castle's bridge
    {   5, { { LIFE_DUST, 50 } },                         20, 0xffb46c,  35,  10, 110, true,  false,  0 }, // the canyon at sunset
    {   6, { { LIFE_RAIN, 75 } },                        -18, 0x7c8cb4,   0,   0, 150, false, false,  0 }, // the castle's roof at night: rain only, as Orchid's
    {   7, { { LIFE_RAIN, 75 } },                        -18, 0x7c8cb4,   0,   0, 140, false, false,  0 }, // the rooftop at night (Orchid's): rain only
    {   8, { { LIFE_NONE, 0 } },                           0, 0xd8b08c,   0,   0, 150, false, false,  0 }, // the rooftop at sunset (Cinder's): only the dust of landings
    {  10, { { LIFE_EMBERS, 50 }, { LIFE_DUST, 30 } },     4, 0xdb843c,  25,  15, 130, false, false,  0 }, // the golden temple
    {  11, { { LIFE_SNOW, 100 } },                        30, 0xe4ecf8,  40,  35, 125, false, false,  0 }, // the mountain in the snow
    {  12, { { LIFE_DUST, 40 } },                          2, 0x6c8463,  20,  45, 140, false, false,  0 }, // the ship's hold
    {  14, { { LIFE_EMBERS, 70 }, { LIFE_ASH, 25 } },      3, 0xff7830,  25,  25, 150, true,  false,  0 }, // the temple over lava (the last fight)
    {  15, { { LIFE_SPARKS, 60 }, { LIFE_DUST, 30 } },     0, 0x938b84,  30,  20, 130, false, false,  0 }, // the factory
    {  20, { { LIFE_EMBERS, 90 }, { LIFE_ASH, 30 } },      5, 0xff7830,  30,  25, 160, true,  false,  0 }, // the ring over lava
};

// The pictures of combo names (words.h), in the bank's order (v1.5d).
enum { W_TRIPLE, W_SUPER, W_HYPER, W_MASTER, W_MONSTER, W_BRUTAL, W_KING, W_BLASTER, W_AWESOME, W_AWESOME2,
       W_KILLER, W_KILLER2 };

// Letters cut from them to spell the 2013 game's names the game has no
// picture of, and Holy Shit: column ranges of whole letters (each with its
// shadow), and C, D and Z pieced together from parts of others. Q and X
// can't be. A space is a gap the width of I.
static const combo_letter_t ki1_letters[] = {
    { 'A', 18, { { W_MASTER, 22, 0, 39, 8, 1, 0 },             // not the M's dark side in column 21
                 { W_MASTER, 21, 8, 39, 13, 0, 8 } } },
    { 'B', 17, { { W_BRUTAL, 0, 0, 17, 13, 0, 0 } } },
    { 'C', 19, { { W_KING, 43, 0, 53, 4, 0, 0 },            // G without its bar and the stem under it
                 { W_KING, 43, 4, 52, 9, 0, 4 }, { W_KING, 43, 9, 53, 13, 0, 9 },   // (the bar ends in column 52)
                 { W_KING, 53, 0, 62, 4, 10, 0 }, { W_KING, 59, 4, 62, 5, 16, 4 }, { W_KING, 53, 9, 62, 13, 10, 9 } } },
    { 'D', 19, { { W_BRUTAL, 0, 0, 6, 3, 0, 0 },            // B's stem and the ends of its bars, then O's right half
                 { W_BRUTAL, 0, 3, 4, 9, 0, 3 }, { W_BRUTAL, 0, 9, 6, 13, 0, 9 }, { W_AWESOME, 87, 0, 98, 13, 6, 0 } } },
    { 'E', 16, { { W_KILLER, 54, 0, 70, 13, 0, 0 } } },
    { 'G', 19, { { W_KING, 43, 0, 62, 13, 0, 0 } } },
    { 'H', 18, { { W_HYPER, 0, 0, 17, 1, 0, 0 }, { W_HYPER, 0, 1, 18, 13, 0, 1 } } },  // not the Y's corner
    { 'I', 8,  { { W_KILLER, 18, 0, 25, 13, 1, 0 } } },       // not the tip of the K's arm
    { 'K', 17, { { W_KILLER, 0, 0, 17, 13, 0, 0 } } },
    { 'L', 15, { { W_KILLER, 25, 0, 40, 13, 0, 0 } } },
    { 'N', 18, { { W_KING, 25, 0, 43, 13, 0, 0 } } },
    { 'O', 21, { { W_AWESOME, 77, 0, 98, 13, 0, 0 } } },
    { 'R', 18, { { W_KILLER, 70, 0, 88, 13, 0, 0 } } },
    { 'S', 17, { { W_MASTER, 39, 0, 56, 13, 0, 0 } } },
    { 'T', 16, { { W_MASTER, 56, 0, 72, 13, 0, 0 } } },
    { 'Y', 18, { { W_HYPER, 18, 1, 35, 13, 1, 1 }, { W_HYPER, 17, 0, 34, 1, 0, 0 } } },   // not P's corner or H's dark side
    { ' ', 8,  { { 0 } } },
    { 'Z', 16, { { W_KILLER, 54, 0, 70, 2, 0, 0 },          // E's top arm, K's arm twice down, L's foot
                 { W_KILLER, 58, 2, 69, 4, 2, 2 }, { W_KILLER, 6, 0, 17, 4, 5, 2 }, { W_KILLER, 7, 1, 17, 4, 0, 6 },
                 { W_KILLER, 25, 9, 40, 13, 0, 9 } } },
};

// The game's other chrome pictures (words.h), by hash (v1.5d), found by
// looking through every picture on the disk that isn't a fighter's. ULTRA
// and BREAKER! are in the combo names' blue, the rest in their own colours.
// Left to the pack, where the chrome came out worse: READY and the words at
// the end of a round (smooth faces, which the bands cut into patches), and
// the VS screen's Vs (a smooth 3D render).
#define OWN true
static const chrome_sprite_t ki1_chrome[] = {
    // the names' bank after the names: ULTRA, BREAKER!; TIME OUT, ULTIMATE
    { 0x75e194011d39132bULL, false }, { 0x62fa6cd2a7e8777dULL, false },
    { 0x8f20f820b9996cb7ULL, OWN }, { 0x9f056b6aec0de2c5ULL, OWN },
    // the round's clock, 0 to 9 (drawn see-through)
    { 0x7374139584ce0ae9ULL, OWN }, { 0x0540672e60f633b7ULL, OWN }, { 0x9d6d916bbeedd223ULL, OWN },
    { 0xdd060c91a0f941e3ULL, OWN }, { 0x491968a0618498e7ULL, OWN }, { 0xd44cedb8d595f883ULL, OWN },
    { 0xb2e437aa59176777ULL, OWN }, { 0x15340f4c11820573ULL, OWN }, { 0xcb37f2cfde8edcf7ULL, OWN },
    { 0x6ff8e6597094bf3bULL, OWN },
    // a combo's hit count, 0 to 9, and HITS
    { 0xe65f3599dd0951b1ULL, OWN }, { 0xa9917916d751f8bbULL, OWN }, { 0x0fd90473065a7691ULL, OWN },
    { 0x35088c633d5d0a31ULL, OWN }, { 0x4d62427ad5e28303ULL, OWN }, { 0x14932215b431d763ULL, OWN },
    { 0xd8038d2831eda0a9ULL, OWN }, { 0x10c95ca55b105e7fULL, OWN }, { 0xd82657994a7b26abULL, OWN },
    { 0x437fc4f69fe47e71ULL, OWN }, { 0x3a2eaa7a06120c5fULL, OWN },
    // the high-score tables' headings and fighters' names
    { 0x40245e4a888f536bULL, OWN }, { 0x14cb60b8b5e1d7a9ULL, OWN }, { 0x30321dfb838b2213ULL, OWN },
    { 0xf65ce5669f6f0fafULL, OWN }, { 0x278e88e14cdf6771ULL, OWN }, { 0xa77c390a233edf65ULL, OWN },
    { 0x19227d82999d8767ULL, OWN }, { 0x7b599682a796d743ULL, OWN }, { 0x2ef1f30bf282be0fULL, OWN },
    { 0x46caf1f682e18961ULL, OWN }, { 0xa399483048f2d8dbULL, OWN }, { 0x411247eecea9fa87ULL, OWN },
    { 0xcd3f4ab7d0ca1743ULL, OWN }, { 0x46a08926c7c3e5dfULL, OWN },
};
#undef OWN

const game_t game_ki1 = {
    .id = "ki1",
    .title = "Killer Instinct",
    .product = "UltraCombo",
    .icon_text = "UC",

    .versions = { { "1.5d", "ki-l15d.u98", 0x7b65ca3d }, { "1.4", "ki-l14.u98", 0xafedb75f } },
    .sound_roms = { "u10-l1", "u11-l1", "u12-l1", "u13-l1",
                    "u33-l1", "u34-l1", "u35-l1", "u36-l1" },
    .sound_crc = { 0xb6cc155f, 0x0b5e05df, 0xd05ce6ad, 0x7d0954ea,
                   0x8bbe4f0c, 0xb2e73603, 0x0aaef4fc, 0x0577bb60 },
    // the boot loader page, the sound OS it reboots into (bank 1), and the
    // two programs the OS copies into external RAM
    .sound_code = { { 0x0000, 0x0000, 0, true }, { 0x1000, 0x0000, 0, true },
                    { 0x0800, 0x0800, 0x300 }, { 0x2000, 0x0800, 0x400 } },
    .set = "kinst",
    .disk = "kinst.raw",
    .chd = "kinst.chd",
    .chd_sha1 = "81d833236e994528d1482979261401b198d1ca53",
    .cyls = 419, .heads = 13, .secs = 47,
    .serial_offset = 27,
    .io = { .p1 = 0x10000080, .p2 = 0x10000088, .volume = 0x10000090,
            .unused = 0x10000098, .dsw = 0x100000a0, .coin = 0x100000b0 },

    .snapshot_frames = 900,
    .input_lag = 0,             // measured: the next frame already shows a press
    .has_blood_colour = true,

    .health_p1 = 0x8bc55, .health_step = 0x100, .health_max = 120,   // each of the two bars
    .fighter_p1 = 0x8bc00,          // found by comparing 1- and 2-player fights with demos (v1.5d, v1.4)
    .bars_p1 = 0x8bc8f,         // found with KI2_POKE: preset to 1, emptying the bar ends the match (v1.5d, v1.4)
    // the spark at the end of the life bar: a level the game raises to at
    // most 5, any of them drawn the same; a real breaker against the CPU left 3
    .power_p1 = 0x8bcbb, .power_full = 3, .power_name = "Breaker spark",
    .timer_tick = 0x884f8, .timer_ones = 0x884f9, .timer_tens = 0x884fa,
    // the combo announcer (v1.5d): Triple to Killer, Ultra, combo breaker
    .combo_display = 0x87b60, .combo_hits = 0x87b39, .combo_quiet = 0x88524, .combo_ultra = 0x89f12,
    .sound_mute = { 0x8f5e2, 0x86244 }, .combo_call_at = 136,
    .combo_sounds = { 0x14d6, 0x14d9, 0x14da, 0x14e0, 0x14dc, 0x14e6, 0x14e4, 0x14dd, 0x14e2, 0x14e8, 0x14ea, 0x14ee },
    .announcer_loudness = { -34.3, -33.2, -34.1, -32.1, -34.4, -32.9, -32.8, -31.5, -32.2, -32.4, -31.5, -33.1, -36.4 },
    // Danger: called only on the last bar, the frame before the danger flash
    // starts; heard in play as the bar ran out (1508, a few seconds later
    // as the loser falls, isn't it) (v1.5d)
    .danger_sound = 0x158e,
    // the names' pictures, found by following the draw of KILLER at 12 hits
    // back from the blitter (v1.5d): the bank holds ULTRA, BREAKER! and
    // more after them
    .combo_words = 0x90184, .combo_words_off = 0x7504, .combo_words_head = 0x0013000e,
    .combo_word_names = { "triple", "super", "hyper", "master", "monster", "brutal", "king", "blaster",
                          "awesome", "awesome", "killer", "killer" },
    .combo_letters = ki1_letters, .combo_letters_n = sizeof ki1_letters / sizeof ki1_letters[0],
    // the blues of the game's own names, made a little richer, light at the top
    .combo_chrome = { { { 0, 0x2c3a78 }, { 1, 0x101638 } },
                      { { 0, 0x4e68c4 }, { 1, 0x34489c } },
                      { { 0, 0xa0cdff }, { 0.5f, 0x73a4ff }, { 1, 0x628cf0 } },
                      { { 0, 0xf5faff }, { 1, 0xc3ebfa } } },
    .chrome_sprites = ki1_chrome, .chrome_sprites_n = sizeof ki1_chrome / sizeof ki1_chrome[0],
    .vars = 0x880000, .vars_len = 0x10000,
    // found by recording which code wrote each pixel of a fight frame (v1.5d)
    .blit = 0x880107a8, .blit_op = 0x3c108800, .blit_palette = 0x90000,
    .glow_tables = 0x88034714, .glow_select = 0x880861fc,
    .blit_dest = 0x86200,
    .backdrop = 0x88018c98, .backdrop_op = 0x04a1000d,
    // the night rooftop's two billboards: an advert, and the fight made
    // small (found by recording what wrote to its sky, v1.5d)
    .insets = 0x880160cc, .insets_op = 0x8c640000, .insets_list = 0x8808dff8, .insets_pic = 0x880359ec,
    .inset_copy = { 58, 39, 15, 0, 5, 6 },
    // the clouds drifting over the night rooftop (found the same way)
    .clouds = 0x88016694, .clouds_op = 0x00641821, .clouds_tab = 0x880359e8, .clouds_fb = 0x88040dc8,
    // and the haze drifting over the canyon's river, which jumps into its loop
    .clouds_at = 0x880166d8, .clouds_at_op = 0x32e80003,
    .bgvideo = 0x88030ac0, .bgvideo_op = 0x90636238, .bgvideo_ret = 0x8800ce20,
    .bgvideo_vars = { 0x885b1000 }, .bgvideo_format = BGVIDEO_BLOCKS,
    .movie = { 0x88031250, 0x880313fc }, .movie_op = { 0x1840002a, 0x1840002c },
    .movie_done = 0x880321a4, .movie_back = { 0x88031304, 0x880314b8 },
    .addpic = 0x88023b84, .addpic_op = 0x00481021, .addpic_fb = 0x88040dc8,
    .piccopy = 0x88029410, .piccopy_op = 0x114b001a, .piccopy_src = 0x883d0000,
    .piccopy_vars = { 0x8808f56e, 0x8808f570, 0x8808f5d0 },
    .rlepic = 0x8800c598, .rlepic_op = 0x3c040002, .rlepic_flip = 0x88086200,
    .picbank = 0x8802cdbc, .picbank_op = 0x00a00821, .picbank_src = 0x88100000, .picbank_fb = 0x88040dc8,
    .glyph = 0x880227b8, .glyph_op = 0xafa30008,
    // found by recording which code wrote each pixel of the select screen (v1.5d)
    .portrait = 0x880250f4, .portrait_op = 0xafa4000c, .portrait_tab = 0x885a0000, .portrait_fb = 0x88040dc8,
    .piccheck = 0x88029f84, .piccheck_op = 0x8f7bf5d4, .piccheck_src = 0x884a0000,
    // found by comparing which routines run with a fighter in danger, and
    // on the Game over screen (v1.5d)
    .fbsub = 0x8800153c, .fbsub_op = 0x00eb3825, .fbsub_mask = 0x8808852a, .fbsub_flip = 0x88086200,
    .fbcopy = 0x8802309c, .fbcopy_op = 0xdc860000, .fbcopy_src = 0x884a0000, .fbcopy_fb = 0x88040dc8,
    // found by saving both framebuffers at each routine run while the legal
    // screen dissolves into the coin (v1.5d)
    .fade = 0x880230fc, .fade_op = 0x3c03884a, .fade_src = 0x884a0000, .fade_fb = 0x88040dc8,
    // found by recording which code wrote the castle roof's edge pixels (v1.5d)
    .edges = { 0x8801cf0c, 0x8801d28c }, .edges_op = 0x0154001a,
    .layers = 0x8800c744, .layers_op = 0x00063a40, .layers_sky = 0x8800c6f4, .layers_ret = 0x8800c70c,
    .layers_vars = { 0x88034f3c, 0x88600004 },
    .darken = 0x880294d0, .darken_op = 0x000131c0, .shrink = 0x8802a218, .shrink_op = 0x00050c38,
    .glyph_vars = { 0x8808f2da, 0x8808f2d4, 0x8808f27c, 0x8803c139, 0x885a00b4, 0x885a00c4,
                    0x8808f2c4, 0x8808f2cc, 0x8803bfac, 0x8808f280, 0x88040dc8 },
    .shade = 0x8801c740, .shade_rev = 0x8801c820, .shade_op = 0x0014ad03,
    .tex = 0x8801b9ac, .tex_rev = 0x8801baec, .tex_op = 0x240700ef,
    .hud_rows = 32,
    // found by comparing fights on each stage, and walking (v1.5d); the
    // stage is the one the game picks for every fight (0x8808dc28 holds only
    // the last random pick of two-player fights), before stages 6-9 share
    // one set of art at 0x86238; stage 20 is loaded as 5 with 0x34f3a set
    .stage = 0x8623a, .camera_x = 0x861c0, .camera_reversed = true,
    .fighter_x = 0x6a, .fighter_y = 0x6e, .fighter_air = 0x0c,   // by jumping and walking
    .stage_alt = 0x34f3a, .stage_alt_of = 5, .stage_alt_is = 20,
    .stage_life = ki1_life, .stage_life_n = sizeof ki1_life / sizeof ki1_life[0],

    // found by changing the difficulty in the game's operator menu (both versions)
    .adj_data = 0x1a00, .adj_len = 512, .adj_difficulty = 0x1a18,
    .adj_headers = { 0x1800, 0x2400 },
};
