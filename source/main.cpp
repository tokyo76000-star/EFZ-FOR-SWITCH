#include "efz_assets.hpp"
#include "efz_chardata.hpp"
#include "efz_exemoves.hpp"
#include "efz_exedata.hpp"
#include "efz_exephysics.hpp"
#include "efz_extmoves.hpp"
#include "efz_subchildren.hpp"
#include "efz_save.hpp"
#include "efz_missing_skills.hpp"

#include <SDL2/SDL.h>
#include <SDL2/SDL_mixer.h>

#ifdef __SWITCH__
#include <switch.h>
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <fstream>
#include <cstdlib>
#include <ctime>
#include <string>
#include <vector>

namespace {

constexpr int kLogicalW = 640;
constexpr int kLogicalH = 480;
constexpr int kGroundY = 420;
constexpr float kStageWorldW = 1280.0f;
constexpr float kStageMargin = 72.0f;
constexpr int kScale = 2;
constexpr int kMaxHP = 1000;

enum class AppState {
    Title,
    Config,
    Gallery,
    Records,
    Replay,
    CharSelect,
    StageSelect,
    Battle,
    Result,
    StaffRoll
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

// Per-character Character Select portrait horizontal offset (1P = -off, 2P = +off)
// Tuned individually for wide/off-center portraits (Misuzu=-236, Mishio=-132, Kano/NayukiB=-224)
constexpr int kPortraitOffset[24] = {
    192, 192, 192,
    192, 192, 192,
    192, 192, 192,
    192, 192, 192,
    236, 224, 192,
    192, 192, 192,
    224, 132, 192,
    192, 192, 192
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
    bool btn_a = false;    // Light (Y)
    bool btn_b = false;    // Medium (X)
    bool btn_c = false;    // Heavy (A)
    bool btn_d = false;    // Special / Extra (B)
    bool btn_dash = false; // Dash shortcut (L)
    bool btn_sp = false;   // Special/Super shortcut (R)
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
    SDL_SetTextureBlendMode(tex, img.additive_hint ? SDL_BLENDMODE_ADD : SDL_BLENDMODE_BLEND);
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
    std::string root;
    Mix_Music* bgm = nullptr;
    int current_bgm_id = -1;
    int bgm_vol = 80; // 0..100
    int se_vol  = 90; // 0..100

    // 100% EFZ.exe-verified SE IDs:
    // 0x406860 callers: 06=Confirm, 07=Cancel, 08=Move
    // 0x768b91: Guard=03.WAV | 0x7686e0: Burst/Super=10.WAV | 0x7653ed: DOWN/KO=29.WAV
    // +0x2c9: 09=Swing(333), 00/01/02/20/21=Hits, 04=Jump, 05=KO impact, 33/37=Special/Super
    Mix_Chunk* se_hit_light = nullptr;  // 00.WAV
    Mix_Chunk* se_hit_med = nullptr;    // 01.WAV
    Mix_Chunk* se_hit_heavy = nullptr;  // 02.WAV (fallback 21.WAV)
    Mix_Chunk* se_guard = nullptr;      // 03.WAV (verified @ 0x768b91!)
    Mix_Chunk* se_dash = nullptr;       // 04.WAV
    Mix_Chunk* se_jump = nullptr;       // 04.WAV
    Mix_Chunk* se_ko = nullptr;         // 05.WAV
    Mix_Chunk* se_confirm = nullptr;    // 06.WAV (verified @ 0x754759!)
    Mix_Chunk* se_cancel = nullptr;     // 07.WAV
    Mix_Chunk* se_move = nullptr;       // 08.WAV (verified @ 0x754029!)
    Mix_Chunk* se_swing = nullptr;      // 09.WAV (333 refs)
    Mix_Chunk* se_burst = nullptr;      // 10.WAV (verified @ 0x7686e0!)
    Mix_Chunk* se_ready = nullptr;      // 23.WAV (verified @ 0x402cf5 'GET READY?'!)
    Mix_Chunk* se_attack = nullptr;     // 24.WAV (verified @ 0x403019 'ATTACK!!'!)
    Mix_Chunk* se_down = nullptr;       // 29.WAV (verified @ 0x7653ed 'DOWN'!)
    Mix_Chunk* se_special = nullptr;    // 33.WAV (104 refs)
    Mix_Chunk* se_super = nullptr;      // 37.WAV (102 refs)

    Mix_Chunk* load_se_id(int id) const {
        char rel[64];
        std::snprintf(rel, sizeof(rel), "WAVE/SE/%02d.WAV", id);
        std::string full = efz::resolve_path_ci(root, rel);
        return Mix_LoadWAV(full.c_str());
    }

    void apply_volumes() const {
        Mix_VolumeMusic((bgm_vol * 128) / 100);
        int sv = (se_vol * 128) / 100;
        Mix_Chunk* all[] = {
            se_hit_light, se_hit_med, se_hit_heavy, se_guard, se_dash, se_ko,
            se_confirm, se_cancel, se_move, se_swing, se_burst, se_ready, se_attack, se_down, se_special, se_super
        };
        for (Mix_Chunk* c : all) {
            if (c) Mix_VolumeChunk(c, sv);
        }
        for (int i = 0; i < 65; ++i) {
            if (se_cache[i]) Mix_VolumeChunk(se_cache[i], sv);
        }
    }

    void stop_bgm() {
        Mix_HaltMusic();
        if (bgm) { Mix_FreeMusic(bgm); bgm = nullptr; }
        current_bgm_id = -1;
    }

    void play_bgm(int bgm_id, bool loop = true) {
        if (root.empty()) return;
        if (current_bgm_id == bgm_id && bgm != nullptr) return;
        if (bgm) {
            Mix_FreeMusic(bgm);
            bgm = nullptr;
        }
        char rel[64];
        std::snprintf(rel, sizeof(rel), "WAVE/BGM/BGM%02d.WAV", bgm_id);
        std::string full = efz::resolve_path_ci(root, rel);
        bgm = Mix_LoadMUS(full.c_str());
        if (!bgm && bgm_id != 0) {
            std::string fb = efz::resolve_path_ci(root, "WAVE/BGM/BGM00.WAV");
            bgm = Mix_LoadMUS(fb.c_str());
        }
        if (bgm) {
            current_bgm_id = bgm_id;
            Mix_VolumeMusic((bgm_vol * 128) / 100);
            Mix_PlayMusic(bgm, loop ? -1 : 1);
        } else {
            current_bgm_id = -1;
        }
    }

    void load(const std::string& data_root) {
        root = data_root;
        se_hit_light = load_se_id(0);
        se_hit_med   = load_se_id(1);
        se_hit_heavy = load_se_id(2);
        if (!se_hit_heavy) se_hit_heavy = load_se_id(21);
        se_guard     = load_se_id(3);
        se_dash      = load_se_id(4);
        se_jump      = se_dash;
        se_ko        = load_se_id(5);
        se_confirm   = load_se_id(6);
        se_cancel    = load_se_id(7);
        se_move      = load_se_id(8);
        se_swing     = load_se_id(9);
        se_burst     = load_se_id(10);
        se_ready     = load_se_id(23);
        se_attack    = load_se_id(24);
        se_down      = load_se_id(29);
        se_special   = load_se_id(33);
        se_super     = load_se_id(37);
        apply_volumes();
        // EFZ.exe Title Screen has NO BGM — only menu SE! BGM starts on Character Select (BGM01.WAV @ 0x759bd4)
    }

    mutable Mix_Chunk* se_cache[65] = {};
    mutable bool se_tried[65] = {};

    void play(Mix_Chunk* c) const {
        if (c) Mix_PlayChannel(-1, c, 0);
    }

    void play_id(int id) const {
        if (id < 0 || id >= 65 || root.empty()) return;
        if (!se_tried[id]) {
            se_tried[id] = true;
            se_cache[id] = load_se_id(id);
            if (se_cache[id]) Mix_VolumeChunk(se_cache[id], (se_vol * 128) / 100);
        }
        if (se_cache[id]) Mix_PlayChannel(-1, se_cache[id], 0);
    }

    void destroy() {
        if (bgm) Mix_FreeMusic(bgm);
        bgm = nullptr;
        current_bgm_id = -1;
        auto free_c = [](Mix_Chunk*& c) { if (c) { Mix_FreeChunk(c); c = nullptr; } };
        se_jump = nullptr;
        free_c(se_hit_light); free_c(se_hit_med); free_c(se_hit_heavy);
        free_c(se_guard); free_c(se_dash); free_c(se_ko);
        free_c(se_confirm); free_c(se_cancel); free_c(se_move);
        free_c(se_swing); free_c(se_burst); free_c(se_ready); free_c(se_attack); free_c(se_down);
        free_c(se_special); free_c(se_super);
        for (int i = 0; i < 65; ++i) { free_c(se_cache[i]); se_tried[i] = false; }
    }
};

struct ActiveSpark {
    int32_t pat_id = -1;
    int32_t frame_idx = 0;
    int32_t timer = 0;
    float x = 0.0f;
    float y = 0.0f;
    bool facing_right = true;
};

struct EffectSystem {
    efz::PatFile pat;
    std::vector<SDL_Texture*> textures; // sparse cache indexed by effect.dat sprite index

    // Announcer multi-layer sequence:
    // stage 0: ROUND (pat 21) + round digit (pat 57..60) + streak overlay (pat 5)
    // stage 1: GET READY? part 1 (pat 22) + hollow sweep overlay (pat 6)
    // stage 2: GET READY? part 2 (pat 23)
    // stage 3: ATTACK!! part 1 (pat 24) + motion-blur overlay (pat 7) [combat unlocks!]
    // stage 4: ATTACK!! part 2 (pat 25)
    // stage 10: DOWN (pat 48) or DOUBLE K.O (pat 30)
    int seq_stage = -1;
    int round_num = 1;
    int32_t main_pat_id = -1;
    int32_t main_frame = 0;
    int32_t main_timer = 0;

    int32_t sub_pat_id = -1; // round number or overlay
    int32_t sub_frame = 0;
    int32_t sub_timer = 0;

    int32_t fx_pat_id = -1; // speed streak / hollow outline overlay
    int32_t fx_frame = 0;
    int32_t fx_timer = 0;

    int32_t ribbon_pat_id = -1; // pat 26 blue S-shaped light ribbon / pat 18 cyan flash
    int32_t ribbon_frame = 0;
    int32_t ribbon_timer = 0;

    int32_t sub2_pat_id = -1; // pat 27 'The true eternal does exists here'
    int32_t sub2_frame = 0;
    int32_t sub2_timer = 0;

    bool active = false;
    std::vector<ActiveSpark> sparks;
    std::vector<efz::ColorRGBA> shared_palette;

    void load(SDL_Renderer* ren, const std::string& data_root) {
        std::string dat_path = efz::resolve_path_ci(data_root, "SYSTEM/EFFECT/effect.dat");
        std::string pat_path = efz::resolve_path_ci(data_root, "SYSTEM/EFFECT/effect.pat");
        efz::SpritePack sp;
        if (!efz::load_pat(pat_path, pat)) return;
        if (!efz::load_sprite_dat(dat_path, sp, 0, nullptr, 81)) return;
        shared_palette = sp.palette;

        textures.assign(sp.sprites.size(), nullptr);
        for (const auto& anim_obj : pat.patterns) {
            const efz::PatAnimation* anim = &anim_obj;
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
        sparks.clear();
    }

    void clear_sparks() {
        sparks.clear();
    }

    bool simple_fx = false;

    void spawn_spark(int32_t pat_id, float wx, float wy, bool facing_right) {
        if (textures.empty() || !pat.find_by_id(pat_id)) return;
        if (simple_fx && (pat_id == 8 || pat_id == 31 || pat_id == 32 || pat_id == 15)) return;
        size_t max_sp = simple_fx ? 8u : 24u;
        if (sparks.size() >= max_sp) sparks.erase(sparks.begin());
        ActiveSpark s;
        s.pat_id = pat_id;
        s.frame_idx = 0;
        s.timer = 0;
        s.x = wx;
        s.y = wy;
        s.facing_right = facing_right;
        sparks.push_back(s);
    }

    void start_round_intro(int rnum) {
        round_num = std::max(1, std::min(4, rnum));
        seq_stage = 0;
        main_pat_id = 21; // ROUND
        main_frame = 0;
        main_timer = 0;
        sub_pat_id = 56 + round_num; // pat 57='1', 58='2', 59='3', 60='4'
        sub_frame = 0;
        sub_timer = 0;
        fx_pat_id = 5; // horizontal speed streak + ring
        fx_frame = 0;
        fx_timer = 0;
        ribbon_pat_id = 26; // Iconic EFZ blue S-shaped light ribbon!
        ribbon_frame = 0;
        ribbon_timer = 0;
        sub2_pat_id = -1;
        active = !textures.empty();
    }

    void start_ko(bool double_ko) {
        seq_stage = 10;
        main_pat_id = double_ko ? 30 : 19; // DOUBLE K.O or DOWN + 'Don't give up!'
        main_frame = 0;
        main_timer = 0;
        sub_pat_id = -1;
        fx_pat_id = 49; // Blue glowing K.O. flash!
        fx_frame = 0;
        fx_timer = 0;
        ribbon_pat_id = -1;
        sub2_pat_id = -1;
        active = !textures.empty();
    }

    bool locks_combat() const {
        return active && (seq_stage == 0 || seq_stage == 1 || seq_stage == 2);
    }

    void advance_layer(int32_t& pid, int32_t& fidx, int32_t& tmr, bool clear_on_end) {
        if (pid < 0) return;
        const efz::PatAnimation* anim = pat.find_by_id(pid);
        if (!anim || anim->frames.empty()) { pid = -1; return; }
        int32_t dur = std::max<int32_t>(1, anim->frames[static_cast<size_t>(fidx)].duration);
        tmr++;
        if (tmr >= dur) {
            tmr = 0;
            fidx++;
            if (fidx >= static_cast<int32_t>(anim->frames.size())) {
                if (clear_on_end) pid = -1;
                else fidx = static_cast<int32_t>(anim->frames.size()) - 1;
            }
        }
    }

    void update(const SoundBank& sounds) {
        // Update world hit/guard/dash/super sparks
        for (size_t i = 0; i < sparks.size(); ) {
            auto& s = sparks[i];
            const efz::PatAnimation* anim = pat.find_by_id(s.pat_id);
            if (!anim || anim->frames.empty()) {
                sparks.erase(sparks.begin() + static_cast<std::ptrdiff_t>(i));
                continue;
            }
            int32_t dur = std::max<int32_t>(1, anim->frames[static_cast<size_t>(s.frame_idx)].duration);
            s.timer++;
            if (s.timer >= dur) {
                s.timer = 0;
                s.frame_idx++;
                if (s.frame_idx >= static_cast<int32_t>(anim->frames.size())) {
                    sparks.erase(sparks.begin() + static_cast<std::ptrdiff_t>(i));
                    continue;
                }
            }
            ++i;
        }

        if (!active) return;

        advance_layer(sub_pat_id, sub_frame, sub_timer, true);
        advance_layer(fx_pat_id, fx_frame, fx_timer, true);
        advance_layer(ribbon_pat_id, ribbon_frame, ribbon_timer, true);
        advance_layer(sub2_pat_id, sub2_frame, sub2_timer, true);

        const efz::PatAnimation* anim = pat.find_by_id(main_pat_id);
        if (!anim || anim->frames.empty()) { active = false; return; }
        int32_t dur = std::max<int32_t>(1, anim->frames[static_cast<size_t>(main_frame)].duration);
        main_timer++;
        if (main_timer >= dur) {
            main_timer = 0;
            main_frame++;
            if (main_frame >= static_cast<int32_t>(anim->frames.size())) {
                if (seq_stage == 0) {
                    // ROUND X -> GET READY? part 1 + hollow sweep (pat 6) + cyan band (pat 18) + subtitle (pat 27)
                    sounds.play(sounds.se_ready);
                    seq_stage = 1;
                    main_pat_id = 22; main_frame = 0; main_timer = 0;
                    sub_pat_id = -1;
                    fx_pat_id = 6; fx_frame = 0; fx_timer = 0;
                    ribbon_pat_id = 18; ribbon_frame = 0; ribbon_timer = 0;
                    sub2_pat_id = 27; sub2_frame = 0; sub2_timer = 0;
                } else if (seq_stage == 1) {
                    // GET READY? part 1 -> GET READY? part 2
                    seq_stage = 2;
                    main_pat_id = 23; main_frame = 0; main_timer = 0;
                    fx_pat_id = -1;
                } else if (seq_stage == 2) {
                    // GET READY? -> ATTACK!! part 1 + motion-blur streak (pat 7) + cyan band (pat 18)
                    sounds.play(sounds.se_attack ? sounds.se_attack : sounds.se_burst);
                    seq_stage = 3;
                    main_pat_id = 24; main_frame = 0; main_timer = 0;
                    fx_pat_id = 7; fx_frame = 0; fx_timer = 0;
                    ribbon_pat_id = 18; ribbon_frame = 0; ribbon_timer = 0;
                    sub2_pat_id = -1;
                } else if (seq_stage == 3) {
                    // ATTACK!! part 1 -> ATTACK!! part 2
                    seq_stage = 4;
                    main_pat_id = 25; main_frame = 0; main_timer = 0;
                    fx_pat_id = -1;
                } else if (seq_stage == 10) {
                    // Hold KO banner until round resets
                    main_frame = static_cast<int32_t>(anim->frames.size()) - 1;
                } else {
                    active = false;
                }
            }
        }
    }

    void draw_pat_frame(SDL_Renderer* ren, int32_t pid, int32_t fidx, int anchor_x, int anchor_y,
                        bool facing_right = true, Uint8 alpha = 255, bool additive = false) const {
        if (pid < 0) return;
        const efz::PatAnimation* anim = pat.find_by_id(pid);
        if (!anim || anim->frames.empty()) return;
        if (fidx < 0 || fidx >= static_cast<int32_t>(anim->frames.size())) return;
        const auto& f = anim->frames[static_cast<size_t>(fidx)];
        if (f.image_index < 0 || static_cast<size_t>(f.image_index) >= textures.size()) return;
        SDL_Texture* tex = textures[static_cast<size_t>(f.image_index)];
        if (!tex) return;
        int tw = 0, th = 0;
        SDL_QueryTexture(tex, nullptr, nullptr, &tw, &th);
        int w = (f.width > 0 && f.width <= tw) ? f.width : tw;
        int h = (f.height > 0 && f.height <= th) ? f.height : th;
        SDL_Rect src{0, 0, w, h};
        int dx = facing_right ? (anchor_x - f.origin_x * kScale) : (anchor_x - (w - f.origin_x) * kScale);
        int dy = anchor_y - f.origin_y * kScale;
        SDL_Rect dst{dx, dy, w * kScale, h * kScale};
        if (additive) SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_ADD);
        SDL_SetTextureAlphaMod(tex, alpha);
        SDL_RendererFlip flip = facing_right ? SDL_FLIP_NONE : SDL_FLIP_HORIZONTAL;
        SDL_RenderCopyEx(ren, tex, &src, &dst, 0.0, nullptr, flip);
        if (alpha != 255) SDL_SetTextureAlphaMod(tex, 255);
        if (additive) SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    }

    void render_sparks(SDL_Renderer* ren, int cam_x_px, int cam_y_px) const {
        for (const auto& s : sparks) {
            bool use_add = (s.pat_id <= 16 && s.pat_id != 8);
            Uint8 al = use_add ? 205 : 255;
            draw_pat_frame(ren, s.pat_id, s.frame_idx,
                           static_cast<int>(s.x) - cam_x_px,
                           static_cast<int>(s.y) - cam_y_px, s.facing_right, al, use_add);
        }
    }

    void render_announcer(SDL_Renderer* ren) const {
        if (!active) return;
        constexpr int cx = kLogicalW / 2;
        constexpr int cy = 228;
        if (seq_stage == 10 && main_pat_id == 30) {
            // DOUBLE K.O has origin (0,0), center it nicely
            draw_pat_frame(ren, main_pat_id, main_frame, cx - 288, cy - 47, true, 255);
            return;
        }
        if (ribbon_pat_id >= 0) {
            int ry = (ribbon_pat_id == 26) ? (kLogicalH / 2) : cy;
            // Original EFZ ribbon (pat 26 / 18) is translucent additive light!
            draw_pat_frame(ren, ribbon_pat_id, ribbon_frame, cx, ry, true, 165, true);
        }
        if (fx_pat_id >= 0) {
            draw_pat_frame(ren, fx_pat_id, fx_frame, cx, cy, true, 175, true);
        }
        draw_pat_frame(ren, main_pat_id, main_frame, cx, cy, true, 255);
        if (sub_pat_id >= 0) {
            draw_pat_frame(ren, sub_pat_id, sub_frame, cx, cy, true, 255);
        }
        if (sub2_pat_id >= 0) {
            draw_pat_frame(ren, sub2_pat_id, sub2_frame, cx, cy + 54, true, 220);
        }
    }
};

struct SubEntity {
    int32_t pat_idx = -1;
    int32_t frame_idx = 0;
    int32_t frame_timer = 0;
    float x = 0.0f;
    float y = 0.0f;
    float vx = 0.0f;
    float vy = 0.0f;
    float gravity = 0.0f;
    float ax = 0.0f;
    bool tracks_opp = false;
    bool gnd_check = false;
    uint8_t blend_mode = 0; // EFZ.exe +0x520: 0=normal, 1=ADD, 2=ALPHA50
    bool z_behind = false;  // EFZ.exe +0x521: render behind fighter
    int16_t next_sub_pat = -1; // EFZ.exe v[7] mid-flight / post-hit transition pat_id
    uint8_t sub_chain_depth = 0;
    bool facing_right = true;
    bool has_hit = false;
    int hits_left = 1;
    int hit_cooldown = 0;
    int life = 90;
    int bonus_damage = 35;
    bool loop_anim = false;
    bool visual_only = false;
};

struct StageAnimLayer {
    efz::PatFile pat;
    std::vector<SDL_Texture*> frames_tex;
    std::vector<int32_t> cur_frame;
    std::vector<int32_t> cur_timer;

    void destroy() {
        for (SDL_Texture* t : frames_tex) if (t) SDL_DestroyTexture(t);
        frames_tex.clear();
        pat.patterns.clear();
        cur_frame.clear();
        cur_timer.clear();
    }

    void load(SDL_Renderer* ren, const std::string& data_root, int stage_idx) {
        destroy();
        char pat_rel[64];
        std::snprintf(pat_rel, sizeof(pat_rel), "SYSTEM/BG/bg%02d/bg%02d.pat", stage_idx, stage_idx);
        std::string pat_full = efz::resolve_path_ci(data_root, pat_rel);
        if (!efz::load_pat(pat_full, pat) || pat.patterns.empty()) {
            pat.patterns.clear();
            return;
        }
        int max_img = -1;
        for (const auto& p : pat.patterns) {
            for (const auto& f : p.frames) {
                if (f.image_index > max_img) max_img = f.image_index;
            }
        }
        if (max_img < 0 || max_img > 128) { pat.patterns.clear(); return; }
        frames_tex.assign(static_cast<size_t>(max_img + 1), nullptr);
        for (int i = 0; i <= max_img; ++i) {
            char irel[64];
            std::snprintf(irel, sizeof(irel), "SYSTEM/BG/bg%02d/%03d.dat", stage_idx, i);
            std::string ifull = efz::resolve_path_ci(data_root, irel);
            frames_tex[static_cast<size_t>(i)] = load_ui_dat(ren, ifull, true, true, 0, 0, 0, true);
        }
        cur_frame.assign(pat.patterns.size(), 0);
        cur_timer.assign(pat.patterns.size(), 0);
    }

    void update() {
        for (size_t i = 0; i < pat.patterns.size(); ++i) {
            const auto& anim = pat.patterns[i];
            if (anim.frames.empty()) continue;
            int32_t dur = std::max<int32_t>(1, anim.frames[static_cast<size_t>(cur_frame[i])].duration);
            if (dur >= 9000) continue; // static overlay layer
            cur_timer[i]++;
            if (cur_timer[i] >= dur) {
                cur_timer[i] = 0;
                cur_frame[i] = (cur_frame[i] + 1) % static_cast<int32_t>(anim.frames.size());
            }
        }
    }

    void render(SDL_Renderer* ren, float cam_x, float cam_y) const {
        for (size_t i = 0; i < pat.patterns.size(); ++i) {
            const auto& anim = pat.patterns[i];
            if (anim.frames.empty()) continue;
            const auto& f = anim.frames[static_cast<size_t>(cur_frame[i])];
            if (f.image_index < 0 || static_cast<size_t>(f.image_index) >= frames_tex.size()) continue;
            SDL_Texture* tex = frames_tex[static_cast<size_t>(f.image_index)];
            if (!tex) continue;
            int w = 0, h = 0;
            SDL_QueryTexture(tex, nullptr, nullptr, &w, &h);
            // Animated stage layer coords live in 640x480 stage space at (-origin_x, -origin_y)
            int stage_x = -f.origin_x;
            int stage_y = -f.origin_y;
            int sx = static_cast<int>((static_cast<float>(stage_x) - cam_x) * 2.0f);
            int sy = static_cast<int>((static_cast<float>(stage_y) - cam_y) * 2.0f);
            SDL_Rect dst{sx, sy, w * kScale, h * kScale};
            SDL_RenderCopy(ren, tex, nullptr, &dst);
        }
    }
};

struct Fighter {
    std::string char_name;
    int char_index = 0;
    int grid_slot = 0; // 0..23 index in kGridRoster for HUD corner portrait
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

    const efz::CharMoveProfile* profile = &efz::kCharProfiles[0];
    const efz::ExeCharRuleTable* exe_rules = nullptr;
    const efz::CharExtMoves* ext_moves = nullptr;
    const efz::CharSubChildTable* sub_children = nullptr;
    int32_t last_rule_pat_id = -1;
    int32_t last_rule_frame  = -1;
    int32_t last_eff_pat_id = -1;
    int chain_depth = 0;
    int max_hp = kMaxHP;
    int hp = kMaxHP;
    float display_hp = static_cast<float>(kMaxHP);
    int power = 0;       // 0..3000 (Lv.0 .. Lv.3)
    int rf_gauge = 0;    // 0..1000 (Reinforce / IC gauge)
    int rf_cycle = 0;    // 0=Dark Blue, 1=Red, 2=Light Blue
    int max_stun_frames = 1;
    int guard_gauge = 1000; // 0..1000 (Guard Crush at 0!)
    int attack_height = 0;  // 0=Mid, 1=Low (must crouch-block), 2=Overhead (must stand-block)
    int air_dash_count = 0;
    bool double_jump_used = false;
    bool prev_up = false;
    bool knocked_down = false;
    int wakeup_invuln = 0;

    int32_t pat_idx = 0;
    int32_t frame_idx = 0;
    int32_t frame_timer = 0;

    bool action_locked = false;
    bool move_has_hit = false;
    int last_hit_frame = -1;
    int multi_hit_cd = 0;
    int ext_sup_cycle = 0;
    int ext_sp_cycle = 0;
    int ext_norm_cycle = 0;
    int juggle_hits = 0;
    int install_timer = 0;
    int recoil_window = 0;
    int wall_bounced = 0;
    int move_tier = 0; // 0=none, 1=light, 2=med, 3=heavy, 4=special, 5=super
    int dash_frames = 0;
    int dash_dir = 0; // +1 forward, -1 back
    struct GhostFrame { float gx = 0; float gy = 0; int32_t img_idx = -1; int32_t ox = 0; int32_t oy = 0; bool fr = true; int life = 0; };
    GhostFrame ghosts[4] = {};
    int ghost_head = 0;
    int stun_frames = 0;
    int flash_frames = 0;
    bool flash_guard = false;
    bool mirror_tint = false;

