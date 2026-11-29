#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace efz {

struct ColorRGBA {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 255;
};

struct RawImage {
    uint16_t width = 0;
    uint16_t height = 0;
    bool additive_hint = false; // true when black (0,0,1) effect canvas border was keyed out
    std::vector<uint32_t> rgba; // SDL_PIXELFORMAT_RGBA32
};

struct SpritePack {
    std::vector<ColorRGBA> palette;
    std::vector<RawImage> sprites;
};

struct Box {
    int32_t x1 = 0;
    int32_t y1 = 0;
    int32_t x2 = 0;
    int32_t y2 = 0;

    bool valid() const {
        return (x2 > x1) && (y2 > y1);
    }
};

struct PatFrame {
    int32_t duration = 1;      // vals[0]
    int32_t image_index = 0;   // vals[1]
    int32_t width = 0;         // vals[2]
    int32_t height = 0;        // vals[3]
    int32_t origin_x = 0;      // vals[4]
    int32_t origin_y = 0;      // vals[5]
    int32_t damage = 0;        // vals[6]  real EFZ attack damage (10000-HP scale, e.g. 180..800)
    int32_t atk_flags = 0;     // vals[7]  0x01=stand-blockable, 0x02=crouch-blockable
    int32_t hit_pat_gnd = 0;   // vals[8]  ground hit reaction pat_id (59/63/71/82)
    int32_t flags = 0;         // vals[9]  state & cancel bitflags
    int32_t hit_param = 0;     // vals[10] guard gauge damage
    int32_t chip_dmg = 0;      // vals[11] chip / untech param
    int32_t sp_gain_hit = 0;   // vals[12] SP meter gain on hit
    int32_t hitstun = 0;       // vals[13] SP meter gain on guard / stun param
    int16_t kb_vx = 0;         // vals[14] low16: knockback X
    int16_t kb_vy = 0;         // vals[14] high16: knockback Y
    int16_t hit_level = 0;     // vals[15] low16: hit strength (0=L,1=M,2=H)
    int16_t hit_se = 0;        // vals[15] high16: hit SE id (11/12/13)
    int32_t hitstop_atk = 0;   // vals[16] attacker hitstop
    int32_t hitstop_def = 0;   // vals[17] defender hitstop
    int32_t proration = 0;     // vals[18] combo damage scaling (870..990 => 87%..99%)
    int32_t hit_pat_air = 0;   // vals[19] air/launch hit reaction pat_id
    Box pushbox;
    std::vector<Box> hurtboxes;
    std::vector<Box> hitboxes;
};

struct PatAnimation {
    int32_t id = 0;
    int32_t flag1 = 0;
    int32_t loop_flag = 0;
    std::vector<PatFrame> frames;
};

struct PatFile {
    std::vector<PatAnimation> patterns;

    const PatAnimation* find_by_id(int32_t id) const;
};

struct CharacterEntry {
    std::string name;
    std::string dir_path;
    std::string dat_path;
    std::string pat_path;
};

std::string resolve_path_ci(const std::string& base_dir, const std::string& rel_path);
std::vector<CharacterEntry> scan_characters(const std::string& data_root);
bool load_pal_file(const std::string& path, std::vector<ColorRGBA>& out_pal);

bool load_raw_dat(const std::string& path, RawImage& out, bool flip_y = true,
                  bool transparent_zero = false, int color_slot = 0,
                  const std::vector<ColorRGBA>* custom_pal = nullptr);

// rle_thresh: 0x80 (128) for character .dat, 81 for SYSTEM/EFFECT/effect.dat
bool load_sprite_dat(const std::string& path, SpritePack& out, int color_slot = 0,
                     const std::vector<ColorRGBA>* custom_pal = nullptr,
                     uint8_t rle_thresh = 0x80,
                     const std::vector<ColorRGBA>* effect_pal = nullptr);

bool load_pat(const std::string& path, PatFile& out);

} // namespace efz
