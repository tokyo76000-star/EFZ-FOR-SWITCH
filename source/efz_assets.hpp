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
    std::string name;     // folder name, e.g. "MIZUKA"
    std::string dir_path; // full path to character folder
    std::string dat_path; // full path to <name>.dat
    std::string pat_path; // full path to <name>.pat
};

// Case-insensitive relative path resolver for Switch SD / Linux.
std::string resolve_path_ci(const std::string& base_dir, const std::string& rel_path);

// Scan data_root for all valid character directories containing both .dat and .pat.
std::vector<CharacterEntry> scan_characters(const std::string& data_root);

// Load uncompressed stage/UI .dat (bottom-up BMP scanline order).
bool load_raw_dat(const std::string& path, RawImage& out, bool flip_y = true, bool transparent_zero = false);

// Load RLE-compressed character sprite .dat (top-down scanline order).
bool load_sprite_dat(const std::string& path, SpritePack& out);

// Load animation + hitbox/hurtbox .pat.
bool load_pat(const std::string& path, PatFile& out);

} // namespace efz
