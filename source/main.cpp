#include "efz_assets.hpp"

#include <SDL2/SDL.h>
#include <SDL2/SDL_mixer.h>

#ifdef __SWITCH__
#include <switch.h>
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>
#include <vector>

namespace {

constexpr int kLogicalW = 640;
constexpr int kLogicalH = 480;
constexpr int kGroundY = 432;
constexpr int kScale = 2;
constexpr int kMaxHP = 1000;

enum class AppState {
    Title,
    CharSelect,
    StageSelect,
    Battle
};

enum class GameMode {
    Arcade,
    VsCpu,
    VsHuman,
    Practice
};

enum class CharSelStep {
    PickP1Char,
    PickP1Color,
    PickP2Char,
    PickP2Color
};

// Exact 3x8 EFZ 4.02 Character Select grid verified against chr_sel_ob.dat icons & portraits
constexpr const char* kGridRoster[24] = {
    "NAGAMORI", "NANASE",   "AKANE",
    "MISAKI",   "MAYU",     "MIO",
    "AYU",      "NAYUKI",   "MAKOTO",
    "SHIORI",   "MAI",      "SAYURI",
    "misuzu",   "kano",     "minagi",
    "ikumi",    "EXnanase", "MIZUKA",
    "nayukib",  "mishio",   "kaori",
    "akiko",    "RANDOM",   "kanna"
};

// Exact Japanese nameplate row index in SYSTEM/chr_sel_ob.dat (y = 256 + idx * 32)
constexpr int kNameplateRow[24] = {
    2,  5,  0,
    1,  4,  3,
    7,  8,  9,
    10, 11, 12,
    16, 17, 18,
    20, 21, 6,
    8,  14, 13,
    15, -1, 19
};

std::string to_lower_str(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

struct InputState {
    bool left = false;
    bool right = false;
    bool down = false;
    bool up = false;
    bool btn_a = false; // Light (Y)
    bool btn_b = false; // Medium (X)
    bool btn_c = false; // Heavy (A)
    bool btn_d = false; // Special (B)
};

struct ColorChoice {
    int slot = 0;         // 0..5 (built-in 6 alt colors)
    bool edit_mode = false;
    int edit_idx = 0;     // 0..5 -> <name>1.pal .. <name>6.pal
    std::vector<efz::ColorRGBA> custom_pal;
};

SDL_Texture* create_texture_from_raw(SDL_Renderer* ren, const efz::RawImage& img) {
    if (img.width == 0 || img.height == 0 || img.rgba.empty()) return nullptr;
    SDL_Texture* tex = SDL_CreateTexture(
        ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, img.width, img.height);
    if (!tex) return nullptr;
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_UpdateTexture(tex, nullptr, img.rgba.data(), img.width * 4);
    return tex;
}

SDL_Texture* load_ui_dat(SDL_Renderer* ren, const std::string& path, bool flip_y,
                         bool use_key, uint8_t kr = 0, uint8_t kg = 0, uint8_t kb = 0,
                         bool key_from_topleft = false, int color_slot = 0,
                         const std::vector<efz::ColorRGBA>* custom_pal = nullptr) {
    efz::RawImage img;
    if (!efz::load_raw_dat(path, img, flip_y, false, color_slot, custom_pal)) return nullptr;
    if (use_key && !img.rgba.empty()) {
        if (key_from_topleft) {
            uint32_t c0 = img.rgba[0];
            kr = static_cast<uint8_t>(c0 & 0xFF);
            kg = static_cast<uint8_t>((c0 >> 8) & 0xFF);
            kb = static_cast<uint8_t>((c0 >> 16) & 0xFF);
        }
        for (uint32_t& px : img.rgba) {
            uint8_t r = static_cast<uint8_t>(px & 0xFF);
            uint8_t g = static_cast<uint8_t>((px >> 8) & 0xFF);
            uint8_t b = static_cast<uint8_t>((px >> 16) & 0xFF);
            if (std::abs(static_cast<int>(r) - static_cast<int>(kr)) <= 4 &&
                std::abs(static_cast<int>(g) - static_cast<int>(kg)) <= 4 &&
                std::abs(static_cast<int>(b) - static_cast<int>(kb)) <= 4) {
                px &= 0x00FFFFFFu;
            }
        }
    }
    return create_texture_from_raw(ren, img);
}

bool rects_overlap(const SDL_Rect& a, const SDL_Rect& b) {
    return a.w > 0 && a.h > 0 && b.w > 0 && b.h > 0 &&
           a.x < b.x + b.w && a.x + a.w > b.x &&
           a.y < b.y + b.h && a.y + a.h > b.y;
}

struct SoundBank {
    Mix_Music* bgm = nullptr;
    Mix_Chunk* se_hit_light = nullptr;
    Mix_Chunk* se_hit_heavy = nullptr;
    Mix_Chunk* se_guard = nullptr;
    Mix_Chunk* se_ko = nullptr;
    Mix_Chunk* se_move = nullptr;
    Mix_Chunk* se_confirm = nullptr;
    Mix_Chunk* se_cancel = nullptr;

    void load(const std::string& data_root) {
        std::string bgm_path = efz::resolve_path_ci(data_root, "WAVE/BGM/BGM00.WAV");
        bgm = Mix_LoadMUS(bgm_path.c_str());
        if (bgm) {
            Mix_VolumeMusic(72);
            Mix_PlayMusic(bgm, -1);
        }
        se_hit_light = Mix_LoadWAV(efz::resolve_path_ci(data_root, "WAVE/SE/00.WAV").c_str());
        se_hit_heavy = Mix_LoadWAV(efz::resolve_path_ci(data_root, "WAVE/SE/01.WAV").c_str());
        se_guard     = Mix_LoadWAV(efz::resolve_path_ci(data_root, "WAVE/SE/02.WAV").c_str());
        se_ko        = Mix_LoadWAV(efz::resolve_path_ci(data_root, "WAVE/SE/05.WAV").c_str());
        se_move      = Mix_LoadWAV(efz::resolve_path_ci(data_root, "WAVE/SE/08.WAV").c_str());
        se_confirm   = Mix_LoadWAV(efz::resolve_path_ci(data_root, "WAVE/SE/07.WAV").c_str());
        se_cancel    = Mix_LoadWAV(efz::resolve_path_ci(data_root, "WAVE/SE/09.WAV").c_str());
    }

    void play(Mix_Chunk* c) const {
        if (c) Mix_PlayChannel(-1, c, 0);
    }

    void destroy() {
        if (bgm) Mix_FreeMusic(bgm);
        if (se_hit_light) Mix_FreeChunk(se_hit_light);
        if (se_hit_heavy) Mix_FreeChunk(se_hit_heavy);
        if (se_guard) Mix_FreeChunk(se_guard);
        if (se_ko) Mix_FreeChunk(se_ko);
        if (se_move) Mix_FreeChunk(se_move);
        if (se_confirm) Mix_FreeChunk(se_confirm);
        if (se_cancel) Mix_FreeChunk(se_cancel);
        bgm = nullptr;
        se_hit_light = se_hit_heavy = se_guard = se_ko = nullptr;
        se_move = se_confirm = se_cancel = nullptr;
    }
};

struct Fighter {
    std::string char_name;
    int char_index = 0;
    efz::SpritePack pack;
    efz::PatFile pat;
    std::vector<SDL_Texture*> textures;
    std::vector<Mix_Chunk*> voices;

    float x = 200.0f;
    float y = static_cast<float>(kGroundY);
    float vx = 0.0f;
    float vy = 0.0f;
    bool facing_right = true;
    bool grounded = true;

    int hp = kMaxHP;
    float display_hp = static_cast<float>(kMaxHP);

    int32_t pat_idx = 0;
    int32_t frame_idx = 0;
    int32_t frame_timer = 0;

    bool action_locked = false;
    bool move_has_hit = false;
    int stun_frames = 0;
    int flash_frames = 0;
    bool flash_guard = false;
    bool mirror_tint = false;

    int ai_timer = 0;
    int ai_action = 0;

    // Misuzu's crow companion (Sora, pattern id=409)
    bool has_crow = false;
    int32_t crow_pat_idx = -1;
    int32_t crow_frame_idx = 0;
    int32_t crow_timer = 0;
    float crow_x = 0.0f;
    float crow_y = 0.0f;
    int crow_tick = 0;

    void destroy() {
        for (SDL_Texture* t : textures) {
            if (t) SDL_DestroyTexture(t);
        }
        textures.clear();
        for (Mix_Chunk* c : voices) {
            if (c) Mix_FreeChunk(c);
        }
        voices.clear();
    }

    bool load_character(SDL_Renderer* ren, const efz::CharacterEntry& entry, int idx, bool audio_ok,
                        const ColorChoice& col) {
        destroy();
        char_name = entry.name;
        char_index = idx;
        pack.sprites.clear();
        pat.patterns.clear();

        const std::vector<efz::ColorRGBA>* cpal = (col.edit_mode && !col.custom_pal.empty())
            ? &col.custom_pal : nullptr;

        if (!efz::load_sprite_dat(entry.dat_path, pack, col.slot, cpal)) return false;
        if (!efz::load_pat(entry.pat_path, pat)) return false;

        textures.reserve(pack.sprites.size());
        for (const auto& sp : pack.sprites) {
            textures.push_back(create_texture_from_raw(ren, sp));
        }

        if (audio_ok) {
            for (int i = 0; i < 6; ++i) {
                char vrel[64];
                std::snprintf(vrel, sizeof(vrel), "WAVE/%02d.wav", i);
                std::string vpath = efz::resolve_path_ci(entry.dir_path, vrel);
                voices.push_back(Mix_LoadWAV(vpath.c_str()));
            }
        }

        pat_idx = 0;
        frame_idx = 0;
        frame_timer = 0;
        action_locked = false;
        move_has_hit = false;
        stun_frames = 0;

        // Enable Misuzu's flying crow companion (pattern id=409)
        has_crow = false;
        crow_pat_idx = -1;
        if (to_lower_str(entry.name) == "misuzu") {
            crow_pat_idx = find_pattern_index(409);
            if (crow_pat_idx >= 0) {
                has_crow = true;
                crow_frame_idx = 0;
                crow_timer = 0;
                crow_tick = 0;
            }
        }
        return true;
    }

    void reset_round(float start_x, bool face_r) {
        x = start_x;
        y = static_cast<float>(kGroundY);
        vx = 0.0f;
        vy = 0.0f;
        facing_right = face_r;
        grounded = true;
        hp = kMaxHP;
        display_hp = static_cast<float>(kMaxHP);
        action_locked = false;
        move_has_hit = false;
        stun_frames = 0;
        flash_frames = 0;
        crow_x = start_x + (face_r ? -62.0f : 62.0f);
        crow_y = static_cast<float>(kGroundY) - 148.0f;
        crow_frame_idx = 0;
        crow_timer = 0;
        set_pattern_by_id(0, false);
    }

    int32_t find_pattern_index(int32_t id) const {
        for (size_t i = 0; i < pat.patterns.size(); ++i) {
            if (pat.patterns[i].id == id) return static_cast<int32_t>(i);
        }
        return -1;
    }

    int32_t find_attack_pattern(int32_t preferred_id) const {
        int32_t idx = find_pattern_index(preferred_id);
        if (idx >= 0) return idx;
        for (size_t i = 0; i < pat.patterns.size(); ++i) {
            for (const auto& f : pat.patterns[i].frames) {
                if (!f.hitboxes.empty()) return static_cast<int32_t>(i);
            }
        }
        return 0;
    }

    void set_pattern_by_index(int32_t idx, bool lock = false) {
        if (pat.patterns.empty()) return;
        if (idx < 0) idx = static_cast<int32_t>(pat.patterns.size()) - 1;
        if (idx >= static_cast<int32_t>(pat.patterns.size())) idx = 0;
        if (pat_idx == idx && !lock) return;
        pat_idx = idx;
        frame_idx = 0;
        frame_timer = 0;
        action_locked = lock;
        move_has_hit = false;
    }

    void set_pattern_by_id(int32_t id, bool lock = false) {
        int32_t idx = find_pattern_index(id);
        if (idx >= 0) {
            set_pattern_by_index(idx, lock);
        } else if (lock) {
            set_pattern_by_index(find_attack_pattern(id), true);
        }
    }

    void play_voice(size_t slot) {
        if (slot < voices.size() && voices[slot]) {
            Mix_PlayChannel(-1, voices[slot], 0);
        }
    }

    const efz::PatFrame* current_frame() const {
        if (pat.patterns.empty()) return nullptr;
        const auto& anim = pat.patterns[static_cast<size_t>(pat_idx)];
        if (anim.frames.empty()) return nullptr;
        return &anim.frames[static_cast<size_t>(frame_idx)];
    }

    void get_draw_origin(int& draw_x, int& draw_y, int& tex_w, int& tex_h) const {
        draw_x = static_cast<int>(x);
        draw_y = static_cast<int>(y);
        tex_w = 0;
        tex_h = 0;
        const efz::PatFrame* f = current_frame();
        if (!f) return;
        if (f->image_index >= 0 && static_cast<size_t>(f->image_index) < textures.size() &&
            textures[static_cast<size_t>(f->image_index)]) {
            SDL_QueryTexture(textures[static_cast<size_t>(f->image_index)], nullptr, nullptr, &tex_w, &tex_h);
        } else {
            tex_w = f->width;
            tex_h = f->height;
        }
        draw_x = facing_right
            ? static_cast<int>(x) - f->origin_x * kScale
            : static_cast<int>(x) - (tex_w - f->origin_x) * kScale;
        draw_y = static_cast<int>(y) - f->origin_y * kScale;
    }

    SDL_Rect to_world_rect(const efz::Box& b, int draw_x, int draw_y, int tex_w) const {
        if (!b.valid()) return SDL_Rect{0, 0, 0, 0};
        int bx1 = facing_right ? b.x1 : (tex_w - b.x2);
        int bx2 = facing_right ? b.x2 : (tex_w - b.x1);
        return SDL_Rect{
            draw_x + bx1 * kScale,
            draw_y + b.y1 * kScale,
            (bx2 - bx1) * kScale,
            (b.y2 - b.y1) * kScale
        };
    }

    SDL_Rect world_pushbox() const {
        const efz::PatFrame* f = current_frame();
        if (!f) return SDL_Rect{0, 0, 0, 0};
        int dx, dy, tw, th;
        get_draw_origin(dx, dy, tw, th);
        return to_world_rect(f->pushbox, dx, dy, tw);
    }

    bool is_holding_back(const InputState& in) const {
        return (facing_right && in.left) || (!facing_right && in.right);
    }

    void take_hit(int dmg, bool guarded, float attacker_x, const SoundBank& sounds, bool infinite_hp) {
        int final_dmg = guarded ? std::max(5, dmg / 5) : std::max(25, dmg * 2);
        if (!infinite_hp) {
            hp = std::max(0, hp - final_dmg);
        }
        float push_dir = (x >= attacker_x) ? 1.0f : -1.0f;
        vx = push_dir * (guarded ? 4.0f : 6.5f);
        action_locked = true;
        move_has_hit = true;
        flash_frames = 8;
        flash_guard = guarded;

        if (hp <= 0) {
            stun_frames = 60;
            vy = -7.0f;
            grounded = false;
            set_pattern_by_id(50, true);
            sounds.play(sounds.se_ko);
        } else if (guarded) {
            stun_frames = 12;
            set_pattern_by_id(68, true);
            sounds.play(sounds.se_guard);
        } else {
            stun_frames = 18;
            set_pattern_by_id(50, true);
            sounds.play((dmg >= 40 && sounds.se_hit_heavy) ? sounds.se_hit_heavy : sounds.se_hit_light);
        }
    }

    void update(const InputState& in, float opponent_x, bool round_over) {
        if (pat.patterns.empty()) return;

        if (display_hp > static_cast<float>(hp)) {
            display_hp = std::max(static_cast<float>(hp), display_hp - 5.0f);
        }
        if (flash_frames > 0) flash_frames--;

        if (stun_frames > 0) {
            stun_frames--;
            vx *= 0.85f;
            if (stun_frames == 0 && hp > 0) {
                action_locked = false;
                set_pattern_by_id(0, false);
            }
        } else if (!round_over && !action_locked) {
            if (grounded) {
                facing_right = (opponent_x >= x);
            }

            if (in.btn_a || in.btn_b || in.btn_c || in.btn_d) {
                vx = 0.0f;
                int32_t atk_id = 200;
                size_t voice_slot = 0;
                if (in.down && grounded) {
                    atk_id = (in.btn_c || in.btn_d) ? 205 : 204;
                    voice_slot = 1;
                } else if (in.btn_a) {
                    atk_id = 200; voice_slot = 0;
                } else if (in.btn_b) {
                    atk_id = 201; voice_slot = 1;
                } else if (in.btn_c) {
                    atk_id = 202; voice_slot = 2;
                } else {
                    atk_id = 203; voice_slot = 3;
                }
                set_pattern_by_index(find_attack_pattern(atk_id), true);
                play_voice(voice_slot);
            } else if (grounded) {
                if (in.up) {
                    vy = -10.5f;
                    vx = in.right ? 3.0f : (in.left ? -3.0f : 0.0f);
                    grounded = false;
                    set_pattern_by_id(9, false);
                } else if (in.down) {
                    vx = 0.0f;
                    set_pattern_by_id(3, false);
                } else if (in.right) {
                    vx = 3.2f;
                    set_pattern_by_id(facing_right ? 1 : 2, false);
                } else if (in.left) {
                    vx = -3.2f;
                    set_pattern_by_id(facing_right ? 2 : 1, false);
                } else {
                    vx = 0.0f;
                    set_pattern_by_id(0, false);
                }
            }
        } else {
            vx *= 0.85f;
        }

        x += vx;
        if (!grounded) {
            y += vy;
            vy += 0.55f;
            if (y >= static_cast<float>(kGroundY)) {
                y = static_cast<float>(kGroundY);
                vy = 0.0f;
                grounded = true;
                if (!action_locked && stun_frames == 0) set_pattern_by_id(0, false);
            }
        }

        if (x < 48.0f) x = 48.0f;
        if (x > kLogicalW - 48.0f) x = kLogicalW - 48.0f;

        // Update Misuzu's crow companion (smooth hover behind shoulder)
        if (has_crow && crow_pat_idx >= 0) {
            crow_tick++;
            float target_cx = x + (facing_right ? -62.0f : 62.0f);
            float target_cy = y - 148.0f + std::sin(static_cast<float>(crow_tick) * 0.08f) * 10.0f;
            crow_x += (target_cx - crow_x) * 0.09f;
            crow_y += (target_cy - crow_y) * 0.09f;
            const auto& canim = pat.patterns[static_cast<size_t>(crow_pat_idx)];
            if (!canim.frames.empty()) {
                int32_t cdur = std::max<int32_t>(1, canim.frames[static_cast<size_t>(crow_frame_idx)].duration);
                crow_timer++;
                if (crow_timer >= cdur) {
                    crow_timer = 0;
                    crow_frame_idx = (crow_frame_idx + 1) % static_cast<int32_t>(canim.frames.size());
                }
            }
        }

        const auto& anim = pat.patterns[static_cast<size_t>(pat_idx)];
        if (anim.frames.empty()) return;
        const auto& f = anim.frames[static_cast<size_t>(frame_idx)];
        int32_t dur = std::max<int32_t>(1, f.duration);
        frame_timer++;
        if (frame_timer >= dur) {
            frame_timer = 0;
            frame_idx++;
            if (frame_idx >= static_cast<int32_t>(anim.frames.size())) {
                if (stun_frames > 0) {
                    frame_idx = static_cast<int32_t>(anim.frames.size()) - 1;
                } else if (action_locked) {
                    action_locked = false;
                    set_pattern_by_id(0, false);
                } else {
                    frame_idx = 0;
                }
            }
        }
    }

    void render(SDL_Renderer* ren, bool show_boxes) const {
        if (has_crow && crow_pat_idx >= 0) {
            const auto& canim = pat.patterns[static_cast<size_t>(crow_pat_idx)];
            if (!canim.frames.empty()) {
                const auto& cf = canim.frames[static_cast<size_t>(crow_frame_idx)];
                if (cf.image_index >= 0 && static_cast<size_t>(cf.image_index) < textures.size() &&
                    textures[static_cast<size_t>(cf.image_index)]) {
                    SDL_Texture* ctex = textures[static_cast<size_t>(cf.image_index)];
                    int cw = 0, ch = 0;
                    SDL_QueryTexture(ctex, nullptr, nullptr, &cw, &ch);
                    SDL_Rect cdst{
                        static_cast<int>(crow_x) - cw,
                        static_cast<int>(crow_y) - ch,
                        cw * kScale,
                        ch * kScale
                    };
                    SDL_RendererFlip cflip = facing_right ? SDL_FLIP_NONE : SDL_FLIP_HORIZONTAL;
                    SDL_RenderCopyEx(ren, ctex, nullptr, &cdst, 0.0, nullptr, cflip);
                }
            }
        }

        const efz::PatFrame* f = current_frame();
        if (!f) return;
        if (f->image_index < 0 || static_cast<size_t>(f->image_index) >= textures.size()) return;
        SDL_Texture* tex = textures[static_cast<size_t>(f->image_index)];
        if (!tex) return;

        int draw_x, draw_y, tex_w, tex_h;
        get_draw_origin(draw_x, draw_y, tex_w, tex_h);

        if (flash_frames > 0) {
            if (flash_guard) SDL_SetTextureColorMod(tex, 130, 190, 255);
            else SDL_SetTextureColorMod(tex, 255, 110, 110);
        } else if (mirror_tint) {
            SDL_SetTextureColorMod(tex, 190, 210, 255);
        } else {
            SDL_SetTextureColorMod(tex, 255, 255, 255);
        }

        SDL_Rect dst{draw_x, draw_y, tex_w * kScale, tex_h * kScale};
        SDL_RendererFlip flip = facing_right ? SDL_FLIP_NONE : SDL_FLIP_HORIZONTAL;
        SDL_RenderCopyEx(ren, tex, nullptr, &dst, 0.0, nullptr, flip);

        if (show_boxes) {
            auto draw_box = [&](const efz::Box& b, Uint8 r, Uint8 g, Uint8 bl) {
                SDL_Rect rc = to_world_rect(b, draw_x, draw_y, tex_w);
                if (rc.w <= 0 || rc.h <= 0) return;
                SDL_SetRenderDrawColor(ren, r, g, bl, 70);
                SDL_RenderFillRect(ren, &rc);
                SDL_SetRenderDrawColor(ren, r, g, bl, 220);
                SDL_RenderDrawRect(ren, &rc);
            };
            draw_box(f->pushbox, 255, 220, 40);
            for (const auto& hb : f->hurtboxes) draw_box(hb, 60, 220, 100);
            for (const auto& ab : f->hitboxes) draw_box(ab, 240, 60, 60);
        }
    }
};

InputState compute_ai_input(Fighter& ai, const Fighter& target) {
    InputState in;
    float dist = target.x - ai.x;
    float adist = std::fabs(dist);

    if (ai.ai_timer <= 0) {
        ai.ai_timer = 18 + (std::rand() % 28);
        int r = std::rand() % 100;
        if (adist > 135.0f) {
            ai.ai_action = (r < 75) ? 1 : 0;
        } else if (adist < 95.0f) {
            if (r < 35) ai.ai_action = 3;
            else if (r < 60) ai.ai_action = 4;
            else if (r < 80) ai.ai_action = 2;
            else ai.ai_action = 5;
        } else {
            if (r < 40) ai.ai_action = 1;
            else if (r < 70) ai.ai_action = 4;
            else ai.ai_action = 2;
        }
    }
    ai.ai_timer--;

    if (target.action_locked && adist < 140.0f && (ai.ai_timer % 3 != 0)) {
        if (dist > 0) in.left = true;
        else in.right = true;
        return in;
    }

    switch (ai.ai_action) {
        case 1:
            if (dist > 0) in.right = true;
            else in.left = true;
            break;
        case 2:
            if (dist > 0) in.left = true;
            else in.right = true;
            break;
        case 3:
            in.btn_a = true;
            ai.ai_action = 0;
            break;
        case 4:
            if (std::rand() % 2 == 0) in.btn_b = true;
            else in.btn_c = true;
            ai.ai_action = 0;
            break;
        case 5:
            in.down = true;
            in.btn_c = true;
            ai.ai_action = 0;
            break;
        default:
            break;
    }
    return in;
}

void resolve_pushboxes(Fighter& p1, Fighter& p2) {
    SDL_Rect r1 = p1.world_pushbox();
    SDL_Rect r2 = p2.world_pushbox();
    if (!rects_overlap(r1, r2)) return;

    int c1 = r1.x + r1.w / 2;
    int c2 = r2.x + r2.w / 2;
    int overlap = std::min(r1.x + r1.w, r2.x + r2.w) - std::max(r1.x, r2.x);
    if (overlap <= 0) return;

    float push = static_cast<float>(overlap) * 0.5f + 0.5f;
    if (c1 <= c2) {
        p1.x = std::max(48.0f, p1.x - push);
        p2.x = std::min(static_cast<float>(kLogicalW - 48), p2.x + push);
    } else {
        p1.x = std::min(static_cast<float>(kLogicalW - 48), p1.x + push);
        p2.x = std::max(48.0f, p2.x - push);
    }
}

bool check_attack_hit(Fighter& atk, Fighter& def, const InputState& def_in,
                      const SoundBank& sounds, int& hitstop, bool infinite_hp) {
    if (atk.move_has_hit || def.hp <= 0) return false;
    const efz::PatFrame* af = atk.current_frame();
    const efz::PatFrame* df = def.current_frame();
    if (!af || !df || af->hitboxes.empty() || df->hurtboxes.empty()) return false;

    int ax, ay, atw, ath;
    int dx, dy, dtw, dth;
    atk.get_draw_origin(ax, ay, atw, ath);
    def.get_draw_origin(dx, dy, dtw, dth);

    for (const auto& hb : af->hitboxes) {
        SDL_Rect a_rc = atk.to_world_rect(hb, ax, ay, atw);
        for (const auto& hurt : df->hurtboxes) {
            SDL_Rect d_rc = def.to_world_rect(hurt, dx, dy, dtw);
            if (rects_overlap(a_rc, d_rc)) {
                atk.move_has_hit = true;
                bool guarded = def.grounded && !def.action_locked && def.is_holding_back(def_in);
                def.take_hit(af->damage, guarded, atk.x, sounds, infinite_hp);
                hitstop = guarded ? 3 : 5;
                return true;
            }
        }
    }
    return false;
}

struct AnnouncerSystem {
    efz::PatFile pat;
    std::vector<SDL_Texture*> textures; // indexed by effect image_index (sparse, only banner frames allocated)

    // Round intro sequence: pat 21 (ROUND) -> pat 22 (GET READY? + subtitle) -> pat 25 (ATTACK!!)
    int seq_stage = 0; // 0=ROUND, 1=GET READY, 2=ATTACK!!, 3=DONE
    int32_t cur_pat_id = -1;
    int32_t frame_idx = 0;
    int32_t timer = 0;
    bool active = false;

    void load(SDL_Renderer* ren, const std::string& data_root) {
        std::string dat_path = efz::resolve_path_ci(data_root, "SYSTEM/EFFECT/effect.dat");
        std::string pat_path = efz::resolve_path_ci(data_root, "SYSTEM/EFFECT/effect.pat");
        efz::SpritePack sp;
        if (!efz::load_pat(pat_path, pat)) return;
        if (!efz::load_sprite_dat(dat_path, sp, 0, nullptr, 81)) return;

        textures.assign(sp.sprites.size(), nullptr);
        const int32_t needed_ids[] = {21, 22, 25, 27};
        for (int32_t pid : needed_ids) {
            const efz::PatAnimation* anim = pat.find_by_id(pid);
            if (!anim) continue;
            for (const auto& f : anim->frames) {
                if (f.image_index >= 0 && static_cast<size_t>(f.image_index) < sp.sprites.size() &&
                    !textures[static_cast<size_t>(f.image_index)]) {
                    textures[static_cast<size_t>(f.image_index)] =
                        create_texture_from_raw(ren, sp.sprites[static_cast<size_t>(f.image_index)]);
                }
            }
        }
    }

    void destroy() {
        for (SDL_Texture* t : textures) if (t) SDL_DestroyTexture(t);
        textures.clear();
    }

    void start_round_intro() {
        seq_stage = 0;
        cur_pat_id = 21; // ROUND
        frame_idx = 0;
        timer = 0;
        active = !textures.empty();
    }

    void start_ko() {
        seq_stage = 10;
        cur_pat_id = 27; // K.O.
        frame_idx = 0;
        timer = 0;
        active = !textures.empty();
    }

    bool locks_combat() const {
        return active && (seq_stage == 0 || seq_stage == 1);
    }

    void update() {
        if (!active) return;
        const efz::PatAnimation* anim = pat.find_by_id(cur_pat_id);
        if (!anim || anim->frames.empty()) { active = false; return; }
        int32_t dur = std::max<int32_t>(1, anim->frames[static_cast<size_t>(frame_idx)].duration);
        timer++;
        if (timer >= dur) {
            timer = 0;
            frame_idx++;
            if (frame_idx >= static_cast<int32_t>(anim->frames.size())) {
                if (seq_stage == 0) {
                    seq_stage = 1; cur_pat_id = 22; frame_idx = 0; // GET READY? + subtitle
                } else if (seq_stage == 1) {
                    seq_stage = 2; cur_pat_id = 25; frame_idx = 0; // ATTACK!!
                } else {
                    active = false;
                }
            }
        }
    }

    void render(SDL_Renderer* ren) const {
        if (!active) return;
        const efz::PatAnimation* anim = pat.find_by_id(cur_pat_id);
        if (!anim || anim->frames.empty()) return;
        const auto& f = anim->frames[static_cast<size_t>(frame_idx)];
        if (f.image_index < 0 || static_cast<size_t>(f.image_index) >= textures.size()) return;
        SDL_Texture* tex = textures[static_cast<size_t>(f.image_index)];
        if (!tex) return;
        int w = 0, h = 0;
        SDL_QueryTexture(tex, nullptr, nullptr, &w, &h);
        SDL_Rect dst{
            (kLogicalW - w * kScale) / 2,
            (kLogicalH - h * kScale) / 2 - 20,
            w * kScale,
            h * kScale
        };
        SDL_RenderCopy(ren, tex, nullptr, &dst);
    }
};

void draw_hud(SDL_Renderer* ren, SDL_Texture* tex_obj, const Fighter& p1, const Fighter& p2, bool p2_ai, int ko_timer) {
    (void)p2_ai;
    (void)ko_timer;
    if (tex_obj) {
        // Original EFZ top HP bar fill (yellow-orange active + red trailing) inside top frame
        constexpr int bar_w = 240;
        constexpr int bar_h = 16;
        constexpr int bar_y = 20;
        constexpr int p1_x = 34;
        constexpr int p2_x = kLogicalW - 34 - bar_w;

        auto draw_grad_bar = [&](int x, int hp, float disp_hp, bool from_right) {
            int red_w = static_cast<int>((disp_hp / static_cast<float>(kMaxHP)) * bar_w);
            int cur_w = static_cast<int>((static_cast<float>(hp) / static_cast<float>(kMaxHP)) * bar_w);
            if (red_w > 0) {
                SDL_Rect src_red{0, 88, 240, 8};
                SDL_Rect dst_red = from_right
                    ? SDL_Rect{x + (bar_w - red_w), bar_y, red_w, bar_h}
                    : SDL_Rect{x, bar_y, red_w, bar_h};
                SDL_RenderCopy(ren, tex_obj, &src_red, &dst_red);
            }
            if (cur_w > 0) {
                SDL_Rect src_hp{0, 74, 240, 10};
                SDL_Rect dst_hp = from_right
                    ? SDL_Rect{x + (bar_w - cur_w), bar_y, cur_w, bar_h}
                    : SDL_Rect{x, bar_y, cur_w, bar_h};
                SDL_RenderCopy(ren, tex_obj, &src_hp, &dst_hp);
            }
        };

        draw_grad_bar(p1_x, p1.hp, p1.display_hp, true);
        draw_grad_bar(p2_x, p2.hp, p2.display_hp, false);

        // Original top metal HP frame + center FPS trapezoid (320x42 -> 640x84)
        SDL_Rect top_src{0, 0, 320, 42};
        SDL_Rect top_dst{0, 0, kLogicalW, 84};
        SDL_RenderCopy(ren, tex_obj, &top_src, &top_dst);

        // Round victory diamonds under HP bar
        SDL_Rect dia_empty{84, 148, 8, 12};
        SDL_Rect d1a{242, 46, 16, 24}, d1b{260, 46, 16, 24};
        SDL_Rect d2a{364, 46, 16, 24}, d2b{382, 46, 16, 24};
        SDL_RenderCopy(ren, tex_obj, &dia_empty, &d1a);
        SDL_RenderCopy(ren, tex_obj, &dia_empty, &d1b);
        SDL_RenderCopy(ren, tex_obj, &dia_empty, &d2a);
        SDL_RenderCopy(ren, tex_obj, &dia_empty, &d2b);

        // Original bottom Super/IC gauge metal frame (320x31 -> 640x62)
        SDL_Rect bot_src{0, 42, 320, 31};
        SDL_Rect bot_dst{0, kLogicalH - 62, kLogicalW, 62};
        SDL_RenderCopy(ren, tex_obj, &bot_src, &bot_dst);
    }
}

SDL_Texture* load_stage_bg(SDL_Renderer* ren, const std::string& data_root, int stage_idx) {
    char rel[64];
    std::snprintf(rel, sizeof(rel), "SYSTEM/BG/bg%02d.dat", stage_idx);
    std::string full = efz::resolve_path_ci(data_root, rel);
    efz::RawImage img;
    if (!efz::load_raw_dat(full, img, true, false)) return nullptr;
    return create_texture_from_raw(ren, img);
}

int find_roster_index_by_name(const std::vector<efz::CharacterEntry>& roster, const std::string& name) {
    std::string low = to_lower_str(name);
    for (size_t i = 0; i < roster.size(); ++i) {
        if (to_lower_str(roster[i].name) == low) return static_cast<int>(i);
    }
    return -1;
}

bool load_edit_palette_for_char(const std::string& data_root, const std::string& char_name,
                                int edit_idx, std::vector<efz::ColorRGBA>& out_pal) {
    out_pal.clear();
    if (char_name == "RANDOM") return false;
    char rel[128];
    std::snprintf(rel, sizeof(rel), "%s/%s%d.pal", char_name.c_str(), char_name.c_str(), edit_idx + 1);
    std::string full = efz::resolve_path_ci(data_root, rel);
    return efz::load_pal_file(full, out_pal);
}

SDL_Texture* load_colored_portrait(SDL_Renderer* ren, const std::string& data_root,
                                   const std::string& char_name, const ColorChoice& col) {
    if (char_name == "RANDOM") return nullptr;
    std::string rel = "SYSTEM/" + char_name + "/" + char_name + ".dat";
    std::string full = efz::resolve_path_ci(data_root, rel);
    const std::vector<efz::ColorRGBA>* cpal = (col.edit_mode && !col.custom_pal.empty())
        ? &col.custom_pal : nullptr;
    return load_ui_dat(ren, full, true, true, 0, 120, 140, true, col.slot, cpal);
}

InputState poll_pad_input(SDL_GameController* pad, bool prev_btns[4]) {
    InputState in;
    if (!pad) return in;
    Sint16 ax = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX);
    Sint16 ay = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY);
    in.left  = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_LEFT)  || ax < -12000;
    in.right = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || ax > 12000;
    in.down  = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_DOWN)  || ay > 12000;
    in.up    = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_UP)    || ay < -12000;

    bool cur[4] = {
        SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_Y) != 0,
        SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_X) != 0,
        SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_A) != 0,
        SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_B) != 0
    };
    in.btn_a = cur[0] && !prev_btns[0];
    in.btn_b = cur[1] && !prev_btns[1];
    in.btn_c = cur[2] && !prev_btns[2];
    in.btn_d = cur[3] && !prev_btns[3];
    for (int i = 0; i < 4; ++i) prev_btns[i] = cur[i];
    return in;
}

} // namespace

