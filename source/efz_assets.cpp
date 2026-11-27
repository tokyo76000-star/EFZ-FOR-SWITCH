#include "efz_assets.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <sstream>

namespace efz {

namespace {

inline uint16_t read_u16_le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline int32_t read_i32_le(const uint8_t* p) {
    uint32_t v = static_cast<uint32_t>(p[0]) |
                 (static_cast<uint32_t>(p[1]) << 8) |
                 (static_cast<uint32_t>(p[2]) << 16) |
                 (static_cast<uint32_t>(p[3]) << 24);
    return static_cast<int32_t>(v);
}

inline uint32_t pack_rgba32(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return static_cast<uint32_t>(r) |
           (static_cast<uint32_t>(g) << 8) |
           (static_cast<uint32_t>(b) << 16) |
           (static_cast<uint32_t>(a) << 24);
}

bool read_file_bytes(const std::string& path, std::vector<uint8_t>& buf) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) return false;
    std::streamsize sz = ifs.tellg();
    if (sz <= 0) return false;
    buf.resize(static_cast<size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    return static_cast<bool>(ifs.read(reinterpret_cast<char*>(buf.data()), sz));
}

std::string to_lower_ascii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

bool ends_with_ci(const std::string& s, const std::string& suffix) {
    if (s.size() < suffix.size()) return false;
    return to_lower_ascii(s.substr(s.size() - suffix.size())) == to_lower_ascii(suffix);
}

inline bool color_close(const ColorRGBA& a, const ColorRGBA& b, int tol = 3) {
    return std::abs(static_cast<int>(a.r) - static_cast<int>(b.r)) <= tol &&
           std::abs(static_cast<int>(a.g) - static_cast<int>(b.g)) <= tol &&
           std::abs(static_cast<int>(a.b) - static_cast<int>(b.b)) <= tol;
}

} // namespace

const PatAnimation* PatFile::find_by_id(int32_t id) const {
    for (const auto& p : patterns) {
        if (p.id == id) return &p;
    }
    return nullptr;
}

std::string resolve_path_ci(const std::string& base_dir, const std::string& rel_path) {
    std::string cur = base_dir;
    while (!cur.empty() && cur.back() == '/') {
        cur.pop_back();
    }

    std::stringstream ss(rel_path);
    std::string part;
    while (std::getline(ss, part, '/')) {
        if (part.empty() || part == ".") continue;
        std::string direct = cur.empty() ? part : (cur + "/" + part);

        DIR* dir = opendir(cur.empty() ? "." : cur.c_str());
        if (!dir) {
            cur = direct;
            continue;
        }

        std::string target_low = to_lower_ascii(part);
        std::string matched = part;
        while (struct dirent* ent = readdir(dir)) {
            if (to_lower_ascii(ent->d_name) == target_low) {
                matched = ent->d_name;
                break;
            }
        }
        closedir(dir);
        cur = cur.empty() ? matched : (cur + "/" + matched);
    }
    return cur;
}

std::vector<CharacterEntry> scan_characters(const std::string& data_root) {
    std::vector<CharacterEntry> list;
    DIR* root_dir = opendir(data_root.c_str());
    if (!root_dir) return list;

    while (struct dirent* ent = readdir(root_dir)) {
        std::string dname = ent->d_name;
        if (dname == "." || dname == "..") continue;
        std::string low = to_lower_ascii(dname);
        if (low == "system" || low == "wave" || low == "source" ||
            low == "replay" || low == "manual") {
            continue;
        }

        std::string sub_path = data_root + "/" + dname;
        DIR* sub = opendir(sub_path.c_str());
        if (!sub) continue;

        std::string dat_file, pat_file;
        while (struct dirent* f = readdir(sub)) {
            std::string fname = f->d_name;
            if (ends_with_ci(fname, ".dat") && dat_file.empty()) {
                dat_file = sub_path + "/" + fname;
            } else if (ends_with_ci(fname, ".pat") && pat_file.empty()) {
                pat_file = sub_path + "/" + fname;
            }
        }
        closedir(sub);

        if (!dat_file.empty() && !pat_file.empty()) {
            list.push_back(CharacterEntry{dname, sub_path, dat_file, pat_file});
        }
    }
    closedir(root_dir);

    std::sort(list.begin(), list.end(), [](const CharacterEntry& a, const CharacterEntry& b) {
        return to_lower_ascii(a.name) < to_lower_ascii(b.name);
    });
    return list;
}

