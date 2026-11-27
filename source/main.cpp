#include "efz_assets.hpp"

#include <SDL2/SDL.h>
#include <SDL2/SDL_mixer.h>

#ifdef __SWITCH__
#include <switch.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

constexpr int kLogicalW = 640;
constexpr int kLogicalH = 480;
constexpr int kGroundY = 432;
constexpr int kScale = 2;
constexpr int kMaxHP = 1000;

struct InputState {
    bool left = false;
    bool right = false;
    bool down = false;
    bool up = false;
    bool btn_a = false; // Light (Y / J)
    bool btn_b = false; // Medium (X / K)
    bool btn_c = false; // Heavy (A / L)
    bool btn_d = false; // Special (B / U)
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
    }

    void destroy() {
        if (bgm) Mix_FreeMusic(bgm);
        if (se_hit_light) Mix_FreeChunk(se_hit_light);
        if (se_hit_heavy) Mix_FreeChunk(se_hit_heavy);
        if (se_guard) Mix_FreeChunk(se_guard);
        if (se_ko) Mix_FreeChunk(se_ko);
        bgm = nullptr;
        se_hit_light = se_hit_heavy = se_guard = se_ko = nullptr;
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

    // Simple AI state
    int ai_timer = 0;
    int ai_action = 0;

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

    bool load_character(SDL_Renderer* ren, const efz::CharacterEntry& entry, int idx, bool audio_ok) {
        destroy();
        char_name = entry.name;
        char_index = idx;
        pack.sprites.clear();
        pat.patterns.clear();

        if (!efz::load_sprite_dat(entry.dat_path, pack)) return false;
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
        set_pattern_by_id(0, false);
    }

    int32_t find_pattern_index(int32_t id) const {
        for (size_t i = 0; i < pat.patterns.size(); ++i) {
            if (pat.patterns[i].id == id) return static_cast<int32_t>(i);
        }
        return -1;
    }

    // Fallback to first pattern with hitboxes if a standard ID is absent in a character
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

    void take_hit(int dmg, bool guarded, float attacker_x, const SoundBank& sounds) {
        int final_dmg = guarded ? std::max(5, dmg / 5) : std::max(25, dmg * 2);
        hp = std::max(0, hp - final_dmg);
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
            if (sounds.se_ko) Mix_PlayChannel(-1, sounds.se_ko, 0);
        } else if (guarded) {
            stun_frames = 12;
            set_pattern_by_id(68, true);
            if (sounds.se_guard) Mix_PlayChannel(-1, sounds.se_guard, 0);
        } else {
            stun_frames = 18;
            set_pattern_by_id(50, true);
            Mix_Chunk* se = (dmg >= 40 && sounds.se_hit_heavy) ? sounds.se_hit_heavy : sounds.se_hit_light;
            if (se) Mix_PlayChannel(-1, se, 0);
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
            // Auto face opponent when grounded and free
            if (grounded) {
                facing_right = (opponent_x >= x);
            }

            // Trigger attacks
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

        // Advance animation frame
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
        const efz::PatFrame* f = current_frame();
        if (!f) return;
        if (f->image_index < 0 || static_cast<size_t>(f->image_index) >= textures.size()) return;
        SDL_Texture* tex = textures[static_cast<size_t>(f->image_index)];
        if (!tex) return;

        int draw_x, draw_y, tex_w, tex_h;
        get_draw_origin(draw_x, draw_y, tex_w, tex_h);

        // Apply flash or mirror tint
        if (flash_frames > 0) {
            if (flash_guard) {
                SDL_SetTextureColorMod(tex, 130, 190, 255);
            } else {
                SDL_SetTextureColorMod(tex, 255, 110, 110);
            }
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
            ai.ai_action = (r < 75) ? 1 : 0; // approach
        } else if (adist < 95.0f) {
            if (r < 35) ai.ai_action = 3;      // light attack
            else if (r < 60) ai.ai_action = 4; // medium/heavy
            else if (r < 80) ai.ai_action = 2; // back off / guard
            else ai.ai_action = 5;             // crouch sweep
        } else {
            if (r < 40) ai.ai_action = 1;
            else if (r < 70) ai.ai_action = 4;
            else ai.ai_action = 2;
        }
    }
    ai.ai_timer--;

    // Reactively guard if opponent is attacking nearby
    if (target.action_locked && adist < 140.0f && (ai.ai_timer % 3 != 0)) {
        if (dist > 0) in.left = true;
        else in.right = true;
        return in;
    }

    switch (ai.ai_action) {
        case 1: // walk toward
            if (dist > 0) in.right = true;
            else in.left = true;
            break;
        case 2: // walk away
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
                      const SoundBank& sounds, int& hitstop) {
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
                def.take_hit(af->damage, guarded, atk.x, sounds);
                hitstop = guarded ? 3 : 5;
                return true;
            }
        }
    }
    return false;
}

