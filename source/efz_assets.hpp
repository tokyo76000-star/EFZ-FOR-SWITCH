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
    std::vector<uint32_t> rgba; // ABGR8888 / RGBA8888 (SDL_PIXELFORMAT_RGBA32)
};

struct SpritePack {
    std::vector<ColorRGBA> palette; // up to 256 entries, index 0 = transparent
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

// Resolve case-insensitive relative path on case-sensitive filesystems (Switch SD / Linux).
std::string resolve_path_ci(const std::string& base_dir, const std::string& rel_path);

// Load uncompressed stage/UI .dat (e.g., SYSTEM/BG/bg00.dat, bottom-up BMP scanline order).
bool load_raw_dat(const std::string& path, RawImage& out, bool flip_y = true, bool transparent_zero = false);

// Load RLE-compressed character sprite .dat (e.g., MIZUKA/mizuka.dat, top-down scanline order).
bool load_sprite_dat(const std::string& path, SpritePack& out);

// Load animation + hitbox/hurtbox .pat (e.g., MIZUKA/mizuka.pat).
bool load_pat(const std::string& path, PatFile& out);

} // namespace efz
