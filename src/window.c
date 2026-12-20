/*
 * window.c — the SDL3 window behind neogeorecomp's ng_window_t.
 *
 * Picture: the 320x224 frame scaled to any window or screen, shaped like the
 * 4:3 TV it was made for (or square pixels, or stretched), with SDL's pixel
 * art filter (sharp edges, no shimmer at odd sizes), smooth, or plain
 * pixels; integer steps only if asked.
 *
 * Pacing: the game ticks at the Neo Geo's 59.19 Hz. With vsync the frame is
 * presented at the display's rate and the next game frame starts once it is
 * due, so a 60 Hz screen repeats one frame about every 1.2 s. "Match display"
 * runs the game at the display's rate instead (1.4% fast at 60 Hz, 120 Hz
 * too; not at rates without a close fit, like 144 Hz), and the sound
 * follows. Variable refresh presents each frame once, when due, and a
 * FreeSync/G-Sync display refreshes then: 59.19 Hz exactly. Off: timed, may
 * tear.
 *
 * Motion: on a display at least 1.2 times as fast as the game, with vsync,
 * each refresh between two game frames shows an in-between frame
 * (motion.c): the previous frame, its sprites part of the way to where the
 * newest has them. The picture is a game frame late (16.9 ms).
 *
 * Sound: an SDL audio stream at the YM2610's 55.5 kHz; its rate is nudged by
 * up to 0.5% to keep about 60 ms queued, so it neither runs dry nor drifts.
 *
 * Keys: Esc menu, F11 or Alt+Enter full screen, F12 screenshot. Pads: Guide,
 * or Back and Start together, open the menu. The mouse shows a menu button
 * and opens the menu with a right click.
 *
 * Testing without a display: SDL_VIDEO_DRIVER=offscreen with
 *   SB2020_TEST_EVENTS="N:key:Escape,N:hold:Return,N:release:Return,N:pad:a,
 *                       N:padhold:dpup,N:padrelease:dpup,N:axis:leftx+"
 *                      at present N: a key pressed (and let go), held, let go;
 *                      the same for a virtual pad's buttons (SDL names)
 *   N:move:XxY, N:click:XxY, N:rclick:XxY, N:wheel:+1  the mouse, in window coordinates
 *   N:unplug:, N:plug:ps5               the virtual pad disconnected, connected
 *   SB2020_TEST_PAD=xbox|ps5|ps4|switch   the virtual pad, connected at start
 *   SB2020_TEST_SHOTS="N:file.png,..."   the window saved at present N
 *   SB2020_TEST_REFRESH=240              act as a display at that rate (vblank simulated)
 */
#include "window.h"
#include "input.h"
#include "menu.h"
#include "motion.h"
#include "radar.h"
#include "render.h"
#include "settings.h"
#include "switcher.h"
#include "widescreen.h"
#include "widescreen_logic.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define GAME_W 320
#define GAME_H 224
#define NATIVE_HZ 59.185606
#define AUDIO_TARGET_MS 60.0

static SDL_Window *s_win;
static SDL_Renderer *s_ren;
static SDL_Texture *s_tex;            /* the console's own picture, 320x224 */
static SDL_Texture *s_hi;             /* the frame renderer's, at s_hi_scale */
static SDL_Texture *s_cur;            /* the one on screen */
static int s_hi_scale, s_hi_w, s_have_frame, s_need_render;
static const uint32_t *s_last_fb;
static uint64_t s_motion_t0;                   /* the newest game frame's place on the 59.19 Hz timeline */
static uint64_t s_picture_ns, s_pictures;      /* time spent making pictures (pace log) */
static float s_alpha;                          /* where the next picture is between the two game frames */
static SDL_AudioStream *s_audio;
static int s_audio_rate;
static video_config_t s_cfg;
static int s_quit, s_vsync_on, s_shot_pending, s_block_input = 1;
static uint64_t s_next_ns, s_presents, s_mouse_ns, s_last_present;
static double s_period_ns = 1e9 / NATIVE_HZ, s_refresh_hz;
static float s_audio_ratio = 1.0f;
static char s_title[128];

/* ---- configuration ---- */

static const char *const k_aspect[] = { "tv", "square", "stretch", "wide" };
static const char *const k_wide_hud[] = { "centered", "anchored" };
static const char *const k_filter[] = { "sharp", "smooth", "pixels", "crt", "edges" };
static const char *const k_resolution[] = { "auto", "original", "2x", "3x", "4x", "6x", "8x" };
static const int k_res_scale[] = { 0, 1, 2, 3, 4, 6, 8 };
static const char *const k_shrink[] = { "smooth", "original" };
static const char *const k_transparency[] = { "smooth", "original" };
static const char *const k_motion[] = { "smooth", "off" };
static const char *const k_language[] = { "english", "japanese" };
static const char *const k_pacing[] = { "original", "display" };
static const char *const k_sync[] = { "vsync", "vrr", "off" };