    // Combo tracking (when THIS fighter is hitting the opponent)
    int combo_count = 0;
    int combo_damage = 0;
    int combo_display_timer = 0;

    // 16-frame numpad directional input buffer (relative to facing: 6=fwd, 4=back, 2=down, 8=up)
    static constexpr int kBufLen = 16;
    int dir_buf[kBufLen] = {};
    int dir_buf_head = 0;
    int last_tap_dir = 0;
    int last_tap_age = 99;
    bool prev_fwd = false;
    bool prev_back = false;

    // Auto-discovered real EFZ Specials (250..299), Supers (300..370) & Character Effects/Projectiles (400..499)
    int32_t sp_qcf_id = 250;
    int32_t sp_qcb_id = 253;
    int32_t sp_dp_id  = 256;
    int32_t sp_dd_id  = 259;
    int32_t super_id  = 300;
    int32_t proj1_pat_idx = -1;   // primary projectile / wave (pat >= 400)
    int32_t proj2_pat_idx = -1;   // secondary projectile / aura (pat >= 400)
    int32_t super_fx_idx  = -1;   // super multi-hit effect (pat >= 400)
    int32_t atk_fx_idx    = -1;   // heavy/special visual effect (pat >= 400)
    bool pending_proj_spawn = false;
    int pending_proj_kind = 0;    // 1=QCF proj, 2=QCB proj, 3=DP burst, 4=DD trap, 5=Super barrage, 6=Heavy FX
    int pending_proj_delay = 0;

    std::vector<SubEntity> sub_entities;

    int ai_timer = 0;
    int ai_action = 0;

    // Character-specific persistent companion / aura:
    // mode 1 = Misuzu's Sora crow (flying pat 400 + swoop pat 409)
    // mode 2 = Minagi's Michiru (ground follower pat 400)
    // mode 3 = Nagamori's floating Red Musical Note aura (pat 400/401/402)
    // mode 4 = Shiori's snow/crystal aura (pat 400)
    int companion_mode = 0;
    int32_t crow_pat_idx = -1;
    int32_t crow_dive_idx = -1;
    bool crow_diving = false;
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

    int32_t find_pattern_index(int32_t id) const {
        for (size_t i = 0; i < pat.patterns.size(); ++i) {
            if (pat.patterns[i].id == id) return static_cast<int32_t>(i);
        }
        return -1;
    }

    void discover_special_patterns() {
        profile = &efz::find_char_profile(to_lower_str(char_name));
        exe_rules = efz::find_exe_rule_table(to_lower_str(char_name));
        ext_moves = efz::find_char_ext_moves(to_lower_str(char_name));
        sub_children = efz::find_sub_child_table(to_lower_str(char_name));
        max_hp = profile->max_hp;
        sp_qcf_id = profile->qcf_m;
        sp_qcb_id = profile->qcb_m;
        sp_dp_id  = profile->dp_m;
        sp_dd_id  = profile->dd_l;
        super_id  = profile->sup1;
        proj1_pat_idx = (profile->proj1 >= 0) ? find_pattern_index(profile->proj1) : -1;
        proj2_pat_idx = (profile->proj2 >= 0) ? find_pattern_index(profile->proj2) : -1;
        super_fx_idx  = (profile->sup_fx >= 0) ? find_pattern_index(profile->sup_fx) : proj1_pat_idx;
        atk_fx_idx    = (profile->atk_fx >= 0) ? find_pattern_index(profile->atk_fx) : proj1_pat_idx;
    }

    void spawn_sub_entity(int32_t p_idx, float sx, float sy, float svx, float svy,
                          int hits, int life_frames, int dmg_val, bool vis_only = false, bool loop = false) {
        if (p_idx < 0 || static_cast<size_t>(p_idx) >= pat.patterns.size()) return;
        if (sub_entities.size() >= 10) sub_entities.erase(sub_entities.begin());
        SubEntity e;
        e.pat_idx = p_idx;
        e.x = sx;
        e.y = sy;
        e.vx = svx;
        e.vy = svy;
        if (to_lower_str(char_name) == "akiko" && (svx != 0.0f || svy != 0.0f)) {
            static uint32_t akiko_rng = 0x5A17C3D1u;
            akiko_rng = akiko_rng * 1664525u + 1013904223u;
            float rx = 0.82f + static_cast<float>(akiko_rng & 0xFFu) * (0.36f / 255.0f);
            akiko_rng = akiko_rng * 1664525u + 1013904223u;
            float ry = 0.82f + static_cast<float>(akiko_rng & 0xFFu) * (0.36f / 255.0f);
            e.vx *= rx;
            e.vy *= ry;
        }
        e.facing_right = facing_right;
        e.hits_left = hits;
        e.life = life_frames;
        e.bonus_damage = dmg_val;
        e.visual_only = vis_only;
        e.loop_anim = loop;
        sub_entities.push_back(e);
    }

    void spawn_sub_children(int32_t parent_pid, int8_t trig_mode, float sx, float sy, bool face_r, int depth) {
        if (!sub_children || depth >= 3 || sub_entities.size() >= 22) return;
        std::string lname = to_lower_str(char_name);
        float dir = face_r ? 1.0f : -1.0f;
        for (int i = 0; i < sub_children->count; ++i) {
            const auto& r = sub_children->rules[i];
            if (r.parent_sub_pat != parent_pid || r.trigger_mode != trig_mode) continue;
            int32_t cidx = find_pattern_index(r.child_sub_pat);
            if (cidx < 0 || static_cast<size_t>(cidx) >= pat.patterns.size()) continue;
            const auto& canim = pat.patterns[static_cast<size_t>(cidx)];
            if (canim.frames.empty()) continue;
            int chb = 0, cdmg = 0, cdur = 0;
            for (const auto& cf : canim.frames) {
                if (!cf.hitboxes.empty()) chb++;
                if (cf.damage > cdmg) cdmg = cf.damage;
                cdur += std::max<int32_t>(1, cf.duration);
            }
            const auto* cp = efz::find_exe_sub_physics(lname, r.child_sub_pat);
            float cvx = (cp && cp->vx != 0.0f) ? (dir * std::abs(cp->vx) * 0.85f) : (dir * static_cast<float>(r.dx_off) * 0.15f);
            float cvy = (cp && cp->vy != 0.0f) ? (-cp->vy * 0.75f) : (static_cast<float>(r.dy_off) * 0.12f);
            bool vis = (chb == 0 && cdmg == 0);
            int chits = vis ? 0 : std::max(1, std::min(10, chb));
            int clife = std::max(20, std::min(120, cdur + 4));
            spawn_sub_entity(cidx, sx + dir * static_cast<float>(r.dx_off), sy + static_cast<float>(r.dy_off),
                             cvx, cvy, chits, clife, cdmg > 0 ? cdmg : 220, vis, false);
            if (!sub_entities.empty()) {
                auto& ce = sub_entities.back();
                ce.sub_chain_depth = depth + 1;
                if (cp) {
                    ce.ax = dir * cp->ax * 0.5f;
                    ce.gravity = (cp->ay > 0.01f) ? (cp->ay * 0.65f) : 0.0f;
                    ce.tracks_opp = (cp->flags & 1) != 0;
                    ce.gnd_check  = (cp->flags & 2) != 0;
                    ce.blend_mode = static_cast<uint8_t>((cp->flags >> 2) & 3);
                    ce.z_behind   = (cp->flags & 16) != 0;
                    ce.next_sub_pat = cp->next_sub_pat;
                }
            }
            if (sub_entities.size() >= 22) break;
        }
    }

    void spawn_char_aura(int slot, float sx, float sy) {
        if (!sub_children || sub_entities.size() >= 22) return;
        int32_t ap = sub_children->aura_pats[slot % 5];
        if (ap < 400) {
            for (int k = 0; k < 5; ++k) if (sub_children->aura_pats[k] >= 400) { ap = sub_children->aura_pats[k]; break; }
        }
        if (ap < 400) return;
        int32_t aidx = find_pattern_index(ap);
        if (aidx < 0) return;
        spawn_sub_entity(aidx, sx, sy, 0.0f, 0.0f, 0, 26, 0, true, false);
        if (!sub_entities.empty()) {
            sub_entities.back().blend_mode = 1;
            sub_entities.back().sub_chain_depth = 3;
        }
    }

    bool load_character(SDL_Renderer* ren, const efz::CharacterEntry& entry, int idx, int slot_in_grid,
                        bool audio_ok, const ColorChoice& col,
                        const std::vector<efz::ColorRGBA>* effect_pal = nullptr) {
        destroy();
        char_name = entry.name;
        char_index = idx;
        grid_slot = slot_in_grid;
        pack.sprites.clear();
        pat.patterns.clear();

        const std::vector<efz::ColorRGBA>* cpal = (col.edit_mode && !col.custom_pal.empty())
            ? &col.custom_pal : nullptr;
        int eff_slot = col.edit_mode ? col.edit_idx : col.slot;

        if (!efz::load_sprite_dat(entry.dat_path, pack, eff_slot, cpal, 0x80, effect_pal)) return false;
        if (!efz::load_pat(entry.pat_path, pat)) return false;

        textures.reserve(pack.sprites.size());
        for (const auto& sp : pack.sprites) {
            textures.push_back(create_texture_from_raw(ren, sp));
        }

        if (audio_ok) {
            for (int i = 0; i < 32; ++i) {
                char vrel[64];
                std::snprintf(vrel, sizeof(vrel), "WAVE/%02d.wav", i);
                std::string vpath = efz::resolve_path_ci(entry.dir_path, vrel);
                voices.push_back(Mix_LoadWAV(vpath.c_str()));
            }
        }

        discover_special_patterns();

        pat_idx = 0;
        frame_idx = 0;
        frame_timer = 0;
        action_locked = false;
        move_has_hit = false;
        move_tier = 0;
        stun_frames = 0;
        power = 0;

        // Data-driven persistent companion / aura from efz_chardata.hpp
        companion_mode = 0;
        crow_pat_idx = -1;
        crow_dive_idx = -1;
        crow_diving = false;
        sub_entities.clear();
        if (profile && profile->companion_mode > 0 && profile->comp_idle_id >= 0) {
            crow_pat_idx = find_pattern_index(profile->comp_idle_id);
            crow_dive_idx = (profile->comp_atk_id >= 0) ? find_pattern_index(profile->comp_atk_id) : -1;
            if (crow_pat_idx >= 0) companion_mode = profile->companion_mode;
        }
        crow_frame_idx = 0;
        crow_timer = 0;
        crow_tick = 0;
        return true;
    }