void draw_hud(SDL_Renderer* ren, const Fighter& p1, const Fighter& p2, bool p2_ai, int ko_timer) {
    // Top bar backing
    constexpr int bar_w = 250;
    constexpr int bar_h = 18;
    constexpr int bar_y = 22;
    constexpr int p1_x = 34;
    constexpr int p2_x = kLogicalW - 34 - bar_w;

    auto draw_hp_bar = [&](int x, int hp, float disp_hp, bool fill_from_right) {
        SDL_Rect border{x - 2, bar_y - 2, bar_w + 4, bar_h + 4};
        SDL_SetRenderDrawColor(ren, 235, 240, 255, 220);
        SDL_RenderFillRect(ren, &border);

        SDL_Rect bg{x, bar_y, bar_w, bar_h};
        SDL_SetRenderDrawColor(ren, 35, 18, 25, 230);
        SDL_RenderFillRect(ren, &bg);

        int red_w = static_cast<int>((disp_hp / static_cast<float>(kMaxHP)) * bar_w);
        int cur_w = static_cast<int>((static_cast<float>(hp) / static_cast<float>(kMaxHP)) * bar_w);

        SDL_Rect red_rc = fill_from_right
            ? SDL_Rect{x + (bar_w - red_w), bar_y, red_w, bar_h}
            : SDL_Rect{x, bar_y, red_w, bar_h};
        SDL_SetRenderDrawColor(ren, 220, 50, 50, 240);
        SDL_RenderFillRect(ren, &red_rc);

        SDL_Rect hp_rc = fill_from_right
            ? SDL_Rect{x + (bar_w - cur_w), bar_y, cur_w, bar_h}
            : SDL_Rect{x, bar_y, cur_w, bar_h};
        SDL_SetRenderDrawColor(ren, 250, 215, 45, 255);
        SDL_RenderFillRect(ren, &hp_rc);
    };

    draw_hp_bar(p1_x, p1.hp, p1.display_hp, true);
    draw_hp_bar(p2_x, p2.hp, p2.display_hp, false);

    // Center emblem box (blue = AI, green = 2P human)
    SDL_Rect mid{kLogicalW / 2 - 18, bar_y - 4, 36, bar_h + 8};
    SDL_SetRenderDrawColor(ren, 240, 245, 255, 230);
    SDL_RenderFillRect(ren, &mid);
    SDL_Rect mid_in{kLogicalW / 2 - 15, bar_y - 1, 30, bar_h + 2};
    if (p2_ai) SDL_SetRenderDrawColor(ren, 40, 110, 220, 255);
    else SDL_SetRenderDrawColor(ren, 45, 185, 95, 255);
    SDL_RenderFillRect(ren, &mid_in);

    // Subtle KO flash banner
    if (ko_timer > 0) {
        SDL_Rect banner{0, kLogicalH / 2 - 26, kLogicalW, 52};
        SDL_SetRenderDrawColor(ren, 200, 30, 40, 140);
        SDL_RenderFillRect(ren, &banner);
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
        "Eternal Fighter Zero - Switch Native Port v0.2",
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

    int stage_idx = 0;
    SDL_Texture* bg_tex = load_stage_bg(ren, data_root, stage_idx);

    std::vector<efz::CharacterEntry> roster = efz::scan_characters(data_root);
    Fighter p1, p2;

    if (!roster.empty()) {
        int idx1 = 0;
        int idx2 = (roster.size() > 1) ? 1 : 0;
        p1.load_character(ren, roster[idx1], idx1, audio_ok);
        p2.load_character(ren, roster[idx2], idx2, audio_ok);
        p2.mirror_tint = (idx1 == idx2);
    }

    p1.reset_round(210.0f, true);
    p2.reset_round(430.0f, false);

    bool running = true;
    bool show_boxes = false; // Clean view by default; press Minus (-) to toggle
    bool p2_ai = (pads[1] == nullptr);
    int hitstop = 0;
    int ko_timer = 0;

    bool prev_p1_btns[4] = {};
    bool prev_p2_btns[4] = {};
    bool prev_zl = false, prev_zr = false;

    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                running = false;
            } else if (ev.type == SDL_CONTROLLERDEVICEADDED) {
                if (!pads[0] && SDL_IsGameController(ev.cdevice.which)) {
                    pads[0] = SDL_GameControllerOpen(ev.cdevice.which);
                } else if (!pads[1] && SDL_IsGameController(ev.cdevice.which)) {
                    pads[1] = SDL_GameControllerOpen(ev.cdevice.which);
                    p2_ai = false;
                }
            } else if (ev.type == SDL_CONTROLLERBUTTONDOWN) {
                switch (ev.cbutton.button) {
                    case SDL_CONTROLLER_BUTTON_START: // Plus (+)
                        running = false;
                        break;
                    case SDL_CONTROLLER_BUTTON_BACK: // Minus (-)
                        show_boxes = !show_boxes;
                        break;
                    case SDL_CONTROLLER_BUTTON_RIGHTSTICK: // R3: Toggle 2P AI
                        p2_ai = !p2_ai;
                        break;
                    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: // L: Prev Stage
                        stage_idx = (stage_idx + 22) % 23;
                        if (bg_tex) SDL_DestroyTexture(bg_tex);
                        bg_tex = load_stage_bg(ren, data_root, stage_idx);
                        break;
                    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: // R: Next Stage
                        stage_idx = (stage_idx + 1) % 23;
                        if (bg_tex) SDL_DestroyTexture(bg_tex);
                        bg_tex = load_stage_bg(ren, data_root, stage_idx);
                        break;
                    default:
                        break;
                }
            } else if (ev.type == SDL_KEYDOWN && !ev.key.repeat) {
                switch (ev.key.keysym.sym) {
                    case SDLK_ESCAPE: running = false; break;
                    case SDLK_h: show_boxes = !show_boxes; break;
                    case SDLK_F2: p2_ai = !p2_ai; break;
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

        // ZL / ZR switches 1P / 2P character from scanned roster
        bool cur_zl = pads[0] && SDL_GameControllerGetAxis(pads[0], SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 16000;
        bool cur_zr = pads[0] && SDL_GameControllerGetAxis(pads[0], SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 16000;
        if (!roster.empty()) {
            if (cur_zl && !prev_zl) {
                int next1 = (p1.char_index + 1) % static_cast<int>(roster.size());
                p1.load_character(ren, roster[next1], next1, audio_ok);
                p1.reset_round(210.0f, true);
                p2.mirror_tint = (p1.char_index == p2.char_index);
            }
            if (cur_zr && !prev_zr) {
                int next2 = (p2.char_index + 1) % static_cast<int>(roster.size());
                p2.load_character(ren, roster[next2], next2, audio_ok);
                p2.reset_round(430.0f, false);
                p2.mirror_tint = (p1.char_index == p2.char_index);
            }
        }
        prev_zl = cur_zl;
        prev_zr = cur_zr;

        // Poll 1P input (Gamepad 0 + Keyboard)
        InputState in1 = poll_pad_input(pads[0], prev_p1_btns);
        const Uint8* keys = SDL_GetKeyboardState(nullptr);
        in1.left  = in1.left  || keys[SDL_SCANCODE_A] || keys[SDL_SCANCODE_LEFT];
        in1.right = in1.right || keys[SDL_SCANCODE_D] || keys[SDL_SCANCODE_RIGHT];
        in1.down  = in1.down  || keys[SDL_SCANCODE_S] || keys[SDL_SCANCODE_DOWN];
        in1.up    = in1.up    || keys[SDL_SCANCODE_W] || keys[SDL_SCANCODE_UP];

        // Poll 2P input (AI or Gamepad 1)
        InputState in2 = p2_ai ? compute_ai_input(p2, p1) : poll_pad_input(pads[1], prev_p2_btns);

        bool round_over = (p1.hp <= 0 || p2.hp <= 0);
        if (round_over) {
            ko_timer++;
            if (ko_timer > 120) {
                ko_timer = 0;
                p1.reset_round(210.0f, true);
                p2.reset_round(430.0f, false);
            }
        }

        if (hitstop > 0) {
            hitstop--;
        } else {
            p1.update(in1, p2.x, round_over);
            p2.update(in2, p1.x, round_over);
            resolve_pushboxes(p1, p2);
            if (!round_over) {
                check_attack_hit(p1, p2, in2, sounds, hitstop);
                check_attack_hit(p2, p1, in1, sounds, hitstop);
            }
        }

        // Render frame
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);

        if (bg_tex) {
            SDL_Rect bg_dst{0, 0, kLogicalW, kLogicalH};
            SDL_RenderCopy(ren, bg_tex, nullptr, &bg_dst);
        }

        p1.render(ren, show_boxes);
        p2.render(ren, show_boxes);
        draw_hud(ren, p1, p2, p2_ai, ko_timer);
        SDL_RenderPresent(ren);
    }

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