static int pick(const char *v, const char *const *names, int n, int def) {
    for (int i = 0; i < n; i++) if (v && !strcmp(v, names[i])) return i;
    return def;
}

/* Started from RecompLauncher's Big Picture mode: full screen, without changing the player's own
 * choice in settings.ini, until they leave full screen themselves */
static int s_fs_forced;

static void load_config(void) {
    s_cfg.fullscreen = settings_get_int("fullscreen", 0, 0, 1);
    const char *mode = getenv("RECOMPLAUNCHER_MODE");
    if (!s_cfg.fullscreen && mode && !strcmp(mode, "bigpicture")) s_cfg.fullscreen = s_fs_forced = 1;
    s_cfg.aspect = pick(settings_get("aspect", NULL), k_aspect, ASPECT_COUNT, ASPECT_TV);
    s_cfg.wide_hud = pick(settings_get("wide_hud", NULL), k_wide_hud, WIDE_HUD_MODE_COUNT, WIDE_HUD_CENTERED);
    s_cfg.filter = pick(settings_get("filter", NULL), k_filter, FILTER_COUNT, FILTER_SHARP);
    s_cfg.resolution = pick(settings_get("resolution", NULL), k_resolution, RES_COUNT, RES_AUTO);
    s_cfg.shrink = pick(settings_get("shrink", NULL), k_shrink, SHRINK_COUNT, SHRINK_SMOOTH);
    s_cfg.transparency = pick(settings_get("transparency", NULL), k_transparency, TRANSPARENCY_COUNT, TRANSPARENCY_SMOOTH);
    s_cfg.motion = pick(settings_get("motion", NULL), k_motion, MOTION_COUNT, MOTION_SMOOTH);
    s_cfg.radar = settings_get_int("fielding_radar", 1, 0, 1);
    s_cfg.language = pick(settings_get("language", NULL), k_language, LANG_COUNT, LANG_ENGLISH);
    s_cfg.integer = settings_get_int("integer_scale", 0, 0, 1);
    s_cfg.pacing = pick(settings_get("pacing", NULL), k_pacing, PACE_COUNT, PACE_ORIGINAL);
    s_cfg.sync = pick(settings_get("sync", NULL), k_sync, SYNC_COUNT, SYNC_VSYNC);
    s_cfg.music = settings_get_int("music_volume", 100, 0, 100);
    s_cfg.effects = settings_get_int("effects_volume", 100, 0, 100);
}

static void save_config(void) {
    if (!s_cfg.fullscreen) s_fs_forced = 0;
    settings_set_int("fullscreen", s_fs_forced ? 0 : s_cfg.fullscreen);
    settings_set("aspect", k_aspect[s_cfg.aspect]);
    settings_set("wide_hud", k_wide_hud[s_cfg.wide_hud]);
    settings_set("filter", k_filter[s_cfg.filter]);
    settings_set("resolution", k_resolution[s_cfg.resolution]);
    settings_set("shrink", k_shrink[s_cfg.shrink]);
    settings_set("transparency", k_transparency[s_cfg.transparency]);
    settings_set("motion", k_motion[s_cfg.motion]);
    settings_set_int("fielding_radar", s_cfg.radar);
    settings_set("language", k_language[s_cfg.language]);
    settings_set_int("integer_scale", s_cfg.integer);
    settings_set("pacing", k_pacing[s_cfg.pacing]);
    settings_set("sync", k_sync[s_cfg.sync]);
    settings_set_int("music_volume", s_cfg.music);
    settings_set_int("effects_volume", s_cfg.effects);
    settings_save();
}

video_config_t *window_config(void) { return &s_cfg; }
int window_language_country(int language) { return language == LANG_JAPANESE ? 0 : 2; }
double window_refresh_hz(void) { return s_refresh_hz; }

int window_motion_active(void) {
    return s_cfg.motion == MOTION_SMOOTH && s_cfg.sync == SYNC_VSYNC && s_vsync_on &&
           s_refresh_hz >= NATIVE_HZ * 1.2 && s_cfg.resolution != RES_ORIGINAL && s_cfg.filter != FILTER_EDGES;
}
void window_quit(void) { s_quit = 1; fprintf(stderr, "[window] quit from the menu\n"); }
void window_toast(const char *msg) { menu_toast(msg); }

static void update_refresh(void) {
    const SDL_DisplayMode *m = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(s_win));
    s_refresh_hz = m && m->refresh_rate > 1.0f ? m->refresh_rate : 0.0;
    if (getenv("SB2020_TEST_REFRESH")) s_refresh_hz = atof(getenv("SB2020_TEST_REFRESH"));
    /* Match display: as many refreshes per game frame as fit 59.19 Hz best,
     * if that is within 2% of it. */
    s_period_ns = 1e9 / NATIVE_HZ;
    if (s_cfg.pacing == PACE_DISPLAY && s_cfg.sync == SYNC_VSYNC && s_refresh_hz > 0 && s_vsync_on) {
        int k = (int)(s_refresh_hz / NATIVE_HZ + 0.5);
        if (k < 1) k = 1;
        double hz = s_refresh_hz / k;
        if (hz > NATIVE_HZ * 0.98 && hz < NATIVE_HZ * 1.02) s_period_ns = 1e9 / hz;
    }
    s_audio_ratio = (float)((1e9 / NATIVE_HZ) / s_period_ns);
}

