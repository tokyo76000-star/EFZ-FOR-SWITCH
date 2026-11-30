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

inline bool color_close(const ColorRGBA& a, const ColorRGBA& b, int tol = 2) {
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

        std::string dat_file, pat_file, pat_exact, pat_v2;
        const std::string want_dat = low + ".dat";
        const std::string want_pat = low + ".pat";
        const std::string want_pat2 = low + "2.pat";
        while (struct dirent* f = readdir(sub)) {
            std::string fname = f->d_name;
            std::string fl = to_lower_ascii(fname);
            if (ends_with_ci(fname, ".dat")) {
                if (fl == want_dat || dat_file.empty()) dat_file = sub_path + "/" + fname;
            } else if (ends_with_ci(fname, ".pat")) {
                if (fl == want_pat2) pat_v2 = sub_path + "/" + fname;
                else if (fl == want_pat) pat_exact = sub_path + "/" + fname;
                else if (pat_file.empty()) pat_file = sub_path + "/" + fname;
            }
        }
        closedir(sub);
        // Authentic EFZ 4.02 (EFZ.exe): prefer <char>2.pat (nanase2.pat, ikumi2.pat) over legacy <char>.pat
        if (!pat_v2.empty()) pat_file = pat_v2;
        else if (!pat_exact.empty()) pat_file = pat_exact;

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

bool load_pal_file(const std::string& path, std::vector<ColorRGBA>& out_pal) {
    std::vector<uint8_t> data;
    if (!read_file_bytes(path, data) || data.size() < 4) return false;
    uint8_t count = data[0];
    if (count == 0 || 1 + static_cast<size_t>(count) * 3 > data.size()) return false;
    out_pal.resize(count);
    for (size_t i = 0; i < count; ++i) {
        uint8_t b = data[1 + i * 3 + 0];
        uint8_t g = data[1 + i * 3 + 1];
        uint8_t r = data[1 + i * 3 + 2];
        out_pal[i] = ColorRGBA{r, g, b, 255};
    }
    return true;
}

bool load_raw_dat(const std::string& path, RawImage& out, bool flip_y, bool transparent_zero,
                  int color_slot, const std::vector<ColorRGBA>* custom_pal) {
    std::vector<uint8_t> data;
    if (!read_file_bytes(path, data) || data.size() < 5) return false;

    uint8_t n_pal = data[0];
    size_t pal_end = 1 + static_cast<size_t>(n_pal) * 3;
    if (pal_end + 4 > data.size()) return false;

    ColorRGBA pal_rgba[256];
    for (int i = 0; i < 256; ++i) pal_rgba[i] = ColorRGBA{0, 0, 0, 255};
    for (size_t i = 0; i < n_pal; ++i) {
        uint8_t b = data[1 + i * 3 + 0];
        uint8_t g = data[1 + i * 3 + 1];
        uint8_t r = data[1 + i * 3 + 2];
        pal_rgba[i] = ColorRGBA{r, g, b, 255};
    }

    if (custom_pal && !custom_pal->empty()) {
        size_t n = std::min<size_t>(40, custom_pal->size());
        for (size_t i = 0; i < n; ++i) {
            pal_rgba[i] = (*custom_pal)[i];
        }
    } else if (color_slot > 0 && color_slot < 6 && (color_slot * 40 + 40) <= static_cast<int>(n_pal)) {
        for (int i = 0; i < 40; ++i) {
            pal_rgba[i] = pal_rgba[color_slot * 40 + i];
        }
    }

    uint32_t pal[256] = {};
    for (int i = 0; i < 256; ++i) {
        uint8_t a = (transparent_zero && i == 0) ? 0 : pal_rgba[i].a;
        pal[i] = pack_rgba32(pal_rgba[i].r, pal_rgba[i].g, pal_rgba[i].b, a);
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

bool load_sprite_dat(const std::string& path, SpritePack& out, int color_slot,
                     const std::vector<ColorRGBA>* custom_pal, uint8_t rle_thresh,
                     const std::vector<ColorRGBA>* effect_pal) {
    std::vector<uint8_t> data;
    if (!read_file_bytes(path, data) || data.size() < 5) return false;

    uint8_t n_pal = data[0];
    size_t pos = 1 + static_cast<size_t>(n_pal) * 3;
    if (pos > data.size()) return false;

    out.palette.assign(256, ColorRGBA{0, 0, 0, 255});
    for (size_t i = 0; i < n_pal; ++i) {
        uint8_t b = data[1 + i * 3 + 0];
        uint8_t g = data[1 + i * 3 + 1];
        uint8_t r = data[1 + i * 3 + 2];
        out.palette[i] = ColorRGBA{r, g, b, 255};
    }

    if (custom_pal && !custom_pal->empty()) {
        size_t n = std::min<size_t>(40, custom_pal->size());
        for (size_t i = 0; i < n; ++i) {
            out.palette[i] = (*custom_pal)[i];
        }
    } else if (color_slot > 0 && color_slot < 6 && (color_slot * 40 + 40) <= static_cast<int>(n_pal)) {
        for (int i = 0; i < 40; ++i) {
            out.palette[i] = out.palette[color_slot * 40 + i];
        }
    }

    // EFZ 256-color shared skill/effect palette: character sprites with indices 40..119
    // reference SYSTEM/EFFECT/effect.dat's 80-color palette (not alternate costume slots!).
    if (effect_pal && !effect_pal->empty()) {
        size_t en = std::min<size_t>(80, effect_pal->size());
        for (size_t i = 0; i < en; ++i) {
            out.palette[40 + i] = (*effect_pal)[i];
        }
    }

    uint32_t pal32[256] = {};
    for (size_t i = 0; i < 256; ++i) {
        pal32[i] = pack_rgba32(out.palette[i].r, out.palette[i].g, out.palette[i].b, out.palette[i].a);
    }

    out.sprites.clear();
    std::vector<uint8_t> decoded;
    bool resolved_transparent_key = false;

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
            if (b > rle_thresh) {
                size_t cnt = static_cast<size_t>(b - rle_thresh);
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

        if (!resolved_transparent_key && !decoded.empty()) {
            resolved_transparent_key = true;
            uint8_t bg_idx = (rle_thresh == 81) ? 0 : decoded[0];
            // Ensure unused entries beyond n_pal are transparent black
            for (size_t i = n_pal; i < 256; ++i) { out.palette[i] = ColorRGBA{0,0,0,0}; pal32[i] = 0; }
            const ColorRGBA key_bg = out.palette[bg_idx];
            for (size_t i = 0; i < n_pal; ++i) {
                if (i == bg_idx || color_close(out.palette[i], key_bg, 2)) {
                    out.palette[i].a = 0;
                    pal32[i] = pack_rgba32(out.palette[i].r, out.palette[i].g, out.palette[i].b, 0);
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
        // Key out near-black (0,0,1) additive-effect canvas borders (effect.dat slot 1 -> char pal[41],
        // fixes 570+ opaque black-boxed skill/explosion/beam sprites across akiko, nayukib, minagi, EXnanase, kano, mio)
        if (w >= 12 && h >= 12) {
            uint8_t blk_idx = (rle_thresh == 81) ? 1 : 41;
            const ColorRGBA& bc = out.palette[blk_idx];
            if (bc.a == 255 && bc.r <= 2 && bc.g <= 2 && bc.b <= 2) {
                int c_hits = 0;
                if (decoded[0] == blk_idx) c_hits++;
                if (decoded[w - 1] == blk_idx) c_hits++;
                if (decoded[static_cast<size_t>(h - 1) * w] == blk_idx) c_hits++;
                if (decoded[static_cast<size_t>(h - 1) * w + (w - 1)] == blk_idx) c_hits++;
                if (c_hits >= 3) {
                    img.additive_hint = true;
                    for (size_t i = 0; i < total; ++i) {
                        if (decoded[i] == blk_idx) img.rgba[i] = 0x00000000u;
                    }
                }
            }
        }
        // Clean stray 1px BMP padding border lines on all 4 edges (e.g. Kanna #23, Ikumi #1074..1077/#1095)
        if (img.height >= 8 && img.width >= 8) {
            auto clean_edge_col = [&](uint16_t cx, uint16_t inner_x) {
                int opaque = 0, inner_opaque = 0, same_col = 0;
                uint32_t first_col = 0;
                for (uint16_t y = 0; y < img.height; ++y) {
                    uint32_t p = img.rgba[static_cast<size_t>(y) * img.width + cx];
                    uint32_t pi = img.rgba[static_cast<size_t>(y) * img.width + inner_x];
                    if ((p >> 24) != 0) {
                        opaque++;
                        if (first_col == 0) first_col = p;
                        if (p == first_col) same_col++;
                    }
                    if ((pi >> 24) != 0) inner_opaque++;
                }
                bool solid_line = (opaque >= (img.height * 95) / 100 && same_col >= (opaque * 90) / 100 &&
                                   inner_opaque < (img.height * 85) / 100);
                bool detached_line = (opaque >= std::max(6, (img.height * 25) / 100) &&
                                      inner_opaque <= std::max(2, (img.height * 8) / 100));
                if (solid_line || detached_line) {
                    for (uint16_t y = 0; y < img.height; ++y) {
                        img.rgba[static_cast<size_t>(y) * img.width + cx] = 0x00000000u;
                    }
                }
            };
            auto clean_edge_row = [&](uint16_t ry, uint16_t inner_y) {
                int opaque = 0, inner_opaque = 0, same_col = 0;
                uint32_t first_col = 0;
                for (uint16_t x = 0; x < img.width; ++x) {
                    uint32_t p = img.rgba[static_cast<size_t>(ry) * img.width + x];
                    uint32_t pi = img.rgba[static_cast<size_t>(inner_y) * img.width + x];
                    if ((p >> 24) != 0) {
                        opaque++;
                        if (first_col == 0) first_col = p;
                        if (p == first_col) same_col++;
                    }
                    if ((pi >> 24) != 0) inner_opaque++;
                }
                bool solid_line = (opaque >= (img.width * 95) / 100 && same_col >= (opaque * 90) / 100 &&
                                   inner_opaque < (img.width * 85) / 100);
                bool detached_line = (opaque >= std::max(6, (img.width * 25) / 100) &&
                                      inner_opaque <= std::max(2, (img.width * 8) / 100));
                if (solid_line || detached_line) {
                    for (uint16_t x = 0; x < img.width; ++x) {
                        img.rgba[static_cast<size_t>(ry) * img.width + x] = 0x00000000u;
                    }
                }
            };
            clean_edge_col(0, 1);
            // Strip 1..3px right-edge BMP 4-byte stride padding bars (e.g. Makoto, Ikumi, Kanna, Misuzu)
            {
                int pad_k = 0;
                while (pad_k < 3 && (img.width - 1 - pad_k) > 1) {
                    uint16_t cx = static_cast<uint16_t>(img.width - 1 - pad_k);
                    int op = 0, same = 0;
                    uint32_t fc = 0;
                    for (uint16_t y = 0; y < img.height; ++y) {
                        uint32_t p = img.rgba[static_cast<size_t>(y) * img.width + cx];
                        if ((p >> 24) != 0) {
                            op++;
                            if (fc == 0) fc = p;
                            if (p == fc) same++;
                        }
                    }
                    if (op >= (img.height * 95) / 100 && same >= (op * 90) / 100) pad_k++;
                    else break;
                }
                if (pad_k > 0) {
                    uint16_t inner_x = static_cast<uint16_t>(img.width - 1 - pad_k);
                    int in_op = 0;
                    for (uint16_t y = 0; y < img.height; ++y) {
                        if ((img.rgba[static_cast<size_t>(y) * img.width + inner_x] >> 24) != 0) in_op++;
                    }
                    if (in_op < (img.height * 85) / 100) {
                        for (int k = 0; k < pad_k; ++k) {
                            uint16_t cx = static_cast<uint16_t>(img.width - 1 - k);
                            for (uint16_t y = 0; y < img.height; ++y) {
                                img.rgba[static_cast<size_t>(y) * img.width + cx] = 0x00000000u;
                            }
                        }
                    }
                }
            }
            clean_edge_col(static_cast<uint16_t>(img.width - 1), static_cast<uint16_t>(img.width - 2));
            clean_edge_row(0, 1);
            clean_edge_row(static_cast<uint16_t>(img.height - 1), static_cast<uint16_t>(img.height - 2));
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
            f.damage = read_i32_le(fp + 6 * 4);
            f.atk_flags = read_i32_le(fp + 7 * 4);
            f.hit_pat_gnd = read_i32_le(fp + 8 * 4);
            f.flags = read_i32_le(fp + 9 * 4);
            f.hit_param = read_i32_le(fp + 10 * 4);
            f.chip_dmg = read_i32_le(fp + 11 * 4);
            f.sp_gain_hit = read_i32_le(fp + 12 * 4);
            f.hitstun = read_i32_le(fp + 13 * 4);
            uint32_t v14 = static_cast<uint32_t>(read_i32_le(fp + 14 * 4));
            f.kb_vx = static_cast<int16_t>(v14 & 0xFFFFu);
            f.kb_vy = static_cast<int16_t>((v14 >> 16) & 0xFFFFu);
            uint32_t v15 = static_cast<uint32_t>(read_i32_le(fp + 15 * 4));
            f.hit_level = static_cast<int16_t>(v15 & 0xFFFFu);
            f.hit_se = static_cast<int16_t>((v15 >> 16) & 0xFFFFu);
            f.hitstop_atk = read_i32_le(fp + 16 * 4);
            f.hitstop_def = read_i32_le(fp + 17 * 4);
            f.proration = read_i32_le(fp + 18 * 4);
            f.hit_pat_air = read_i32_le(fp + 19 * 4);

            f.pushbox = Box{
                read_i32_le(fp + 20 * 4),
                read_i32_le(fp + 21 * 4),
                read_i32_le(fp + 22 * 4),
                read_i32_le(fp + 23 * 4)
            };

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

            if (f.damage > 0 || f.sp_gain_hit > 0 || f.atk_flags != 0) {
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