bool load_raw_dat(const std::string& path, RawImage& out, bool flip_y, bool transparent_zero) {
    std::vector<uint8_t> data;
    if (!read_file_bytes(path, data) || data.size() < 5) return false;

    uint8_t n_pal = data[0];
    size_t pal_end = 1 + static_cast<size_t>(n_pal) * 3;
    if (pal_end + 4 > data.size()) return false;

    uint32_t pal[256] = {};
    for (size_t i = 0; i < n_pal; ++i) {
        uint8_t b = data[1 + i * 3 + 0];
        uint8_t g = data[1 + i * 3 + 1];
        uint8_t r = data[1 + i * 3 + 2];
        uint8_t a = (transparent_zero && i == 0) ? 0 : 255;
        pal[i] = pack_rgba32(r, g, b, a);
    }

    uint16_t w = read_u16_le(&data[pal_end]);
    uint16_t h = read_u16_le(&data[pal_end + 2]);
    size_t pix_off = pal_end + 4;
    size_t total = static_cast<size_t>(w) * static_cast<size_t>(h);
    if (w == 0 || h == 0 || pix_off + total > data.size()) return false;

    out.width = w;
    out.height = h;
    out.rgba.resize(total);

    for (uint16_t y = 0; y < h; ++y) {
        uint16_t dst_y = flip_y ? static_cast<uint16_t>(h - 1 - y) : y;
        const uint8_t* src_row = &data[pix_off + static_cast<size_t>(y) * w];
        uint32_t* dst_row = &out.rgba[static_cast<size_t>(dst_y) * w];
        for (uint16_t x = 0; x < w; ++x) {
            dst_row[x] = pal[src_row[x]];
        }
    }
    return true;
}

bool load_sprite_dat(const std::string& path, SpritePack& out) {
    std::vector<uint8_t> data;
    if (!read_file_bytes(path, data) || data.size() < 5) return false;

    uint8_t n_pal = data[0];
    size_t pos = 1 + static_cast<size_t>(n_pal) * 3;
    if (pos > data.size()) return false;

    out.palette.assign(256, ColorRGBA{0, 0, 0, 0});
    uint32_t pal32[256] = {};
    for (size_t i = 0; i < n_pal; ++i) {
        uint8_t b = data[1 + i * 3 + 0];
        uint8_t g = data[1 + i * 3 + 1];
        uint8_t r = data[1 + i * 3 + 2];
        out.palette[i] = ColorRGBA{r, g, b, (i == 0) ? static_cast<uint8_t>(0) : static_cast<uint8_t>(255)};
    }

    // EFZ uses DirectDraw RGB color-key matching palette[0] (usually cyan 0,120,140)
    const ColorRGBA key0 = out.palette[0];
    for (size_t i = 0; i < n_pal; ++i) {
        if (i == 0 || color_close(out.palette[i], key0, 3)) {
            out.palette[i].a = 0;
        }
        pal32[i] = pack_rgba32(out.palette[i].r, out.palette[i].g, out.palette[i].b, out.palette[i].a);
    }

    out.sprites.clear();
    std::vector<uint8_t> decoded;
    bool checked_corner_key = false;

    while (pos + 4 <= data.size()) {
        uint16_t w = read_u16_le(&data[pos]);
        uint16_t h = read_u16_le(&data[pos + 2]);
        pos += 4;

        size_t total = static_cast<size_t>(w) * static_cast<size_t>(h);
        if (total == 0 || total > 1024 * 1024) {
            break;
        }

        decoded.clear();
        decoded.reserve(total);

        while (decoded.size() < total && pos < data.size()) {
            uint8_t b = data[pos++];
            if (b >= 0x80) {
                size_t cnt = static_cast<size_t>(b - 0x80);
                uint8_t prev = decoded.empty() ? 0 : decoded.back();
                if (decoded.size() + cnt > total) {
                    cnt = total - decoded.size();
                }
                decoded.insert(decoded.end(), cnt, prev);
            } else {
                decoded.push_back(b);
            }
        }

        if (decoded.size() != total) {
            break;
        }

        // Some characters (e.g. AYU) paint transparent background using a non-zero corner index
        if (!checked_corner_key && w >= 2 && h >= 2) {
            checked_corner_key = true;
            uint8_t c0 = decoded[0];
            uint8_t c1 = decoded[w - 1];
            uint8_t c2 = decoded[static_cast<size_t>(h - 1) * w];
            uint8_t c3 = decoded[total - 1];
            uint8_t bg_idx = c0;
            int matches = (c0 == bg_idx) + (c1 == bg_idx) + (c2 == bg_idx) + (c3 == bg_idx);
            if (matches >= 2 && out.palette[bg_idx].a != 0) {
                const ColorRGBA key_bg = out.palette[bg_idx];
                for (size_t i = 0; i < n_pal; ++i) {
                    if (i == bg_idx || color_close(out.palette[i], key_bg, 3)) {
                        out.palette[i].a = 0;
                        pal32[i] = pack_rgba32(out.palette[i].r, out.palette[i].g, out.palette[i].b, 0);
                    }
                }
            }
        }

        RawImage img;
        img.width = w;
        img.height = h;
        img.rgba.resize(total);
        for (size_t i = 0; i < total; ++i) {
            img.rgba[i] = pal32[decoded[i]];
        }
        out.sprites.push_back(std::move(img));
    }

    return !out.sprites.empty();
}