static SDL_ScaleMode scale_mode(void) {
    return s_cfg.filter == FILTER_SHARP ? SDL_SCALEMODE_PIXELART :
           s_cfg.filter == FILTER_PIXELS ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR;
}

void window_apply(void) {
    if (!s_win) return;
    SDL_SetWindowFullscreen(s_win, s_cfg.fullscreen != 0);
    SDL_SetTextureScaleMode(s_tex, scale_mode());
    if (s_hi) SDL_SetTextureScaleMode(s_hi, scale_mode());
    s_need_render = 1;
    widescreen_set(s_cfg.aspect == ASPECT_WIDE);
    widescreen_hud_set(s_cfg.aspect == ASPECT_WIDE && s_cfg.wide_hud == WIDE_HUD_ANCHORED);
    radar_set_enabled(s_cfg.radar);
    s_vsync_on = s_cfg.sync != SYNC_OFF && SDL_SetRenderVSync(s_ren, 1);
    if (s_cfg.sync == SYNC_OFF) SDL_SetRenderVSync(s_ren, 0);
    update_refresh();
    ng_set_volume(s_cfg.music, s_cfg.effects);
    save_config();
}

/* ---- picture ---- */

static SDL_FRect game_rect(int w, int h) {
    double gw = s_cfg.aspect == ASPECT_WIDE ? (double)WIDE_W : (double)GAME_W;
    double aspect = s_cfg.aspect == ASPECT_TV ? 4.0 / 3.0 :
                    s_cfg.aspect == ASPECT_WIDE ? 16.0 / 9.0 : (double)GAME_W / GAME_H;
    SDL_FRect r;
    if (s_cfg.aspect == ASPECT_STRETCH) { r.x = 0; r.y = 0; r.w = (float)w; r.h = (float)h; return r; }
    double rh = h, rw = rh * aspect;
    if (rw > w) { rw = w; rh = rw / aspect; }
    if (s_cfg.integer && rh >= GAME_H) {
        int k = (int)(rh / GAME_H);
        rh = (double)k * GAME_H;
        rw = s_cfg.aspect == ASPECT_TV ? rh * aspect : (double)k * gw;
    }
    r.w = (float)(int)(rw + 0.5); r.h = (float)(int)(rh + 0.5);
    r.x = (float)(int)((w - r.w) / 2); r.y = (float)(int)((h - r.h) / 2);
    return r;
}

static void save_png(const char *path, const SDL_Rect *area) {
    SDL_Surface *s = SDL_RenderReadPixels(s_ren, area);
    if (!s) { fprintf(stderr, "[window] cannot read the picture: %s\n", SDL_GetError()); return; }
    if (!SDL_SavePNG(s, path)) fprintf(stderr, "[window] cannot write %s: %s\n", path, SDL_GetError());
    SDL_DestroySurface(s);
}

/* The picture as it is on screen (its size, shape and filter), without the bars. */
static void screenshot(SDL_FRect r) {
    char path[1300], stamp[32];
    time_t t = time(NULL);
    strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", localtime(&t));
    SDL_CreateDirectory(paths_screenshots());
    snprintf(path, sizeof(path), "%s/sb2020-%s.png", paths_screenshots(), stamp);
    for (int i = 2; SDL_GetPathInfo(path, NULL) && i < 100; i++)
        snprintf(path, sizeof(path), "%s/sb2020-%s-%d.png", paths_screenshots(), stamp, i);
    SDL_Rect area = { (int)r.x, (int)r.y, (int)r.w, (int)r.h };
    save_png(path, &area);
    menu_toast("Screenshot saved");
    fprintf(stderr, "[window] screenshot %s\n", path);
}

/* The picture for the frame just run (or again, after a setting changed):
 * the console's own, or the frame renderer's at 2x-8x; "auto" is the
 * smallest whole step at least as tall as the picture on screen, so the
 * last scaling step is a small one. CRT needs at least 2x. */
static void make_picture_now(void);
static void make_picture(void) {
    uint64_t t = SDL_GetTicksNS();
    make_picture_now();
    s_picture_ns += SDL_GetTicksNS() - t;
    s_pictures++;
}

