#include "efz_assets.hpp"

#include <SDL2/SDL.h>
#include <SDL2/SDL_mixer.h>

#ifdef __SWITCH__
#include <switch.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

constexpr int kLogicalW = 640;
constexpr int kLogicalH = 480;
constexpr int kGroundY = 432;

SDL_Texture* create_texture_from_raw(SDL_Renderer* ren, const efz::RawImage& img) {
    if (img.width == 0 || img.height == 0 || img.rgba.empty()) return nullptr;
    SDL_Texture* tex = SDL_CreateTexture(
        ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, img.width, img.height);
    if (!tex) return nullptr;
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_UpdateTexture(tex, nullptr, img.rgba.data(), img.width * 4);
    return tex;
}

struct Fighter {
    efz::SpritePack pack;
    efz::PatFile pat;
    std::vector<SDL_Texture*> textures;
    std::vector<Mix_Chunk*> voices;

    float x = 320.0f;
    float y = static_cast<float>(kGroundY);
    float vx = 0.0f;
    float vy = 0.0f;
    bool facing_right = true;
    bool grounded = true;

    int32_t pat_idx = 0;   // index into pat.patterns
    int32_t frame_idx = 0;
    int32_t frame_timer = 0;
    bool action_locked = false;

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

    void set_pattern_by_index(int32_t idx, bool lock = false) {
        if (pat.patterns.empty()) return;
        if (idx < 0) idx = static_cast<int32_t>(pat.patterns.size()) - 1;
        if (idx >= static_cast<int32_t>(pat.patterns.size())) idx = 0;
        if (pat_idx == idx && !lock) return;
        pat_idx = idx;
        frame_idx = 0;
        frame_timer = 0;
        action_locked = lock;
    }

    void set_pattern_by_id(int32_t id, bool lock = false) {
        int32_t idx = find_pattern_index(id);
        if (idx >= 0) set_pattern_by_index(idx, lock);
    }

    void play_voice(size_t slot) {
        if (slot < voices.size() && voices[slot]) {
            Mix_PlayChannel(-1, voices[slot], 0);
        }
    }