bool load_pat(const std::string& path, PatFile& out) {
    std::vector<uint8_t> data;
    if (!read_file_bytes(path, data) || data.size() < 4) return false;

    uint32_t num_pats = static_cast<uint32_t>(read_i32_le(&data[0]));
    size_t pos = 4;
    out.patterns.clear();
    out.patterns.reserve(num_pats);

    for (uint32_t i = 0; i < num_pats; ++i) {
        if (pos + 16 > data.size()) return false;
        PatAnimation anim;
        anim.id = read_i32_le(&data[pos + 0]);
        anim.flag1 = read_i32_le(&data[pos + 4]);
        anim.loop_flag = read_i32_le(&data[pos + 8]);
        int32_t nframes = read_i32_le(&data[pos + 12]);
        pos += 16;

        if (nframes < 0 || pos + static_cast<size_t>(nframes) * 240 > data.size()) {
            return false;
        }

        anim.frames.reserve(static_cast<size_t>(nframes));
        for (int32_t j = 0; j < nframes; ++j) {
            const uint8_t* fp = &data[pos];
            pos += 240;

            PatFrame f;
            f.duration = read_i32_le(fp + 0 * 4);
            f.image_index = read_i32_le(fp + 1 * 4);
            f.width = read_i32_le(fp + 2 * 4);
            f.height = read_i32_le(fp + 3 * 4);
            f.origin_x = read_i32_le(fp + 4 * 4);
            f.origin_y = read_i32_le(fp + 5 * 4);
            f.flags = read_i32_le(fp + 9 * 4);
            f.hit_param = read_i32_le(fp + 10 * 4);
            f.damage = read_i32_le(fp + 12 * 4);
            f.hitstun = read_i32_le(fp + 13 * 4);

            // Pushbox at int32[20..23]
            f.pushbox = Box{
                read_i32_le(fp + 20 * 4),
                read_i32_le(fp + 21 * 4),
                read_i32_le(fp + 22 * 4),
                read_i32_le(fp + 23 * 4)
            };

            // Hurtboxes: int32[24..31] (head + body)
            for (int b = 0; b < 2; ++b) {
                int base = 24 + b * 4;
                Box box{
                    read_i32_le(fp + (base + 0) * 4),
                    read_i32_le(fp + (base + 1) * 4),
                    read_i32_le(fp + (base + 2) * 4),
                    read_i32_le(fp + (base + 3) * 4)
                };
                if (box.valid()) f.hurtboxes.push_back(box);
            }

            // Active attack hitboxes: int32[32..59] when damage > 0
            if (f.damage > 0) {
                for (int b = 0; b < 7; ++b) {
                    int base = 32 + b * 4;
                    Box box{
                        read_i32_le(fp + (base + 0) * 4),
                        read_i32_le(fp + (base + 1) * 4),
                        read_i32_le(fp + (base + 2) * 4),
                        read_i32_le(fp + (base + 3) * 4)
                    };
                    if (box.valid()) f.hitboxes.push_back(box);
                }
            }

            anim.frames.push_back(std::move(f));
        }

        out.patterns.push_back(std::move(anim));
    }

    return true;
}

} // namespace efz