static void make_picture_now(void) {
    if (!s_have_frame) return;
    s_need_render = 0;
    int crt = s_cfg.filter == FILTER_CRT, scale;
    int wide_mode = s_cfg.aspect == ASPECT_WIDE;
    int gw = wide_mode ? WIDE_W : GAME_W;
    int wide_opt = wide_mode ? (widescreen_scene_wide() ? 1 : 2) : 0;
    if (s_cfg.resolution == RES_AUTO) {
        int w, h;
        SDL_GetRenderOutputSize(s_ren, &w, &h);
        SDL_FRect r = game_rect(w, h);
        scale = (int)SDL_ceilf(r.h / GAME_H - 0.01f);
    } else {
        scale = k_res_scale[s_cfg.resolution];
    }
    if (scale > RENDER_MAX_SCALE) scale = RENDER_MAX_SCALE;
    if (scale < (crt ? 2 : 1)) scale = crt ? 2 : 1;
    if (s_cfg.resolution == RES_ORIGINAL && !crt && s_cfg.filter != FILTER_EDGES && !wide_mode) {
        if (s_cfg.radar) {
            radar_state_t rs;
            radar_snapshot(&rs);
            if (rs.active) {
                static uint32_t rbuf[GAME_W * GAME_H];
                memcpy(rbuf, s_last_fb, sizeof(rbuf));
                radar_draw(rbuf, GAME_W, 1, &rs);
                SDL_UpdateTexture(s_tex, NULL, rbuf, GAME_W * 4);
                s_cur = s_tex;
                return;
            }
        }
        SDL_UpdateTexture(s_tex, NULL, s_last_fb, GAME_W * 4);
        s_cur = s_tex;
        return;
    }
    if (s_cfg.filter == FILTER_EDGES) scale = 4;              /* 1x, then Scale2x twice */
    if (!s_hi || s_hi_scale != scale || s_hi_w != gw) {
        if (s_hi) SDL_DestroyTexture(s_hi);
        s_hi = SDL_CreateTexture(s_ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, gw * scale, GAME_H * scale);
        if (!s_hi) { fprintf(stderr, "[window] no %dx picture: %s\n", scale, SDL_GetError()); s_cur = s_tex; return; }
        SDL_SetTextureScaleMode(s_hi, scale_mode());
        s_hi_scale = scale;
        s_hi_w = gw;
    }
    void *pixels;
    int pitch;
    if (!SDL_LockTexture(s_hi, NULL, &pixels, &pitch)) { s_cur = s_tex; return; }
    int motion_here = window_motion_active() && motion_ready() && !menu_is_open();
    int deflicker = (s_cfg.resolution != RES_ORIGINAL && s_cfg.transparency == TRANSPARENCY_SMOOTH)
                    ? (motion_here ? 2 : 1) : 0;
    render_opts_t o = {
        scale,
        (s_cfg.resolution == RES_ORIGINAL || s_cfg.shrink == SHRINK_ORIGINAL) ? RENDER_SHRINK_ORIGINAL : RENDER_SHRINK_TRUE,
        crt, deflicker, wide_opt,
        wide_opt == 1 ? widescreen_hud_mask() : 0
    };
    if (motion_here) {
        static render_geom_t geom[381];
        const ng_video_frame_t *fr = motion_frame(s_alpha, geom);
        render_frame_geom(fr, geom, &o, (uint32_t *)pixels, pitch / 4);
    } else if (s_cfg.filter == FILTER_EDGES) {
        static uint32_t one[WIDE_W * GAME_H], two[WIDE_W * 2 * GAME_H * 2];
        const uint32_t *src = s_last_fb;
        if (s_cfg.resolution != RES_ORIGINAL || wide_mode) {
            o.scale = 1;
            render_frame(ng_video_frame(), &o, one, gw);
            src = one;
        }
        render_scale2x(src, gw, GAME_H, gw, two, gw * 2);
        render_scale2x(two, gw * 2, GAME_H * 2, gw * 2, (uint32_t *)pixels, pitch / 4);
    } else if (s_cfg.resolution == RES_ORIGINAL && !wide_mode) render_from_fb(s_last_fb, &o, (uint32_t *)pixels, pitch / 4);
    else render_frame(ng_video_frame(), &o, (uint32_t *)pixels, pitch / 4);
    if (s_cfg.radar) {
        radar_state_t rs;
        radar_snapshot(&rs);
        if (rs.active) radar_draw((uint32_t *)pixels, pitch / 4, scale, &rs);
    }
    SDL_UnlockTexture(s_hi);
    s_cur = s_hi;
}

static void draw(void) {
    int w, h;
    SDL_GetRenderOutputSize(s_ren, &w, &h);
    SDL_SetRenderDrawColor(s_ren, 0, 0, 0, 255);
    SDL_RenderClear(s_ren);
    SDL_FRect r = game_rect(w, h);
    if (s_need_render) make_picture();
    SDL_RenderTexture(s_ren, s_cur, NULL, &r);
    if (s_shot_pending) { s_shot_pending = 0; screenshot(r); }
    int show_cursor_ui = SDL_GetTicksNS() - s_mouse_ns < 2500000000ull && s_mouse_ns;
    menu_draw(s_ren, w, h, show_cursor_ui);
}

/* ---- SB2020_PACE_LOG=1: every 5 s, game frames and presents per second and the sound queued ---- */

