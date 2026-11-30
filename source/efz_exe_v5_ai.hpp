#pragma once
#include <cstdint>

namespace efz_exe {

struct V5FighterSnapshot {
    uint16_t pat_id       = 0;
    uint16_t frame_idx    = 0;
    int32_t  frame_timer  = 0;
    double   x            = 0.0;
    double   y            = 0.0;
    double   vx           = 0.0;
    double   vy           = 0.0;
    uint8_t  facing       = 0;   // 0=right, 1=left (matches EFZ.exe [this+0x50])
    float    cpu_lv       = 4.0f;
    int32_t  hp           = 10000;
    int16_t  sp           = 0;   // 0..3000
    int32_t  hit_state    = 0;   // [this+0x168]
    int32_t  stun_frames  = 0;   // [this+0x16c]
    int32_t  guard_stun   = 0;   // [this+0x170]
    int32_t  priv[8]      = {};  // character-private state mirrored at +0x3144..+0x3150 / +0x344c..+0x3458
};

struct V5PersistState {
    int32_t  ai_timer_a   = 0;   // [this+0x1a0]
    int32_t  ai_timer_b   = 0;   // [this+0x1a4]
    int32_t  ai_scratch   = 0;   // [this+0x3110]
    int32_t  ai_mode      = 0;   // [this+0x3114]
    uint32_t rng_state    = 0x2468ACE1u;
};

struct V5AIOutput {
    int8_t   dir_x        = 0;    // [this+0x188]: -1=left, +1=right
    int8_t   dir_y        = 0;    // [this+0x189]: +1=down, -1=up
    uint8_t  btn_a        = 0;    // [this+0x18a]
    uint8_t  btn_b        = 0;    // [this+0x18b]
    uint8_t  btn_c        = 0;    // [this+0x18c]
    uint8_t  btn_d        = 0;    // [this+0x18d]
    uint16_t guard_ticks  = 0;    // [this+0x14e]
    uint16_t cmd_id       = 0x63; // [this+0x262] (0x63 = none)
};

// Executes the 100% natively lifted EFZ.exe v[5] CPU AI function for any of the 24 characters.
// Returns true if char_name matched one of the 24 playable characters.
bool run_authentic_v5_ai(const char* char_name,
                         const V5FighterSnapshot& self_snap,
                         const V5FighterSnapshot& opp_snap,
                         V5PersistState& persist,
                         V5AIOutput& out);

} // namespace efz_exe