    void reset_round(float start_x, bool face_r, bool reset_power = false) {
        x = start_x;
        y = static_cast<float>(kGroundY);
        vx = 0.0f;
        vy = 0.0f;
        facing_right = face_r;
        grounded = true;
        hp = max_hp;
        display_hp = static_cast<float>(max_hp);
        guard_gauge = 1000;
        if (reset_power) { rf_gauge = 0; rf_cycle = 0; }
        max_stun_frames = 1;
        attack_height = 0;
        air_dash_count = 0;
        double_jump_used = false;
        prev_up = false;
        knocked_down = false;
        wakeup_invuln = 0;
        juggle_hits = 0;
        install_timer = 0;
        recoil_window = 0;
        wall_bounced = 0;
        if (reset_power) power = 0;
        action_locked = false;
        move_has_hit = false;
        move_tier = 0;
        dash_frames = 0;
        dash_dir = 0;
        for (auto& g : ghosts) g.life = 0;
        stun_frames = 0;
        flash_frames = 0;
        combo_count = 0;
        combo_damage = 0;
        combo_display_timer = 0;
        for (int i = 0; i < kBufLen; ++i) dir_buf[i] = 5;
        dir_buf_head = 0;
        last_tap_dir = 0;
        last_tap_age = 99;
        prev_fwd = false;
        prev_back = false;
        sub_entities.clear();
        pending_proj_spawn = false;
        crow_diving = false;
        crow_x = start_x + (face_r ? -56.0f : 56.0f);
        crow_y = (companion_mode == 2) ? static_cast<float>(kGroundY) : (static_cast<float>(kGroundY) - 134.0f);
        crow_frame_idx = 0;
        crow_timer = 0;
        crow_tick = 0;
        set_pattern_by_id(0, false);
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
        last_rule_pat_id = -1;
        last_rule_frame = -1;
        action_locked = lock;
        move_has_hit = false;
        last_hit_frame = -1;
        multi_hit_cd = 0;
        if (!lock) move_tier = 0;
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
            int tw = 0, th = 0;
            SDL_QueryTexture(textures[static_cast<size_t>(f->image_index)], nullptr, nullptr, &tw, &th);
            tex_w = (f->width > 0 && f->width <= tw) ? f->width : tw;
            tex_h = (f->height > 0 && f->height <= th) ? f->height : th;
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

    int encode_numpad(const InputState& in) const {
        int hx = (in.right ? 1 : 0) - (in.left ? 1 : 0);
        if (!facing_right) hx = -hx; // +1 = forward, -1 = back
        int hy = (in.up ? 1 : 0) - (in.down ? 1 : 0);
        if (hy < 0) return (hx < 0) ? 1 : ((hx > 0) ? 3 : 2);
        if (hy > 0) return (hx < 0) ? 7 : ((hx > 0) ? 9 : 8);
        return (hx < 0) ? 4 : ((hx > 0) ? 6 : 5);
    }

    bool match_motion(const int* seq, int len, int max_end_age = 6, int max_window = 14) const {
        // Strict EFZ motion matcher: final direction must be fresh (<= max_end_age frames)
        // and the full sequence must complete within max_window frames in exact order.
        int s = len - 1;
        int lim = std::min(kBufLen, max_window);
        for (int age = 0; age < lim && s >= 0; ++age) {
            int idx = (dir_buf_head - 1 - age + kBufLen * 2) % kBufLen;
            int d = dir_buf[idx];
            if (s == len - 1 && age > max_end_age) return false;
            if (d == seq[s]) {
                s--;
            }
        }
        return s < 0;
    }

    void add_power(int delta) {
        power = std::max(0, std::min(3000, power + delta));
        if (delta > 0) {
            rf_gauge += (delta * 7) / 4;
            while (rf_gauge >= 1000) {
                rf_gauge -= 1000;
                rf_cycle = (rf_cycle + 1) % 3;
            }
        }
    }

    int take_hit(int dmg, bool guarded, int atk_tier, int attacker_combo, bool is_counter,
                 bool causes_kd, float attacker_x, const SoundBank& sounds, EffectSystem& fx, bool infinite_hp,
                 int32_t custom_hit_pat = -1) {
        // Authentic EFZ Combo Damage Proration (scales down per hit in combo, min 35%)
        float proration = std::max(0.35f, 1.0f - static_cast<float>(std::max(0, attacker_combo - 1)) * 0.11f);
        float counter_mul = is_counter ? 1.25f : 1.0f;
        float scale = (atk_tier == 5) ? 2.6f : ((atk_tier == 4) ? 2.1f : 1.85f);
        int raw = std::max(18, static_cast<int>(static_cast<float>(dmg) * scale * proration * counter_mul));
        int final_dmg = guarded ? std::max(4, raw / 7) : raw;

        if (!infinite_hp) {
            hp = std::max(0, hp - final_dmg);
        }
        add_power(guarded ? 65 : 95);

        float push_dir = (x >= attacker_x) ? 1.0f : -1.0f;
        vx = push_dir * (guarded ? 4.4f : (atk_tier >= 3 ? 7.6f : 5.6f));
        action_locked = true;
        move_has_hit = true;
        move_tier = 0;
        dash_frames = 0;
        flash_frames = 8;
        flash_guard = guarded;

        if (hp <= 0) {
            stun_frames = 240;
            knocked_down = true;
            vy = -8.6f;
            vx = push_dir * 6.8f;
            grounded = false;
            int32_t ko_pat = (find_pattern_index(60) >= 0) ? 60 : 50;
            set_pattern_by_id(ko_pat, true);
            fx.spawn_spark(33, x, y - 75.0f, facing_right);
            sounds.play(sounds.se_ko);
            return final_dmg;
        }

        if (guarded) {
            // Drain Guard Gauge -> Guard Crush (pat 9) at 0!
            guard_gauge -= (atk_tier >= 4 ? 260 : (atk_tier == 3 ? 190 : 110));
            if (guard_gauge <= 0) {
                guard_gauge = 1000;
                stun_frames = 38;
                flash_guard = false;
                fx.spawn_spark(9, x, y - 90.0f, facing_right); // Guard Crush ring!
                sounds.play(sounds.se_burst ? sounds.se_burst : sounds.se_hit_heavy);
                int32_t gc_pat = (find_pattern_index(59) >= 0) ? 59 : (profile ? profile->p_hit_hi : 50);
                set_pattern_by_id(gc_pat, true);
                return final_dmg;
            }
            stun_frames = (atk_tier >= 3) ? 14 : 10;
            int32_t cur_id = (pat_idx >= 0 && static_cast<size_t>(pat_idx) < pat.patterns.size())
                                 ? pat.patterns[static_cast<size_t>(pat_idx)].id : 0;
            bool is_crouching_now = (cur_id == 3 || cur_id == 8 || (cur_id >= 153 && cur_id <= 155));
            int32_t g_off = (atk_tier >= 4) ? 2 : ((atk_tier >= 2) ? 1 : 0);
            int32_t g_base = !grounded ? (profile ? profile->p_guard_air : 156)
                                       : (is_crouching_now ? (profile ? profile->p_guard_lo : 153)
                                                           : (profile ? profile->p_guard_hi : 150));
            int32_t gpat = (find_pattern_index(g_base + g_off) >= 0) ? (g_base + g_off) : g_base;
            set_pattern_by_id(gpat, true);
            sounds.play(sounds.se_guard);
            return final_dmg;
        }

        // Hitstun decay on long combos
        int decay = std::min(8, std::max(0, attacker_combo - 2) * 2);
        int base_stun = (atk_tier >= 4) ? 23 : ((atk_tier == 3) ? 20 : 15);
        stun_frames = std::max(8, base_stun - decay + (is_counter ? 4 : 0));
        max_stun_frames = std::max(1, stun_frames);

        bool has_custom_hit = (custom_hit_pat >= 50 && custom_hit_pat <= 95 && find_pattern_index(custom_hit_pat) >= 0);
        if (causes_kd || !grounded || atk_tier == 5) {
            if (!grounded) juggle_hits++;
            knocked_down = causes_kd || (atk_tier == 5);
            vy = knocked_down ? -6.8f : -5.4f;
            grounded = false;
            int32_t rpat = has_custom_hit ? custom_hit_pat
                                          : (knocked_down && profile ? profile->p_kd : (profile ? profile->p_hit_hi : 50));
            set_pattern_by_id(rpat, true);
        } else {
            int32_t cur_id2 = (pat_idx >= 0 && static_cast<size_t>(pat_idx) < pat.patterns.size())
                                  ? pat.patterns[static_cast<size_t>(pat_idx)].id : 0;
            bool crouch_hit = (cur_id2 == 3 || cur_id2 == 8 || (cur_id2 >= 153 && cur_id2 <= 155));
            int32_t h_off = (atk_tier >= 4) ? 2 : ((atk_tier >= 2) ? 1 : 0);
            int32_t h_base = crouch_hit ? 53 : 50;
            int32_t fallback_hit = (find_pattern_index(h_base + h_off) >= 0) ? (h_base + h_off)
                                 : (crouch_hit ? (profile ? profile->p_hit_lo : 51) : (profile ? profile->p_hit_hi : 50));
            set_pattern_by_id(has_custom_hit ? custom_hit_pat : fallback_hit, true);
        }

        if (atk_tier >= 3 && sounds.se_hit_heavy) sounds.play(sounds.se_hit_heavy);
        else if (atk_tier == 2 && sounds.se_hit_med) sounds.play(sounds.se_hit_med);
        else sounds.play(sounds.se_hit_light);
        if (voices.size() > 7) play_voice(6 + (std::rand() % 3));
        return final_dmg;
    }

    void update(const InputState& in, float opponent_x, bool round_over,
                const SoundBank& sounds, EffectSystem& fx, int& super_freeze) {
        if (pat.patterns.empty()) return;

        if (display_hp > static_cast<float>(hp)) {
            display_hp = std::max(static_cast<float>(hp), display_hp - 4.5f);
        }
        if (flash_frames > 0) flash_frames--;
        if (wakeup_invuln > 0) wakeup_invuln--;
        if (multi_hit_cd > 0) multi_hit_cd--;
        if (recoil_window > 0) recoil_window--;
        if (install_timer > 0) {
            install_timer--;
            if (install_timer % 36 == 0) spawn_char_aura(install_timer / 36, x, y - 72.0f);
        }
        if (stun_frames == 0 && guard_gauge < 1000) guard_gauge = std::min(1000, guard_gauge + 3);
        for (auto& g : ghosts) { if (g.life > 0) g.life--; }
        if (dash_frames > 0 && (dash_frames % 3 == 0)) {
            if (const efz::PatFrame* gf = current_frame()) {
                ghosts[ghost_head] = {x, y, gf->image_index, gf->origin_x, gf->origin_y, facing_right, 10};
                ghost_head = (ghost_head + 1) % 4;
            }
        }
        if (combo_display_timer > 0) {
            combo_display_timer--;
            if (combo_display_timer == 0) {
                combo_count = 0;
                combo_damage = 0;
            }
        }

        // Record numpad direction & double-tap dash detector
        int np = encode_numpad(in);
        dir_buf[dir_buf_head] = np;
        dir_buf_head = (dir_buf_head + 1) % kBufLen;

        bool cur_fwd  = (facing_right && in.right) || (!facing_right && in.left);
        bool cur_back = (facing_right && in.left)  || (!facing_right && in.right);
        if (last_tap_age < 99) last_tap_age++;
        bool dbl_fwd = false, dbl_back = false;
        if (cur_fwd && !prev_fwd) {
            if (last_tap_dir == 1 && last_tap_age <= 14) dbl_fwd = true;
            last_tap_dir = 1;
            last_tap_age = 0;
        }
        if (cur_back && !prev_back) {
            if (last_tap_dir == -1 && last_tap_age <= 14) dbl_back = true;
            last_tap_dir = -1;
            last_tap_age = 0;
        }
        bool up_edge_now = in.up && !prev_up;
        prev_fwd = cur_fwd;
        prev_back = cur_back;
        prev_up = in.up;

        bool any_atk = in.btn_a || in.btn_b || in.btn_c || in.btn_d || in.btn_sp;

        auto try_launch_attack = [&](bool is_cancel) -> bool {
            if (!any_atk) return false;

            // Full EFZ command motion recognition: 236 (QCF), 214 (QCB), 623 (DP), 22 (DD), 236236 (Super)
            static constexpr int kQCF[3]   = {2, 3, 6};
            static constexpr int kQCB[3]   = {2, 1, 4};
            static constexpr int kDP[3]    = {6, 2, 3};
            static constexpr int kDD[3]    = {2, 5, 2};
            static constexpr int kDQCF[5]  = {2, 3, 6, 2, 6};
            static constexpr int kDQCB[5]  = {2, 1, 4, 2, 4};
            static constexpr int kRDP[3]   = {4, 2, 1};
            static constexpr int kHCF[4]   = {4, 2, 3, 6};
            static constexpr int kHCB[4]   = {6, 2, 1, 4};
            static constexpr int kQCF_fast[2] = {2, 6};
            static constexpr int kQCB_fast[2] = {2, 4};
            static constexpr int kDP_fast[3]  = {6, 2, 6};
            bool m_qcf  = match_motion(kQCF, 3, 10, 22) || match_motion(kQCF_fast, 2, 5, 10);
            bool m_qcb  = match_motion(kQCB, 3, 10, 22) || match_motion(kQCB_fast, 2, 5, 10);
            bool m_dp   = (np == 3 || np == 6) && (match_motion(kDP, 3, 8, 20) || match_motion(kDP_fast, 3, 8, 20));
            bool m_rdp  = (np == 1 || np == 4) && match_motion(kRDP, 3, 8, 20);
            bool m_hcf  = (np == 6) && match_motion(kHCF, 4, 10, 24);
            bool m_hcb  = (np == 4) && match_motion(kHCB, 4, 10, 24);
            bool m_dd   = (np == 2 || np == 1 || np == 3) && match_motion(kDD, 3, 8, 20);
            bool m_dqcf = match_motion(kDQCF, 5, 10, 28);
            bool m_dqcb = match_motion(kDQCB, 5, 10, 28);

            int wanted_tier = 0;
            int32_t atk_id = 200;
            size_t voice_slot = 0;
            float launch_vx = 0.0f;
            int spawn_kind = 0;

            // Select L/M/H strength from pressed button (Y=L, X=M, A/B/R=H)
            auto pick_lmh = [&](int32_t l, int32_t m, int32_t h) -> int32_t {
                if (in.btn_a) return l;
                if (in.btn_b) return m;
                return h;
            };
            attack_height = 0; // default Mid

            auto pick_ext3 = [&](const int16_t arr[3], int32_t fb) -> int32_t {
                int idx = in.btn_a ? 0 : (in.btn_b ? 1 : 2);
                if (arr[idx] >= 0) return arr[idx];
                for (int k = 0; k < 3; ++k) if (arr[k] >= 0) return arr[k];
                return fb;
            };
            int sup_lv = (power >= 3000) ? 2 : ((power >= 2000) ? 1 : 0);

            if (!grounded && power >= 1000 && ext_moves && ext_moves->air_sup[sup_lv] >= 0 &&
                (m_dqcf || m_dqcb || (in.btn_sp && (in.btn_c || in.btn_d)) || ((m_qcf || m_qcb) && in.btn_d))) {
                wanted_tier = 5;
                atk_id = ext_moves->air_sup[sup_lv];
                voice_slot = 4;
                launch_vx = 0.0f;
                spawn_kind = 5;
            } else if (grounded && power >= 1000 &&
                (m_dqcf || m_dqcb || (in.btn_sp && (in.btn_c || in.btn_d)) || ((m_qcf || m_qcb) && in.btn_d))) {
                wanted_tier = 5;
                if (ext_moves) {
                    if (in.up && ext_moves->extra_sup[0] >= 0) {
                        int cnt_es = 0;
                        for (int k = 0; k < 16; ++k) if (ext_moves->extra_sup[k] >= 0) cnt_es++;
                        atk_id = ext_moves->extra_sup[(ext_sup_cycle++) % std::max(1, cnt_es)];
                    } else if ((m_hcb || (cur_back && in.up)) && ext_moves->final_mem >= 0 && sup_lv == 2) {
                        atk_id = ext_moves->final_mem;
                    } else if ((m_hcb || (cur_back && in.btn_c)) && ext_moves->sup4_lv[sup_lv] >= 0) {
                        atk_id = ext_moves->sup4_lv[sup_lv];
                    } else if ((m_hcf || (cur_fwd && in.btn_c)) && ext_moves->sup3_lv[sup_lv] >= 0) {
                        atk_id = ext_moves->sup3_lv[sup_lv];
                    } else if (m_dqcb || m_qcb || cur_back || in.down) {
                        atk_id = ext_moves->sup2_lv[sup_lv];
                    } else {
                        atk_id = ext_moves->sup1_lv[sup_lv];
                    }
                } else {
                    atk_id = (m_dqcb || m_qcb || cur_back) ? profile->sup2 : profile->sup1;
                }
                voice_slot = 4;
                launch_vx = 0.0f;
                spawn_kind = 5;
            } else if (!grounded && (m_qcf || m_qcb || in.btn_sp)) {
                wanted_tier = 4;
                if (ext_moves && m_qcb && ext_moves->air_qcb[0] >= 0) atk_id = pick_ext3(ext_moves->air_qcb, profile->air_sp);
                else if (ext_moves && m_qcf && ext_moves->air_qcf[0] >= 0) atk_id = pick_ext3(ext_moves->air_qcf, profile->air_sp);
                else atk_id = profile->air_sp;
                voice_slot = 3;
                attack_height = 2;
                spawn_kind = 1;
            } else if (grounded && m_hcf && ext_moves && ext_moves->hcf[0] >= 0) {
                wanted_tier = 4;
                atk_id = pick_ext3(ext_moves->hcf, profile->qcf_h);
                voice_slot = 3;
                spawn_kind = 1;
            } else if (grounded && m_hcb && ext_moves && ext_moves->hcb[0] >= 0) {
                wanted_tier = 4;
                atk_id = pick_ext3(ext_moves->hcb, profile->qcb_h);
                voice_slot = 3;
                spawn_kind = 2;
            } else if (grounded && m_rdp && ext_moves && ext_moves->rdp[0] >= 0) {
                wanted_tier = 4;
                atk_id = pick_ext3(ext_moves->rdp, profile->qcb_h);
                voice_slot = 3;
                spawn_kind = 2;
            } else if (grounded && in.btn_sp && in.up && cur_back && ext_moves && ext_moves->extra_sp[0] >= 0) {
                wanted_tier = 4;
                int cnt_esp = 0;
                for (int k = 0; k < 12; ++k) if (ext_moves->extra_sp[k] >= 0) cnt_esp++;
                atk_id = ext_moves->extra_sp[(ext_sp_cycle++) % std::max(1, cnt_esp)];
                voice_slot = 3;
                spawn_kind = 2;
            } else if (grounded && (m_dp || (in.btn_sp && in.up))) {
                wanted_tier = 4;
                atk_id = pick_lmh(profile->dp_l, profile->dp_m, profile->dp_h);
                voice_slot = 3;
                launch_vx = facing_right ? 1.6f : -1.6f;
                spawn_kind = 3;
            } else if (grounded && (m_dd || (in.btn_sp && in.down))) {
                wanted_tier = 4;
                if (ext_moves && !in.btn_a) {
                    atk_id = (in.btn_b && ext_moves->dd_mh[0] >= 0) ? ext_moves->dd_mh[0]
                           : (ext_moves->dd_mh[1] >= 0 ? ext_moves->dd_mh[1] : profile->dd_l);
                } else {
                    atk_id = profile->dd_l;
                }
                voice_slot = 3;
                launch_vx = 0.0f;
                spawn_kind = 4;
            } else if (grounded && (m_qcb || (in.btn_sp && cur_back))) {
                wanted_tier = 4;
                atk_id = pick_lmh(profile->qcb_l, profile->qcb_m, profile->qcb_h);
                voice_slot = 3;
                launch_vx = 0.0f;
                spawn_kind = 2;
            } else if (grounded && (m_qcf || (in.btn_sp && cur_fwd) || in.btn_sp)) {
                wanted_tier = 4;
                atk_id = pick_lmh(profile->qcf_l, profile->qcf_m, profile->qcf_h);
                voice_slot = 3;
                launch_vx = 0.0f;
                spawn_kind = 1;
            } else if (!grounded) {
                attack_height = 2;
                if (in.btn_d && ext_moves && ext_moves->air_throw >= 0 && std::abs(opponent_x - x) < 110.0f) {
                    wanted_tier = 3; atk_id = ext_moves->air_throw; voice_slot = 2;
                } else if (in.down && in.btn_b && ext_moves && ext_moves->air_2b >= 0) {
                    wanted_tier = 2; atk_id = ext_moves->air_2b; voice_slot = 1;
                } else if (in.down && (in.btn_c || in.btn_d) && ext_moves && ext_moves->air_2c >= 0) {
                    wanted_tier = 3; atk_id = ext_moves->air_2c; voice_slot = 2;
                } else if (in.btn_a) { wanted_tier = 1; atk_id = profile->p_ja; voice_slot = 0; }
                else if (in.btn_b) { wanted_tier = 2; atk_id = profile->p_jb; voice_slot = 1; }
                else { wanted_tier = 3; atk_id = profile->p_jc; voice_slot = 2; }
            } else if (in.down) {
                attack_height = 1;
                if (cur_fwd && (in.btn_c || in.btn_d) && ext_moves && ext_moves->cmd_3c >= 0) {
                    wanted_tier = 3; atk_id = ext_moves->cmd_3c; voice_slot = 2;
                } else if (in.btn_a) { wanted_tier = 1; atk_id = profile->p_2a; voice_slot = 0; }
                else if (in.btn_b) { wanted_tier = 2; atk_id = profile->p_2b; voice_slot = 1; }
                else { wanted_tier = 3; atk_id = profile->p_2c; voice_slot = 2; }
            } else if (grounded && dash_frames > 0 && dash_dir > 0 && ext_moves && ext_moves->dash_atk[0] >= 0) {
                int di = in.btn_a ? 0 : (in.btn_b ? 1 : 2);
                atk_id = (ext_moves->dash_atk[di] >= 0) ? ext_moves->dash_atk[di] : ext_moves->dash_atk[0];
                wanted_tier = in.btn_a ? 1 : (in.btn_b ? 2 : 3);
                voice_slot = di;
            } else if (grounded && cur_back && in.down && (in.btn_a || in.btn_b || in.btn_c) && ext_moves && ext_moves->extra_norm[0] >= 0) {
                int cnt_en = 0;
                for (int k = 0; k < 24; ++k) if (ext_moves->extra_norm[k] >= 0) cnt_en++;
                atk_id = ext_moves->extra_norm[(ext_norm_cycle++) % std::max(1, cnt_en)];
                wanted_tier = in.btn_a ? 1 : (in.btn_b ? 2 : 3);
                voice_slot = 1;
            } else if (cur_fwd && (in.btn_a || in.btn_b || in.btn_c)) {
                if (in.btn_a) { wanted_tier = 1; atk_id = (ext_moves && ext_moves->cmd_6a >= 0) ? ext_moves->cmd_6a : 207; voice_slot = 0; }
                else if (in.btn_b) { wanted_tier = 2; atk_id = (ext_moves && ext_moves->cmd_6b >= 0) ? ext_moves->cmd_6b : 208; voice_slot = 1; }
                else { wanted_tier = 3; atk_id = (ext_moves && ext_moves->cmd_6c >= 0) ? ext_moves->cmd_6c : 209; voice_slot = 2; }
            } else {
                bool close_range = (std::abs(opponent_x - x) < 115.0f);
                if (in.btn_a) { wanted_tier = 1; atk_id = profile->p_5a; voice_slot = 0; }
                else if (in.btn_b) { wanted_tier = 2; atk_id = (close_range && ext_moves && ext_moves->close_5b >= 0) ? ext_moves->close_5b : profile->p_5b; voice_slot = 1; }
                else if (in.btn_c) { wanted_tier = 3; atk_id = profile->p_5c; voice_slot = 2; }
                else if (cur_back && ext_moves && ext_moves->taunt >= 0) { wanted_tier = 1; atk_id = ext_moves->taunt; voice_slot = 5; }
                else if (close_range && profile->p_throw >= 0) { wanted_tier = 3; atk_id = profile->p_throw; voice_slot = 2; }
                else { wanted_tier = 3; atk_id = profile->p_5d; voice_slot = 3; }
            }

            if (is_cancel && wanted_tier <= move_tier) return false;

            if (wanted_tier == 5) {
                int lv_fx = (power >= 3000) ? 2 : ((power >= 2000) ? 1 : 0);
                power -= 1000;
                super_freeze = 14 + lv_fx * 4;
                if (lv_fx == 2) {
                    fx.spawn_spark(70, x, y - 95.0f, facing_right);
                    fx.spawn_spark(71, x, y - 95.0f, facing_right);
                } else if (lv_fx == 1) {
                    fx.spawn_spark(68, x, y - 95.0f, facing_right);
                    fx.spawn_spark(69, x, y - 95.0f, facing_right);
                } else {
                    fx.spawn_spark(1, x, y - 95.0f, facing_right);
                    fx.spawn_spark(67, x, y - 95.0f, facing_right);
                }
                spawn_char_aura(lv_fx, x, y - 80.0f);
                std::string ln_inst = to_lower_str(char_name);
                if (ln_inst == "mai" || ln_inst == "misuzu" || ln_inst == "exnanase" || ln_inst == "mishio") {
                    install_timer = 480;
                }
                sounds.play(sounds.se_super ? sounds.se_super : sounds.se_special);
            } else if (wanted_tier == 4) {
                add_power(45);
                sounds.play(sounds.se_special ? sounds.se_special : sounds.se_swing);
            } else if (!exe_rules) {
                sounds.play(sounds.se_swing);
            }

            bool has_exe_sub = false;
            if (exe_rules) {
                for (int ri = 0; ri < exe_rules->count; ++ri) {
                    if (exe_rules->rules[ri].move_pat_id == atk_id && exe_rules->rules[ri].sub_pat_id >= 400) {
                        has_exe_sub = true;
                        break;
                    }
                }
            }
            if (!has_exe_sub && spawn_kind > 0) {
                pending_proj_spawn = true;
                pending_proj_kind = spawn_kind;
                pending_proj_delay = (spawn_kind == 5) ? 6 : 5;
            } else {
                pending_proj_spawn = false;
            }
            const efz::ExeMoveData* emd = efz::find_exe_move_data(to_lower_str(char_name), atk_id);
            if (emd) {
                float dir = facing_right ? 1.0f : -1.0f;
                if (emd->vx != 0.0f) vx = dir * emd->vx;
                else if (grounded) vx = launch_vx;
                if (emd->vy < -1.5f && grounded) {
                    vy = emd->vy;
                    grounded = false;
                }
            } else if (grounded) {
                vx = launch_vx;
            }
            chain_depth = 0;
            last_eff_pat_id = -1;
            dash_frames = 0;
            move_tier = wanted_tier;
            set_pattern_by_index(find_attack_pattern(atk_id), true);
            if (!exe_rules || wanted_tier >= 4) play_voice(voice_slot);
            return true;
        };

        // Instant Charge (IC) cancel: L + R using Red/Blue RF gauge (or 1000 SP fallback)
        if (!round_over && in.btn_dash && in.btn_sp && (rf_cycle >= 1 || power >= 1000) && hp > 0 && stun_frames == 0 && action_locked) {
            bool blue_ic = (rf_cycle == 2);
            if (rf_cycle >= 1) { rf_gauge = 0; rf_cycle = 0; }
            else { power -= 1000; }
            action_locked = false;
            move_tier = 0;
            dash_frames = 0;
            super_freeze = blue_ic ? 16 : 12;
            if (blue_ic) wakeup_invuln = std::max(wakeup_invuln, 8);
            fx.spawn_spark(blue_ic ? 52 : 72, x, y - 80.0f, facing_right);
            spawn_char_aura(3, x, y - 75.0f);
            sounds.play(sounds.se_special ? sounds.se_special : sounds.se_confirm);
            set_pattern_by_id((grounded && find_pattern_index(171) >= 0) ? 171 : (grounded ? 0 : 9), false);
        }

        if (stun_frames > 0) {
            stun_frames--;
            vx *= 0.86f;
            if (flash_guard && in.btn_d && hp > 0 && stun_frames > 2) {
                int32_t rg_pat = !grounded ? 170 : (in.down ? 169 : 168);
                if (find_pattern_index(rg_pat) >= 0) {
                    stun_frames = 3;
                    flash_guard = false;
                    recoil_window = 10;
                    add_power(180);
                    rf_gauge = std::min(1000, rf_gauge + 160);
                    guard_gauge = std::min(1000, guard_gauge + 120);
                    fx.spawn_spark(17, x, y - 72.0f, facing_right);
                    fx.spawn_spark(40, x, y - 72.0f, facing_right);
                    sounds.play(sounds.se_guard ? sounds.se_guard : sounds.se_confirm);
                    set_pattern_by_id(rg_pat, true);
                }
            }
            // Air recovery when airborne near end of hitstun
            if (!grounded && hp > 0 && stun_frames <= 6 && any_atk) {
                stun_frames = 0;
                action_locked = false;
                move_tier = 0;
                vy = -4.5f;
                vx = facing_right ? -3.0f : 3.0f;
                fx.spawn_spark(8, x, y - 50.0f, facing_right);
                set_pattern_by_id((find_pattern_index(167) >= 0) ? 167 : 9, false);
            } else if (stun_frames == 0 && hp > 0) {
                action_locked = false;
                move_tier = 0;
                set_pattern_by_id(grounded ? 0 : 9, false);
            }
        } else if (!round_over && action_locked && any_atk && pat_idx >= 0 &&
                   static_cast<size_t>(pat_idx) < pat.patterns.size() && frame_idx >= 2 &&
                   efz::find_exe_hook(to_lower_str(char_name), pat.patterns[static_cast<size_t>(pat_idx)].id, 2) != nullptr) {
            // Authentic EFZ.exe v[6] Special Rekka / Follow-Up branch!
            const auto* rk = efz::find_exe_hook(to_lower_str(char_name), pat.patterns[static_cast<size_t>(pat_idx)].id, 2);
            if (rk && find_pattern_index(rk->p1) >= 0) {
                move_has_hit = false;
                last_eff_pat_id = -1;
                set_pattern_by_id(rk->p1, true);
            }
        } else if (!round_over && action_locked && move_has_hit && move_tier > 0 && move_tier < 5 && any_atk) {
            // Chain Combo Cancel (Gatling: Light -> Medium -> Heavy -> Special -> Super)!
            try_launch_attack(true);
        } else if (!round_over && dash_frames > 0) {
            dash_frames--;
            std::string dlname = to_lower_str(char_name);
            bool is_wing_flyer = (dlname == "misuzu" || dlname == "ayu");
            // Misuzu winged flight: transition takeoff prep (163/164) into mid-air winged flight (165/166)
            if (dlname == "misuzu" && !grounded && dash_frames == 12) {
                int32_t fly_pat = (dash_dir > 0) ? 165 : 166;
                if (find_pattern_index(fly_pat) >= 0) set_pattern_by_id(fly_pat, false);
            }
            bool is_step_fwd = (dlname == "mai" || dlname == "akiko" || dlname == "nayuki" || dlname == "mio" || dlname == "nagamori");
            float dspd = (dash_dir > 0) ? profile->dash_speed : (profile->dash_speed * 0.88f);
            vx = static_cast<float>(dash_dir) * (facing_right ? 1.0f : -1.0f) * dspd;
            if (any_atk && dash_dir > 0) {
                try_launch_attack(false);
            } else if (in.up && grounded && dash_dir > 0) {
                // Dash-jump momentum!
                dash_frames = 0;
                vy = -11.2f;
                vx = facing_right ? 5.2f : -5.2f;
                grounded = false;
                set_pattern_by_id(5, false);
            } else if (dash_frames == 0) {
                // Only the 16 L41 continuous ground-runner characters keep running while Forward is held
                if (grounded && dash_dir > 0 && cur_fwd && !is_wing_flyer && dlname != "kanna" && !is_step_fwd) {
                    dash_frames = 4;
                } else {
                    vx *= 0.45f;
                    if (grounded) {
                        fx.spawn_spark(32, x, static_cast<float>(kGroundY), facing_right);
                        set_pattern_by_id(0, false);
                    }
                }
            }
        } else if (!round_over && !action_locked) {
            if (grounded) {
                bool new_face = (opponent_x >= x);
                if (new_face != facing_right) {
                    facing_right = new_face;
                    int32_t tpat = in.down ? 8 : 16;
                    if (find_pattern_index(tpat) >= 0) set_pattern_by_id(tpat, false);
                }
            }

            if (try_launch_attack(false)) {
                // Attack started
            } else if (grounded) {
                bool want_fwd_dash  = dbl_fwd || (in.btn_dash && !cur_back);
                bool want_back_dash = dbl_back || (in.btn_dash && cur_back);
                std::string dlname = to_lower_str(char_name);
                bool is_wing_flyer = (dlname == "misuzu" || dlname == "ayu");
                if (want_fwd_dash) {
                    dash_dir = 1;
                    if (is_wing_flyer) {
                        // Misuzu (163->165) & Ayu (163) airborne winged forward flight dash
                        dash_frames = 18;
                        grounded = false;
                        vy = -4.6f;
                        set_pattern_by_id(profile->p_dashf, false);
                    } else if (dlname == "kanna") {
                        // Boss Kanna floating winged forward glide dash
                        dash_frames = 18;
                        grounded = false;
                        vy = -2.4f;
                        set_pattern_by_id(profile->p_dashf, false);
                    } else if (dlname == "akiko" || dlname == "nayuki") {
                        // Akiko warp-blur (16f) / Nayuki frog-ride (15f) burst dash
                        dash_frames = 16;
                        set_pattern_by_id(profile->p_dashf, false);
                    } else {
                        // Ground step-dash (Mai/Mio/Nagamori) & 16 L41 continuous ground runners
                        dash_frames = 14;
                        set_pattern_by_id(profile->p_dashf, false);
                    }
                    fx.spawn_spark(31, x, static_cast<float>(kGroundY), facing_right);
                    sounds.play(sounds.se_dash);
                } else if (want_back_dash) {
                    dash_dir = -1;
                    if (is_wing_flyer) {
                        // Misuzu (164->166) & Ayu (164) airborne winged backward flight dash
                        dash_frames = 16;
                        grounded = false;
                        vy = -4.4f;
                    } else if (dlname == "kanna") {
                        // Boss Kanna floating winged backward glide dash
                        dash_frames = 16;
                        grounded = false;
                        vy = -2.4f;
                    } else {
                        // All other 21 chars: keep grounded=true so built-in origin_y backflips/warps
                        // (Akane/Akiko/EXnanase/Mai/Mizuka/MizukaB/Nagamori/Nanase/Nayuki) and ground backsteps
                        // play at their exact original .pat height without double-jumping into the sky!
                        dash_frames = 14;
                    }
                    set_pattern_by_id(profile->p_dashb, false);
                    fx.spawn_spark(32, x, static_cast<float>(kGroundY), !facing_right);
                    sounds.play(sounds.se_dash);
                } else if (in.up) {
                    vy = profile->jump_vy;
                    vx = in.right ? profile->walk_fwd : (in.left ? -profile->walk_fwd : 0.0f);
                    grounded = false;
                    // EFZ.exe @ 0x40e8fd..0x40e971: 4 = Neutral Jump, 5 = Fwd Jump, 6 = Back Jump
                    int32_t jpat = cur_fwd ? 5 : (cur_back ? 6 : 4);
                    set_pattern_by_id(jpat, false);
                    sounds.play(sounds.se_jump);
                } else if (in.down) {
                    vx = 0.0f;
                    set_pattern_by_id(profile->p_crouch, false);
                } else if (in.right) {
                    vx = facing_right ? profile->walk_fwd : profile->walk_back;
                    set_pattern_by_id(facing_right ? profile->p_walkf : profile->p_walkb, false);
                } else if (in.left) {
                    vx = facing_right ? -profile->walk_back : -profile->walk_fwd;
                    set_pattern_by_id(facing_right ? profile->p_walkb : profile->p_walkf, false);
                } else {
                    vx = 0.0f;
                    set_pattern_by_id(profile->p_idle, false);
                }
            } else if (!grounded) {
                // Mid-air Double Jump (14/15/16) & Air Dash (165/166): Kanna gets 2x air-dash per jump!
                int max_air_dashes = (to_lower_str(char_name) == "kanna") ? 2 : 1;
                if (air_dash_count < max_air_dashes && (dbl_fwd || dbl_back || in.btn_dash)) {
                    air_dash_count++;
                    dash_frames = 11;
                    dash_dir = (dbl_back || (in.btn_dash && cur_back)) ? -1 : 1;
                    vy = -1.2f;
                    // EFZ.exe @ 0x4249c6/0x424b4d: 165 = Air Fwd Dash, 166 = Air Back Dash
                    set_pattern_by_id(dash_dir > 0 ? 165 : 166, false);
                    fx.spawn_spark(2, x, y - 55.0f, dash_dir > 0 ? facing_right : !facing_right);
                    sounds.play(sounds.se_dash);
                } else if (!double_jump_used && up_edge_now && vy > -5.0f) {
                    double_jump_used = true;
                    vy = profile->jump_vy * 0.90f;
                    vx = in.right ? profile->walk_fwd : (in.left ? -profile->walk_fwd : vx * 0.6f);
                    // EFZ.exe @ 0x41b732..0x41b770: 14/15/16 = Double Jump Neutral/Fwd/Back
                    int32_t djpat = cur_fwd ? 15 : (cur_back ? 16 : 14);
                    set_pattern_by_id(djpat, false);
                    fx.spawn_spark(8, x, y - 16.0f, facing_right);
                    sounds.play(sounds.se_jump);
                }
            }
        } else {
            if (grounded) vx *= 0.84f;
        }

        x += vx;
        if (!grounded) {
            y += vy;
            bool kanna_glide = (!action_locked && stun_frames == 0 && hp > 0 && in.up &&
                                to_lower_str(char_name) == "kanna" && vy > -1.0f);
            float grav_mul = (dash_frames > 0) ? 0.3f
                             : ((stun_frames > 0 && juggle_hits > 3)
                                ? (1.0f + std::min(1.6f, static_cast<float>(juggle_hits - 3) * 0.16f))
                                : (kanna_glide ? 0.30f : 1.0f));
            if (kanna_glide) {
                if (in.right) vx = std::min(3.8f, vx + 0.35f);
                else if (in.left) vx = std::max(-3.8f, vx - 0.35f);
            }
            vy += profile->gravity * grav_mul;
            if (y >= static_cast<float>(kGroundY)) {
                float land_vy = vy;
                juggle_hits = 0;
                wall_bounced = 0;
                y = static_cast<float>(kGroundY);
                vy = 0.0f;
                grounded = true;
                air_dash_count = 0;
                double_jump_used = false;
                if (hp <= 0) {
                    // Authentic EFZ KO ground impact: slam/bounce (pat 97) -> lie flat (pat 99)!
                    knocked_down = false;
                    vx *= 0.45f;
                    fx.spawn_spark(31, x, static_cast<float>(kGroundY), facing_right);
                    fx.spawn_spark(32, x, static_cast<float>(kGroundY), !facing_right);
                    if (find_pattern_index(97) >= 0) set_pattern_by_id(97, true);
                    else if (find_pattern_index(99) >= 0) set_pattern_by_id(99, true);
                } else if (knocked_down && hp > 0) {
                    knocked_down = false;
                    vx *= 0.35f;
                    stun_frames = 22;
                    wakeup_invuln = 18;
                    fx.spawn_spark(31, x, static_cast<float>(kGroundY), facing_right);
                    fx.spawn_spark(32, x, static_cast<float>(kGroundY), !facing_right);
                    if (find_pattern_index(97) >= 0) set_pattern_by_id(97, true);
                    else set_pattern_by_id(profile->p_wakeup, true);
                } else if (stun_frames == 0) {
                    if (land_vy > 3.5f) {
                        fx.spawn_spark(32, x, static_cast<float>(kGroundY), facing_right);
                    }
                    action_locked = false;
                    move_tier = 0;
                    set_pattern_by_id(profile->p_idle, false);
                }
            }
        }

        if (x < kStageMargin) x = kStageMargin;
        if (x > kStageWorldW - kStageMargin) x = kStageWorldW - kStageMargin;

        // Execute delayed character projectile / effect spawns ONLY if no EFZ.exe rule table exists
        // (prevents unrelated/substitute sprites from spawning on characters that already use EFZ.exe rules!)
        if (pending_proj_spawn) {
            pending_proj_delay--;
            if (pending_proj_delay <= 0) {
                pending_proj_spawn = false;
                float dir = facing_right ? 1.0f : -1.0f;
                if (exe_rules != nullptr) {
                    // Only keep Misuzu's Sora crow dive companion trigger if not already diving
                    if (pending_proj_kind == 1 && companion_mode == 1 && crow_dive_idx >= 0 && !crow_diving) {
                        spawn_sub_entity(crow_dive_idx, crow_x, crow_y, dir * 8.2f, 1.2f, 2, 55, 45, false, false);
                        crow_diving = true;
                    }
                } else if (pending_proj_kind == 1) {
                    if (companion_mode == 1 && crow_dive_idx >= 0) {
                        spawn_sub_entity(crow_dive_idx, crow_x, crow_y, dir * 8.2f, 1.2f, 2, 55, 45, false, false);
                        crow_diving = true;
                    } else if (proj1_pat_idx >= 0) {
                        spawn_sub_entity(proj1_pat_idx, x + dir * 56.0f, y - 82.0f, dir * 6.8f, 0.0f, 1, 75, 45, false, true);
                    }
                } else if (pending_proj_kind == 2 && proj2_pat_idx >= 0) {
                    // QCB Secondary Projectile / Slash Wave
                    spawn_sub_entity(proj2_pat_idx, x + dir * 48.0f, y - 76.0f, dir * 5.2f, 0.0f, 2, 65, 40, false, false);
                } else if (pending_proj_kind == 3 && atk_fx_idx >= 0) {
                    // DP Rising Burst Effect
                    spawn_sub_entity(atk_fx_idx, x + dir * 32.0f, y - 96.0f, dir * 1.5f, -2.5f, 1, 32, 35, false, false);
                } else if (pending_proj_kind == 4 && proj2_pat_idx >= 0) {
                    // DD Ground Trap / Pillar
                    spawn_sub_entity(proj2_pat_idx, x + dir * 95.0f, static_cast<float>(kGroundY) - 48.0f, 0.0f, 0.0f, 2, 75, 45, false, false);
                } else if (pending_proj_kind == 5) {
                    // Super Move Multi-Hit Barrage!
                    int32_t sp_fx = (super_fx_idx >= 0) ? super_fx_idx : proj1_pat_idx;
                    if (sp_fx >= 0) {
                        spawn_sub_entity(sp_fx, x + dir * 64.0f, y - 86.0f, dir * 8.0f, 0.0f, 4, 85, 55, false, true);
                        if (atk_fx_idx >= 0 && atk_fx_idx != sp_fx) {
                            spawn_sub_entity(atk_fx_idx, x + dir * 30.0f, y - 90.0f, dir * 2.0f, -0.8f, 1, 45, 30, true, false);
                        }
                    }
                } else if (pending_proj_kind == 6 && atk_fx_idx >= 0) {
                    // Heavy attack signature character visual aura/effect (e.g. Nagamori red music note!)
                    spawn_sub_entity(atk_fx_idx, x + dir * 44.0f, y - 84.0f, dir * 1.8f, -0.5f, 0, 26, 0, true, false);
                }
            }
        }

        // Update active character SubEntities (projectiles / musical notes / waves)
        for (size_t i = 0; i < sub_entities.size(); ) {
            auto& e = sub_entities[i];
            if (e.tracks_opp && !e.visual_only) {
                float dx_opp = opponent_x - e.x;
                if (std::abs(dx_opp) > 12.0f) {
                    e.vx += (dx_opp > 0.0f ? 0.16f : -0.16f);
                    e.vx = std::max(-9.0f, std::min(9.0f, e.vx));
                }
            }
            e.vx += e.ax;
            e.x += e.vx;
            e.y += e.vy;
            e.vy += e.gravity;
            if (e.gnd_check && e.y > static_cast<float>(kGroundY)) {
                e.y = static_cast<float>(kGroundY);
                if (e.vy > 1.5f) e.vy = -e.vy * 0.45f;
                else e.vy = 0.0f;
            }
            e.life--;
            if (e.hit_cooldown > 0) e.hit_cooldown--;
            bool dead = (e.life <= 0) || (e.x < 0.0f) || (e.x > kStageWorldW);
            if (!dead && e.pat_idx >= 0 && static_cast<size_t>(e.pat_idx) < pat.patterns.size()) {
                const auto& eanim = pat.patterns[static_cast<size_t>(e.pat_idx)];
                if (!eanim.frames.empty()) {
                    const auto& cur_ef = eanim.frames[static_cast<size_t>(e.frame_idx)];
                    int32_t edur = std::max<int32_t>(1, cur_ef.duration);
                    e.frame_timer++;
                    // Authentic EFZ trigger-hold skip (110/852 sub-entities like Misuzu crow/feathers 403..408 have dur=480 wait frames):
                    // trigger attack frames when reaching opponent, touching ground, or after 18f travel!
                    bool hold_trigger = (edur >= 60 && cur_ef.hitboxes.empty() &&
                                         e.frame_idx + 1 < static_cast<int32_t>(eanim.frames.size())) &&
                                        ((e.gnd_check && e.y >= static_cast<float>(kGroundY) - 2.0f) ||
                                         std::abs(opponent_x - e.x) < 115.0f ||
                                         e.frame_timer >= 18);
                    if (hold_trigger) {
                        int rem_dur = 0;
                        for (size_t rk = static_cast<size_t>(e.frame_idx + 1); rk < eanim.frames.size(); ++rk) {
                            rem_dur += std::min<int32_t>(30, std::max<int32_t>(1, eanim.frames[rk].duration));
                        }
                        e.life = std::max(e.life, rem_dur + 8);
                        e.vx *= 0.25f;
                    }
                    if (e.frame_timer >= edur || hold_trigger) {
                        e.frame_timer = 0;
                        e.frame_idx++;
                        if (e.frame_idx >= static_cast<int32_t>(eanim.frames.size())) {
                            if (e.next_sub_pat >= 400 && e.sub_chain_depth < 3) {
                                int32_t np_idx = find_pattern_index(e.next_sub_pat);
                                if (np_idx >= 0) {
                                    const auto* np_phys = efz::find_exe_sub_physics(to_lower_str(char_name), e.next_sub_pat);
                                    const auto& np_anim = pat.patterns[static_cast<size_t>(np_idx)];
                                    int np_hb = 0, np_dmg = 0, np_dur = 0;
                                    for (const auto& nf : np_anim.frames) {
                                        if (!nf.hitboxes.empty()) np_hb++;
                                        if (nf.damage > np_dmg) np_dmg = nf.damage;
                                        np_dur += std::max<int32_t>(1, nf.duration);
                                    }
                                    e.pat_idx = np_idx;
                                    e.frame_idx = 0;
                                    e.frame_timer = 0;
                                    e.sub_chain_depth++;
                                    e.next_sub_pat = np_phys ? np_phys->next_sub_pat : -1;
                                    e.life = std::max(e.life, std::min(160, std::max(42, np_dur + 4)));
                                    if (np_hb > 0 || np_dmg > 0) {
                                        e.visual_only = false;
                                        e.hits_left = std::max(e.hits_left, std::max(1, std::min(12, np_hb)));
                                        e.bonus_damage = std::max(e.bonus_damage, np_dmg > 0 ? np_dmg : 300);
                                    }
                                    if (np_phys) {
                                        float ndir = e.facing_right ? 1.0f : -1.0f;
                                        if (np_phys->vx != 0.0f) e.vx = ndir * std::abs(np_phys->vx) * 0.85f;
                                        if (np_phys->vy != 0.0f) e.vy = -np_phys->vy * 0.75f;
                                        e.tracks_opp = (np_phys->flags & 1) != 0;
                                        e.gnd_check  = (np_phys->flags & 2) != 0;
                                        e.blend_mode = static_cast<uint8_t>((np_phys->flags >> 2) & 3);
                                        e.z_behind   = (np_phys->flags & 16) != 0;
                                    }
                                } else {
                                    dead = true;
                                }
                            } else if (e.loop_anim) {
                                e.frame_idx = 0;
                            } else {
                                dead = true;
                            }
                        }
                    }
                }
            }
            if (dead) {
                if (e.pat_idx >= 0 && static_cast<size_t>(e.pat_idx) < pat.patterns.size()) {
                    int32_t dead_pid = pat.patterns[static_cast<size_t>(e.pat_idx)].id;
                    spawn_sub_children(dead_pid, 0, e.x, e.y, e.facing_right, e.sub_chain_depth);
                }
                if (e.pat_idx == crow_dive_idx || companion_mode == 2) {
                    crow_diving = false;
                    if (companion_mode == 2) { crow_x = e.x; crow_y = static_cast<float>(kGroundY); }
                }
                sub_entities.erase(sub_entities.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                ++i;
            }
        }

        // Update persistent character companions & signature auras (Misuzu crow, Minagi Michiru, Nagamori red note!)
        if (companion_mode > 0 && crow_pat_idx >= 0) {
            crow_tick++;
            float target_cx = x + (facing_right ? -56.0f : 56.0f);
            float target_cy = y - 134.0f;
            if (companion_mode == 1) {
                // Misuzu's Sora crow: gentle hover behind head
                target_cy = y - 134.0f + std::sin(static_cast<float>(crow_tick) * 0.055f) * 5.0f;
            } else if (companion_mode == 2) {
                // Minagi's Michiru: follows behind on the ground!
                target_cx = x + (facing_right ? -76.0f : 76.0f);
                target_cy = static_cast<float>(kGroundY);
            } else if (companion_mode == 3) {
                // Nagamori's glowing Red Musical Note: gently orbits behind shoulder!
                target_cx = x + (facing_right ? -44.0f : 44.0f) + std::cos(static_cast<float>(crow_tick) * 0.06f) * 12.0f;
                target_cy = y - 122.0f + std::sin(static_cast<float>(crow_tick) * 0.08f) * 10.0f;
            }
            crow_x += (target_cx - crow_x) * 0.075f;
            crow_y += (target_cy - crow_y) * 0.075f;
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

        // Fire exact EFZ.exe-extracted per-move rules (strictly 1 clean sub-entity per move, zero normal-move fireball spam!)
        if (exe_rules && pat_idx >= 0 && static_cast<size_t>(pat_idx) < pat.patterns.size()) {
            int32_t cur_pid = pat.patterns[static_cast<size_t>(pat_idx)].id;
            if (cur_pid >= 200 && (cur_pid != last_rule_pat_id || frame_idx != last_rule_frame)) {
                bool is_new_move = (cur_pid != last_rule_pat_id);
                last_rule_pat_id = cur_pid;
                last_rule_frame = frame_idx;
                int spawned_sub_this_frame = 0;
                bool played_se_this_frame = false;
                bool played_vo_this_frame = false;
                for (int ri = 0; ri < exe_rules->count; ++ri) {
                    const auto& rule = exe_rules->rules[ri];
                    if (rule.move_pat_id != cur_pid) continue;
                    if (rule.trigger_frame == frame_idx) {
                        if (!played_se_this_frame && rule.se_id >= 0 && (is_new_move || frame_idx > 0)) {
                            sounds.play_id(rule.se_id);
                            played_se_this_frame = true;
                        }
                        if (!played_vo_this_frame && rule.voice_id >= 0 && cur_pid < 250) {
                            play_voice(static_cast<size_t>(rule.voice_id));
                            played_vo_this_frame = true;
                        }
                        if (spawned_sub_this_frame < 2 && rule.sub_pat_id >= 400) {
                            int32_t sp_idx = find_pattern_index(rule.sub_pat_id);
                            if (sp_idx >= 0 && static_cast<size_t>(sp_idx) < pat.patterns.size()) {
                                const auto& sp_anim = pat.patterns[static_cast<size_t>(sp_idx)];
                                bool has_hb = false;
                                int max_d = 35;
                                int max_w = 0, max_h = 0, total_dur = 0;
                                bool ground_anchored = false;
                                for (const auto& sf : sp_anim.frames) {
                                    if (!sf.hitboxes.empty() && sf.damage > 0) { has_hb = true; max_d = std::max(max_d, sf.damage); }
                                    max_w = std::max(max_w, sf.width);
                                    max_h = std::max(max_h, sf.height);
                                    total_dur += std::max<int32_t>(1, sf.duration);
                                    if (sf.height >= 55 && sf.origin_y >= (sf.height * 75) / 100) {
                                        ground_anchored = true;
                                    }
                                }
                                // Skip tiny <=6x6 invisible helper markers (e.g. Ikumi pat 402 4x1 red dot)
                                if (!has_hb && max_w <= 6 && max_h <= 6) {
                                    continue;
                                }
                                float dir = facing_right ? 1.0f : -1.0f;
                                std::string lname = to_lower_str(char_name);
                                bool opp_x_spawn = (rule.dx == 28 && efz::find_exe_hook(lname, cur_pid, 3) != nullptr);
                                float sx = opp_x_spawn ? opponent_x : (x + dir * static_cast<float>(rule.dx * kScale));
                                float sy = ground_anchored ? static_cast<float>(kGroundY)
                                                           : (y - static_cast<float>(rule.dy * kScale));
                                const efz::ExeSubPhysics* sp_phys = efz::find_exe_sub_physics(lname, rule.sub_pat_id);
                                if (cur_pid < 250) {
                                    spawn_sub_entity(sp_idx, sx, sy, 0.0f, 0.0f, 0, 20, 0, true, false);
                                } else if (companion_mode == 2 && rule.sub_pat_id >= 404 && rule.sub_pat_id <= 468) {
                                    // Minagi puppet Michiru launches directly from her standing position on the ground!
                                    bool is_aa = (rule.sub_pat_id >= 410 && rule.sub_pat_id <= 412);
                                    float mvx = dir * (cur_pid >= 300 ? 6.2f : (is_aa ? 3.8f : 5.4f));
                                    float mvy = is_aa ? -4.2f : 0.0f;
                                    int hits  = (cur_pid >= 300 || rule.sub_pat_id == 413) ? 4 : 2;
                                    int life  = 70;
                                    spawn_sub_entity(sp_idx, crow_x, static_cast<float>(kGroundY), mvx, mvy, hits, life, std::max(30, max_d), false, false);
                                    if (is_aa && !sub_entities.empty()) sub_entities.back().gravity = 0.24f;
                                    crow_diving = true;
                                } else {
                                    bool has_hold_wait = false;
                                    for (size_t hi = 0; hi + 1 < sp_anim.frames.size(); ++hi) {
                                        if (sp_anim.frames[hi].duration >= 60 && sp_anim.frames[hi].hitboxes.empty()) {
                                            has_hold_wait = true; break;
                                        }
                                    }
                                    bool is_ground_pillar = !has_hold_wait && ground_anchored && (max_h > (max_w * 13) / 10 || max_h >= 140 || sp_anim.frames.size() >= 30);
                                    bool is_proj = (has_hb || has_hold_wait) && !is_ground_pillar && (sp_anim.frames.size() <= 28);
                                    float svx = (sp_phys && sp_phys->vx != 0.0f) ? (dir * std::abs(sp_phys->vx) * 0.85f)
                                                                                 : (is_proj ? (dir * (cur_pid >= 300 ? 6.4f : 5.4f)) : 0.0f);
                                    float svy = (sp_phys && sp_phys->vy != 0.0f) ? (-sp_phys->vy * 0.75f) : 0.0f;
                                    int hb_cnt = 0;
                                    for (const auto& sf2 : sp_anim.frames) { if (!sf2.hitboxes.empty()) hb_cnt++; }
                                    int hits  = has_hb ? std::max(1, std::min(12, (cur_pid >= 300 ? std::max(4, hb_cnt) : (is_ground_pillar ? std::max(3, hb_cnt) : std::max(1, hb_cnt))))) : 0;
                                    int life  = (is_proj || (sp_phys && (sp_phys->vx != 0.0f || sp_phys->vy != 0.0f)))
                                                ? std::max(55, std::min(140, total_dur))
                                                : std::max(28, std::min(140, total_dur));
                                    spawn_sub_entity(sp_idx, sx, sy, svx, svy, hits, life, max_d, !has_hb, is_proj && sp_anim.frames.size() <= 10);
                                    if (sp_phys && !sub_entities.empty()) {
                                        auto& se_ref = sub_entities.back();
                                        se_ref.ax = dir * sp_phys->ax * 0.5f;
                                        se_ref.gravity = (sp_phys->ay > 0.01f) ? (sp_phys->ay * 0.65f) : 0.0f;
                                        se_ref.tracks_opp = (sp_phys->flags & 1) != 0;
                                        se_ref.gnd_check  = (sp_phys->flags & 2) != 0;
                                        se_ref.blend_mode = static_cast<uint8_t>((sp_phys->flags >> 2) & 3);
                                        se_ref.z_behind   = (sp_phys->flags & 16) != 0;
                                        se_ref.next_sub_pat = sp_phys->next_sub_pat;
                                    }
                                }
                                spawned_sub_this_frame++;
                                pending_proj_spawn = false;
                            }
                        }
                    }
                }
                // Complete fallback coverage for all 146 specials/supers lacking an explicit EFZ.exe table row
                if (spawned_sub_this_frame == 0 && cur_pid >= 250) {
                    std::string lname = to_lower_str(char_name);
                    if (const auto* fb = efz::find_fallback_skill_rule(lname, cur_pid)) {
                        if (fb->trigger_frame == frame_idx) {
                            int32_t sp_idx = find_pattern_index(fb->sub_pat_id);
                            if (sp_idx >= 0 && static_cast<size_t>(sp_idx) < pat.patterns.size()) {
                                const auto& sp_anim = pat.patterns[static_cast<size_t>(sp_idx)];
                                bool has_hb = false, ground_anchored = false, has_hold_wait = false;
                                int max_d = 40, max_w = 0, max_h = 0, total_dur = 0, hb_cnt = 0;
                                for (size_t hi = 0; hi < sp_anim.frames.size(); ++hi) {
                                    const auto& sf = sp_anim.frames[hi];
                                    if (!sf.hitboxes.empty() && sf.damage > 0) { has_hb = true; hb_cnt++; max_d = std::max(max_d, sf.damage); }
                                    max_w = std::max(max_w, sf.width);
                                    max_h = std::max(max_h, sf.height);
                                    total_dur += std::min<int32_t>(30, std::max<int32_t>(1, sf.duration));
                                    if (sf.height >= 55 && sf.origin_y >= (sf.height * 75) / 100) ground_anchored = true;
                                    if (hi + 1 < sp_anim.frames.size() && sf.duration >= 60 && sf.hitboxes.empty()) has_hold_wait = true;
                                }
                                float dir = facing_right ? 1.0f : -1.0f;
                                float sx = x + dir * static_cast<float>(fb->dx * kScale);
                                float sy = ground_anchored ? static_cast<float>(kGroundY) : (y - static_cast<float>(fb->dy * kScale));
                                const efz::ExeSubPhysics* sp_phys = efz::find_exe_sub_physics(lname, fb->sub_pat_id);
                                bool is_ground_pillar = !has_hold_wait && ground_anchored && (max_h > (max_w * 13) / 10 || max_h >= 140 || sp_anim.frames.size() >= 30);
                                bool is_proj = (has_hb || has_hold_wait) && !is_ground_pillar && (sp_anim.frames.size() <= 28);
                                float svx = (sp_phys && sp_phys->vx != 0.0f) ? (dir * std::abs(sp_phys->vx) * 0.85f)
                                                                             : (is_proj ? (dir * (cur_pid >= 300 ? 6.4f : 5.4f)) : 0.0f);
                                float svy = (sp_phys && sp_phys->vy != 0.0f) ? (-sp_phys->vy * 0.75f) : 0.0f;
                                int hits = has_hb ? std::max(1, std::min(12, cur_pid >= 300 ? std::max(4, hb_cnt) : std::max(1, hb_cnt))) : 1;
                                int life = std::max(45, std::min(140, total_dur + 12));
                                spawn_sub_entity(sp_idx, sx, sy, svx, svy, hits, life, max_d, false, is_proj && sp_anim.frames.size() <= 10);
                                if (sp_phys && !sub_entities.empty()) {
                                    auto& se_ref = sub_entities.back();
                                    se_ref.ax = dir * sp_phys->ax * 0.5f;
                                    se_ref.gravity = (sp_phys->ay > 0.01f) ? (sp_phys->ay * 0.65f) : 0.0f;
                                    se_ref.tracks_opp = (sp_phys->flags & 1) != 0;
                                    se_ref.gnd_check  = (sp_phys->flags & 2) != 0;
                                    se_ref.blend_mode = static_cast<uint8_t>((sp_phys->flags >> 2) & 3);
                                    se_ref.z_behind   = (sp_phys->flags & 16) != 0;
                                    se_ref.next_sub_pat = sp_phys->next_sub_pat;
                                }
                                pending_proj_spawn = false;
                            }
                        }
                    }
                }
            }
        }

        const auto& anim = pat.patterns[static_cast<size_t>(pat_idx)];
        if (anim.frames.empty()) return;

        // Fire exact EFZ.exe 0x407100 global effect.pat overlay & SE for this move!
        if (anim.id >= 200 && anim.id != last_eff_pat_id) {
            if (const efz::ExeMoveData* emd = efz::find_exe_move_data(to_lower_str(char_name), anim.id)) {
                if (frame_idx >= emd->eff_frame) {
                    last_eff_pat_id = anim.id;
                    if (emd->eff_pat_id >= 0) {
                        float dir = facing_right ? 1.0f : -1.0f;
                        fx.spawn_spark(emd->eff_pat_id, x + dir * 24.0f, y - 78.0f, facing_right);
                    }
                    if (emd->se_id >= 0) {
                        sounds.play_id(emd->se_id);
                    }
                }
            }
        }

        // EFZ pat 60 (airborne launch/KO): frame 1 holds dur=170 while rising; once falling (vy > 0.5),
        // advance into the horizontal tumble frames (2..end) before slamming into the ground!
        if (!grounded && anim.id >= 59 && anim.id <= 67 && frame_idx == 1 &&
            anim.frames.size() > 2 && anim.frames[1].duration >= 60 && vy > 0.5f) {
            frame_idx = 2;
            frame_timer = 0;
        }
        const auto& f = anim.frames[static_cast<size_t>(frame_idx)];
        int32_t dur = std::max<int32_t>(1, f.duration);
        frame_timer++;
        if (frame_timer >= dur) {
            frame_timer = 0;
            frame_idx++;
            if (frame_idx >= static_cast<int32_t>(anim.frames.size())) {
                if (anim.id == 97 || anim.id == 98) {
                    // Ground slam/bounce finished: KO stays lying flat in pat 99; alive wakes up in pat 96!
                    vx = 0.0f;
                    if (hp <= 0 && find_pattern_index(99) >= 0) {
                        set_pattern_by_id(99, true);
                    } else if (hp > 0) {
                        set_pattern_by_id(profile ? profile->p_wakeup : 96, true);
                    } else {
                        frame_idx = static_cast<int32_t>(anim.frames.size()) - 1;
                    }
                } else if (stun_frames > 0 || hp <= 0) {
                    frame_idx = static_cast<int32_t>(anim.frames.size()) - 1;
                } else if (action_locked) {
                    const efz::ExeMoveData* emd = efz::find_exe_move_data(to_lower_str(char_name), anim.id);
                    if (emd && emd->next_pat_id >= 200 && chain_depth < 3 &&
                        find_pattern_index(emd->next_pat_id) >= 0) {
                        // Seamless EFZ.exe multi-phase move follow-up (e.g. startup -> strike -> finish)!
                        chain_depth++;
                        last_eff_pat_id = -1;
                        move_has_hit = false;
                        if (const efz::ExeMoveData* nemd = efz::find_exe_move_data(to_lower_str(char_name), emd->next_pat_id)) {
                            float dir = facing_right ? 1.0f : -1.0f;
                            if (nemd->vx != 0.0f) vx = dir * nemd->vx;
                            if (nemd->vy < -1.5f && grounded) { vy = nemd->vy; grounded = false; }
                        }
                        set_pattern_by_id(emd->next_pat_id, true);
                    } else {
                        chain_depth = 0;
                        action_locked = false;
                        move_tier = 0;
                        set_pattern_by_id(grounded ? 0 : 9, false);
                    }
                } else {
                    frame_idx = 0;
                }
            }
        }
    }

    void draw_silhouette_shadow(SDL_Renderer* ren, SDL_Texture* tex, int draw_x, int tex_w, int tex_h,
                                int ground_sy, float air_h, bool face_r, int cam_x_px) const {
        if (!tex || tex_w <= 0 || tex_h <= 0) return;
        float shrink = std::max(0.45f, 1.0f - air_h / 300.0f);
        int sh_w = std::max(8, static_cast<int>(static_cast<float>(tex_w * kScale) * shrink));
        int sh_h = std::max(8, static_cast<int>(static_cast<float>(tex_h * kScale) * 0.24f * shrink));
        int full_w = tex_w * kScale;
        int sx = (draw_x - cam_x_px) + (full_w - sh_w) / 2;
        int sy = ground_sy - sh_h / 3;
        SDL_Rect sdst{sx, sy, sh_w, sh_h};
        Uint8 alpha = static_cast<Uint8>(std::max(45.0f, 118.0f * shrink));
        SDL_SetTextureColorMod(tex, 0, 0, 0);
        SDL_SetTextureAlphaMod(tex, alpha);
        SDL_RendererFlip sflip = static_cast<SDL_RendererFlip>(
            (face_r ? SDL_FLIP_NONE : SDL_FLIP_HORIZONTAL) | SDL_FLIP_VERTICAL);
        SDL_Rect ssrc{0, 0, tex_w, tex_h};
        SDL_RenderCopyEx(ren, tex, &ssrc, &sdst, 0.0, nullptr, sflip);
        SDL_SetTextureAlphaMod(tex, 255);
        SDL_SetTextureColorMod(tex, 255, 255, 255);
    }

    void render(SDL_Renderer* ren, bool show_boxes, int cam_x_px, int cam_y_px) const {
        // Render Misuzu's crow (Sora) using exact frame origin_x / origin_y (zero wing-flap jitter!)
        if (companion_mode > 0 && crow_pat_idx >= 0 && !crow_diving) {
            const auto& canim = pat.patterns[static_cast<size_t>(crow_pat_idx)];
            if (!canim.frames.empty()) {
                const auto& cf = canim.frames[static_cast<size_t>(crow_frame_idx)];
                if (cf.image_index >= 0 && static_cast<size_t>(cf.image_index) < textures.size() &&
                    textures[static_cast<size_t>(cf.image_index)]) {
                    SDL_Texture* ctex = textures[static_cast<size_t>(cf.image_index)];
                    int tw = 0, th = 0;
                    SDL_QueryTexture(ctex, nullptr, nullptr, &tw, &th);
                    int cw = (cf.width > 0 && cf.width <= tw) ? cf.width : tw;
                    int ch = (cf.height > 0 && cf.height <= th) ? cf.height : th;
                    SDL_Rect csrc{0, 0, cw, ch};
                    int cdx = (facing_right
                        ? static_cast<int>(crow_x) - cf.origin_x * kScale
                        : static_cast<int>(crow_x) - (cw - cf.origin_x) * kScale) - cam_x_px;
                    int cdy = static_cast<int>(crow_y) - cf.origin_y * kScale - cam_y_px;
                    SDL_Rect cdst{cdx, cdy, cw * kScale, ch * kScale};
                    SDL_RendererFlip cflip = facing_right ? SDL_FLIP_NONE : SDL_FLIP_HORIZONTAL;
                    SDL_RenderCopyEx(ren, ctex, &csrc, &cdst, 0.0, nullptr, cflip);
                }
            }
        }

        // Render translucent dash afterimage ghosts
        for (const auto& g : ghosts) {
            if (g.life <= 0 || g.img_idx < 0 || static_cast<size_t>(g.img_idx) >= textures.size()) continue;
            SDL_Texture* gt = textures[static_cast<size_t>(g.img_idx)];
            if (!gt) continue;
            int gw = 0, gh = 0;
            SDL_QueryTexture(gt, nullptr, nullptr, &gw, &gh);
            int gdx = (g.fr ? static_cast<int>(g.gx) - g.ox * kScale : static_cast<int>(g.gx) - (gw - g.ox) * kScale) - cam_x_px;
            int gdy = static_cast<int>(g.gy) - g.oy * kScale - cam_y_px;
            SDL_Rect gdst{gdx, gdy, gw * kScale, gh * kScale};
            SDL_SetTextureColorMod(gt, 180, 200, 255);
            SDL_SetTextureAlphaMod(gt, static_cast<Uint8>(g.life * 14));
            SDL_RenderCopyEx(ren, gt, nullptr, &gdst, 0.0, nullptr, g.fr ? SDL_FLIP_NONE : SDL_FLIP_HORIZONTAL);
            SDL_SetTextureAlphaMod(gt, 255);
            SDL_SetTextureColorMod(gt, 255, 255, 255);
        }

        auto render_sub_layer = [&](bool want_behind) {
            for (const auto& e : sub_entities) {
                if (e.z_behind != want_behind) continue;
                if (e.pat_idx < 0 || static_cast<size_t>(e.pat_idx) >= pat.patterns.size()) continue;
                const auto& eanim = pat.patterns[static_cast<size_t>(e.pat_idx)];
                if (eanim.frames.empty()) continue;
                const auto& ef = eanim.frames[static_cast<size_t>(e.frame_idx)];
                if (ef.image_index < 0 || static_cast<size_t>(ef.image_index) >= textures.size()) continue;
                SDL_Texture* etex = textures[static_cast<size_t>(ef.image_index)];
                if (!etex) continue;
                int tw = 0, th = 0;
                SDL_QueryTexture(etex, nullptr, nullptr, &tw, &th);
                int ew = (ef.width > 0 && ef.width <= tw) ? ef.width : tw;
                int eh = (ef.height > 0 && ef.height <= th) ? ef.height : th;
                SDL_Rect esrc{0, 0, ew, eh};
                int edx = (e.facing_right
                    ? static_cast<int>(e.x) - ef.origin_x * kScale
                    : static_cast<int>(e.x) - (ew - ef.origin_x) * kScale) - cam_x_px;
                int edy = static_cast<int>(e.y) - ef.origin_y * kScale - cam_y_px;
                SDL_Rect edst{edx, edy, ew * kScale, eh * kScale};
                SDL_SetTextureColorMod(etex, 255, 255, 255);
                bool spr_add = (ef.image_index >= 0 && static_cast<size_t>(ef.image_index) < pack.sprites.size() &&
                                pack.sprites[static_cast<size_t>(ef.image_index)].additive_hint);
                bool add_sub = (e.blend_mode == 1) || spr_add || (e.visual_only && move_tier == 5);
                Uint8 sub_alpha = (e.blend_mode == 2) ? 145 : (add_sub ? 210 : (e.visual_only ? 215 : 255));
                SDL_SetTextureAlphaMod(etex, sub_alpha);
                if (add_sub) SDL_SetTextureBlendMode(etex, SDL_BLENDMODE_ADD);
                SDL_RenderCopyEx(ren, etex, &esrc, &edst, 0.0, nullptr, e.facing_right ? SDL_FLIP_NONE : SDL_FLIP_HORIZONTAL);
                if (add_sub && !spr_add) SDL_SetTextureBlendMode(etex, SDL_BLENDMODE_BLEND);
                SDL_SetTextureAlphaMod(etex, 255);
            }
        };
        render_sub_layer(true);

        const efz::PatFrame* f = current_frame();
        if (!f) return;
        if (f->image_index < 0 || static_cast<size_t>(f->image_index) >= textures.size()) return;
        SDL_Texture* tex = textures[static_cast<size_t>(f->image_index)];
        if (!tex) return;

        int draw_x, draw_y, tex_w, tex_h;
        get_draw_origin(draw_x, draw_y, tex_w, tex_h);

        // Authentic EFZ human-shaped dynamic shadow projected from current sprite onto ground!
        draw_silhouette_shadow(ren, tex, draw_x, tex_w, tex_h,
                               kGroundY - cam_y_px, std::max(0.0f, static_cast<float>(kGroundY) - y),
                               facing_right, cam_x_px);

        if (flash_frames > 0) {
            if (flash_guard) SDL_SetTextureColorMod(tex, 130, 190, 255);
            else SDL_SetTextureColorMod(tex, 255, 110, 110);
        } else if (mirror_tint) {
            SDL_SetTextureColorMod(tex, 190, 210, 255);
        } else {
            SDL_SetTextureColorMod(tex, 255, 255, 255);
        }

        SDL_Rect src{0, 0, tex_w, tex_h};
        SDL_Rect dst{draw_x - cam_x_px, draw_y - cam_y_px, tex_w * kScale, tex_h * kScale};
        SDL_RendererFlip flip = facing_right ? SDL_FLIP_NONE : SDL_FLIP_HORIZONTAL;
        SDL_RenderCopyEx(ren, tex, &src, &dst, 0.0, nullptr, flip);

        if (show_boxes) {
            auto draw_box = [&](const efz::Box& b, Uint8 r, Uint8 g, Uint8 bl) {
                SDL_Rect rc = to_world_rect(b, draw_x, draw_y, tex_w);
                rc.x -= cam_x_px; rc.y -= cam_y_px;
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

        render_sub_layer(false);
    }
};

InputState compute_ai_input(Fighter& ai, const Fighter& target, int cpu_lv = 4) {
    InputState in;
    float dist = target.x - ai.x;
    float adist = std::fabs(dist);

    int lv = std::max(1, std::min(8, cpu_lv));
    std::string aname = to_lower_str(ai.char_name);
    bool is_zoner = (aname == "shiori" || aname == "nayuki" || aname == "kano" || aname == "misuzu" || aname == "kanna");
    bool is_rush  = (aname == "ayu" || aname == "nanase" || aname == "exnanase" || aname == "akane" || aname == "ikumi" || aname == "makoto" || aname == "mio");

    if (!ai.grounded && ai.stun_frames > 0 && ai.stun_frames <= 6 && (std::rand() % 10) < lv) {
        in.btn_a = true;
        return in;
    }
    if (ai.flash_guard && ai.stun_frames > 2 && lv >= 5 && (std::rand() % 100) < (lv * 7)) {
        in.btn_d = true;
        return in;
    }
    if (ai.action_locked && ai.move_has_hit && ai.move_tier > 0 && ai.move_tier < 5 && (std::rand() % 100) < (16 + lv * 9)) {
        if (ai.move_tier == 1) in.btn_b = true;
        else if (ai.move_tier == 2) in.btn_c = true;
        else if (ai.move_tier == 3) in.btn_sp = true;
        else if (ai.move_tier == 4 && ai.power >= 1000 && lv >= 4) { in.btn_sp = true; in.btn_c = true; }
        return in;
    }

    if (ai.ai_timer <= 0) {
        int base_cd = std::max(5, 22 - lv * 2);
        ai.ai_timer = base_cd + (std::rand() % std::max(6, 26 - lv * 2));
        int r = std::rand() % 100;
        if (adist > 185.0f) {
            if (is_zoner && r < 48) ai.ai_action = 8;
            else if (is_rush && r < 55) ai.ai_action = 6;
            else if (r < 35) ai.ai_action = 6;
            else if (r < 80) ai.ai_action = 1;
            else ai.ai_action = 7;
        } else if (adist < 102.0f) {
            if (r < 28) ai.ai_action = 3;
            else if (r < 54) ai.ai_action = 4;
            else if (r < 70) ai.ai_action = 5;
            else if (r < (78 + lv * 2)) ai.ai_action = 8;
            else ai.ai_action = 2;
        } else {
            if (is_zoner && r < 45) ai.ai_action = 8;
            else if (r < 32) ai.ai_action = 1;
            else if (r < 58) ai.ai_action = 4;
            else if (r < 76) ai.ai_action = 8;
            else if (r < 88) ai.ai_action = 7;
            else ai.ai_action = 2;
        }
    }
    ai.ai_timer--;

    if (target.action_locked && adist < 155.0f && (std::rand() % 10) < (2 + lv)) {
        if (dist > 0) in.left = true;
        else in.right = true;
        return in;
    }

    // Air attack if jumping close
    if (!ai.grounded && adist < 120.0f && ai.vy > -1.0f && (std::rand() % 6 == 0)) {
        in.btn_b = true;
        return in;
    }

    switch (ai.ai_action) {
        case 1:
            if (dist > 0) in.right = true; else in.left = true;
            break;
        case 2:
            if (dist > 0) in.left = true; else in.right = true;
            break;
        case 3:
            in.btn_a = true; ai.ai_action = 0;
            break;
        case 4:
            if (std::rand() % 2 == 0) in.btn_b = true; else in.btn_c = true;
            ai.ai_action = 0;
            break;
        case 5:
            in.down = true; in.btn_c = true; ai.ai_action = 0;
            break;
        case 6:
            in.btn_dash = true;
            if (dist > 0) in.right = true; else in.left = true;
            ai.ai_action = 0;
            break;
        case 7:
            in.up = true;
            if (dist > 0) in.right = true; else in.left = true;
            ai.ai_action = 0;
            break;
        case 8:
            in.btn_sp = true;
            if (ai.power >= 1000 && (std::rand() % 3 == 0)) in.btn_c = true;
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
        p1.x = std::max(kStageMargin, p1.x - push);
        p2.x = std::min(kStageWorldW - kStageMargin, p2.x + push);
    } else {
        p1.x = std::min(kStageWorldW - kStageMargin, p1.x + push);
        p2.x = std::max(kStageMargin, p2.x - push);
    }
    // Keep max horizontal distance within one screen (540px) like EFZ camera tether
    float dx_sep = p2.x - p1.x;
    if (std::fabs(dx_sep) > 540.0f) {
        float mid = (p1.x + p2.x) * 0.5f;
        if (dx_sep > 0) { p1.x = mid - 270.0f; p2.x = mid + 270.0f; }
        else            { p1.x = mid + 270.0f; p2.x = mid - 270.0f; }
    }
}

void check_close_throw_and_recoil(Fighter& p1, Fighter& p2, const InputState& in1, const InputState& in2,
                                  const SoundBank& sounds, EffectSystem& fx, int& hitstop, bool infinite_hp) {
    // Recoil Guard (Pushblock): press D while in guard hitstun to shove attacker back!
    auto try_recoil = [&](Fighter& def, Fighter& atk, const InputState& din) {
        if (def.stun_frames > 0 && def.flash_guard && din.btn_d && std::fabs(atk.x - def.x) < 150.0f) {
            atk.vx = (atk.x >= def.x ? 1.0f : -1.0f) * 9.5f;
            def.stun_frames = std::max(2, def.stun_frames - 4);
            fx.spawn_spark(14, (def.x + atk.x) * 0.5f, def.y - 80.0f, def.facing_right);
            sounds.play(sounds.se_guard);
        }
    };
    try_recoil(p1, p2, in1);
    try_recoil(p2, p1, in2);

    // Close-range Guard-Breaking Throw: Forward + D when within 76px & grounded!
    float dist = std::fabs(p2.x - p1.x);
    if (dist > 78.0f || !p1.grounded || !p2.grounded) return;
    bool t1 = !p1.action_locked && p1.stun_frames == 0 && in1.btn_d && ((p1.facing_right && in1.right) || (!p1.facing_right && in1.left));
    bool t2 = !p2.action_locked && p2.stun_frames == 0 && in2.btn_d && ((p2.facing_right && in2.right) || (!p2.facing_right && in2.left));
    if ((t1 && (t2 || (in2.btn_d && p2.stun_frames == 0))) ||
        (t2 && (in1.btn_d && p1.stun_frames == 0))) {
        // Authentic EFZ Throw Tech (拆投): mutual bounce, 0 damage, guard flash!
        p1.vx = (p1.x < p2.x ? -4.8f : 4.8f);
        p2.vx = (p2.x < p1.x ? -4.8f : 4.8f);
        float mx = (p1.x + p2.x) * 0.5f;
        float my = p1.y - 80.0f;
        fx.spawn_spark(2, mx, my, true);
        fx.spawn_spark(14, mx, my, false);
        sounds.play(sounds.se_guard ? sounds.se_guard : sounds.se_confirm);
        hitstop = 6;
    } else if (t1 && p2.wakeup_invuln == 0) {
        p1.set_pattern_by_id(p1.profile->p_throw, true);
        p1.play_voice(3);
        p2.take_hit(55, false, 4, 1, false, true, p1.x, sounds, fx, infinite_hp);
        fx.spawn_spark(0, p2.x, p2.y - 80.0f, p1.facing_right);
        hitstop = 7;
    } else if (t2 && p1.wakeup_invuln == 0) {
        p2.set_pattern_by_id(p2.profile->p_throw, true);
        p2.play_voice(3);
        p1.take_hit(55, false, 4, 1, false, true, p2.x, sounds, fx, infinite_hp);
        fx.spawn_spark(0, p1.x, p1.y - 80.0f, p2.facing_right);
        hitstop = 7;
    }
}

bool check_attack_hit(Fighter& atk, Fighter& def, const InputState& def_in,
                      const SoundBank& sounds, EffectSystem& fx, int& hitstop, bool infinite_hp,
                      int& cam_shake, int& atk_score, int dmg_pct = 100) {
    // Also check attacker's active projectiles / sub-entities (pat >= 400) against defender!
    bool hit_any = false;
    int dx2, dy2, dtw2, dth2;
    def.get_draw_origin(dx2, dy2, dtw2, dth2);
    const efz::PatFrame* df2 = def.current_frame();
    if (df2 && !df2->hurtboxes.empty() && def.hp > 0) {
        for (auto& e : atk.sub_entities) {
            if (e.visual_only || e.hits_left <= 0 || e.hit_cooldown > 0) continue;
            if (e.pat_idx < 0 || static_cast<size_t>(e.pat_idx) >= atk.pat.patterns.size()) continue;
            const auto& eanim = atk.pat.patterns[static_cast<size_t>(e.pat_idx)];
            if (eanim.frames.empty()) continue;
            const auto& ef = eanim.frames[static_cast<size_t>(e.frame_idx)];
            int ew = ef.width, eh = ef.height;
            if (ef.image_index >= 0 && static_cast<size_t>(ef.image_index) < atk.textures.size() &&
                atk.textures[static_cast<size_t>(ef.image_index)]) {
                SDL_QueryTexture(atk.textures[static_cast<size_t>(ef.image_index)], nullptr, nullptr, &ew, &eh);
            }
            int edx = e.facing_right
                ? static_cast<int>(e.x) - ef.origin_x * kScale
                : static_cast<int>(e.x) - (ew - ef.origin_x) * kScale;
            int edy = static_cast<int>(e.y) - ef.origin_y * kScale;

            // Use real .pat hitboxes if present, else use central 70% of projectile sprite
            SDL_Rect p_rc{edx + (ew * kScale) / 6, edy + (eh * kScale) / 6, (ew * kScale * 2) / 3, (eh * kScale * 2) / 3};
            int p_dmg = e.bonus_damage;
            if (!ef.hitboxes.empty()) {
                const auto& hb = ef.hitboxes[0];
                int bx1 = e.facing_right ? hb.x1 : (ew - hb.x2);
                int bx2 = e.facing_right ? hb.x2 : (ew - hb.x1);
                p_rc = SDL_Rect{edx + bx1 * kScale, edy + hb.y1 * kScale, (bx2 - bx1) * kScale, (hb.y2 - hb.y1) * kScale};
                if (ef.damage > 0) p_dmg = ef.damage;
            }

            for (const auto& hurt : df2->hurtboxes) {
                SDL_Rect d_rc = def.to_world_rect(hurt, dx2, dy2, dtw2);
                if (rects_overlap(p_rc, d_rc)) {
                    e.hits_left--;
                    e.hit_cooldown = 8;
                    if (e.hits_left <= 0) e.life = std::min(e.life, 4);
                    if (def.wakeup_invuln > 0) continue;
                    bool guarded = !def.action_locked && def.is_holding_back(def_in);
                    int p_norm = (p_dmg >= 100) ? std::max(10, p_dmg / 10) : std::max(10, p_dmg);
                    if (atk.install_timer > 0) p_norm = (p_norm * 115) / 100;
                    p_norm = std::max(4, (p_norm * dmg_pct) / 100);
                    int dealt = def.take_hit(p_norm, guarded, 4, atk.combo_count + 1, false, false, e.x, sounds, fx, infinite_hp, def.grounded ? ef.hit_pat_gnd : ef.hit_pat_air);
                    if (!guarded) { atk_score += dealt * 20; cam_shake = std::max(cam_shake, 4); }
                    atk.add_power(guarded ? 55 : 95);
                    float sx = static_cast<float>((std::max(p_rc.x, d_rc.x) + std::min(p_rc.x + p_rc.w, d_rc.x + d_rc.w)) / 2);
                    float sy = static_cast<float>((std::max(p_rc.y, d_rc.y) + std::min(p_rc.y + p_rc.h, d_rc.y + d_rc.h)) / 2);
                    fx.spawn_spark(guarded ? (def.grounded ? 14 : 16) : 0, sx, sy, e.facing_right);
                    if (!guarded) atk.spawn_sub_children(eanim.id, 1, sx, sy, e.facing_right, e.sub_chain_depth);
                    hitstop = guarded ? 3 : 5;
                    if (!guarded) {
                        if (def.stun_frames > 0 && atk.combo_display_timer > 0) {
                            atk.combo_count++; atk.combo_damage += dealt;
                        } else {
                            atk.combo_count = 1; atk.combo_damage = dealt;
                        }
                        atk.combo_display_timer = 75;
                    }
                    if (!guarded && atk.action_locked && atk.chain_depth < 3 &&
                        atk.pat_idx >= 0 && static_cast<size_t>(atk.pat_idx) < atk.pat.patterns.size()) {
                        int32_t apid = atk.pat.patterns[static_cast<size_t>(atk.pat_idx)].id;
                        if (const auto* hk2 = efz::find_exe_hook(to_lower_str(atk.char_name), apid, 2)) {
                            if (hk2->p1 >= 200 && hk2->p1 != apid && atk.find_pattern_index(hk2->p1) >= 0) {
                                atk.chain_depth++;
                                atk.last_eff_pat_id = -1;
                                atk.set_pattern_by_id(hk2->p1, true);
                            }
                        }
                    }
                    hit_any = true;
                    break;
                }
            }
        }
    }

    if (def.hp <= 0) return hit_any;
    if (atk.move_has_hit) {
        bool allow_multi = false;
        if (atk.move_tier >= 4 && atk.multi_hit_cd == 0 && atk.frame_idx != atk.last_hit_frame &&
            atk.pat_idx >= 0 && static_cast<size_t>(atk.pat_idx) < atk.pat.patterns.size()) {
            const auto& ap = atk.pat.patterns[static_cast<size_t>(atk.pat_idx)];
            int hbf = 0;
            for (const auto& pf : ap.frames) { if (!pf.hitboxes.empty()) hbf++; }
            const efz::PatFrame* cf = atk.current_frame();
            if (hbf >= 2 && cf && !cf->hitboxes.empty()) allow_multi = true;
        }
        if (!allow_multi) return hit_any;
        atk.move_has_hit = false;
    }
    const efz::PatFrame* af = atk.current_frame();
    const efz::PatFrame* df = def.current_frame();
    if (!af || !df) return hit_any;

    int ax, ay, atw, ath;
    int dx, dy, dtw, dth;
    atk.get_draw_origin(ax, ay, atw, ath);
    def.get_draw_origin(dx, dy, dtw, dth);

    // Build effective hurtboxes (fallback to character body if frame omits hurtbox)
    std::vector<efz::Box> eff_hurts = df->hurtboxes;
    if (eff_hurts.empty()) {
        eff_hurts.push_back(efz::Box{12, 16, std::max(28, dtw - 12), std::max(40, dth - 4)});
    }
    // Build effective hitboxes (if special/super frame has damage>0 or active mid-frames without explicit .pat box)
    std::vector<efz::Box> eff_hits = af->hitboxes;
    int eff_dmg = af->damage;
    if (eff_hits.empty() && af->damage > 0) {
        eff_hits.push_back(efz::Box{0, 0, std::max(96, atw + 90), std::max(64, ath)});
    } else if (eff_hits.empty() && atk.move_tier >= 4 && atk.frame_idx >= 1) {
        bool has_pat_boxes = false;
        if (atk.pat_idx >= 0 && static_cast<size_t>(atk.pat_idx) < atk.pat.patterns.size()) {
            for (const auto& pf : atk.pat.patterns[static_cast<size_t>(atk.pat_idx)].frames) {
                if (!pf.hitboxes.empty()) { has_pat_boxes = true; break; }
            }
        }
        bool has_atk_sub = false;
        for (const auto& se : atk.sub_entities) {
            if (!se.visual_only || se.next_sub_pat >= 400) { has_atk_sub = true; break; }
        }
        if (!has_pat_boxes && !has_atk_sub) {
            eff_hits.push_back(efz::Box{std::max(10, atw / 2), 16, std::max(36, atw + 28), std::max(44, ath - 8)});
            eff_dmg = std::max(eff_dmg, atk.move_tier == 5 ? 95 : 55);
        }
    }
    if (eff_hits.empty()) return hit_any;

    for (const auto& hb : eff_hits) {
        SDL_Rect a_rc = atk.to_world_rect(hb, ax, ay, atw);
        for (const auto& hurt : eff_hurts) {
            SDL_Rect d_rc = def.to_world_rect(hurt, dx, dy, dtw);
            if (rects_overlap(a_rc, d_rc)) {
                if (def.wakeup_invuln > 0) return hit_any;
                // Authentic .pat int[9] bit 5 (0x0020): Strike Invulnerability (DP / Super startup!)
                const efz::ExeSpecialHook* th_pre = (atk.pat_idx >= 0 && static_cast<size_t>(atk.pat_idx) < atk.pat.patterns.size())
                    ? efz::find_exe_hook(to_lower_str(atk.char_name), atk.pat.patterns[static_cast<size_t>(atk.pat_idx)].id, 1)
                    : nullptr;
                if (!th_pre && (df->flags & 0x0020) != 0) {
                    return hit_any;
                }
                atk.move_has_hit = true;
                atk.last_hit_frame = atk.frame_idx;
                atk.multi_hit_cd = 6;
                // Authentic .pat int[9] bits 11|12 (0x1800): Counter / Parry Stance (当身反击!)
                if (!th_pre && (df->flags & 0x1800) != 0 && def.pat_idx >= 0 &&
                    static_cast<size_t>(def.pat_idx) < def.pat.patterns.size()) {
                    int32_t dpid = def.pat.patterns[static_cast<size_t>(def.pat_idx)].id;
                    const efz::ExeMoveData* demd = efz::find_exe_move_data(to_lower_str(def.char_name), dpid);
                    const efz::ExeSpecialHook* drk = efz::find_exe_hook(to_lower_str(def.char_name), dpid, 2);
                    int32_t riposte = (demd && demd->next_pat_id >= 200) ? demd->next_pat_id : (drk ? drk->p1 : -1);
                    if (riposte >= 200 && def.find_pattern_index(riposte) >= 0) {
                        def.move_has_hit = false;
                        def.last_eff_pat_id = -1;
                        def.set_pattern_by_id(riposte, true);
                        fx.spawn_spark(2, def.x, def.y - 72.0f, def.facing_right);
                        fx.spawn_spark(0, def.x, def.y - 72.0f, def.facing_right);
                        sounds.play(sounds.se_guard ? sounds.se_guard : sounds.se_confirm);
                        hitstop = 8;
                        return true;
                    }
                }
                // Authentic .pat int[9] bit 6 (0x0040): Super Armor / Guard Point (absorbs strike without hitstun!)
                if (!th_pre && (df->flags & 0x0040) != 0 && def.action_locked && def.hp > 0) {
                    int arm_dmg = std::max(5, ((eff_dmg >= 100 ? eff_dmg / 10 : eff_dmg) / 2));
                    if (!infinite_hp) def.hp = std::max(1, def.hp - arm_dmg);
                    def.flash_frames = 6;
                    def.flash_guard = true;
                    fx.spawn_spark(14, def.x, def.y - 70.0f, atk.facing_right);
                    sounds.play(sounds.se_guard ? sounds.se_guard : sounds.se_hit_light);
                    hitstop = 4;
                    return true;
                }
                // Authentic EFZ High/Low/Air Guard directly from .pat int[7] atk_flags (0x01=stand, 0x02=crouch)!
                bool holding_back = !def.action_locked && def.is_holding_back(def_in);
                bool guarded = false;
                if (holding_back) {
                    if (!def.grounded) {
                        guarded = true;
                    } else if (af->atk_flags != 0) {
                        bool can_stand  = (af->atk_flags & 0x01) != 0;
                        bool can_crouch = (af->atk_flags & 0x02) != 0;
                        guarded = def_in.down ? can_crouch : can_stand;
                        if (!can_stand && !can_crouch) guarded = false; // Unblockable!
                    } else {
                        if (atk.attack_height == 1) guarded = def_in.down;
                        else if (atk.attack_height == 2) guarded = !def_in.down;
                        else guarded = true;
                    }
                }
                bool is_counter = !guarded && def.action_locked && def.stun_frames == 0 && def.move_tier > 0;
                // Authentic .pat knockdown/launch detection from int[8] / int[19] (pat 71/82)
                bool pat_kd = (af->hit_pat_gnd == 71 || af->hit_pat_gnd == 82 || af->hit_pat_air == 71 || af->hit_pat_air == 82);
                bool causes_kd = pat_kd || (atk.attack_height == 1 && atk.move_tier == 3) || (atk.move_tier == 5);
                // Convert authentic EFZ 10000-HP damage (int[6]: 170..800) to 1000-HP bar cleanly
                int norm_dmg = (eff_dmg >= 100) ? std::max(12, eff_dmg / 10) : std::max(12, eff_dmg);
                if (af->proration >= 500 && af->proration <= 1000 && atk.combo_count > 0) {
                    norm_dmg = std::max(8, (norm_dmg * af->proration) / 1000);
                }
                // Authentic EFZ.exe v[6] Command Throw lock-on (unblockable grab + victim pat 100..105 + lock_dx)
                const efz::ExeSpecialHook* th_hook = nullptr;
                if (atk.pat_idx >= 0 && static_cast<size_t>(atk.pat_idx) < atk.pat.patterns.size()) {
                    th_hook = efz::find_exe_hook(to_lower_str(atk.char_name),
                                                 atk.pat.patterns[static_cast<size_t>(atk.pat_idx)].id, 1);
                }
                if (th_hook && std::abs(def.x - atk.x) < 130.0f) {
                    guarded = false;
                    float dir_t = atk.facing_right ? 1.0f : -1.0f;
                    def.x = atk.x + dir_t * static_cast<float>(th_hook->p2 * kScale);
                    if (def.find_pattern_index(th_hook->p1) >= 0) def.set_pattern_by_id(th_hook->p1, true);
                }
                bool is_norm_throw = (atk.pat_idx >= 0 && static_cast<size_t>(atk.pat_idx) < atk.pat.patterns.size() &&
                                      atk.pat.patterns[static_cast<size_t>(atk.pat_idx)].id == atk.profile->p_throw);
                if (is_norm_throw && !th_hook && def.grounded && def.stun_frames == 0 && def_in.btn_d) {
                    // Authentic EFZ Throw Tech (拆投) on normal throw connect
                    float tdir = (def.x >= atk.x) ? 1.0f : -1.0f;
                    atk.vx = -tdir * 4.8f;
                    def.vx = tdir * 4.8f;
                    atk.action_locked = false;
                    atk.set_pattern_by_id(atk.profile->p_idle, false);
                    float tx = (atk.x + def.x) * 0.5f;
                    float ty = def.y - 76.0f;
                    fx.spawn_spark(2, tx, ty, atk.facing_right);
                    fx.spawn_spark(14, tx, ty, def.facing_right);
                    sounds.play(sounds.se_guard ? sounds.se_guard : sounds.se_confirm);
                    hitstop = 6;
                    return true;
                }
                if (!guarded && is_norm_throw && atk.ext_moves && atk.ext_moves->throw_hit >= 0 &&
                    atk.find_pattern_index(atk.ext_moves->throw_hit) >= 0) {
                    atk.set_pattern_by_id(atk.ext_moves->throw_hit, true);
                }
                if (atk.install_timer > 0) norm_dmg = (norm_dmg * 115) / 100;
                norm_dmg = std::max(4, (norm_dmg * dmg_pct) / 100);
                if (def.recoil_window > 0 && guarded) {
                    float rdir = (atk.x >= def.x) ? 1.0f : -1.0f;
                    atk.vx = rdir * 6.5f;
                    norm_dmg = 0;
                }
                int dealt = def.take_hit(norm_dmg, guarded, atk.move_tier, atk.combo_count + 1,
                                         is_counter, causes_kd, atk.x, sounds, fx, infinite_hp,
                                         def.grounded ? af->hit_pat_gnd : af->hit_pat_air);
                bool def_corner = (def.x <= kStageMargin + 14.0f || def.x >= kStageWorldW - kStageMargin - 14.0f);
                if (def_corner) {
                    float back_dir = (atk.x >= def.x) ? 1.0f : -1.0f;
                    atk.vx = back_dir * (guarded ? 4.8f : 5.6f);
                    if (!guarded && def.hp > 0 && def.wall_bounced == 0 && (atk.move_tier == 5 || std::abs(af->kb_vx) >= 160)) {
                        def.wall_bounced = 1;
                        def.vx = back_dir * 5.2f;
                        def.vy = -6.0f;
                        def.grounded = false;
                        fx.spawn_spark(41, def.x, def.y - 70.0f, !atk.facing_right);
                        cam_shake = std::max(cam_shake, 10);
                    }
                }
                if (!guarded) {
                    atk_score += dealt * 25 + (atk.combo_count * 150);
                    if (atk.move_tier >= 4 || is_counter || def.hp <= 0) cam_shake = std::max(cam_shake, (atk.move_tier == 5 || def.hp <= 0) ? 12 : 6);
                }
                // Apply real .pat knockback vector int[14] if non-zero
                if (!guarded && def.hp > 0 && (af->kb_vx != 0 || af->kb_vy != 0)) {
                    float push_dir = (def.x >= atk.x) ? 1.0f : -1.0f;
                    if (af->kb_vx != 0) def.vx = push_dir * std::min(9.5f, std::max(2.0f, std::abs(static_cast<float>(af->kb_vx)) / 32.0f));
                    if (af->kb_vy > 40 && (causes_kd || !def.grounded)) {
                        def.vy = -std::min(9.5f, std::max(4.5f, static_cast<float>(af->kb_vy) / 22.0f));
                        def.grounded = false;
                    }
                }
                if (!guarded && def.hp > 0 && atk.action_locked && atk.chain_depth < 3 &&
                    atk.pat_idx >= 0 && static_cast<size_t>(atk.pat_idx) < atk.pat.patterns.size()) {
                    int32_t apid = atk.pat.patterns[static_cast<size_t>(atk.pat_idx)].id;
                    if (const auto* hk2 = efz::find_exe_hook(to_lower_str(atk.char_name), apid, 2)) {
                        if (hk2->p1 >= 200 && hk2->p1 != apid && atk.find_pattern_index(hk2->p1) >= 0 &&
                            (atk.move_tier == 5 || th_hook != nullptr || af->damage == 0)) {
                            atk.chain_depth++;
                            atk.last_eff_pat_id = -1;
                            atk.set_pattern_by_id(hk2->p1, true);
                            if (th_hook != nullptr || af->damage == 0) {
                                float dir_c = atk.facing_right ? 1.0f : -1.0f;
                                def.x = std::max(40.0f, std::min(kStageWorldW - 40.0f, atk.x + dir_c * 58.0f));
                                def.vx = 0.0f;
                                def.stun_frames = std::max(def.stun_frames, 36);
                            }
                        }
                    }
                }
                int sp_gain = guarded ? (af->hitstun > 0 ? af->hitstun * 2 : 55)
                                      : (af->sp_gain_hit > 0 ? af->sp_gain_hit * 2 : 100);
                atk.add_power(sp_gain);

                // Exact world intersection center for hit/guard spark
                int ix1 = std::max(a_rc.x, d_rc.x);
                int iy1 = std::max(a_rc.y, d_rc.y);
                int ix2 = std::min(a_rc.x + a_rc.w, d_rc.x + d_rc.w);
                int iy2 = std::min(a_rc.y + a_rc.h, d_rc.y + d_rc.h);
                float sx = static_cast<float>((ix1 + ix2) / 2);
                float sy = static_cast<float>((iy1 + iy2) / 2);

                if (guarded) {
                    fx.spawn_spark(2, sx, sy, atk.facing_right);
                    fx.spawn_spark(def.grounded ? 14 : 16, sx, sy, atk.facing_right);
                    hitstop = (af->hitstop_atk > 0)
                        ? std::max(3, std::min(10, static_cast<int>(af->hitstop_atk) - 1))
                        : 4;
                } else {
                    int32_t spark_pat = 11;
                    if (is_counter) { spark_pat = 4; fx.spawn_spark(15, sx, sy, atk.facing_right); atk.spawn_char_aura(4, sx, sy); }
                    else if (atk.move_tier == 5) { spark_pat = 15; fx.spawn_spark(0, sx, sy, atk.facing_right); }
                    else if (atk.move_tier == 4) spark_pat = 0;
                    else if (atk.move_tier == 3) spark_pat = (af->hit_pat_gnd >= 81 && af->hit_pat_gnd <= 86) ? 17 : 13;
                    else if (atk.move_tier == 2) spark_pat = 12;
                    fx.spawn_spark(spark_pat, sx, sy, atk.facing_right);
                    if (causes_kd) fx.spawn_spark(31, def.x, static_cast<float>(kGroundY) - 6.0f, atk.facing_right);
                    hitstop = (af->hitstop_atk > 0)
                        ? std::max(3, std::min(14, static_cast<int>(af->hitstop_atk)))
                        : ((atk.move_tier >= 3) ? 7 : 5);

                    // Update combo counter
                    if (def.stun_frames > 0 && atk.combo_display_timer > 0) {
                        atk.combo_count++;
                        atk.combo_damage += dealt;
                    } else {
                        atk.combo_count = 1;
                        atk.combo_damage = dealt;
                    }
                    atk.combo_display_timer = 75;
                }
                return true;
            }
        }
    }
    return false;
}

void draw_mini_text(SDL_Renderer* ren, const char* txt, int x, int y, int sc, Uint8 r, Uint8 g, Uint8 b) {
    auto glyph = [](char ch) -> uint16_t {
        switch (ch) {
            case '0': return 0x7B6F; case '1': return 0x2492; case '2': return 0x73E7; case '3': return 0x73CF;
            case '4': return 0x5BC9; case '5': return 0x79CF; case '6': return 0x79EF; case '7': return 0x7249;
            case '8': return 0x7BEF; case '9': return 0x7BC9; case '.': return 0x0002; case '%': return 0x52A5;
            case 'A': return 0x2BED; case 'B': return 0x7AEF; case 'C': return 0x7927; case 'D': return 0x6B6E;
            case 'E': return 0x79E7; case 'F': return 0x79E4; case 'G': return 0x796F; case 'H': return 0x5BED;
            case 'I': return 0x7497; case 'J': return 0x126F; case 'K': return 0x5BAD; case 'L': return 0x4927;
            case 'M': return 0x5FED; case 'N': return 0x5F6D; case 'O': return 0x7B6F; case 'P': return 0x7BC4;
            case 'Q': return 0x7B6B; case 'R': return 0x7BED; case 'S': return 0x79CF; case 'T': return 0x7492;
            case 'U': return 0x5B6F; case 'V': return 0x5B6A; case 'W': return 0x5F7D; case 'X': return 0x5AAD;
            case 'Y': return 0x5ACA; case 'Z': return 0x72A7; case ' ': return 0x0000;
            default:  return 0x0000;
        }
    };
    SDL_SetRenderDrawColor(ren, 10, 12, 20, 230);
    for (int i = 0; txt[i]; ++i) {
        char ch = (txt[i] >= 'a' && txt[i] <= 'z') ? static_cast<char>(txt[i] - 32) : txt[i];
        uint16_t bits = glyph(ch);
        for (int row = 0; row < 5; ++row) {
            for (int col = 0; col < 3; ++col) {
                if (bits & (1 << ((4 - row) * 3 + (2 - col)))) {
                    SDL_Rect sh{x + i * 4 * sc + col * sc + 1, y + row * sc + 1, sc, sc};
                    SDL_RenderFillRect(ren, &sh);
                }
            }
        }
    }
    SDL_SetRenderDrawColor(ren, r, g, b, 255);
    for (int i = 0; txt[i]; ++i) {
        char ch = (txt[i] >= 'a' && txt[i] <= 'z') ? static_cast<char>(txt[i] - 32) : txt[i];
        uint16_t bits = glyph(ch);
        for (int row = 0; row < 5; ++row) {
            for (int col = 0; col < 3; ++col) {
                if (bits & (1 << ((4 - row) * 3 + (2 - col)))) {
                    SDL_Rect px{x + i * 4 * sc + col * sc, y + row * sc, sc, sc};
                    SDL_RenderFillRect(ren, &px);
                }
            }
        }
    }
}

void draw_hud(SDL_Renderer* ren, SDL_Texture* tex_obj, SDL_Texture* tex_csel_ob,
              const Fighter& p1, const Fighter& p2, int p1_wins, int p2_wins, int cur_fps) {
    // 1. Small 1P & 2P corner portraits behind top metal frame (cropped cleanly from chr_sel_ob.dat)
    if (tex_csel_ob) {
        auto draw_corner_ico = [&](int slot, int dst_x, bool flip_h) {
            if (slot < 0 || slot >= 24 || slot == 22) return;
            int r = slot / 3;
            int c = slot % 3;
            int base_x = (r % 2 == 0) ? 9 : 3;
            // Crop 2px inside icon border to remove magenta slant edge
            SDL_Rect src{base_x + c * 40 + 2, 10 + r * 26 + 2, 34, 20};
            SDL_Rect dst{dst_x, 30, 68, 40};
            SDL_RenderCopyEx(ren, tex_csel_ob, &src, &dst, 0.0, nullptr,
                             flip_h ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
        };
        draw_corner_ico(p1.grid_slot, 0, false);
        draw_corner_ico(p2.grid_slot, kLogicalW - 68, true);
    }

    if (!tex_obj) return;

    // 2. Original top metal HP frame + center FPS trapezoid (320x42 -> 640x84) drawn FIRST!
    SDL_Rect top_src{0, 0, 320, 42};
    SDL_Rect top_dst{0, 0, kLogicalW, 84};
    SDL_RenderCopy(ren, tex_obj, &top_src, &top_dst);

    // 3. Original EFZ HP bars drawn ON TOP of the dark crosshatch inner slots!
    // Left inner slot: x=34..274 (w=240), y=36..48 (h=12) — drains left->center
    // Right inner slot: x=366..606 (w=240), y=36..48 (h=12) — drains right->center
    constexpr int bar_w = 240;
    constexpr int bar_h = 12;
    constexpr int bar_y = 36;
    constexpr int p1_x = 34;
    constexpr int p2_x = 366;

    // P1 HP (120px left half of object.dat gradient: orange outside -> red center)
    {
        int red_w = static_cast<int>((p1.display_hp / static_cast<float>(std::max(1, p1.max_hp))) * bar_w);
        int cur_w = static_cast<int>((static_cast<float>(p1.hp) / static_cast<float>(std::max(1, p1.max_hp))) * bar_w);
        if (red_w > 0) {
            int sw = std::max(1, red_w / 2);
            SDL_Rect src_red{120 - sw, 85, sw, 6};
            SDL_Rect dst_red{p1_x + (bar_w - red_w), bar_y, red_w, bar_h};
            SDL_RenderCopy(ren, tex_obj, &src_red, &dst_red);
        }
        if (cur_w > 0) {
            int sw = std::max(1, cur_w / 2);
            SDL_Rect src_hp{120 - sw, 73, sw, 6};
            SDL_Rect dst_hp{p1_x + (bar_w - cur_w), bar_y, cur_w, bar_h};
            SDL_RenderCopy(ren, tex_obj, &src_hp, &dst_hp);
        }
        // Final Memory 1/3 HP zone marker (left-to-center bar: inner 1/3 near center)
        SDL_SetRenderDrawColor(ren, 20, 10, 15, 160);
        SDL_Rect fm_mark{p1_x + bar_w - bar_w / 3, bar_y, 2, bar_h};
        SDL_RenderFillRect(ren, &fm_mark);
    }

    // P2 HP (120px right half of object.dat gradient: red center -> orange outside)
    {
        int red_w = static_cast<int>((p2.display_hp / static_cast<float>(std::max(1, p2.max_hp))) * bar_w);
        int cur_w = static_cast<int>((static_cast<float>(p2.hp) / static_cast<float>(std::max(1, p2.max_hp))) * bar_w);
        if (red_w > 0) {
            int sw = std::max(1, red_w / 2);
            SDL_Rect src_red{120, 85, sw, 6};
            SDL_Rect dst_red{p2_x, bar_y, red_w, bar_h};
            SDL_RenderCopy(ren, tex_obj, &src_red, &dst_red);
        }
        if (cur_w > 0) {
            int sw = std::max(1, cur_w / 2);
            SDL_Rect src_hp{120, 73, sw, 6};
            SDL_Rect dst_hp{p2_x, bar_y, cur_w, bar_h};
            SDL_RenderCopy(ren, tex_obj, &src_hp, &dst_hp);
        }
        // Final Memory 1/3 HP zone marker (right-to-center bar: inner 1/3 near center)
        SDL_SetRenderDrawColor(ren, 20, 10, 15, 160);
        SDL_Rect fm_mark{p2_x + bar_w / 3, bar_y, 2, bar_h};
        SDL_RenderFillRect(ren, &fm_mark);
    }
    // Full official EFZ character names flush under corner portraits (matching PC HUD)
    auto full_char_name = [](const std::string& raw) -> const char* {
        std::string lo = to_lower_str(raw);
        if (lo == "akane")    return "AKANE SATOMI";
        if (lo == "akiko")    return "AKIKO MINASE";
        if (lo == "ayu")      return "AYU TSUKIMIYA";
        if (lo == "exnanase") return "RUMI NANASE EX";
        if (lo == "ikumi")    return "IKUMI AMASAWA";
        if (lo == "kanna")    return "KANNA BI NO MIKOTO";
        if (lo == "kano")     return "KANO KIRISHIMA";
        if (lo == "kaori")    return "KAORI MISAKA";
        if (lo == "mai")      return "MAI KAWASUMI";
        if (lo == "makoto")   return "MAKOTO SAWATARI";
        if (lo == "mayu")     return "MAYU SHIINA";
        if (lo == "minagi")   return "MINAGI TOHNO";
        if (lo == "mio")      return "MIO KOUZUKI";
        if (lo == "misaki")   return "MISAKI KAWANA";
        if (lo == "mishio")   return "MISHIO AMANO";
        if (lo == "misuzu")   return "MISUZU KAMIO";
        if (lo == "mizuka")   return "MIZUKA NAGAMORI";
        if (lo == "mizukab")  return "UNKNOWN";
        if (lo == "nagamori") return "MIZUKA NAGAMORI";
        if (lo == "nanase")   return "RUMI NANASE";
        if (lo == "nayuki")   return "NAYUKI MINASE";
        if (lo == "nayukib")  return "NAYUKI MINASE";
        if (lo == "sayuri")   return "SAYURI KURATA";
        if (lo == "shiori")   return "SHIORI MISAKA";
        return raw.c_str();
    };
    {
        const char* n1 = full_char_name(p1.char_name);
        const char* n2 = full_char_name(p2.char_name);
        draw_mini_text(ren, n1, 5, 74, 2, 20, 22, 30);
        draw_mini_text(ren, n1, 4, 73, 2, 240, 244, 255);
        int nw = static_cast<int>(std::string(n2).size()) * 8;
        draw_mini_text(ren, n2, kLogicalW - 3 - nw, 74, 2, 20, 22, 30);
        draw_mini_text(ren, n2, kLogicalW - 4 - nw, 73, 2, 240, 244, 255);
    }

    // 4. Live FPS digits inside center hex above "FPS" (object.dat y=235..243, 8px per digit)
    {
        int fps_clamped = std::max(0, std::min(99, cur_fps));
        int d_tens = fps_clamped / 10;
        int d_ones = fps_clamped % 10;
        SDL_Rect s1{d_tens * 8, 234, 8, 10};
        SDL_Rect s2{d_ones * 8, 234, 8, 10};
        SDL_Rect o1{304, 16, 16, 20};
        SDL_Rect o2{320, 16, 16, 20};
        SDL_RenderCopy(ren, tex_obj, &s1, &o1);
        SDL_RenderCopy(ren, tex_obj, &s2, &o2);
    }

    // 5. Best-of-3 Round Win Diamonds (exact crops: RedDia x=76..82, BlkDia x=83..89)
    SDL_Rect dia_red{76, 147, 7, 13};
    SDL_Rect dia_blk{83, 147, 7, 13};
    SDL_Rect d1a{268, 52, 14, 26}, d1b{286, 52, 14, 26};
    SDL_Rect d2a{340, 52, 14, 26}, d2b{358, 52, 14, 26};
    SDL_RenderCopy(ren, tex_obj, (p1_wins >= 2) ? &dia_red : &dia_blk, &d1a);
    SDL_RenderCopy(ren, tex_obj, (p1_wins >= 1) ? &dia_red : &dia_blk, &d1b);
    SDL_RenderCopy(ren, tex_obj, (p2_wins >= 1) ? &dia_red : &dia_blk, &d2a);
    SDL_RenderCopy(ren, tex_obj, (p2_wins >= 2) ? &dia_red : &dia_blk, &d2b);

    // 6. Combo Counter ("HIT!" + big bitmap digits when combo >= 2)
    auto draw_combo = [&](const Fighter& f, int base_x) {
        if (f.combo_count < 2 || f.combo_display_timer <= 0) return;
        int c = std::min(99, f.combo_count);
        int x_cur = base_x;
        if (c >= 10) {
            SDL_Rect ds{(c / 10) * 16, 210, 16, 17};
            SDL_Rect dd{x_cur, 118, 28, 30};
            SDL_RenderCopy(ren, tex_obj, &ds, &dd);
            x_cur += 26;
        }
        {
            SDL_Rect ds{(c % 10) * 16, 210, 16, 17};
            SDL_Rect dd{x_cur, 118, 28, 30};
            SDL_RenderCopy(ren, tex_obj, &ds, &dd);
            x_cur += 30;
        }
        SDL_Rect hit_src{30, 175, 31, 18};
        SDL_Rect hit_dst{x_cur, 124, 56, 30};
        SDL_RenderCopy(ren, tex_obj, &hit_src, &hit_dst);

        // Authentic EFZ 3-line combo readout using object.dat DAMAGE & POWER bitmap labels
        char dline[16], pline[16];
        int real_dmg = f.combo_damage * 10; // EFZ displays 10,000-scale HP damage
        float pror = std::max(35.0f, 100.0f - static_cast<float>(std::max(0, c - 1)) * 11.0f);
        std::snprintf(dline, sizeof(dline), "%4d", real_dmg);
        std::snprintf(pline, sizeof(pline), "%4.1f", pror);
        draw_mini_text(ren, dline, base_x, 158, 2, 255, 240, 170);
        SDL_Rect dmg_s{30, 192, 31, 8};
        SDL_Rect dmg_d{base_x + 38, 155, 62, 16};
        SDL_RenderCopy(ren, tex_obj, &dmg_s, &dmg_d);
        draw_mini_text(ren, pline, base_x, 174, 2, 200, 235, 255);
        SDL_Rect pwr_s{30, 202, 26, 8};
        SDL_Rect pwr_d{base_x + 38, 171, 52, 16};
        SDL_RenderCopy(ren, tex_obj, &pwr_s, &pwr_d);
    };
    draw_combo(p1, 24);
    draw_combo(p2, kLogicalW - 140);

    // 7. Original bottom Super/IC gauge metal frame (320x31 -> 640x62 at y=418) + live meter fill
    SDL_Rect bot_src{0, 42, 320, 31};
    SDL_Rect bot_dst{0, kLogicalH - 62, kLogicalW, 62};
    SDL_RenderCopy(ren, tex_obj, &bot_src, &bot_dst);

    constexpr int sup_max_w = 208;
    constexpr int rf_max_w  = 126;
    int sp_anim = static_cast<int>((SDL_GetTicks() / 80u) % 3u);
    auto draw_player_gauges = [&](const Fighter& pf, bool is_p1) {
        int lv = std::min(3, pf.power / 1000);
        int fill_w = (pf.power >= 3000) ? sup_max_w : ((pf.power % 1000) * sup_max_w) / 1000;
        if (lv > 0 && fill_w < 16) fill_w = sup_max_w;
        if (fill_w > 0) {
            // Authentic object.dat SP bars: y=115 (Lv0/1 blue), y=121 (Lv2 red-orange), y=127/133/139 (Lv3 MAX animated ice stripes)
            int sy = (lv >= 3) ? (127 + sp_anim * 6) : ((lv == 2) ? 121 : 115);
            int sw = std::max(1, (fill_w * 108) / sup_max_w);
            SDL_Rect ssrc = is_p1 ? SDL_Rect{0, sy, sw, 5} : SDL_Rect{216 - sw, sy, sw, 5};
            SDL_Rect sdst = is_p1 ? SDL_Rect{66, 450, fill_w, 8} : SDL_Rect{kLogicalW - 66 - fill_w, 450, fill_w, 8};
            SDL_RenderCopy(ren, tex_obj, &ssrc, &sdst);
        }
        // Authentic RF / IC Gauge inside lower narrow slot (y=466..472) using object.dat y=100..113 bars
        int rf_w = (pf.rf_gauge * rf_max_w) / 1000;
        if (pf.rf_cycle > 0 && rf_w < 14) rf_w = rf_max_w;
        if (rf_w > 0) {
            int ry = (pf.rf_cycle == 1) ? 100 : ((pf.rf_cycle == 2) ? 108 : 104);
            int rsw = std::max(1, (rf_w * 60) / rf_max_w);
            SDL_Rect rsrc = is_p1 ? SDL_Rect{0, ry, rsw, 4} : SDL_Rect{120 - rsw, ry, rsw, 4};
            SDL_Rect rdst = is_p1 ? SDL_Rect{148, 466, rf_w, 6} : SDL_Rect{kLogicalW - 148 - rf_w, 466, rf_w, 6};
            SDL_RenderCopy(ren, tex_obj, &rsrc, &rdst);
        }
        // Authentic stylized italic SP Level Digit (1/2/3) from object.dat inside the corner ring!
        if (lv >= 1 && lv <= 3) {
            SDL_Rect lsrc = (lv == 1) ? SDL_Rect{1, 145, 22, 28}
                          : (lv == 2) ? SDL_Rect{23, 145, 26, 27}
                                      : SDL_Rect{49, 145, 27, 27};
            int dw = lsrc.w * 2;
            int dh = lsrc.h * 2;
            int dx = is_p1 ? (36 - dw / 2) : (kLogicalW - 36 - dw / 2);
            int dy = 452 - dh / 2;
            SDL_Rect ldst{dx, dy, dw, dh};
            SDL_RenderCopy(ren, tex_obj, &lsrc, &ldst);
        }
    };
    draw_player_gauges(p1, true);
    draw_player_gauges(p2, false);
}

SDL_Texture* load_stage_bg(SDL_Renderer* ren, const std::string& data_root, int stage_idx, bool b_side = false) {
    char rel[64];
    std::snprintf(rel, sizeof(rel), b_side ? "SYSTEM/BG/bg%02db.dat" : "SYSTEM/BG/bg%02d.dat", stage_idx);
    std::string full = efz::resolve_path_ci(data_root, rel);
    efz::RawImage img;
    if (!efz::load_raw_dat(full, img, true, false)) return nullptr;
    return create_texture_from_raw(ren, img);
}

// Exact EFZ.exe @ 0x75448f (play_se(40 + char_id)) & 0x76da20 character factory order:
int char_select_voice_id(const std::string& name) {
    std::string low = to_lower_str(name);
    if (low == "nanase")   return 40;
    if (low == "ayu")      return 41;
    if (low == "mai")      return 42;
    if (low == "makoto")   return 43;
    if (low == "akane")    return 44;
    if (low == "mayu")     return 45;
    if (low == "nagamori") return 46;
    if (low == "misaki")   return 47;
    if (low == "shiori")   return 48;
    if (low == "sayuri")   return 49;
    if (low == "nayuki")   return 50;
    if (low == "mio")      return 51;
    if (low == "exnanase") return 52;
    if (low == "kaori")    return 53;
    if (low == "ikumi")    return 54;
    if (low == "mishio")   return 55;
    if (low == "akiko")    return 56;
    if (low == "nayukib")  return 57;
    if (low == "mizukab")  return 58;
    if (low == "kanna")    return 59;
    if (low == "kano")     return 60;
    if (low == "minagi")   return 61;
    if (low == "misuzu")   return 63;
    if (low == "mizuka")   return 64;
    return -1;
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
    // SYSTEM/<char>/<char>.dat portraits have their own 40-color index layout per slot (0..5),
    // distinct from in-battle <char>1..6.pal sprite palettes. Use the native portrait slot here
    // while applying the exact .pal file to in-battle sprites in Fighter::load_character.
    int portrait_slot = col.edit_mode ? col.edit_idx : col.slot;
    return load_ui_dat(ren, full, true, true, 0, 120, 140, true, portrait_slot, nullptr);
}

SDL_Texture* load_win_quote(SDL_Renderer* ren, const std::string& data_root,
                            const std::string& char_name, int opp_slot = -1, bool arcade_clear = false) {
    if (char_name == "RANDOM") return nullptr;
    std::vector<int> avail;
    for (int id = 0; id <= 20; ++id) {
        char rel[128];
        std::snprintf(rel, sizeof(rel), "SYSTEM/%s/%02d.dat", char_name.c_str(), id);
        std::string full = efz::resolve_path_ci(data_root, rel);
        if (!full.empty()) {
            std::ifstream tf(full, std::ios::binary);
            if (tf.good()) avail.push_back(id);
        }
    }
    if (avail.empty()) return nullptr;
    int pick = avail[static_cast<size_t>(std::rand()) % avail.size()];
    if (arcade_clear && std::find(avail.begin(), avail.end(), 20) != avail.end()) {
        pick = 20;
    } else if (opp_slot >= 0) {
        int rival_id = 10 + (opp_slot % 7);
        if (std::find(avail.begin(), avail.end(), rival_id) != avail.end() && (std::rand() % 2 == 0)) {
            pick = rival_id;
        }
    }
    char rel[128];
    std::snprintf(rel, sizeof(rel), "SYSTEM/%s/%02d.dat", char_name.c_str(), pick);
    std::string full = efz::resolve_path_ci(data_root, rel);
    return load_ui_dat(ren, full, true, true, 0, 120, 141, false, 0, nullptr);
}

InputState poll_pad_input(SDL_GameController* pad, bool prev_btns[6]) {
    InputState in;
    if (!pad) return in;
    Sint16 ax = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX);
    Sint16 ay = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY);
    in.left  = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_LEFT)  || ax < -12000;
    in.right = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || ax > 12000;
    in.down  = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_DOWN)  || ay > 12000;
    in.up    = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_UP)    || ay < -12000;

    bool cur[6] = {
        SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_Y) != 0,
        SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_X) != 0,
        SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_A) != 0,
        SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_B) != 0,
        SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_LEFTSHOULDER) != 0,
        SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) != 0
    };
    in.btn_a    = cur[0] && !prev_btns[0];
    in.btn_b    = cur[1] && !prev_btns[1];
    in.btn_c    = cur[2] && !prev_btns[2];
    in.btn_d    = cur[3] && !prev_btns[3];
    in.btn_dash = cur[4] && !prev_btns[4];
    in.btn_sp   = cur[5] && !prev_btns[5];
    for (int i = 0; i < 6; ++i) prev_btns[i] = cur[i];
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
        "Eternal Fighter Zero - Switch Native Port v1.0",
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
    SDL_Texture* tex_winner = load_ui_dat(
        ren, efz::resolve_path_ci(data_root, "SYSTEM/WINNER.dat"), true, true, 0, 120, 141, true);
    SDL_Texture* tex_score = load_ui_dat(
        ren, efz::resolve_path_ci(data_root, "SYSTEM/score.dat"), true, true, 255, 0, 255, false);
    SDL_Texture* tex_result = load_ui_dat(
        ren, efz::resolve_path_ci(data_root, "SYSTEM/result.dat"), true, true, 0, 120, 141, true);
    SDL_Texture* tex_cfg_bg = load_ui_dat(
        ren, efz::resolve_path_ci(data_root, "SYSTEM/config_bg.dat"), true, false);
    SDL_Texture* tex_cfg_alt = load_ui_dat(
        ren, efz::resolve_path_ci(data_root, "SYSTEM/CONFIG.dat"), true, false);
    SDL_Texture* tex_cfg_ob = load_ui_dat(
        ren, efz::resolve_path_ci(data_root, "SYSTEM/config_ob.dat"), true, true, 255, 0, 255, false);
    SDL_Texture* tex_replay_bg = load_ui_dat(
        ren, efz::resolve_path_ci(data_root, "SYSTEM/replay_bg.dat"), true, false);
    SDL_Texture* tex_replay_ob = load_ui_dat(
        ren, efz::resolve_path_ci(data_root, "SYSTEM/REPLAY.dat"), true, true, 254, 0, 255, false);
    SDL_Texture* tex_win_portrait = nullptr;
    SDL_Texture* tex_win_quote = nullptr;
    SDL_Texture* tex_stfr = load_ui_dat(ren, efz::resolve_path_ci(data_root, "SYSTEM/stfr.dat"), true, false);
    int arcade_stage = 1;               // EFZ.exe @ 0x7720dd: 8 stages total (1..6 normal, 7 mid-boss, 8 final boss)
    int arcade_ladder[8] = {};          // 8 distinct non-repeating roster indices
    int arcade_stages[8] = {};          // 8 stage indices (Stage 7=bg17, Stage 8=bg22)
    bool arcade_ladder_ready = false;
    float stfr_scroll = 0.0f;
    EffectSystem fx;
    fx.load(ren, data_root);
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
    SDL_Texture* bg_tex = load_stage_bg(ren, data_root, stage_idx, false);
    SDL_Texture* bg_b_tex = load_stage_bg(ren, data_root, stage_idx, true);
    StageAnimLayer stage_anim;
    stage_anim.load(ren, data_root, stage_idx);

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
    int cam_shake = 0;
    int p1_score = 0;
    int p2_score = 0;
    int ko_timer = 0;

    bool prev_p1_btns[6] = {};
    bool prev_p2_btns[6] = {};
    int p1_wins = 0, p2_wins = 0, round_num = 1, super_freeze = 0;
    int rounds_to_win = 2; // configurable in CONFIG (1, 2, or 3)
    int cfg_cursor = 0;
    int result_timer = 0;
    int continue_cursor = 0;   // 0=YES, 1=NO (Arcade defeat continue box)
    int continue_frames = 600; // 10s countdown (9..0)
    int cfg_fps_idx = 1;       // 0=30FPS, 1=60FPS
    int cfg_dmg_idx = 1;       // 0=50%, 1=100%, 2=200%
    int cfg_fx_idx  = 1;       // 0=Simple, 1=Normal
    int cfg_cpu_lv  = 2;       // 1..4
    int gallery_idx = 0;       // 0..174 for SYSTEM/NL/nl000..174.dat
    SDL_Texture* tex_gallery = nullptr;
    int records_char_idx = 0;  // 0..23
    SDL_Texture* tex_rec_portrait = nullptr;
    efz::CharRecord char_records[24] = {};
    int render_frame_parity = 0;

    efz::ReplaySlot replay_slots[9];
    efz::ReplaySlot live_recording;

    auto persist_config = [&]() {
        efz::SavedConfig sc;
        sc.fps_idx = cfg_fps_idx;
        sc.dmg_idx = cfg_dmg_idx;
        sc.fx_idx  = cfg_fx_idx;
        sc.cpu_lv  = cfg_cpu_lv;
        sc.rounds_to_win = rounds_to_win;
        sc.bgm_vol = sounds.bgm_vol;
        sc.se_vol  = sounds.se_vol;
        efz::save_config(data_root, sc);
    };
    {
        efz::SavedConfig sc;
        if (efz::load_config(data_root, sc)) {
            cfg_fps_idx = sc.fps_idx;
            cfg_dmg_idx = sc.dmg_idx;
            cfg_fx_idx  = sc.fx_idx;
            cfg_cpu_lv  = sc.cpu_lv;
            rounds_to_win = sc.rounds_to_win;
            sounds.bgm_vol = sc.bgm_vol;
            sounds.se_vol  = sc.se_vol;
            if (audio_ok) sounds.apply_volumes();
        }
        efz::load_records(data_root, char_records);
        efz::load_all_replays(data_root, replay_slots);
    }
    bool replay_playing = false;
    int replay_play_slot = -1;
    size_t replay_play_frame = 0;
    int replay_cursor = 0;      // 0..8 = DATA 1..9, 9 = EXIT
    int replay_action = 0;      // 0 = Play, 1 = Save Last Match, 2 = Back
    bool replay_in_action = false;

    auto pack_input = [](const InputState& s) -> uint16_t {
        uint16_t v = 0;
        if (s.left) v |= 1 << 0;
        if (s.right) v |= 1 << 1;
        if (s.up) v |= 1 << 2;
        if (s.down) v |= 1 << 3;
        if (s.btn_a) v |= 1 << 4;
        if (s.btn_b) v |= 1 << 5;
        if (s.btn_c) v |= 1 << 6;
        if (s.btn_d) v |= 1 << 7;
        if (s.btn_dash) v |= 1 << 8;
        if (s.btn_sp) v |= 1 << 9;
        return v;
    };
    auto unpack_input = [](uint16_t v) -> InputState {
        InputState s;
        s.left = (v & (1<<0)) != 0; s.right = (v & (1<<1)) != 0;
        s.up   = (v & (1<<2)) != 0; s.down  = (v & (1<<3)) != 0;
        s.btn_a = (v & (1<<4)) != 0; s.btn_b = (v & (1<<5)) != 0;
        s.btn_c = (v & (1<<6)) != 0; s.btn_d = (v & (1<<7)) != 0;
        s.btn_dash = (v & (1<<8)) != 0; s.btn_sp = (v & (1<<9)) != 0;
        return s;
    };
    int last_winner_side = 1; // 1=P1, 2=P2
    float cam_x = 160.0f, cam_y = 240.0f; // 320x240 camera window inside 640x480 stage
    Uint32 fps_last_tick = SDL_GetTicks();
    int fps_frames = 0, cur_fps = 60;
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

        int idx1 = resolve_slot(slot1);
        int idx2 = resolve_slot(slot2);

        if (mode == GameMode::Arcade && roster.size() >= 2) {
            if (!arcade_ladder_ready) {
                int boss_final = find_roster_index_by_name(roster, "kanna");
                int boss_mid   = find_roster_index_by_name(roster, "mizukab");
                int boss_alt   = find_roster_index_by_name(roster, "exnanase");
                if (boss_final < 0 || boss_final == idx1) boss_final = (boss_mid >= 0 && boss_mid != idx1) ? boss_mid : ((idx1 + 1) % static_cast<int>(roster.size()));
                if (boss_mid < 0 || boss_mid == idx1 || boss_mid == boss_final) boss_mid = (boss_alt >= 0 && boss_alt != idx1 && boss_alt != boss_final) ? boss_alt : ((boss_final + 1) % static_cast<int>(roster.size()));

                std::vector<int> pool;
                for (int ri = 0; ri < static_cast<int>(roster.size()); ++ri) {
                    if (ri != idx1 && ri != boss_mid && ri != boss_final) pool.push_back(ri);
                }
                for (int i = static_cast<int>(pool.size()) - 1; i > 0; --i) {
                    int j = std::rand() % (i + 1);
                    std::swap(pool[static_cast<size_t>(i)], pool[static_cast<size_t>(j)]);
                }
                for (int s = 0; s < 6; ++s) {
                    arcade_ladder[s] = pool.empty() ? ((idx1 + s + 1) % static_cast<int>(roster.size()))
                                                    : pool[static_cast<size_t>(s) % pool.size()];
                }
                arcade_ladder[6] = boss_mid;   // Stage 7: Mid-Boss (Unknown / MizukaB)
                arcade_ladder[7] = boss_final; // Stage 8: Final Boss (Kanna)

                std::vector<int> spool;
                for (int si = 0; si < 23; ++si) {
                    if (si != 17 && si != 22) spool.push_back(si);
                }
                for (int i = static_cast<int>(spool.size()) - 1; i > 0; --i) {
                    int j = std::rand() % (i + 1);
                    std::swap(spool[static_cast<size_t>(i)], spool[static_cast<size_t>(j)]);
                }
                for (int s = 0; s < 6; ++s) arcade_stages[s] = spool[static_cast<size_t>(s) % spool.size()];
                arcade_stages[6] = 17; // Mid-Boss stage (bg17 / BGM27)
                arcade_stages[7] = 22; // Final Boss stage (bg22 / BGM32)
                arcade_ladder_ready = true;
            }
            int st = std::max(0, std::min(7, arcade_stage - 1));
            idx2 = arcade_ladder[st];
            stage_idx = arcade_stages[st];
            p2_col = ColorChoice{};
        }

        if (bg_tex) { SDL_DestroyTexture(bg_tex); bg_tex = nullptr; }
        if (bg_b_tex) { SDL_DestroyTexture(bg_b_tex); bg_b_tex = nullptr; }
        bg_tex = load_stage_bg(ren, data_root, stage_idx, false);
        bg_b_tex = load_stage_bg(ren, data_root, stage_idx, true);
        stage_anim.load(ren, data_root, stage_idx);
        int gslot1 = (slot1 == 22) ? 0 : slot1;
        int gslot2 = (slot2 == 22) ? 0 : slot2;
        for (int gs = 0; gs < 24; ++gs) {
            if (to_lower_str(kGridRoster[gs]) == to_lower_str(roster[idx1].name)) gslot1 = gs;
            if (to_lower_str(kGridRoster[gs]) == to_lower_str(roster[idx2].name)) gslot2 = gs;
        }
        p1.load_character(ren, roster[idx1], idx1, gslot1, audio_ok, p1_col, &fx.shared_palette);
        p2.load_character(ren, roster[idx2], idx2, gslot2, audio_ok, p2_col, &fx.shared_palette);
        p2.mirror_tint = (idx1 == idx2 && p1_col.slot == p2_col.slot && !p1_col.edit_mode && !p2_col.edit_mode);
        p1_wins = 0; p2_wins = 0; round_num = 1; super_freeze = 0;
        cam_x = 160.0f; cam_y = 240.0f;
        p1.reset_round(530.0f, true, true);
        p2.reset_round(750.0f, false, true);
        if (!replay_playing && mode != GameMode::Practice) {
            if (gslot1 >= 0 && gslot1 < 24 && gslot1 != 22) char_records[gslot1].uses++;
            if (gslot2 >= 0 && gslot2 < 24 && gslot2 != 22) char_records[gslot2].uses++;
            efz::save_records(data_root, char_records);
        }
        auto try_intro_pose = [](Fighter& f) {
            static constexpr int32_t kIntros[] = {190, 189, 188, 187, 186, 185};
            for (int32_t ip : kIntros) {
                if (f.find_pattern_index(ip) >= 0) {
                    f.set_pattern_by_id(ip, false);
                    break;
                }
            }
        };
        try_intro_pose(p1);
        try_intro_pose(p2);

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
        if (audio_ok) sounds.play_bgm(10 + stage_idx, true);
        fx.clear_sparks();
        if (!replay_playing) {
            live_recording = efz::ReplaySlot{};
        }
        fx.start_round_intro(round_num);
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
                    default: break;
                }
            } else if (ev.type == SDL_KEYDOWN && !ev.key.repeat) {
                switch (ev.key.keysym.sym) {
                    case SDLK_ESCAPE: btn_plus = true; break;
                    case SDLK_RETURN: case SDLK_SPACE: case SDLK_j: menu_confirm = true; break;
                    case SDLK_BACKSPACE: case SDLK_k: menu_cancel = true; break;
                    case SDLK_h: if (state == AppState::Battle) show_boxes = !show_boxes; break;
                    case SDLK_F2: if (state == AppState::Battle) p2_ai = !p2_ai; break;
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
                sounds.play(sounds.se_confirm);
                if (title_cursor == 6) {
                    running = false;
                } else if (title_cursor == 4) {
                    replay_cursor = 0;
                    replay_in_action = false;
                    replay_action = 0;
                    if (audio_ok) sounds.play_bgm(7, true);
                    state = AppState::Replay;
                } else if (title_cursor == 5) {
                    cfg_cursor = 0;
                    if (audio_ok) sounds.play_bgm(7, true); // EFZ.exe @ 0x75a586: Memorial Config BGM07.WAV!
                    state = AppState::Config;
                } else if (title_cursor <= 3) {
                    if (title_cursor == 0) mode = GameMode::Arcade;
                    else if (title_cursor == 1) mode = GameMode::VsCpu;
                    else if (title_cursor == 2) mode = GameMode::VsHuman;
                    else mode = GameMode::Practice;
                    cs_step = CharSelStep::PickP1Char;
                    arcade_stage = 1;
                    arcade_ladder_ready = false;
                    p1_col = ColorChoice{};
                    p2_col = ColorChoice{};
                    if (p1_portrait_tex) { SDL_DestroyTexture(p1_portrait_tex); p1_portrait_tex = nullptr; }
                    if (p2_portrait_tex) { SDL_DestroyTexture(p2_portrait_tex); p2_portrait_tex = nullptr; }
                    if (audio_ok) sounds.play_bgm(0, true); // All CharSelect modes (Arcade/VsCpu/Vs2P/Practice) -> BGM00.WAV
                    state = AppState::CharSelect;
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

        // ---------------- STATE: CONFIG (SYSTEM/config_bg.dat + config_ob.dat) ----------------
        if (state == AppState::Config) {
            if (menu_up)   { cfg_cursor = (cfg_cursor + 7) % 8; sounds.play(sounds.se_move); }
            if (menu_down) { cfg_cursor = (cfg_cursor + 1) % 8; sounds.play(sounds.se_move); }
            if (menu_left || menu_right || menu_confirm) {
                int delta = menu_left ? -1 : 1;
                if (cfg_cursor == 0) {
                    cfg_fps_idx = (cfg_fps_idx + 1) % 2;
                    persist_config();
                    sounds.play(sounds.se_confirm);
                } else if (cfg_cursor == 1) {
                    cfg_dmg_idx = (cfg_dmg_idx + (delta > 0 ? 1 : 2)) % 3;
                    persist_config();
                    sounds.play(sounds.se_confirm);
                } else if (cfg_cursor == 2) {
                    cfg_fx_idx = (cfg_fx_idx + 1) % 2;
                    persist_config();
                    sounds.play(sounds.se_confirm);
                } else if (cfg_cursor == 3) {
                    cfg_cpu_lv = std::max(1, std::min(4, cfg_cpu_lv + delta));
                    persist_config();
                    sounds.play(sounds.se_confirm);
                } else if (cfg_cursor == 4) {
                    rounds_to_win = std::max(1, std::min(3, rounds_to_win + delta));
                    persist_config();
                    sounds.play(sounds.se_confirm);
                } else if (cfg_cursor == 5 && menu_confirm) {
                    sounds.play(sounds.se_confirm);
                    gallery_idx = 0;
                    if (tex_gallery) { SDL_DestroyTexture(tex_gallery); tex_gallery = nullptr; }
                    char nl_rel[64];
                    std::snprintf(nl_rel, sizeof(nl_rel), "SYSTEM/NL/nl%03d.dat", gallery_idx);
                    tex_gallery = load_ui_dat(ren, efz::resolve_path_ci(data_root, nl_rel), true, false);
                    state = AppState::Gallery;
                    continue;
                } else if (cfg_cursor == 6 && menu_confirm) {
                    sounds.play(sounds.se_confirm);
                    records_char_idx = 0;
                    if (tex_rec_portrait) { SDL_DestroyTexture(tex_rec_portrait); tex_rec_portrait = nullptr; }
                    tex_rec_portrait = load_colored_portrait(ren, data_root, kGridRoster[records_char_idx], ColorChoice{});
                    state = AppState::Records;
                    continue;
                } else if (cfg_cursor == 7 && menu_confirm) {
                    sounds.play(sounds.se_cancel);
                    if (audio_ok) sounds.stop_bgm();
                    state = AppState::Title;
                    continue;
                }
            }
            if (menu_cancel || btn_plus) {
                sounds.play(sounds.se_cancel);
                if (audio_ok) sounds.stop_bgm();
                state = AppState::Title;
                continue;
            }

            SDL_SetRenderDrawColor(ren, 255, 255, 255, 255);
            SDL_RenderClear(ren);
            SDL_Texture* active_cfg_bg = tex_cfg_bg ? tex_cfg_bg : tex_cfg_alt;
            if (active_cfg_bg) {
                SDL_Rect dst{0, 0, kLogicalW, kLogicalH};
                SDL_RenderCopy(ren, active_cfg_bg, nullptr, &dst);
            }
            if (tex_cfg_ob) {
                SDL_Rect hdr_s{0, 4, 320, 14};
                SDL_Rect hdr_d{0, 14, 640, 28};
                SDL_RenderCopy(ren, tex_cfg_ob, &hdr_s, &hdr_d);

                for (int r = 0; r < 8; ++r) {
                    bool sel = (cfg_cursor == r);
                    int sy = (sel ? 261 : 95) + r * 18;
                    int dy = 196 + r * 34;
                    SDL_Rect rs{0, sy, 320, 14};
                    SDL_Rect rd{0, dy, 640, 28};
                    SDL_RenderCopy(ren, tex_cfg_ob, &rs, &rd);

                    int hx = -1, hw = 0;
                    if (r == 0) { hx = (cfg_fps_idx == 0) ? 126 : 204; hw = 44; }
                    else if (r == 1) { hx = (cfg_dmg_idx == 0) ? 126 : ((cfg_dmg_idx == 1) ? 184 : 246); hw = 40; }
                    else if (r == 2) { hx = (cfg_fx_idx == 0) ? 126 : 172; hw = 34; }
                    else if (r == 3) { hx = 128 + (cfg_cpu_lv - 1) * 27; hw = 16; }
                    else if (r == 4) { hx = 128 + (rounds_to_win - 1) * 27; hw = 16; }
                    if (hx >= 0) {
                        SDL_Rect vs{hx, 261 + r * 18, hw, 14};
                        SDL_Rect vd{hx * 2, dy, hw * 2, 28};
                        SDL_RenderCopy(ren, tex_cfg_ob, &vs, &vd);
                        SDL_SetRenderDrawColor(ren, sel ? 255 : 90, sel ? 220 : 160, sel ? 60 : 255, 255);
                        SDL_Rect ul{hx * 2, dy + 28, hw * 2, 3};
                        SDL_RenderFillRect(ren, &ul);
                    }
                }
            }
            SDL_RenderPresent(ren);
            continue;
        }

        // ---------------- STATE: GALLERY (Config Row 5: ロード画面閲覧 175 NL Artworks) ----------------
        if (state == AppState::Gallery) {
            int prev_g = gallery_idx;
            if (menu_left)  { gallery_idx = (gallery_idx + 174) % 175; sounds.play(sounds.se_move); }
            if (menu_right) { gallery_idx = (gallery_idx + 1) % 175;   sounds.play(sounds.se_move); }
            if (menu_up)    { gallery_idx = (gallery_idx + 165) % 175; sounds.play(sounds.se_move); }
            if (menu_down)  { gallery_idx = (gallery_idx + 10) % 175;  sounds.play(sounds.se_move); }
            if (gallery_idx != prev_g) {
                if (tex_gallery) { SDL_DestroyTexture(tex_gallery); tex_gallery = nullptr; }
                char nl_rel[64];
                std::snprintf(nl_rel, sizeof(nl_rel), "SYSTEM/NL/nl%03d.dat", gallery_idx);
                tex_gallery = load_ui_dat(ren, efz::resolve_path_ci(data_root, nl_rel), true, false);
            }
            if (menu_cancel || btn_plus) {
                sounds.play(sounds.se_cancel);
                state = AppState::Config;
                continue;
            }
            SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
            SDL_RenderClear(ren);
            if (tex_gallery) {
                SDL_Rect dst{0, 0, kLogicalW, kLogicalH};
                SDL_RenderCopy(ren, tex_gallery, nullptr, &dst);
            }
            char gtxt[32];
            std::snprintf(gtxt, sizeof(gtxt), "NO.%03d / 175", gallery_idx + 1);
            SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(ren, 8, 12, 26, 170);
            SDL_Rect gbar{kLogicalW - 126, kLogicalH - 28, 118, 22};
            SDL_RenderFillRect(ren, &gbar);
            draw_mini_text(ren, gtxt, kLogicalW - 118, kLogicalH - 22, 2, 240, 246, 255);
            SDL_RenderPresent(ren);
            continue;
        }

        // ---------------- STATE: RECORDS (Config Row 6: キャラクター戦跡表示 SYSTEM/score.dat) ----------------
        if (state == AppState::Records) {
            int prev_r = records_char_idx;
            if (menu_left || menu_up) {
                do { records_char_idx = (records_char_idx + 23) % 24; } while (records_char_idx == 22);
                sounds.play(sounds.se_move);
            }
            if (menu_right || menu_down) {
                do { records_char_idx = (records_char_idx + 1) % 24; } while (records_char_idx == 22);
                sounds.play(sounds.se_move);
            }
            if (records_char_idx != prev_r) {
                if (tex_rec_portrait) { SDL_DestroyTexture(tex_rec_portrait); tex_rec_portrait = nullptr; }
                tex_rec_portrait = load_colored_portrait(ren, data_root, kGridRoster[records_char_idx], ColorChoice{});
            }
            if (menu_cancel || btn_plus) {
                sounds.play(sounds.se_cancel);
                state = AppState::Config;
                continue;
            }
            SDL_SetRenderDrawColor(ren, 255, 255, 255, 255);
            SDL_RenderClear(ren);
            if (tex_cfg_bg) {
                SDL_Rect dst{0, 0, kLogicalW, kLogicalH};
                SDL_RenderCopy(ren, tex_cfg_bg, nullptr, &dst);
            }
            if (tex_rec_portrait) {
                SDL_Rect pdst{190, 0, kLogicalW, kLogicalH};
                SDL_RenderCopy(ren, tex_rec_portrait, nullptr, &pdst);
            }
            if (tex_score) {
                SDL_Rect hdr_s{0, 4, 320, 14};
                SDL_Rect hdr_d{0, 14, 640, 28};
                SDL_RenderCopy(ren, tex_score, &hdr_s, &hdr_d);

                const efz::CharRecord& rec = char_records[records_char_idx];
                int vals[5] = {rec.uses, rec.wins, rec.losses, rec.max_damage, rec.max_combo};
                static constexpr int kRowY[5] = {143, 161, 179, 197, 215};
                for (int r = 0; r < 5; ++r) {
                    int dy = 210 + r * 38;
                    SDL_Rect rs{0, kRowY[r], 320, 14};
                    SDL_Rect rd{0, dy, 640, 28};
                    SDL_RenderCopy(ren, tex_score, &rs, &rd);
                    // Draw value using authentic score.dat outlined bitmap digits (y=241, h=11, 16px pitch)
                    char vbuf[16];
                    std::snprintf(vbuf, sizeof(vbuf), "%d", vals[r]);
                    int len = static_cast<int>(std::string(vbuf).size());
                    int start_x = 460 - len * 24;
                    for (int k = 0; k < len; ++k) {
                        int d = vbuf[k] - '0';
                        if (d < 0 || d > 9) continue;
                        SDL_Rect ds{d * 16, 241, 14, 11};
                        SDL_Rect dd{start_x + k * 24, dy + 3, 24, 22};
                        SDL_RenderCopy(ren, tex_score, &ds, &dd);
                    }
                }
                draw_mini_text(ren, kGridRoster[records_char_idx], 28, 174, 3, 255, 240, 150);
            }
            SDL_RenderPresent(ren);
            continue;
        }

        // ---------------- STATE: REPLAY (SYSTEM/replay_bg.dat + REPLAY.dat) ----------------
        if (state == AppState::Replay) {
            if (!replay_in_action) {
                if (menu_up)   { replay_cursor = (replay_cursor + 9) % 10; sounds.play(sounds.se_move); }
                if (menu_down) { replay_cursor = (replay_cursor + 1) % 10; sounds.play(sounds.se_move); }
                if (menu_confirm) {
                    if (replay_cursor == 9) {
                        sounds.play(sounds.se_cancel);
                        if (audio_ok) sounds.stop_bgm();
                        state = AppState::Title;
                        continue;
                    } else {
                        replay_in_action = true;
                        replay_action = replay_slots[replay_cursor].valid ? 0 : 1;
                        sounds.play(sounds.se_confirm);
                    }
                }
                if (menu_cancel || btn_plus) {
                    sounds.play(sounds.se_cancel);
                    if (audio_ok) sounds.stop_bgm();
                    state = AppState::Title;
                    continue;
                }
            } else {
                if (menu_up)   { replay_action = (replay_action + 2) % 3; sounds.play(sounds.se_move); }
                if (menu_down) { replay_action = (replay_action + 1) % 3; sounds.play(sounds.se_move); }
                if (menu_cancel) {
                    replay_in_action = false;
                    sounds.play(sounds.se_cancel);
                } else if (menu_confirm) {
                    if (replay_action == 0 && replay_slots[replay_cursor].valid) {
                        sounds.play(sounds.se_confirm);
                        const auto& rs = replay_slots[replay_cursor];
                        mode = GameMode::VsHuman;
                        stage_idx = rs.stage_idx;
                        replay_playing = true;
                        replay_play_slot = replay_cursor;
                        replay_play_frame = 0;
                        replay_in_action = false;
                        start_battle_from_slots(rs.p1_slot, rs.p2_slot);
                        continue;
                    } else if (replay_action == 1 && live_recording.valid) {
                        replay_slots[replay_cursor] = live_recording;
                        efz::save_replay_slot(data_root, replay_cursor, replay_slots[replay_cursor]);
                        replay_in_action = false;
                        sounds.play(sounds.se_confirm);
                    } else {
                        replay_in_action = false;
                        sounds.play(sounds.se_cancel);
                    }
                }
            }

            SDL_SetRenderDrawColor(ren, 255, 255, 255, 255);
            SDL_RenderClear(ren);
            if (tex_replay_bg) {
                SDL_Rect dst{0, 0, kLogicalW, kLogicalH};
                SDL_RenderCopy(ren, tex_replay_bg, nullptr, &dst);
            }
            if (tex_replay_ob) {
                SDL_Rect hdr_s{0, (replay_cursor == 9) ? 6 : 25, 320, 15};
                SDL_Rect hdr_d{0, 12, 640, 30};
                SDL_RenderCopy(ren, tex_replay_ob, &hdr_s, &hdr_d);

                for (int i = 0; i < 9; ++i) {
                    bool sel = (replay_cursor == i);
                    int sy = (sel ? 92 : 252) + i * 16;
                    int dy = 196 + i * 28;
                    SDL_Rect rs{0, sy, 320, 12};
                    SDL_Rect rd{0, dy, 640, 24};
                    SDL_RenderCopy(ren, tex_replay_ob, &rs, &rd);
                    if (replay_slots[i].valid) {
                        SDL_SetRenderDrawColor(ren, 60, 210, 110, 255);
                        SDL_Rect badge{220, dy + 6, 12, 12};
                        SDL_RenderFillRect(ren, &badge);
                    }
                }
                if (replay_in_action) {
                    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
                    SDL_SetRenderDrawColor(ren, 12, 18, 40, 220);
                    SDL_Rect panel{180, 220, 280, 120};
                    SDL_RenderFillRect(ren, &panel);
                    SDL_SetRenderDrawColor(ren, 255, 220, 90, 255);
                    SDL_RenderDrawRect(ren, &panel);
                    for (int a = 0; a < 3; ++a) {
                        bool asel = (replay_action == a);
                        int sy = (asel ? 852 : 716) + a * 16;
                        SDL_Rect as{0, sy, 320, 12};
                        SDL_Rect ad{0, 236 + a * 32, 640, 24};
                        SDL_RenderCopy(ren, tex_replay_ob, &as, &ad);
                    }
                }
            }
            SDL_RenderPresent(ren);
            continue;
        }

        // ---------------- STATE: STAFF ROLL (SYSTEM/stfr.dat) ----------------
        if (state == AppState::StaffRoll) {
            stfr_scroll += 1.2f;
            if (menu_confirm || menu_cancel || btn_plus || stfr_scroll > 5040.0f) {
                if (audio_ok) sounds.stop_bgm();
                state = AppState::Title;
                continue;
            }
            SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
            SDL_RenderClear(ren);
            if (tex_stfr) {
                SDL_Rect dst{0, kLogicalH - static_cast<int>(stfr_scroll), kLogicalW, 5040};
                SDL_RenderCopy(ren, tex_stfr, nullptr, &dst);
            }
            SDL_RenderPresent(ren);
            continue;
        }

        // ---------------- STATE: RESULT (SYSTEM/WINNER.dat + result.dat + <CHAR>/00.dat) ----------------
        if (state == AppState::Result) {
            result_timer++;
            bool arcade_defeat = (mode == GameMode::Arcade && last_winner_side == 2);
            if (arcade_defeat) {
                if (result_timer >= 28) {
                    int prev_sec = std::max(0, std::min(9, (continue_frames - 1) / 60));
                    continue_frames--;
                    int cur_sec = std::max(0, std::min(9, (continue_frames - 1) / 60));
                    if (cur_sec != prev_sec && continue_frames > 0) {
                        sounds.play(sounds.se_move);
                    }
                    if (menu_left || menu_right || menu_up || menu_down) {
                        continue_cursor = 1 - continue_cursor;
                        sounds.play(sounds.se_move);
                    }
                    if (menu_cancel) {
                        if (continue_cursor == 0) {
                            continue_cursor = 1;
                            sounds.play(sounds.se_move);
                        } else {
                            continue_frames = 0;
                        }
                    }
                    if (menu_confirm || btn_plus) {
                        if (continue_cursor == 0) {
                            sounds.play(sounds.se_confirm);
                            p1_score = 0; // Authentic Arcade continue score reset
                            start_battle_from_slots(cs_p1_slot, cs_p2_slot);
                            continue;
                        } else {
                            continue_frames = 0;
                        }
                    }
                    if (continue_frames <= 0) {
                        sounds.play(sounds.se_cancel);
                        if (audio_ok) sounds.stop_bgm();
                        arcade_stage = 1;
                        arcade_ladder_ready = false;
                        state = AppState::Title;
                        continue;
                    }
                }
            } else {
                if (menu_confirm && result_timer >= 35) {
                    sounds.play(sounds.se_confirm);
                    if (mode == GameMode::Arcade && last_winner_side == 1) {
                        arcade_stage++;
                        if (arcade_stage > 8) {
                            arcade_stage = 1;
                            arcade_ladder_ready = false;
                            stfr_scroll = 0.0f;
                            if (audio_ok) sounds.play_bgm(5, false); // EFZ.exe @ 0x775a17: Staff Roll BGM05.WAV
                            state = tex_stfr ? AppState::StaffRoll : AppState::Title;
                            continue;
                        }
                    }
                    start_battle_from_slots(cs_p1_slot, cs_p2_slot);
                    continue;
                }
                if (menu_cancel || btn_plus) {
                    sounds.play(sounds.se_cancel);
                    if (audio_ok) sounds.play_bgm(0, true);
                    arcade_stage = 1;
                    arcade_ladder_ready = false;
                    cs_step = CharSelStep::PickP1Char;
                    state = AppState::CharSelect;
                    continue;
                }
            }
            SDL_SetRenderDrawColor(ren, 12, 18, 42, 255);
            SDL_RenderClear(ren);
            if (tex_csel_bg) {
                SDL_Rect src_b{0, 240, 320, 240};
                SDL_Rect dst_b{0, 0, kLogicalW, kLogicalH};
                SDL_RenderCopy(ren, tex_csel_bg, &src_b, &dst_b);
            }
            // Smooth ease-out transition: portrait slides in from left, quote bubble & WINNER slide/fade in
            if (tex_win_portrait && result_timer >= 4) {
                float pt = std::min(1.0f, static_cast<float>(result_timer - 4) / 24.0f);
                float ease = 1.0f - (1.0f - pt) * (1.0f - pt);
                int target_x = tex_win_quote ? -115 : 0;
                int px = target_x - static_cast<int>((1.0f - ease) * 260.0f);
                SDL_SetTextureAlphaMod(tex_win_portrait, static_cast<Uint8>(ease * 255.0f));
                SDL_Rect pdst{px, 0, kLogicalW, kLogicalH};
                SDL_RenderCopy(ren, tex_win_portrait, nullptr, &pdst);
                SDL_SetTextureAlphaMod(tex_win_portrait, 255);
            }
            if (tex_win_quote && result_timer >= 20) {
                float qt = std::min(1.0f, static_cast<float>(result_timer - 20) / 18.0f);
                float qease = 1.0f - (1.0f - qt) * (1.0f - qt);
                int qx = static_cast<int>((1.0f - qease) * 90.0f);
                SDL_SetTextureAlphaMod(tex_win_quote, static_cast<Uint8>(qease * 255.0f));
                SDL_Rect qdst{qx, 0, kLogicalW, kLogicalH};
                SDL_RenderCopy(ren, tex_win_quote, nullptr, &qdst);
                SDL_SetTextureAlphaMod(tex_win_quote, 255);
            }
            if (tex_winner && result_timer >= 16) {
                float wt = std::min(1.0f, static_cast<float>(result_timer - 16) / 18.0f);
                float wease = 1.0f - (1.0f - wt) * (1.0f - wt);
                int wy = 14 - static_cast<int>((1.0f - wease) * 48.0f);
                SDL_SetTextureAlphaMod(tex_winner, static_cast<Uint8>(wease * 255.0f));
                // WINNER.dat is 320x96: y=0..47 gold WINNER (1P), y=48..95 orange WINNER (2P)
                SDL_Rect wsrc{0, (last_winner_side == 1) ? 0 : 48, 320, 48};
                SDL_Rect wdst{10, wy, 320, 48};
                SDL_RenderCopy(ren, tex_winner, &wsrc, &wdst);
                SDL_SetTextureAlphaMod(tex_winner, 255);
            }
            if (tex_result && mode == GameMode::Arcade && result_timer >= 24) {
                // Authentic SYSTEM/result.dat "stage 1..final result" banner in top-right (non-overlapping!)
                static constexpr int kStageResY[8] = {4, 44, 86, 130, 170, 214, 254, 294};
                int st_i = std::max(0, std::min(7, arcade_stage - 1));
                SDL_Rect rsrc{0, kStageResY[st_i], 216, 42};
                SDL_Rect rdst{kLogicalW - 228, 12, 216, 42};
                SDL_RenderCopy(ren, tex_result, &rsrc, &rdst);
                char sc_txt[32];
                std::snprintf(sc_txt, sizeof(sc_txt), "SCORE %08d", p1_score);
                draw_mini_text(ren, sc_txt, kLogicalW - 140, 58, 2, 255, 240, 140);
            }
            // Authentic EFZ Arcade Defeat Continue Countdown Box (SYSTEM/result.dat)
            if (arcade_defeat && result_timer >= 28 && tex_result) {
                SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
                SDL_SetRenderDrawColor(ren, 6, 10, 26, 178);
                SDL_Rect dim_bg{0, 0, kLogicalW, kLogicalH};
                SDL_RenderFillRect(ren, &dim_bg);

                // "コンティニュー?" (0, 475, 154, 23) -> 308x46 centered
                SDL_Rect c_src{0, 475, 154, 23};
                SDL_Rect c_dst{(kLogicalW - 308) / 2, 134, 308, 46};
                SDL_RenderCopy(ren, tex_result, &c_src, &c_dst);

                // Glowing countdown digit 9..0 (digit*16, 454, 16, 21) -> 64x84 centered
                int sec_dig = std::max(0, std::min(9, (continue_frames - 1) / 60));
                int pulse = ((continue_frames % 60) > 50) ? 4 : 0;
                SDL_Rect d_src{sec_dig * 16, 454, 16, 21};
                SDL_Rect d_dst{(kLogicalW - (64 + pulse * 2)) / 2, 200 - pulse, 64 + pulse * 2, 84 + pulse * 2};
                SDL_RenderCopy(ren, tex_result, &d_src, &d_dst);

                // YES / NO (lit y=498 h=22, dim y=520 h=16)
                SDL_Rect yes_s = (continue_cursor == 0) ? SDL_Rect{0, 498, 51, 22} : SDL_Rect{0, 520, 39, 16};
                SDL_Rect yes_d = (continue_cursor == 0) ? SDL_Rect{186, 310, 102, 44} : SDL_Rect{198, 316, 78, 32};
                SDL_Rect no_s  = (continue_cursor == 1) ? SDL_Rect{51, 498, 40, 22} : SDL_Rect{39, 520, 29, 16};
                SDL_Rect no_d  = (continue_cursor == 1) ? SDL_Rect{358, 310, 80, 44} : SDL_Rect{368, 316, 58, 32};
                SDL_RenderCopy(ren, tex_result, &yes_s, &yes_d);
                SDL_RenderCopy(ren, tex_result, &no_s, &no_d);
            }
            // Seamless white-to-scene fade-in continuing from KO white flash
            if (result_timer < 24) {
                Uint8 fa = static_cast<Uint8>(std::max(0, 255 - result_timer * 11));
                SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
                SDL_SetRenderDrawColor(ren, 255, 255, 255, fa);
                SDL_Rect full{0, 0, kLogicalW, kLogicalH};
                SDL_RenderFillRect(ren, &full);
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
                        if (audio_ok) sounds.stop_bgm();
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
                            int vid = char_select_voice_id(kGridRoster[cs_p1_slot]);
                            if (audio_ok && vid >= 0) sounds.play_id(vid);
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
                            int vid = char_select_voice_id(kGridRoster[cs_p2_slot]);
                            if (audio_ok && vid >= 0) sounds.play_id(vid);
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

            // 1P Portrait (left side): per-character tuned offset (Misuzu=-236, Mishio=-132, others=-192)
            bool show_p1_portrait = (cs_step != CharSelStep::PickP1Char) && p1_portrait_tex;
            if (show_p1_portrait) {
                int off1 = kPortraitOffset[cs_p1_slot];
                SDL_Rect dst{-off1, 0, 640, 480};
                SDL_RenderCopyEx(ren, p1_portrait_tex, nullptr, &dst, 0.0, nullptr, SDL_FLIP_HORIZONTAL);
            }

            // 2P Portrait (right side): per-character tuned offset
            bool show_p2_portrait = (cs_step == CharSelStep::PickP2Color) && p2_portrait_tex;
            if (show_p2_portrait) {
                int off2 = kPortraitOffset[cs_p2_slot];
                SDL_Rect dst{off2, 0, 640, 480};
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
        fps_frames++;
        Uint32 now_tick = SDL_GetTicks();
        if (now_tick - fps_last_tick >= 500) {
            cur_fps = static_cast<int>((fps_frames * 1000u) / std::max<Uint32>(1u, now_tick - fps_last_tick));
            fps_frames = 0;
            fps_last_tick = now_tick;
        }

        if (btn_plus) {
            sounds.play(sounds.se_cancel);
            if (replay_playing) {
                replay_playing = false;
                if (audio_ok) sounds.play_bgm(7, true);
                state = AppState::Replay;
                continue;
            }
            cs_step = CharSelStep::PickP1Char;
            if (p1_portrait_tex) { SDL_DestroyTexture(p1_portrait_tex); p1_portrait_tex = nullptr; }
            if (p2_portrait_tex) { SDL_DestroyTexture(p2_portrait_tex); p2_portrait_tex = nullptr; }
            if (audio_ok) sounds.play_bgm(0, true);
            state = AppState::CharSelect;
            continue;
        }

        (void)prev_zl; (void)prev_zr;

        InputState in1 = poll_pad_input(pads[0], prev_p1_btns);
        in1.left  = in1.left  || keys[SDL_SCANCODE_A] || keys[SDL_SCANCODE_LEFT];
        in1.right = in1.right || keys[SDL_SCANCODE_D] || keys[SDL_SCANCODE_RIGHT];
        in1.down  = in1.down  || keys[SDL_SCANCODE_S] || keys[SDL_SCANCODE_DOWN];
        in1.up    = in1.up    || keys[SDL_SCANCODE_W] || keys[SDL_SCANCODE_UP];

        InputState in2 = p2_ai ? compute_ai_input(p2, p1, cfg_cpu_lv) : poll_pad_input(pads[1], prev_p2_btns);
        if (replay_playing && replay_play_slot >= 0 && replay_play_slot < 9) {
            const auto& rs = replay_slots[replay_play_slot];
            if (replay_play_frame < rs.p1_frames.size()) {
                in1 = unpack_input(rs.p1_frames[replay_play_frame]);
                in2 = unpack_input(rs.p2_frames[replay_play_frame]);
                replay_play_frame++;
            } else {
                replay_playing = false;
                state = AppState::Replay;
                if (audio_ok) sounds.play_bgm(7, true);
                continue;
            }
        } else if (!replay_playing && live_recording.p1_frames.size() < 18000) {
            live_recording.valid = true;
            live_recording.p1_slot = p1.grid_slot;
            live_recording.p2_slot = p2.grid_slot;
            live_recording.stage_idx = stage_idx;
            live_recording.p1_frames.push_back(pack_input(in1));
            live_recording.p2_frames.push_back(pack_input(in2));
        }

        bool infinite_hp = (mode == GameMode::Practice);
        if (infinite_hp) {
            if (p1.power < 1000) p1.power = 1000;
            if (p2.power < 1000) p2.power = 1000;
        }

        bool round_over = (!infinite_hp) && (p1.hp <= 0 || p2.hp <= 0);
        if (round_over) {
            if (ko_timer == 0) {
                bool dbl = (p1.hp <= 0 && p2.hp <= 0);
                if (p1.hp <= 0 && p2.hp > 0) p2_wins++;
                else if (p2.hp <= 0 && p1.hp > 0) p1_wins++;
                fx.start_ko(dbl);
                sounds.play(sounds.se_down);
            }
            ko_timer++;
            // Trigger winner victory pose after dramatic KO slow-mo finishes and winner is grounded
            if (ko_timer == 56) {
                bool dbl = (p1.hp <= 0 && p2.hp <= 0);
                if (!dbl) {
                    Fighter& winner = (p2.hp <= 0) ? p1 : p2;
                    if (winner.grounded && winner.hp > 0) {
                        int32_t w_cands[] = {180, 181, 182, 172, 173, 174, 175, 176, 177};
                        int32_t w_ok[9]; int w_cnt = 0;
                        for (int32_t wp : w_cands) if (winner.find_pattern_index(wp) >= 0) w_ok[w_cnt++] = wp;
                        int32_t vpat = (w_cnt > 0) ? w_ok[std::rand() % w_cnt] : 171;
                        winner.set_pattern_by_id(vpat, true);
                    }
                }
            }
            if (ko_timer > 165) {
                ko_timer = 0;
                bool match_over = (p1_wins >= rounds_to_win || p2_wins >= rounds_to_win);
                if (match_over) {
                    if (replay_playing) {
                        replay_playing = false;
                        if (audio_ok) sounds.play_bgm(7, true);
                        state = AppState::Replay;
                        continue;
                    }
                    last_winner_side = (p1_wins >= p2_wins) ? 1 : 2;
                    if (p1.grid_slot >= 0 && p1.grid_slot < 24 && p1.grid_slot != 22) {
                        if (last_winner_side == 1) char_records[p1.grid_slot].wins++;
                        else char_records[p1.grid_slot].losses++;
                    }
                    if (p2.grid_slot >= 0 && p2.grid_slot < 24 && p2.grid_slot != 22) {
                        if (last_winner_side == 2) char_records[p2.grid_slot].wins++;
                        else char_records[p2.grid_slot].losses++;
                    }
                    efz::save_records(data_root, char_records);
                    const Fighter& wf = (last_winner_side == 1) ? p1 : p2;
                    const ColorChoice& wcol = (last_winner_side == 1) ? p1_col : p2_col;
                    if (tex_win_portrait) { SDL_DestroyTexture(tex_win_portrait); tex_win_portrait = nullptr; }
                    if (tex_win_quote) { SDL_DestroyTexture(tex_win_quote); tex_win_quote = nullptr; }
                    // Load authentic full-size winner portrait + Japanese speech-bubble victory quote (SYSTEM/<CHAR>/00..03.dat)!
                    tex_win_portrait = load_colored_portrait(ren, data_root, wf.char_name, wcol);
                    const Fighter& lf_opp = (last_winner_side == 1) ? p2 : p1;
                    bool is_arc_clear = (mode == GameMode::Arcade && last_winner_side == 1 && arcade_stage == 8);
                    tex_win_quote = load_win_quote(ren, data_root, wf.char_name, lf_opp.grid_slot, is_arc_clear);
                    int win_bgm = (mode == GameMode::Arcade && last_winner_side == 1 && arcade_stage == 8) ? 4 : 2;
                    if (audio_ok) sounds.play_bgm(win_bgm, false); // EFZ.exe: BGM02 Victory / BGM04 Final Boss Clear
                    result_timer = 0;
                    continue_cursor = 0;
                    continue_frames = 600;
                    state = AppState::Result;
                    continue;
                } else {
                    round_num++;
                    cam_x = 160.0f;
                    cam_y = 240.0f;
                }
                p1.reset_round(530.0f, true, match_over);
                p2.reset_round(750.0f, false, match_over);
                fx.clear_sparks();
                fx.start_round_intro(round_num);
                            }
        }

        stage_anim.update();
        fx.update(sounds);
        bool intro_lock = fx.locks_combat();
        if (intro_lock) {
            in1 = InputState{};
            in2 = InputState{};
        }

        if (super_freeze > 0) {
            super_freeze--;
        } else if (hitstop > 0) {
            hitstop--;
        } else {
            // Authentic EFZ KO dramatic slow-motion (1/3 speed during first 42 frames of KO!)
            bool ko_slowmo_skip = (round_over && ko_timer > 0 && ko_timer <= 42 && (ko_timer % 3 != 0));
            if (!ko_slowmo_skip) {
                p1.update(in1, p2.x, round_over || intro_lock, sounds, fx, super_freeze);
                p2.update(in2, p1.x, round_over || intro_lock, sounds, fx, super_freeze);
                resolve_pushboxes(p1, p2);
                fx.simple_fx = (cfg_fx_idx == 0);
                int battle_dmg_pct = (cfg_dmg_idx == 0) ? 50 : ((cfg_dmg_idx == 2) ? 200 : 100);
                if (!round_over && !intro_lock) {
                    check_close_throw_and_recoil(p1, p2, in1, in2, sounds, fx, hitstop, infinite_hp);
                    check_attack_hit(p1, p2, in2, sounds, fx, hitstop, infinite_hp, cam_shake, p1_score, battle_dmg_pct);
                    check_attack_hit(p2, p1, in1, sounds, fx, hitstop, infinite_hp, cam_shake, p2_score, battle_dmg_pct);
                    auto upd_rec = [&](const Fighter& f) {
                        if (!replay_playing && mode != GameMode::Practice &&
                            f.grid_slot >= 0 && f.grid_slot < 24 && f.grid_slot != 22) {
                            if (f.combo_count > char_records[f.grid_slot].max_combo)
                                char_records[f.grid_slot].max_combo = f.combo_count;
                            if (f.combo_damage * 10 > char_records[f.grid_slot].max_damage)
                                char_records[f.grid_slot].max_damage = f.combo_damage * 10;
                        }
                    };
                    upd_rec(p1);
                    upd_rec(p2);
                }
            }
        }

        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);

        // Authentic EFZ 320x240 camera smoothly tracking midpoint inside 640x480 stage
        float mid_world_x = (p1.x + p2.x) * 0.5f;
        float target_cam_x = std::max(0.0f, std::min(320.0f, (mid_world_x * 0.5f) - 160.0f));
        float top_air_y = std::min(p1.y, p2.y);
        float lift = std::max(0.0f, (static_cast<float>(kGroundY) - top_air_y) * 0.35f);
        float target_cam_y = std::max(150.0f, 240.0f - lift);
        cam_x += (target_cam_x - cam_x) * 0.18f;
        cam_y += (target_cam_y - cam_y) * 0.18f;
        int shake_dx = 0, shake_dy = 0;
        if (cam_shake > 0) {
            shake_dx = ((cam_shake & 1) ? 1 : -1) * std::min(10, cam_shake);
            shake_dy = ((cam_shake & 2) ? 1 : -1) * std::min(6, (cam_shake + 1) / 2);
            cam_shake--;
        }
        int cam_x_px = static_cast<int>(cam_x * 2.0f) + shake_dx;
        int cam_y_px = static_cast<int>((cam_y - 240.0f) * 2.0f) + shake_dy;

        bool super_active = (p1.move_tier == 5 || p2.move_tier == 5);
        if (super_freeze > 0) {
            // Original EFZ Super Freeze: dramatic darkened stage spotlight for Super Flash
            SDL_Texture* freeze_bg = bg_b_tex ? bg_b_tex : bg_tex;
            if (freeze_bg) {
                SDL_Rect bg_src{static_cast<int>(cam_x), static_cast<int>(cam_y), 320, 240};
                SDL_Rect bg_dst{0, 0, kLogicalW, kLogicalH};
                SDL_RenderCopy(ren, freeze_bg, &bg_src, &bg_dst);
            }
            SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(ren, 0, 0, 12, 212);
            SDL_Rect full{0, 0, kLogicalW, kLogicalH};
            SDL_RenderFillRect(ren, &full);
        } else {
            SDL_Texture* active_bg = (super_active && bg_b_tex) ? bg_b_tex : bg_tex;
            if (active_bg) {
                SDL_Rect bg_src{static_cast<int>(cam_x), static_cast<int>(cam_y), 320, 240};
                SDL_Rect bg_dst{0, 0, kLogicalW, kLogicalH};
                SDL_RenderCopy(ren, active_bg, &bg_src, &bg_dst);
            }
            if (!super_active) stage_anim.render(ren, cam_x, cam_y);
        }

        p1.render(ren, show_boxes, cam_x_px, cam_y_px);
        p2.render(ren, show_boxes, cam_x_px, cam_y_px);

        // Under-character Juggle / Stun Meter during aerial hitstun
        auto draw_juggle_bar = [&](const Fighter& f) {
            if (f.stun_frames <= 0 || f.grounded) return;
            int sx = static_cast<int>(f.x) - cam_x_px - 32;
            int sy = static_cast<int>(f.y) - cam_y_px + 8;
            float ratio = std::max(0.0f, std::min(1.0f, static_cast<float>(f.stun_frames) / static_cast<float>(std::max(1, f.max_stun_frames))));
            SDL_SetRenderDrawColor(ren, 12, 16, 28, 220);
            SDL_Rect bg{sx - 1, sy - 1, 66, 7};
            SDL_RenderFillRect(ren, &bg);
            SDL_SetRenderDrawColor(ren, ratio > 0.4f ? 60 : 255, ratio > 0.4f ? 220 : 185, ratio > 0.4f ? 255 : 40, 255);
            SDL_Rect fg{sx, sy, static_cast<int>(64.0f * ratio), 5};
            SDL_RenderFillRect(ren, &fg);
        };
        draw_juggle_bar(p1);
        draw_juggle_bar(p2);

        fx.render_sparks(ren, cam_x_px, cam_y_px);
        draw_hud(ren, tex_obj, tex_csel_ob, p1, p2, p1_wins, p2_wins, cur_fps);

        // High-jump off-screen top bubble indicator (using cropped portrait from chr_sel_ob.dat)
        if (tex_csel_ob) {
            auto draw_air_bubble = [&](const Fighter& f) {
                int sy = static_cast<int>(f.y) - cam_y_px;
                if (sy >= 85 || f.grid_slot < 0 || f.grid_slot >= 24 || f.grid_slot == 22) return;
                int bx = std::max(24, std::min(kLogicalW - 60, static_cast<int>(f.x) - cam_x_px - 18));
                int r = f.grid_slot / 3, c = f.grid_slot % 3;
                int base_x = (r % 2 == 0) ? 9 : 3;
                SDL_SetRenderDrawColor(ren, 235, 245, 255, 230);
                SDL_Rect frame{bx - 2, 86, 40, 26};
                SDL_RenderFillRect(ren, &frame);
                SDL_Rect src{base_x + c * 40 + 2, 10 + r * 26 + 2, 34, 20};
                SDL_Rect dst{bx, 88, 36, 22};
                SDL_RenderCopy(ren, tex_csel_ob, &src, &dst);
            };
            draw_air_bubble(p1);
            draw_air_bubble(p2);
        }
        fx.render_announcer(ren);
        if (round_over && (p1_wins >= rounds_to_win || p2_wins >= rounds_to_win) && ko_timer > 125) {
            int alpha = std::min(255, (ko_timer - 125) * 7);
            SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(ren, 255, 255, 255, static_cast<Uint8>(alpha));
            SDL_Rect full{0, 0, kLogicalW, kLogicalH};
            SDL_RenderFillRect(ren, &full);
        }
        render_frame_parity++;
        if (cfg_fps_idx != 0 || (render_frame_parity & 1) == 0) {
            SDL_RenderPresent(ren);
        } else {
            // 30FPS draw cycle: preserve exact 60Hz (16.67ms) logic pacing without skipping VSync time!
            SDL_Delay(16);
        }
    }

    persist_config();
    efz::save_records(data_root, char_records);
    if (tex_gallery) SDL_DestroyTexture(tex_gallery);
    if (tex_rec_portrait) SDL_DestroyTexture(tex_rec_portrait);
    if (p1_portrait_tex) SDL_DestroyTexture(p1_portrait_tex);
    if (p2_portrait_tex) SDL_DestroyTexture(p2_portrait_tex);
    if (tex_title_bg) SDL_DestroyTexture(tex_title_bg);
    if (tex_title_ob) SDL_DestroyTexture(tex_title_ob);
    if (tex_csel_bg) SDL_DestroyTexture(tex_csel_bg);
    if (tex_csel_ob) SDL_DestroyTexture(tex_csel_ob);
    if (tex_stage_all) SDL_DestroyTexture(tex_stage_all);
    if (tex_stage_preview) SDL_DestroyTexture(tex_stage_preview);
    if (tex_obj) SDL_DestroyTexture(tex_obj);
    fx.destroy();
    sounds.destroy();
    p1.destroy();
    p2.destroy();
    stage_anim.destroy();
    if (tex_score) SDL_DestroyTexture(tex_score);
    if (tex_winner) SDL_DestroyTexture(tex_winner);
    if (tex_result) SDL_DestroyTexture(tex_result);
    if (tex_cfg_bg) SDL_DestroyTexture(tex_cfg_bg);
    if (tex_cfg_alt) SDL_DestroyTexture(tex_cfg_alt);
    if (tex_cfg_ob) SDL_DestroyTexture(tex_cfg_ob);
    if (tex_replay_bg) SDL_DestroyTexture(tex_replay_bg);
    if (tex_replay_ob) SDL_DestroyTexture(tex_replay_ob);
    if (tex_win_portrait) SDL_DestroyTexture(tex_win_portrait);
    if (tex_win_quote) SDL_DestroyTexture(tex_win_quote);
    if (tex_stfr) SDL_DestroyTexture(tex_stfr);
    if (bg_b_tex) SDL_DestroyTexture(bg_b_tex);
    if (bg_tex) SDL_DestroyTexture(bg_tex);
    if (pads[0]) SDL_GameControllerClose(pads[0]);
    if (pads[1]) SDL_GameControllerClose(pads[1]);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    if (audio_ok) Mix_CloseAudio();
    SDL_Quit();
    return 0;
}