static uint64_t s_frames;

static void pace_log(void) {
    static int on = -1;
    static uint64_t t0, f0, p0;
    if (on < 0) on = getenv("SB2020_PACE_LOG") != NULL;
    if (!on) return;
    uint64_t t = SDL_GetTicksNS();
    if (!t0) { t0 = t; f0 = s_frames; p0 = s_presents; return; }
    if (t - t0 < 5000000000ull) return;
    double s = (t - t0) / 1e9;
    double q = s_audio && s_audio_rate ? SDL_GetAudioStreamQueued(s_audio) * 1000.0 / (s_audio_rate * 4) : 0;
    fprintf(stderr, "[pace] %.3f frames/s, %.2f presents/s, sound queued %.1f ms, rate x%.4f, pictures %.3f ms\n",
            (s_frames - f0) / s, (s_presents - p0) / s, q,
            s_audio ? SDL_GetAudioStreamFrequencyRatio(s_audio) : 0.0f, s_pictures ? s_picture_ns / 1e6 / s_pictures : 0.0);
    s_picture_ns = 0; s_pictures = 0;
    t0 = t; f0 = s_frames; p0 = s_presents;
}

/* ---- test hooks ---- */

typedef struct { uint64_t at; char what[96]; } test_ev_t;
static test_ev_t s_tev[256];
static int s_ntev;

static void parse_test_list(const char *env, const char *prefix) {
    const char *v = getenv(env);
    if (!v) return;
    char buf[8192];
    snprintf(buf, sizeof(buf), "%s", v);
    for (char *tok = strtok(buf, ","); tok && s_ntev < 256; tok = strtok(NULL, ",")) {
        char *colon = strchr(tok, ':');
        if (!colon) continue;
        s_tev[s_ntev].at = strtoull(tok, NULL, 10);
        snprintf(s_tev[s_ntev].what, sizeof(s_tev[0].what), "%s%s", prefix, colon + 1);
        s_ntev++;
    }
}

static void push_key(SDL_Scancode sc, int down) {
    SDL_Event e;
    memset(&e, 0, sizeof(e));
    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.scancode = sc;
    e.key.key = SDL_GetKeyFromScancode(sc, SDL_KMOD_NONE, false);
    e.key.down = down != 0;
    e.key.windowID = SDL_GetWindowID(s_win);
    SDL_PushEvent(&e);
}

static SDL_Joystick *s_vpad;
static SDL_JoystickID s_vpad_id;
static int s_vrelease[SDL_GAMEPAD_BUTTON_COUNT];   /* present + 1 at which a tap's button goes up */

static void test_pad_open(const char *kind) {
    static const struct { const char *name; Uint16 vid, pid; } k[] = {
        { "xbox", 0x045e, 0x0b12 }, { "ps5", 0x054c, 0x0ce6 }, { "ps4", 0x054c, 0x09cc }, { "switch", 0x057e, 0x2009 },
    };
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    d.naxes = SDL_GAMEPAD_AXIS_COUNT;
    d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    d.name = "Test pad";
    for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++)
        if (!strcmp(kind, k[i].name)) { d.vendor_id = k[i].vid; d.product_id = k[i].pid; }
    SDL_JoystickID id = SDL_AttachVirtualJoystick(&d);
    s_vpad = id ? SDL_OpenJoystick(id) : NULL;
    s_vpad_id = id;
    if (!s_vpad) fprintf(stderr, "[test] no virtual pad: %s\n", SDL_GetError());
}