    void update(bool left, bool right, bool down, bool up) {
        if (pat.patterns.empty()) return;

        // Horizontal / jump physics when not action-locked
        if (!action_locked) {
            if (grounded) {
                if (up) {
                    vy = -10.5f;
                    grounded = false;
                    set_pattern_by_id(9, false); // jump
                } else if (down) {
                    vx = 0.0f;
                    set_pattern_by_id(3, false); // crouch
                } else if (right) {
                    vx = 3.2f;
                    facing_right = true;
                    set_pattern_by_id(1, false); // walk forward
                } else if (left) {
                    vx = -3.2f;
                    facing_right = false;
                    set_pattern_by_id(2, false); // walk back / move
                } else {
                    vx = 0.0f;
                    set_pattern_by_id(0, false); // idle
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
                if (!action_locked) set_pattern_by_id(0, false);
            }
        }

        if (x < 40.0f) x = 40.0f;
        if (x > kLogicalW - 40.0f) x = kLogicalW - 40.0f;

        // Advance frame timer
        const auto& anim = pat.patterns[static_cast<size_t>(pat_idx)];
        if (anim.frames.empty()) return;
        const auto& f = anim.frames[static_cast<size_t>(frame_idx)];
        int32_t dur = std::max<int32_t>(1, f.duration);
        frame_timer++;
        if (frame_timer >= dur) {
            frame_timer = 0;
            frame_idx++;
            if (frame_idx >= static_cast<int32_t>(anim.frames.size())) {
                if (action_locked) {
                    action_locked = false;
                    set_pattern_by_id(0, false);
                } else {
                    frame_idx = 0;
                }
            }
        }
    }

    void render(SDL_Renderer* ren, bool show_boxes) const {
        if (pat.patterns.empty()) return;
        const auto& anim = pat.patterns[static_cast<size_t>(pat_idx)];
        if (anim.frames.empty()) return;
        const auto& f = anim.frames[static_cast<size_t>(frame_idx)];

        if (f.image_index < 0 || static_cast<size_t>(f.image_index) >= textures.size()) return;
        SDL_Texture* tex = textures[static_cast<size_t>(f.image_index)];
        if (!tex) return;

        int tex_w = 0, tex_h = 0;
        SDL_QueryTexture(tex, nullptr, nullptr, &tex_w, &tex_h);

        // Scale character 2x to match EFZ 320x240 sprite space on 640x480 stage
        constexpr int kScale = 2;
        int draw_w = tex_w * kScale;
        int draw_h = tex_h * kScale;

        int draw_x = facing_right
            ? static_cast<int>(x) - f.origin_x * kScale
            : static_cast<int>(x) - (tex_w - f.origin_x) * kScale;
        int draw_y = static_cast<int>(y) - f.origin_y * kScale;

        SDL_Rect dst{draw_x, draw_y, draw_w, draw_h};
        SDL_RendererFlip flip = facing_right ? SDL_FLIP_NONE : SDL_FLIP_HORIZONTAL;
        SDL_RenderCopyEx(ren, tex, nullptr, &dst, 0.0, nullptr, flip);

        if (show_boxes) {
            auto draw_box = [&](const efz::Box& b, Uint8 r, Uint8 g, Uint8 bl) {
                if (!b.valid()) return;
                int bx1 = facing_right ? b.x1 : (tex_w - b.x2);
                int bx2 = facing_right ? b.x2 : (tex_w - b.x1);
                SDL_Rect rc{
                    draw_x + bx1 * kScale,
                    draw_y + b.y1 * kScale,
                    (bx2 - bx1) * kScale,
                    (b.y2 - b.y1) * kScale
                };
                SDL_SetRenderDrawColor(ren, r, g, bl, 70);
                SDL_RenderFillRect(ren, &rc);
                SDL_SetRenderDrawColor(ren, r, g, bl, 220);
                SDL_RenderDrawRect(ren, &rc);
            };

            draw_box(f.pushbox, 255, 220, 40);
            for (const auto& hb : f.hurtboxes) draw_box(hb, 60, 220, 100);
            for (const auto& ab : f.hitboxes) draw_box(ab, 240, 60, 60);
        }
    }
};

SDL_Texture* load_stage_bg(SDL_Renderer* ren, const std::string& data_root, int stage_idx) {
    char rel[64];
    std::snprintf(rel, sizeof(rel), "SYSTEM/BG/bg%02d.dat", stage_idx);
    std::string full = efz::resolve_path_ci(data_root, rel);
    efz::RawImage img;
    if (!efz::load_raw_dat(full, img, true, false)) return nullptr;
    return create_texture_from_raw(ren, img);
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
        "Eternal Fighter Zero - Switch Native Port",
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

    SDL_GameController* pad = nullptr;
    for (int i = 0; i < SDL_NumJoysticks(); ++i) {
        if (SDL_IsGameController(i)) {
            pad = SDL_GameControllerOpen(i);
            if (pad) break;
        }
    }

    // Load initial stage background
    int stage_idx = 0;
    SDL_Texture* bg_tex = load_stage_bg(ren, data_root, stage_idx);

    // Load Mizuka sprites & pattern data
    Fighter fighter;
    std::string dat_path = efz::resolve_path_ci(data_root, "MIZUKA/mizuka.dat");
    std::string pat_path = efz::resolve_path_ci(data_root, "MIZUKA/mizuka.pat");

    if (efz::load_sprite_dat(dat_path, fighter.pack)) {
        fighter.textures.reserve(fighter.pack.sprites.size());
        for (const auto& sp : fighter.pack.sprites) {
            fighter.textures.push_back(create_texture_from_raw(ren, sp));
        }
    }
    efz::load_pat(pat_path, fighter.pat);

    // Load BGM & sample character voices
    Mix_Music* bgm = nullptr;
    if (audio_ok) {
        std::string bgm_path = efz::resolve_path_ci(data_root, "WAVE/BGM/BGM00.WAV");
        bgm = Mix_LoadMUS(bgm_path.c_str());
        if (bgm) {
            Mix_VolumeMusic(80);
            Mix_PlayMusic(bgm, -1);
        }
        for (int i = 0; i < 6; ++i) {
            char vrel[64];
            std::snprintf(vrel, sizeof(vrel), "MIZUKA/WAVE/%02d.wav", i);
            std::string vpath = efz::resolve_path_ci(data_root, vrel);
            fighter.voices.push_back(Mix_LoadWAV(vpath.c_str()));
        }
    }

    bool running = true;
    bool show_boxes = true;

    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                running = false;
            } else if (ev.type == SDL_CONTROLLERDEVICEADDED && !pad) {
                if (SDL_IsGameController(ev.cdevice.which)) {
                    pad = SDL_GameControllerOpen(ev.cdevice.which);
                }
            } else if (ev.type == SDL_CONTROLLERBUTTONDOWN) {
                switch (ev.cbutton.button) {
                    case SDL_CONTROLLER_BUTTON_START: // Switch Plus (+)
                        running = false;
                        break;
                    case SDL_CONTROLLER_BUTTON_BACK: // Switch Minus (-)
                        show_boxes = !show_boxes;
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
                    case SDL_CONTROLLER_BUTTON_A:
                        fighter.set_pattern_by_index(12, true);
                        fighter.play_voice(0);
                        break;
                    case SDL_CONTROLLER_BUTTON_B:
                        fighter.set_pattern_by_index(14, true);
                        fighter.play_voice(1);
                        break;
                    case SDL_CONTROLLER_BUTTON_X:
                        fighter.set_pattern_by_index(16, true);
                        fighter.play_voice(2);
                        break;
                    case SDL_CONTROLLER_BUTTON_Y:
                        fighter.set_pattern_by_index(18, true);
                        fighter.play_voice(3);
                        break;
                    default:
                        break;
                }
            } else if (ev.type == SDL_KEYDOWN && !ev.key.repeat) {
                switch (ev.key.keysym.sym) {
                    case SDLK_ESCAPE: running = false; break;
                    case SDLK_h: show_boxes = !show_boxes; break;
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
                    case SDLK_z: fighter.set_pattern_by_index(fighter.pat_idx - 1, true); break;
                    case SDLK_x: fighter.set_pattern_by_index(fighter.pat_idx + 1, true); break;
                    case SDLK_j: fighter.set_pattern_by_index(12, true); fighter.play_voice(0); break;
                    case SDLK_k: fighter.set_pattern_by_index(14, true); fighter.play_voice(1); break;
                    default: break;
                }
            }
        }

        // Poll ZL/ZR triggers for stepping through all 241 patterns
        static bool prev_zl = false, prev_zr = false;
        bool cur_zl = pad && SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 16000;
        bool cur_zr = pad && SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 16000;
        if (cur_zl && !prev_zl) fighter.set_pattern_by_index(fighter.pat_idx - 1, true);
        if (cur_zr && !prev_zr) fighter.set_pattern_by_index(fighter.pat_idx + 1, true);
        prev_zl = cur_zl;
        prev_zr = cur_zr;

        const Uint8* keys = SDL_GetKeyboardState(nullptr);
        bool left = keys[SDL_SCANCODE_LEFT] || keys[SDL_SCANCODE_A];
        bool right = keys[SDL_SCANCODE_RIGHT] || keys[SDL_SCANCODE_D];
        bool down = keys[SDL_SCANCODE_DOWN] || keys[SDL_SCANCODE_S];
        bool up = keys[SDL_SCANCODE_UP] || keys[SDL_SCANCODE_W];

        if (pad) {
            Sint16 ax = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX);
            Sint16 ay = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY);
            left = left || SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_LEFT) || ax < -12000;
            right = right || SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || ax > 12000;
            down = down || SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_DOWN) || ay > 12000;
            up = up || SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_UP) || ay < -12000;
        }

        fighter.update(left, right, down, up);

        // Render 640x480 scene
        SDL_SetRenderDrawColor(ren, 16, 18, 28, 255);
        SDL_RenderClear(ren);

        if (bg_tex) {
            SDL_Rect bg_dst{0, 0, kLogicalW, kLogicalH};
            SDL_RenderCopy(ren, bg_tex, nullptr, &bg_dst);
        }

        fighter.render(ren, show_boxes);
        SDL_RenderPresent(ren);
    }

    if (bgm) Mix_FreeMusic(bgm);
    fighter.destroy();
    if (bg_tex) SDL_DestroyTexture(bg_tex);
    if (pad) SDL_GameControllerClose(pad);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    if (audio_ok) Mix_CloseAudio();
    SDL_Quit();
    return 0;
}