int main(int argc, char* argv[]) {
    std::srand(static_cast<unsigned>(std::time(nullptr)));

#ifdef __SWITCH__
    std::string data_root = "sdmc:/switch/efz";
#else
    std::string data_root = (argc > 1) ? argv[1] : ".";
#endif

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    bool audio_ok = (Mix_OpenAudio(22050, AUDIO_S16SYS, 2, 1024) == 0);

    SDL_Window* win = SDL_CreateWindow(
        "Eternal Fighter Zero - Switch Native Port v0.3.3",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        1280, 720,
#ifdef __SWITCH__
        SDL_WINDOW_FULLSCREEN
#else
        SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE
#endif
    );
    if (!win) {
        SDL_Quit();
        return 1;
    }

    SDL_Renderer* ren = SDL_CreateRenderer(
        win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) {
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
    }

    SDL_RenderSetLogicalSize(ren, kLogicalW, kLogicalH);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);

    SDL_GameController* pads[2] = {nullptr, nullptr};
    int pad_count = 0;
    for (int i = 0; i < SDL_NumJoysticks() && pad_count < 2; ++i) {
        if (SDL_IsGameController(i)) {
            pads[pad_count] = SDL_GameControllerOpen(i);
            if (pads[pad_count]) pad_count++;
        }
    }

    SoundBank sounds;
    if (audio_ok) sounds.load(data_root);

    SDL_Texture* tex_title_bg = load_ui_dat(
        ren, efz::resolve_path_ci(data_root, "SYSTEM/title.dat"), true, false);
    SDL_Texture* tex_title_ob = load_ui_dat(
        ren, efz::resolve_path_ci(data_root, "SYSTEM/title_ob.dat"), true, true, 255, 255, 255, false);
    SDL_Texture* tex_csel_bg = load_ui_dat(
        ren, efz::resolve_path_ci(data_root, "SYSTEM/chr_sel_bg.dat"), true, false);
    SDL_Texture* tex_csel_ob = load_ui_dat(
        ren, efz::resolve_path_ci(data_root, "SYSTEM/chr_sel_ob.dat"), true, true, 255, 0, 255, false);
    SDL_Texture* tex_stage_all = load_ui_dat(
        ren, efz::resolve_path_ci(data_root, "SYSTEM/stage/all.dat"), true, true, 254, 0, 255, false);
    SDL_Texture* tex_obj = load_ui_dat(
        ren, efz::resolve_path_ci(data_root, "SYSTEM/object.dat"), true, true, 0, 120, 140, true);
    AnnouncerSystem announcer;
    announcer.load(ren, data_root);
    SDL_Texture* tex_stage_preview = nullptr;

    auto load_stage_preview = [&](int idx) {
        if (tex_stage_preview) { SDL_DestroyTexture(tex_stage_preview); tex_stage_preview = nullptr; }
        char rel[64];
        std::snprintf(rel, sizeof(rel), "SYSTEM/stage/%02d.dat", idx);
        tex_stage_preview = load_ui_dat(
            ren, efz::resolve_path_ci(data_root, rel), true, true, 254, 0, 255, false);
    };

    std::vector<efz::CharacterEntry> roster = efz::scan_characters(data_root);

    int stage_idx = 0;
    SDL_Texture* bg_tex = load_stage_bg(ren, data_root, stage_idx);

    Fighter p1, p2;
    AppState state = tex_title_bg ? AppState::Title : AppState::Battle;
    GameMode mode = GameMode::Arcade;
    int title_cursor = 0;

    CharSelStep cs_step = CharSelStep::PickP1Char;
    int cs_p1_slot = 0;  // NAGAMORI
    int cs_p2_slot = 12; // misuzu
    int strip_scroll = 0;
    ColorChoice p1_col, p2_col;
    SDL_Texture* p1_portrait_tex = nullptr;
    SDL_Texture* p2_portrait_tex = nullptr;

    auto refresh_p1_portrait = [&]() {
        if (p1_portrait_tex) { SDL_DestroyTexture(p1_portrait_tex); p1_portrait_tex = nullptr; }
        if (p1_col.edit_mode) {
            load_edit_palette_for_char(data_root, kGridRoster[cs_p1_slot], p1_col.edit_idx, p1_col.custom_pal);
        }
        p1_portrait_tex = load_colored_portrait(ren, data_root, kGridRoster[cs_p1_slot], p1_col);
    };

    auto refresh_p2_portrait = [&]() {
        if (p2_portrait_tex) { SDL_DestroyTexture(p2_portrait_tex); p2_portrait_tex = nullptr; }
        if (p2_col.edit_mode) {
            load_edit_palette_for_char(data_root, kGridRoster[cs_p2_slot], p2_col.edit_idx, p2_col.custom_pal);
        }
        p2_portrait_tex = load_colored_portrait(ren, data_root, kGridRoster[cs_p2_slot], p2_col);
    };

    bool running = true;
    bool show_boxes = false;
    bool p2_ai = true;
    int hitstop = 0;
    int ko_timer = 0;

    bool prev_p1_btns[4] = {};
    bool prev_p2_btns[4] = {};
    bool prev_zl = false, prev_zr = false;
    bool prev_dir[4] = {};

    auto start_battle_from_slots = [&](int slot1, int slot2) {
        if (roster.empty()) return;

        // Show random official NOW LOADING illustration (SYSTEM/NL/nl000.dat .. nl174.dat)
        Uint32 load_start = SDL_GetTicks();
        {
            int nl_idx = std::rand() % 175;
            char nl_rel[64];
            std::snprintf(nl_rel, sizeof(nl_rel), "SYSTEM/NL/nl%03d.dat", nl_idx);
            SDL_Texture* nl_tex = load_ui_dat(
                ren, efz::resolve_path_ci(data_root, nl_rel), true, false);
            if (nl_tex) {
                SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
                SDL_RenderClear(ren);
                SDL_Rect dst{0, 0, kLogicalW, kLogicalH};
                SDL_RenderCopy(ren, nl_tex, nullptr, &dst);
                SDL_RenderPresent(ren);
                SDL_DestroyTexture(nl_tex);
            }
        }

        auto resolve_slot = [&](int slot) -> int {
            if (slot == 22 || std::string(kGridRoster[slot]) == "RANDOM") {
                return std::rand() % static_cast<int>(roster.size());
            }
            int idx = find_roster_index_by_name(roster, kGridRoster[slot]);
            return (idx >= 0) ? idx : 0;
        };

        if (bg_tex) { SDL_DestroyTexture(bg_tex); bg_tex = nullptr; }
        bg_tex = load_stage_bg(ren, data_root, stage_idx);

        int idx1 = resolve_slot(slot1);
        int idx2 = resolve_slot(slot2);
        p1.load_character(ren, roster[idx1], idx1, audio_ok, p1_col);
        p2.load_character(ren, roster[idx2], idx2, audio_ok, p2_col);
        p2.mirror_tint = (idx1 == idx2 && p1_col.slot == p2_col.slot && !p1_col.edit_mode && !p2_col.edit_mode);
        p1.reset_round(210.0f, true);
        p2.reset_round(430.0f, false);

        if (mode == GameMode::VsHuman) p2_ai = (pads[1] == nullptr);
        else if (mode == GameMode::Practice) p2_ai = false;
        else p2_ai = true;

        // Keep NOW LOADING illustration visible at least 850ms so players see it clearly
        Uint32 elapsed = SDL_GetTicks() - load_start;
        if (elapsed < 850) {
            SDL_Delay(850 - elapsed);
        }

        ko_timer = 0;
        hitstop = 0;
        announcer.start_round_intro();
        state = AppState::Battle;
    };

    if (state == AppState::Battle && !roster.empty()) {
        start_battle_from_slots(cs_p1_slot, cs_p2_slot);
    }

    while (running) {
        bool menu_up = false, menu_down = false, menu_left = false, menu_right = false;
        bool menu_confirm = false, menu_cancel = false, btn_plus = false;

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                running = false;
            } else if (ev.type == SDL_CONTROLLERDEVICEADDED) {
                if (!pads[0] && SDL_IsGameController(ev.cdevice.which)) {
                    pads[0] = SDL_GameControllerOpen(ev.cdevice.which);
                } else if (!pads[1] && SDL_IsGameController(ev.cdevice.which)) {
                    pads[1] = SDL_GameControllerOpen(ev.cdevice.which);
                }
            } else if (ev.type == SDL_CONTROLLERBUTTONDOWN) {
                switch (ev.cbutton.button) {
                    case SDL_CONTROLLER_BUTTON_START: btn_plus = true; break;
                    case SDL_CONTROLLER_BUTTON_A: menu_confirm = true; break;
                    case SDL_CONTROLLER_BUTTON_B: menu_cancel = true; break;
                    case SDL_CONTROLLER_BUTTON_BACK:
                        if (state == AppState::Battle) show_boxes = !show_boxes;
                        break;
                    case SDL_CONTROLLER_BUTTON_RIGHTSTICK:
                        if (state == AppState::Battle) p2_ai = !p2_ai;
                        break;
                    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:
                        stage_idx = (stage_idx + 22) % 23;
                        if (bg_tex) SDL_DestroyTexture(bg_tex);
                        bg_tex = load_stage_bg(ren, data_root, stage_idx);
                        break;
                    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:
                        stage_idx = (stage_idx + 1) % 23;
                        if (bg_tex) SDL_DestroyTexture(bg_tex);
                        bg_tex = load_stage_bg(ren, data_root, stage_idx);
                        break;
                    default: break;
                }
            } else if (ev.type == SDL_KEYDOWN && !ev.key.repeat) {
                switch (ev.key.keysym.sym) {
                    case SDLK_ESCAPE: btn_plus = true; break;
                    case SDLK_RETURN: case SDLK_SPACE: case SDLK_j: menu_confirm = true; break;
                    case SDLK_BACKSPACE: case SDLK_k: menu_cancel = true; break;
                    case SDLK_h: if (state == AppState::Battle) show_boxes = !show_boxes; break;
                    case SDLK_F2: if (state == AppState::Battle) p2_ai = !p2_ai; break;
                    case SDLK_q:
                        stage_idx = (stage_idx + 22) % 23;
                        if (bg_tex) SDL_DestroyTexture(bg_tex);
                        bg_tex = load_stage_bg(ren, data_root, stage_idx);
                        break;
                    case SDLK_e:
                        stage_idx = (stage_idx + 1) % 23;
                        if (bg_tex) SDL_DestroyTexture(bg_tex);
                        bg_tex = load_stage_bg(ren, data_root, stage_idx);
                        break;
                    default: break;
                }
            }
        }

        const Uint8* keys = SDL_GetKeyboardState(nullptr);
        bool cur_up    = keys[SDL_SCANCODE_UP]    || keys[SDL_SCANCODE_W];
        bool cur_down  = keys[SDL_SCANCODE_DOWN]  || keys[SDL_SCANCODE_S];
        bool cur_left  = keys[SDL_SCANCODE_LEFT]  || keys[SDL_SCANCODE_A];
        bool cur_right = keys[SDL_SCANCODE_RIGHT] || keys[SDL_SCANCODE_D];
        if (pads[0]) {
            Sint16 ax = SDL_GameControllerGetAxis(pads[0], SDL_CONTROLLER_AXIS_LEFTX);
            Sint16 ay = SDL_GameControllerGetAxis(pads[0], SDL_CONTROLLER_AXIS_LEFTY);
            cur_up    = cur_up    || SDL_GameControllerGetButton(pads[0], SDL_CONTROLLER_BUTTON_DPAD_UP)    || ay < -16000;
            cur_down  = cur_down  || SDL_GameControllerGetButton(pads[0], SDL_CONTROLLER_BUTTON_DPAD_DOWN)  || ay > 16000;
            cur_left  = cur_left  || SDL_GameControllerGetButton(pads[0], SDL_CONTROLLER_BUTTON_DPAD_LEFT)  || ax < -16000;
            cur_right = cur_right || SDL_GameControllerGetButton(pads[0], SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || ax > 16000;
        }
        menu_up    = cur_up    && !prev_dir[0];
        menu_down  = cur_down  && !prev_dir[1];
        menu_left  = cur_left  && !prev_dir[2];
        menu_right = cur_right && !prev_dir[3];
        prev_dir[0] = cur_up; prev_dir[1] = cur_down;
        prev_dir[2] = cur_left; prev_dir[3] = cur_right;

        // ---------------- STATE: TITLE SCREEN ----------------
        if (state == AppState::Title) {
            if (menu_up) {
                title_cursor = (title_cursor + 6) % 7;
                sounds.play(sounds.se_move);
            } else if (menu_down) {
                title_cursor = (title_cursor + 1) % 7;
                sounds.play(sounds.se_move);
            } else if (menu_confirm || btn_plus) {
                if (title_cursor == 6) {
                    running = false;
                } else if (title_cursor <= 3) {
                    sounds.play(sounds.se_confirm);
                    if (title_cursor == 0) mode = GameMode::Arcade;
                    else if (title_cursor == 1) mode = GameMode::VsCpu;
                    else if (title_cursor == 2) mode = GameMode::VsHuman;
                    else mode = GameMode::Practice;
                    cs_step = CharSelStep::PickP1Char;
                    p1_col = ColorChoice{};
                    p2_col = ColorChoice{};
                    if (p1_portrait_tex) { SDL_DestroyTexture(p1_portrait_tex); p1_portrait_tex = nullptr; }
                    if (p2_portrait_tex) { SDL_DestroyTexture(p2_portrait_tex); p2_portrait_tex = nullptr; }
                    state = AppState::CharSelect;
                } else {
                    sounds.play(sounds.se_cancel);
                }
            }

            SDL_SetRenderDrawColor(ren, 255, 255, 255, 255);
            SDL_RenderClear(ren);

            if (tex_title_bg) {
                SDL_Rect dst{0, 0, kLogicalW, kLogicalH};
                SDL_RenderCopy(ren, tex_title_bg, nullptr, &dst);
            }
            if (tex_title_ob) {
                for (int i = 0; i < 7; ++i) {
                    int row = (i == title_cursor) ? (i + 7) : i;
                    SDL_Rect src{0, row * 14, 120, 14};
                    SDL_Rect dst{372, 278 + i * 26, 240, 26};
                    SDL_RenderCopy(ren, tex_title_ob, &src, &dst);
                }
            }
            SDL_RenderPresent(ren);
            continue;
        }

        // ---------------- STATE: CHARACTER SELECT (AUTHENTIC EFZ FLOW) ----------------
        if (state == AppState::CharSelect) {
            strip_scroll = (strip_scroll + 2) % kLogicalH;

            if (cs_step == CharSelStep::PickP1Char || cs_step == CharSelStep::PickP2Char) {
                int* active_slot = (cs_step == CharSelStep::PickP1Char) ? &cs_p1_slot : &cs_p2_slot;
                int col = (*active_slot) % 3;
                int row = (*active_slot) / 3;

                if (menu_left)  { col = (col + 2) % 3; *active_slot = row * 3 + col; sounds.play(sounds.se_move); }
                if (menu_right) { col = (col + 1) % 3; *active_slot = row * 3 + col; sounds.play(sounds.se_move); }
                if (menu_up)    { row = (row + 7) % 8; *active_slot = row * 3 + col; sounds.play(sounds.se_move); }
                if (menu_down)  { row = (row + 1) % 8; *active_slot = row * 3 + col; sounds.play(sounds.se_move); }

                if (menu_cancel || btn_plus) {
                    sounds.play(sounds.se_cancel);
                    if (cs_step == CharSelStep::PickP2Char) {
                        cs_step = CharSelStep::PickP1Color;
                    } else {
                        state = AppState::Title;
                    }
                } else if (menu_confirm) {
                    sounds.play(sounds.se_confirm);
                    if (cs_step == CharSelStep::PickP1Char) {
                        if (cs_p1_slot == 22) {
                            p1_col = ColorChoice{};
                            if (mode == GameMode::Arcade) {
                                cs_p2_slot = 22;
                                p2_col = ColorChoice{};
                                stage_idx = std::rand() % 23;
                                start_battle_from_slots(cs_p1_slot, cs_p2_slot);
                            } else {
                                cs_step = CharSelStep::PickP2Char;
                            }
                        } else {
                            p1_col = ColorChoice{};
                            refresh_p1_portrait();
                            cs_step = CharSelStep::PickP1Color;
                        }
                    } else {
                        if (cs_p2_slot == 22) {
                            p2_col = ColorChoice{};
                            load_stage_preview(stage_idx);
                            state = AppState::StageSelect;
                        } else {
                            p2_col = ColorChoice{};
                            refresh_p2_portrait();
                            cs_step = CharSelStep::PickP2Color;
                        }
                    }
                }
            } else {
                bool is_p1 = (cs_step == CharSelStep::PickP1Color);
                ColorChoice& cc = is_p1 ? p1_col : p2_col;
                auto refresh_fn = [&]() {
                    if (is_p1) refresh_p1_portrait();
                    else refresh_p2_portrait();
                };

                if (menu_left) {
                    if (cc.edit_mode) cc.edit_idx = (cc.edit_idx + 5) % 6;
                    else cc.slot = (cc.slot + 5) % 6;
                    refresh_fn();
                    sounds.play(sounds.se_move);
                } else if (menu_right) {
                    if (cc.edit_mode) cc.edit_idx = (cc.edit_idx + 1) % 6;
                    else cc.slot = (cc.slot + 1) % 6;
                    refresh_fn();
                    sounds.play(sounds.se_move);
                } else if (menu_down && !cc.edit_mode) {
                    cc.edit_mode = true;
                    cc.edit_idx = 0;
                    refresh_fn();
                    sounds.play(sounds.se_move);
                } else if (menu_up && cc.edit_mode) {
                    cc.edit_mode = false;
                    refresh_fn();
                    sounds.play(sounds.se_move);
                } else if (menu_cancel || btn_plus) {
                    sounds.play(sounds.se_cancel);
                    if (is_p1) {
                        if (p1_portrait_tex) { SDL_DestroyTexture(p1_portrait_tex); p1_portrait_tex = nullptr; }
                        cs_step = CharSelStep::PickP1Char;
                    } else {
                        if (p2_portrait_tex) { SDL_DestroyTexture(p2_portrait_tex); p2_portrait_tex = nullptr; }
                        cs_step = CharSelStep::PickP2Char;
                    }
                } else if (menu_confirm) {
                    sounds.play(sounds.se_confirm);
                    if (is_p1) {
                        if (mode == GameMode::Arcade) {
                            cs_p2_slot = 22;
                            p2_col = ColorChoice{};
                            stage_idx = std::rand() % 23;
                            start_battle_from_slots(cs_p1_slot, cs_p2_slot);
                        } else {
                            cs_step = CharSelStep::PickP2Char;
                        }
                    } else {
                        load_stage_preview(stage_idx);
                        state = AppState::StageSelect;
                    }
                }
            }

            // ---- Render Character Select ----
            SDL_SetRenderDrawColor(ren, 12, 24, 60, 255);
            SDL_RenderClear(ren);

            if (tex_csel_bg) {
                SDL_Rect src{0, 240, 320, 240};
                SDL_Rect dst{0, 0, kLogicalW, kLogicalH};
                SDL_RenderCopy(ren, tex_csel_bg, &src, &dst);
            }

            // 1P Portrait (left side): exact 1:1 PC 2x scale (640x480), flipped to face center
            bool show_p1_portrait = (cs_step != CharSelStep::PickP1Char) && p1_portrait_tex;
            if (show_p1_portrait) {
                SDL_Rect dst{-256, 0, 640, 480};
                SDL_RenderCopyEx(ren, p1_portrait_tex, nullptr, &dst, 0.0, nullptr, SDL_FLIP_HORIZONTAL);
            }

            // 2P Portrait (right side): exact 1:1 PC 2x scale (640x480), unflipped to face center
            bool show_p2_portrait = (cs_step == CharSelStep::PickP2Color) && p2_portrait_tex;
            if (show_p2_portrait) {
                SDL_Rect dst{256, 0, 640, 480};
                SDL_RenderCopy(ren, p2_portrait_tex, nullptr, &dst);
            }

            if (tex_csel_ob) {
                // Scrolling Red "SELECT YOUR CHARACTER" strip on far left (top-to-bottom like PC!)
                if (cs_step == CharSelStep::PickP1Char) {
                    SDL_Rect strip_src{135, 128, 18, 240};
                    SDL_Rect d1{0, strip_scroll, 36, kLogicalH};
                    SDL_Rect d2{0, strip_scroll - kLogicalH, 36, kLogicalH};
                    SDL_RenderCopy(ren, tex_csel_ob, &strip_src, &d1);
                    SDL_RenderCopy(ren, tex_csel_ob, &strip_src, &d2);
                }
                // Scrolling Blue "SELECT YOUR CHARACTER" strip on far right (bottom-to-top)
                // Shown immediately in VS CPU / VS HUMAN / PRACTICE until 2P confirms character
                if (mode != GameMode::Arcade && cs_step != CharSelStep::PickP2Color) {
                    SDL_Rect strip_src{167, 128, 18, 240};
                    int s2 = (kLogicalH - strip_scroll) % kLogicalH;
                    SDL_Rect d1{kLogicalW - 36, s2, 36, kLogicalH};
                    SDL_Rect d2{kLogicalW - 36, s2 - kLogicalH, 36, kLogicalH};
                    SDL_RenderCopy(ren, tex_csel_ob, &strip_src, &d1);
                    SDL_RenderCopy(ren, tex_csel_ob, &strip_src, &d2);
                }

                // Center 3x8 Official Portrait Icon Grid (1:1 PC placement)
                constexpr int grid_x = 192;
                constexpr int grid_y = 18;
                SDL_Rect grid_src{0, 10, 128, 208};
                SDL_Rect grid_dst{grid_x, grid_y, 256, 416};
                SDL_RenderCopy(ren, tex_csel_ob, &grid_src, &grid_dst);

                // Exact cursor crops (strictly < x=192 so zero white wing tip bleeds into sky!)
                auto draw_cursor_1p = [&](int slot) {
                    int c = slot % 3;
                    int r = slot / 3;
                    int row_shift = (r % 2 == 0) ? 12 : 0;
                    SDL_Rect csrc{129, 0, 49, 26};
                    SDL_Rect cdst{grid_x + row_shift + c * 80 - 14, grid_y + r * 52 - 1, 98, 52};
                    SDL_RenderCopy(ren, tex_csel_ob, &csrc, &cdst);
                };
                auto draw_cursor_2p = [&](int slot) {
                    int c = slot % 3;
                    int r = slot / 3;
                    int row_shift = (r % 2 == 0) ? 12 : 0;
                    SDL_Rect csrc{138, 32, 52, 26};
                    SDL_Rect cdst{grid_x + row_shift + c * 80 + 4, grid_y + r * 52 - 1, 104, 52};
                    SDL_RenderCopy(ren, tex_csel_ob, &csrc, &cdst);
                };
                auto draw_cursor_both = [&](int slot) {
                    int c = slot % 3;
                    int r = slot / 3;
                    int row_shift = (r % 2 == 0) ? 12 : 0;
                    SDL_Rect csrc{129, 62, 61, 26};
                    SDL_Rect cdst{grid_x + row_shift + c * 80 - 14, grid_y + r * 52 - 1, 122, 52};
                    SDL_RenderCopy(ren, tex_csel_ob, &csrc, &cdst);
                };

                bool show_p2_cur = (cs_step == CharSelStep::PickP2Char || cs_step == CharSelStep::PickP2Color);
                if (show_p2_cur && cs_p1_slot == cs_p2_slot) {
                    draw_cursor_both(cs_p1_slot);
                } else {
                    draw_cursor_1p(cs_p1_slot);
                    if (show_p2_cur) draw_cursor_2p(cs_p2_slot);
                }

                // 1P Wing Base + Japanese Nameplate + EDIT COLOR badge
                if (cs_step != CharSelStep::PickP1Char) {
                    SDL_Rect wsrc{192, 0, 128, 110};
                    SDL_Rect wdst{0, 276, 256, 204};
                    SDL_RenderCopy(ren, tex_csel_ob, &wsrc, &wdst);

                    int p1_plate = kNameplateRow[cs_p1_slot];
                    if (p1_plate >= 0) {
                        SDL_Rect nsrc{0, 256 + p1_plate * 32, 122, 32};
                        SDL_Rect ndst{0, 412, 244, 64};
                        SDL_RenderCopy(ren, tex_csel_ob, &nsrc, &ndst);
                    }
                    if (p1_col.edit_mode) {
                        SDL_Rect esrc{0, 215, 126, 40};
                        SDL_Rect edst{0, 16, 232, 64};
                        SDL_RenderCopy(ren, tex_csel_ob, &esrc, &edst);
                    }
                }

                // 2P Wing Base + Japanese Nameplate + EDIT COLOR badge
                if (cs_step == CharSelStep::PickP2Color) {
                    SDL_Rect wsrc{192, 124, 128, 110};
                    SDL_Rect wdst{kLogicalW - 256, 276, 256, 204};
                    SDL_RenderCopy(ren, tex_csel_ob, &wsrc, &wdst);

                    int p2_plate = kNameplateRow[cs_p2_slot];
                    if (p2_plate >= 0) {
                        SDL_Rect nsrc{198, 256 + p2_plate * 32, 122, 32};
                        SDL_Rect ndst{kLogicalW - 244, 412, 244, 64};
                        SDL_RenderCopy(ren, tex_csel_ob, &nsrc, &ndst);
                    }
                    if (p2_col.edit_mode) {
                        SDL_Rect esrc{0, 215, 126, 40};
                        SDL_Rect edst{kLogicalW - 232, 16, 232, 64};
                        SDL_RenderCopy(ren, tex_csel_ob, &esrc, &edst);
                    }
                }
            }

            SDL_RenderPresent(ren);
            continue;
        }

        // ---------------- STATE: STAGE SELECT (VS CPU / VS HUMAN / PRACTICE) ----------------
        if (state == AppState::StageSelect) {
            if (menu_up || menu_left) {
                stage_idx = (stage_idx + 22) % 23;
                load_stage_preview(stage_idx);
                sounds.play(sounds.se_move);
            } else if (menu_down || menu_right) {
                stage_idx = (stage_idx + 1) % 23;
                load_stage_preview(stage_idx);
                sounds.play(sounds.se_move);
            } else if (menu_cancel || btn_plus) {
                sounds.play(sounds.se_cancel);
                state = AppState::CharSelect;
                continue;
            } else if (menu_confirm) {
                sounds.play(sounds.se_confirm);
                start_battle_from_slots(cs_p1_slot, cs_p2_slot);
                continue;
            }

            SDL_SetRenderDrawColor(ren, 12, 24, 60, 255);
            SDL_RenderClear(ren);

            // Static sunflower background
            if (tex_csel_bg) {
                SDL_Rect src{0, 240, 320, 240};
                SDL_Rect dst{0, 0, kLogicalW, kLogicalH};
                SDL_RenderCopy(ren, tex_csel_bg, &src, &dst);
            }

            // Left slanted stage preview (196x222 scaled 2x -> 392x444)
            if (tex_stage_preview) {
                SDL_Rect dst{0, 0, 392, 444};
                SDL_RenderCopy(ren, tex_stage_preview, nullptr, &dst);
            }

            // Right slanted list of 7 Japanese stage name bars (centered on selected stage)
            if (tex_stage_all) {
                for (int d = -3; d <= 3; ++d) {
                    int idx = (stage_idx + d + 23) % 23;
                    int src_x = (d == 0) ? 160 : 0; // Right half = selected bright, left = unselected
                    SDL_Rect ssrc{src_x, idx * 32, 160, 32};
                    int row_i = d + 3; // 0..6
                    SDL_Rect sdst{364 - row_i * 14, 18 + row_i * 64, 300, 56};
                    SDL_RenderCopy(ren, tex_stage_all, &ssrc, &sdst);
                }
            }

            SDL_RenderPresent(ren);
            continue;
        }

        // ---------------- STATE: BATTLE ----------------
        if (btn_plus) {
            sounds.play(sounds.se_cancel);
            cs_step = CharSelStep::PickP1Char;
            if (p1_portrait_tex) { SDL_DestroyTexture(p1_portrait_tex); p1_portrait_tex = nullptr; }
            if (p2_portrait_tex) { SDL_DestroyTexture(p2_portrait_tex); p2_portrait_tex = nullptr; }
            state = AppState::CharSelect;
            continue;
        }

        bool cur_zl = pads[0] && SDL_GameControllerGetAxis(pads[0], SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 16000;
        bool cur_zr = pads[0] && SDL_GameControllerGetAxis(pads[0], SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 16000;
        if (!roster.empty()) {
            if (cur_zl && !prev_zl) {
                int next1 = (p1.char_index + 1) % static_cast<int>(roster.size());
                ColorChoice def_c;
                p1.load_character(ren, roster[next1], next1, audio_ok, def_c);
                p1.reset_round(210.0f, true);
                p2.mirror_tint = (p1.char_index == p2.char_index);
            }
            if (cur_zr && !prev_zr) {
                int next2 = (p2.char_index + 1) % static_cast<int>(roster.size());
                ColorChoice def_c;
                p2.load_character(ren, roster[next2], next2, audio_ok, def_c);
                p2.reset_round(430.0f, false);
                p2.mirror_tint = (p1.char_index == p2.char_index);
            }
        }
        prev_zl = cur_zl;
        prev_zr = cur_zr;

        InputState in1 = poll_pad_input(pads[0], prev_p1_btns);
        in1.left  = in1.left  || keys[SDL_SCANCODE_A] || keys[SDL_SCANCODE_LEFT];
        in1.right = in1.right || keys[SDL_SCANCODE_D] || keys[SDL_SCANCODE_RIGHT];
        in1.down  = in1.down  || keys[SDL_SCANCODE_S] || keys[SDL_SCANCODE_DOWN];
        in1.up    = in1.up    || keys[SDL_SCANCODE_W] || keys[SDL_SCANCODE_UP];

        InputState in2 = p2_ai ? compute_ai_input(p2, p1) : poll_pad_input(pads[1], prev_p2_btns);

        bool infinite_hp = (mode == GameMode::Practice);
        bool round_over = (!infinite_hp) && (p1.hp <= 0 || p2.hp <= 0);
        if (round_over) {
            if (ko_timer == 0) announcer.start_ko();
            ko_timer++;
            if (ko_timer > 120) {
                ko_timer = 0;
                p1.reset_round(210.0f, true);
                p2.reset_round(430.0f, false);
                announcer.start_round_intro();
            }
        }

        announcer.update();
        bool intro_lock = announcer.locks_combat();
        if (intro_lock) {
            in1 = InputState{};
            in2 = InputState{};
        }

        if (hitstop > 0) {
            hitstop--;
        } else {
            p1.update(in1, p2.x, round_over || intro_lock);
            p2.update(in2, p1.x, round_over || intro_lock);
            resolve_pushboxes(p1, p2);
            if (!round_over && !intro_lock) {
                check_attack_hit(p1, p2, in2, sounds, hitstop, infinite_hp);
                check_attack_hit(p2, p1, in1, sounds, hitstop, infinite_hp);
            }
        }

        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);

        if (bg_tex) {
            SDL_Rect bg_dst{0, 0, kLogicalW, kLogicalH};
            SDL_RenderCopy(ren, bg_tex, nullptr, &bg_dst);
        }

        p1.render(ren, show_boxes);
        p2.render(ren, show_boxes);
        draw_hud(ren, tex_obj, p1, p2, p2_ai, ko_timer);
        announcer.render(ren);
        SDL_RenderPresent(ren);
    }

    if (p1_portrait_tex) SDL_DestroyTexture(p1_portrait_tex);
    if (p2_portrait_tex) SDL_DestroyTexture(p2_portrait_tex);
    if (tex_title_bg) SDL_DestroyTexture(tex_title_bg);
    if (tex_title_ob) SDL_DestroyTexture(tex_title_ob);
    if (tex_csel_bg) SDL_DestroyTexture(tex_csel_bg);
    if (tex_csel_ob) SDL_DestroyTexture(tex_csel_ob);
    if (tex_stage_all) SDL_DestroyTexture(tex_stage_all);
    if (tex_stage_preview) SDL_DestroyTexture(tex_stage_preview);
    if (tex_obj) SDL_DestroyTexture(tex_obj);
    announcer.destroy();
    sounds.destroy();
    p1.destroy();
    p2.destroy();
    if (bg_tex) SDL_DestroyTexture(bg_tex);
    if (pads[0]) SDL_GameControllerClose(pads[0]);
    if (pads[1]) SDL_GameControllerClose(pads[1]);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    if (audio_ok) Mix_CloseAudio();
    SDL_Quit();
    return 0;
}