static void run_test_events(void) {
    if (s_vpad)
        for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++)
            if (s_vrelease[b] && (uint64_t)s_vrelease[b] == s_presents + 1) {
                SDL_SetJoystickVirtualButton(s_vpad, b, false);
                s_vrelease[b] = 0;
            }
    for (int i = 0; i < s_ntev; i++) {
        if (s_tev[i].at != s_presents) continue;
        const char *w = s_tev[i].what;
        if (!strncmp(w, "unplug:", 7) && s_vpad) {
            SDL_CloseJoystick(s_vpad);
            SDL_DetachVirtualJoystick(s_vpad_id);
            s_vpad = NULL;
            continue;
        }
        if (!strncmp(w, "plug:", 5) && !s_vpad) { test_pad_open(w + 5); continue; }
        if (s_vpad && !strncmp(w, "pad", 3)) {
            const char *name = strchr(w, ':') + 1;
            SDL_GamepadButton b = SDL_GetGamepadButtonFromString(name);
            if (b == SDL_GAMEPAD_BUTTON_INVALID) { fprintf(stderr, "[test] no button %s\n", name); continue; }
            if (!strncmp(w, "pad:", 4)) { SDL_SetJoystickVirtualButton(s_vpad, b, true); s_vrelease[b] = (int)s_presents + 4; }
            else SDL_SetJoystickVirtualButton(s_vpad, b, !strncmp(w, "padhold:", 8));
            continue;
        }
        if (s_vpad && !strncmp(w, "axis:", 5)) {
            char name[32];
            snprintf(name, sizeof(name), "%s", w + 5);
            size_t n = strlen(name);
            char sign = n ? name[n - 1] : 0;
            if (n) name[n - 1] = 0;
            SDL_GamepadAxis a = SDL_GetGamepadAxisFromString(name);
            if (a != SDL_GAMEPAD_AXIS_INVALID)
                SDL_SetJoystickVirtualAxis(s_vpad, a, sign == '+' ? 32767 : sign == '-' ? -32768 : 0);
            continue;
        }
        if (!strncmp(w, "move:", 5) || !strncmp(w, "click:", 6) || !strncmp(w, "rclick:", 7) || !strncmp(w, "wheel:", 6)) {
            SDL_Event e;
            float x = 0, y = 0;
            const char *at = strchr(w, ':') + 1;
            SDL_GetMouseState(&x, &y);
            if (w[0] != 'w') sscanf(at, "%fx%f", &x, &y);
            memset(&e, 0, sizeof(e));
            e.common.timestamp = SDL_GetTicksNS();
            if (w[0] == 'w') {
                e.type = SDL_EVENT_MOUSE_WHEEL;
                e.wheel.windowID = SDL_GetWindowID(s_win);
                e.wheel.y = (float)atof(at);
                e.wheel.mouse_x = x; e.wheel.mouse_y = y;
                SDL_PushEvent(&e);
                continue;
            }
            SDL_WarpMouseInWindow(s_win, x, y);
            e.type = SDL_EVENT_MOUSE_MOTION;
            e.motion.windowID = SDL_GetWindowID(s_win);
            e.motion.x = x; e.motion.y = y;
            SDL_PushEvent(&e);
            if (w[0] == 'm') continue;
            memset(&e, 0, sizeof(e));
            e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            e.button.windowID = SDL_GetWindowID(s_win);
            e.button.button = w[0] == 'r' ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
            e.button.down = true; e.button.clicks = 1;
            e.button.x = x; e.button.y = y;
            SDL_PushEvent(&e);
            e.type = SDL_EVENT_MOUSE_BUTTON_UP;
            e.button.down = false;
            SDL_PushEvent(&e);
            continue;
        }
        if (!strncmp(w, "key:", 4)) {
            SDL_Scancode sc = SDL_GetScancodeFromName(w + 4);
            push_key(sc, 1);
            push_key(sc, 0);
        } else if (!strncmp(w, "hold:", 5)) {
            push_key(SDL_GetScancodeFromName(w + 5), 1);
        } else if (!strncmp(w, "release:", 8)) {
            push_key(SDL_GetScancodeFromName(w + 8), 0);
        }
    }
}

static struct { SDL_Surface *pic; const char *path; } s_held_shot[64];
static int s_nheld;

static void write_test_shots(void) {
    for (int i = 0; i < s_nheld; i++) {
        if (s_held_shot[i].pic && !SDL_SavePNG(s_held_shot[i].pic, s_held_shot[i].path))
            fprintf(stderr, "[window] cannot write %s: %s\n", s_held_shot[i].path, SDL_GetError());
        SDL_DestroySurface(s_held_shot[i].pic);
    }
    s_nheld = 0;
}

static void run_test_shots(void) {
    for (int i = 0; i < s_ntev; i++)
        if (s_tev[i].at == s_presents && !strncmp(s_tev[i].what, "shot:", 5) && s_nheld < 64) {
            /* kept until the end: writing it now would hold up the next present */
            s_held_shot[s_nheld].pic = SDL_RenderReadPixels(s_ren, NULL);
            s_held_shot[s_nheld++].path = s_tev[i].what + 5;
            fprintf(stderr, "[test] shot at present %llu: game frame %llu, in-between %.3f\n",
                    (unsigned long long)s_presents, (unsigned long long)s_frames, s_alpha);
        }
}

/* ---- events ---- */

static void toggle_fullscreen(void) {
    s_cfg.fullscreen = !s_cfg.fullscreen;
    window_apply();
}

