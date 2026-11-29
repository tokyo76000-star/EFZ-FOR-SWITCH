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
    int32_t duration = 1;
    int32_t image_index = 0;
    int32_t width = 0;
    int32_t height = 0;
    int32_t origin_x = 0;
    int32_t origin_y = 0;
    int32_t flags = 0;
    int32_t hit_param = 0; // vals[10]
    int32_t damage = 0;    // vals[12]
    int32_t hitstun = 0;   // vals[13]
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