static void handle(SDL_Event *e) {
    input_event(e);
    if (e->type == SDL_EVENT_QUIT || e->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) { s_quit = 1; return; }
    if (e->type == SDL_EVENT_WINDOW_DISPLAY_CHANGED) update_refresh();
    if (e->type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) s_need_render = 1;     /* "auto" may pick another size */
    if (e->type == SDL_EVENT_WINDOW_RESIZED && !s_cfg.fullscreen && !(SDL_GetWindowFlags(s_win) & SDL_WINDOW_MAXIMIZED)) {
        settings_set_int("window_width", e->window.data1);
        settings_set_int("window_height", e->window.data2);
    }
    if (e->type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN || e->type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN) {
        int fs = e->type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN;
        if (fs != s_cfg.fullscreen) { s_cfg.fullscreen = fs; save_config(); }
    }
    if (e->type == SDL_EVENT_KEY_DOWN && !e->key.repeat) {
        if (e->key.scancode == SDL_SCANCODE_F11 ||
            (e->key.scancode == SDL_SCANCODE_RETURN && (e->key.mod & SDL_KMOD_ALT))) { toggle_fullscreen(); return; }
        if (e->key.scancode == SDL_SCANCODE_F12) { s_shot_pending = 1; return; }
    }
    if (e->type == SDL_EVENT_MOUSE_MOTION || e->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        s_mouse_ns = SDL_GetTicksNS();
        SDL_ShowCursor();
    }
    SDL_ConvertEventToRenderCoordinates(s_ren, e);
    if (menu_is_open()) { menu_event(e); return; }
    /* Opening the menu */
    int open = 0;
    if (e->type == SDL_EVENT_KEY_DOWN && !e->key.repeat && e->key.scancode == SDL_SCANCODE_ESCAPE) open = 1;
    if (e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        SDL_Gamepad *p = SDL_GetGamepadFromID(e->gbutton.which);
        if (e->gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE) open = 1;
        if (p && SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_BACK) && SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_START)) open = 1;
    }
    if (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
        (e->button.button == SDL_BUTTON_RIGHT || menu_button_hit(e->button.x, e->button.y))) open = 1;
    if (open) {
        menu_open();
        if (s_audio) SDL_PauseAudioStreamDevice(s_audio);
    }
}

/* ---- ng_window_t ---- */

static int win_open(const char *title, int scale) {
    (void)scale;
    snprintf(s_title, sizeof(s_title), "%s", title);
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        fprintf(stderr, "error: SDL_Init: %s\n", SDL_GetError());
        return -1;
    }
    load_config();
    int ww = settings_get_int("window_width", 0, 0, 16384), wh = settings_get_int("window_height", 0, 0, 16384);
    if (!ww || !wh) {           /* a 4:3 window about 80% of the screen's height, in steps of 224 */
        SDL_Rect usable;
        int k = 3;
        if (SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &usable)) k = (int)(usable.h * 0.8 / GAME_H);
        if (k < 2) k = 2;
        wh = GAME_H * k; ww = wh * 4 / 3;
    }
    s_win = SDL_CreateWindow(title, ww, wh, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!s_win) { fprintf(stderr, "error: cannot open a window: %s\n", SDL_GetError()); return -1; }
    SDL_SetWindowMinimumSize(s_win, GAME_W, GAME_H);
    s_ren = SDL_CreateRenderer(s_win, NULL);
    if (!s_ren) { fprintf(stderr, "error: cannot draw in the window: %s\n", SDL_GetError()); return -1; }
    s_tex = SDL_CreateTexture(s_ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, GAME_W, GAME_H);
    s_cur = s_tex;
    render_init(0);
    render_deflicker_reset();
    window_apply();
    fprintf(stderr, "[window] %s renderer, display %.2f Hz, vsync %s, in-between frames %s\n", SDL_GetRendererName(s_ren),
            s_refresh_hz, s_vsync_on ? "on" : "off", window_motion_active() ? "on" : "off");

    if (SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 55555 };
        s_audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
    }
    if (!s_audio) fprintf(stderr, "warning: no sound: %s\n", SDL_GetError());
    input_init();
    menu_init();
    parse_test_list("SB2020_TEST_EVENTS", "");
    parse_test_list("SB2020_TEST_SHOTS", "shot:");
    if (getenv("SB2020_TEST_PAD")) test_pad_open(getenv("SB2020_TEST_PAD"));
    s_next_ns = SDL_GetTicksNS();
    return 0;
}

static void win_audio(const int16_t *samples, size_t frames, int rate) {
    if (!s_audio) return;
    if (rate != s_audio_rate) {
        SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, rate };
        SDL_SetAudioStreamFormat(s_audio, &spec, NULL);
        s_audio_rate = rate;
        static const int16_t silence[2 * 4096];
        int head = (rate * 4 * 40 / 1000) & ~3;                   /* 40 ms head start */
        SDL_PutAudioStreamData(s_audio, silence, head < (int)sizeof(silence) ? head : (int)sizeof(silence));
        SDL_ResumeAudioStreamDevice(s_audio);
    }
    double queued_ms = SDL_GetAudioStreamQueued(s_audio) * 1000.0 / (rate * 4);
    if (queued_ms > 4 * AUDIO_TARGET_MS) { SDL_ClearAudioStream(s_audio); queued_ms = 0; }   /* after a stall */
    double err = (queued_ms - AUDIO_TARGET_MS) / AUDIO_TARGET_MS;
    if (err > 1) err = 1;
    if (err < -1) err = -1;
    SDL_SetAudioStreamFrequencyRatio(s_audio, s_audio_ratio * (float)(1.0 + 0.005 * err));
    SDL_PutAudioStreamData(s_audio, samples, (int)(frames * 4));
}

static bool win_frame(const uint32_t *fb, ng_input_t *in) {
    if (fb) {
        s_last_fb = fb; s_have_frame = 1; s_need_render = 1;
        render_deflicker_push(ng_video_frame());
        /* s_next_ns is already the next frame's time: this one's is a period before */
        if (window_motion_active()) { motion_push(ng_video_frame()); s_motion_t0 = s_next_ns - (uint64_t)s_period_ns; }
        else motion_reset();
    }
    int was_open = menu_is_open();
    for (;;) {
        run_test_events();
        SDL_Event e;
        while (SDL_PollEvent(&e)) handle(&e);
        const char *msg = input_take_message();
        if (msg) menu_toast(msg);
        if (s_quit) return false;
        if (s_mouse_ns && SDL_GetTicksNS() - s_mouse_ns > 2500000000ull && !menu_is_open()) {
            SDL_HideCursor();
            s_mouse_ns = 0;
        }
        int timed = !s_vsync_on || s_refresh_hz <= 0 || s_cfg.sync == SYNC_VRR;
        if (timed && !menu_is_open() && !was_open) {   /* wait, then show it */
            uint64_t t = SDL_GetTicksNS();
            if (t < s_next_ns) SDL_DelayPrecise(s_next_ns - t);
        }
        if (window_motion_active()) {
            /* This picture is shown at the next vblank. A frame's pictures
             * are shown from half a refresh after its time to half a refresh
             * after the next frame's (the loop's end test), so measured from
             * half a refresh on, they run evenly from 0 to 1. */
            double shown = (double)s_last_present + 0.5e9 / s_refresh_hz;
            s_alpha = (float)((shown - (double)s_motion_t0) / s_period_ns);
            if (motion_moving() && !menu_is_open()) s_need_render = 1;    /* a new in-between each refresh */
        }
        draw();
        run_test_shots();
        SDL_RenderPresent(s_ren);
        s_presents++;
        if (getenv("SB2020_TEST_REFRESH") && s_refresh_hz > 0) {     /* the next simulated vblank */
            static uint64_t vblank;
            uint64_t t = SDL_GetTicksNS(), period = (uint64_t)(1e9 / s_refresh_hz);
            vblank = vblank + period > t ? vblank + period : t + period;
            SDL_DelayPrecise(vblank - t);
        }
        pace_log();
        uint64_t now = SDL_GetTicksNS();
        /* A present that didn't wait for the display (a hidden window, a
         * driver without vsync) mustn't spin: no faster than the refresh. */
        double min_ns = 1e9 / (s_refresh_hz > 0 && !timed ? s_refresh_hz * 1.1 : 240.0);
        if ((double)(now - s_last_present) < min_ns * 0.5) {
            SDL_DelayPrecise((uint64_t)min_ns - (now - s_last_present));
            now = SDL_GetTicksNS();
        }
        s_last_present = now;
        if (menu_is_open()) {                    /* paused */
            was_open = 1;
            if (timed) SDL_DelayPrecise(16666667);
            s_next_ns = SDL_GetTicksNS();
            continue;
        }
        if (was_open) {                          /* back from the menu */
            was_open = 0;
            s_block_input = 1;
            if (s_audio) SDL_ResumeAudioStreamDevice(s_audio);
            s_next_ns = now;
            break;
        }
        if (timed) break;
        if ((double)now + 0.5e9 / s_refresh_hz >= (double)s_next_ns) break;
    }
    uint64_t now = SDL_GetTicksNS();
    s_frames++;
    s_next_ns += (uint64_t)s_period_ns;
    if (now > s_next_ns + 100000000ull) s_next_ns = now;     /* fell behind (a stall): start again */

    ng_input_t mine;
    memset(&mine, 0, sizeof(mine));
    input_read(&mine);
    if (s_block_input) {                         /* nothing until what closed the menu is let go */
        static const ng_input_t none;
        if (memcmp(&mine, &none, sizeof(mine))) memset(&mine, 0, sizeof(mine));
        else s_block_input = 0;
    } else {
        if (input_switch_edge(0)) switcher_trigger(0);
        if (input_switch_edge(1)) switcher_trigger(1);
    }
    in->p1 |= mine.p1; in->p2 |= mine.p2;
    in->start1 |= mine.start1; in->start2 |= mine.start2;
    in->select1 |= mine.select1; in->select2 |= mine.select2;
    return true;
}

static void win_close(void) {
    write_test_shots();
    settings_save();
    input_shutdown();
    if (s_audio) SDL_DestroyAudioStream(s_audio);
    render_deflicker_reset();
    render_shutdown();
    if (s_hi) SDL_DestroyTexture(s_hi);
    if (s_tex) SDL_DestroyTexture(s_tex);
    if (s_ren) SDL_DestroyRenderer(s_ren);
    if (s_win) SDL_DestroyWindow(s_win);
    SDL_Quit();
}

static const ng_window_t k_window = { win_open, win_frame, win_audio, win_close };
const ng_window_t *window_get(void) { return &k_window; }
