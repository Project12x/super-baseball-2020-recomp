/*
 * render_check.c — the frame renderer against neogeorecomp's scanline one.
 *
 * --render-check: each visible line is drawn again by the frame renderer
 * (1x, original shrink) from the state at the moment the scanline renderer
 * draws it, and the frames must match pixel for pixel. That is exact even
 * on frames the game changes while they are on screen (it writes sprite
 * tiles and the fix layer during the display; the hardware shows such a
 * change from the line it lands on). How many frames the whole-frame
 * snapshot (ng_video_frame(), the frame as it stands at its end) draws
 * differently from the hardware is counted too.
 * At 3x, the original shrink must give the 1x frame in 3x3 blocks, every
 * frame; so must the true shrink on frames without shrunk sprites.
 * --render-check-dump DIR writes the first mismatches as PNG pairs.
 * --render-bench SCALE: times render_frame at SCALE (true shrink).
 * --render-shot FRAME:FILE: that frame at 4x, original and true shrink,
 * as FILE-original.png and FILE-true.png.
 * Motion (motion.c): an in-between frame at alpha 0 must be the previous
 * frame exactly (1x original shrink, 2x true shrink); how many chains
 * move, stay or snap is counted. --motion-shot FRAME:FILE writes the
 * in-betweens from the frame before FRAME to FRAME at 4x (alpha 0, 0.25,
 * 0.5, 0.75) as FILE-0.png .. FILE-3.png.
 */
#include "render_check.h"
#include "radar.h"
#include "render.h"
#include "motion.h"
#include "widescreen.h"
#include "widescreen_logic.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static long s_shot_frame = -1, s_motion_shot_frame = -1, s_motion_checked, s_motion_bad;
static const char *s_motion_shot_file;
static const char *s_shot_file;
static struct { long frame; const char *prefix; } s_df_shots[32];
static int s_ndf_shots;
static long s_raw_from = -1, s_raw_to = -1;
static int s_raw_mode; /* 0 = before, 1 = after, 2 = split */
static FILE *s_raw_fp;
static struct { long frame; const char *prefix; } s_sp_shots[32];
static int s_nsp_shots;
static struct { long frame; int scale; const char *file; } s_scale_shots[16];
static int s_nscale_shots;
static long s_sp_raw_from = -1, s_sp_raw_to = -1;
static int s_sp_raw_mode; /* 0 = before (no radar), 1 = after (with radar), 2 = split */
static int s_sp_radar;
static FILE *s_sp_raw_fp;
static int s_check_line_on;
static long s_frames, s_bad_frames, s_bad_pixels, s_first_bad = -1, s_torn;
static long s_shrunk_frames, s_shrunk_max, s_shrunk_max_frame = -1;
static long s_scaled_checked[2], s_scaled_bad[2];      /* [original, true shrink] at 3x */
static uint32_t *s_big;

/* 1 if `big` (3x) is `small` (1x) in 3x3 blocks */
static int blocks_match(const uint32_t *small, const uint32_t *big) {
    for (int y = 0; y < 224 * 3; y++)
        for (int x = 0; x < 320 * 3; x++)
            if (big[y * 960 + x] != small[(y / 3) * 320 + x / 3]) return 0;
    return 1;
}

/* Sprites on screen that are shrunk, either way. */
static int count_shrunk(const ng_video_frame_t *f) {
    int x = 0, y = 0, rows = 0, zy = 0, zx = 0, n_shrunk = 0;
    for (int n = 0; n < 381; n++) {
        uint16_t ctl = f->vram[0x8200 + n], zoom = f->vram[0x8000 + n];
        if (ctl & 0x40) { x = (x + zx + 1) & 0x1FF; zx = (zoom >> 8) & 0x0F; }
        else { y = 0x200 - (ctl >> 7); x = f->vram[0x8400 + n] >> 7; zy = zoom & 0xFF; zx = (zoom >> 8) & 0x0F; rows = ctl & 0x3F; }
        if (!rows || (x >= 0x140 && x <= 0x1F0)) continue;
        int top = y, bottom = y + (rows > 0x20 ? 0x20 : rows) * 16;      /* on screen: scanlines 16-239 */
        int seen = 0;
        for (int l = 16; l < 240 && !seen; l++) seen = ((l - top) & 0x1FF) < bottom - top;
        if (seen && (zy != 0xFF || zx != 0x0F)) n_shrunk++;
    }
    return n_shrunk;
}
static int s_dumped, s_bench_scale;
static const char *s_dump_dir;
static uint32_t *s_buf, *s_lines;
static uint64_t s_bench_ns;
static char s_ranges[2048];          /* the mismatching frames, as ranges */
static long s_range_start = -1, s_range_end = -1;

static void flush_range(void) {
    if (s_range_start < 0) return;
    char t[48];
    if (s_range_start == s_range_end) snprintf(t, sizeof(t), " %ld", s_range_start);
    else snprintf(t, sizeof(t), " %ld-%ld", s_range_start, s_range_end);
    if (strlen(s_ranges) + strlen(t) < sizeof(s_ranges) - 8) strcat(s_ranges, t);
    else if (!strstr(s_ranges, " ...")) strcat(s_ranges, " ...");
    s_range_start = -1;
}

static void save(const char *path, const uint32_t *px, int w, int h) {
    SDL_Surface *sf = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_ARGB8888, (void *)px, w * 4);
    if (sf) { SDL_SavePNG(sf, path); SDL_DestroySurface(sf); }
}

static void line(int l, void *user) {
    (void)user;
    ng_video_frame_t live;
    ng_video_live(&live);
    static const render_opts_t one = { 1, RENDER_SHRINK_ORIGINAL, 0, 0, 0, 0 };
    render_lines(&live, l, 1, &one, s_lines, 320);
}

static int s_on;

static void observe(long frame, const uint32_t *fb, void *user) {
    (void)user;
    const ng_video_frame_t *f = ng_video_frame();
    if (s_ndf_shots || s_raw_fp) {
        render_deflicker_push(f);
        static uint32_t pic_a[640 * 448], pic_b[640 * 448], split[1280 * 448];
        for (int i = 0; i < s_ndf_shots; i++) {
            if (frame == s_df_shots[i].frame || frame == s_df_shots[i].frame + 1) {
                char p[1200];
                render_opts_t o0 = { 2, RENDER_SHRINK_TRUE, 0, 0, 0, 0 };
                render_opts_t o1 = { 2, RENDER_SHRINK_TRUE, 0, 1, 0, 0 };
                render_frame(f, &o0, pic_a, 640);
                snprintf(p, sizeof(p), "%s-f%ld-before.png", s_df_shots[i].prefix, frame);
                save(p, pic_a, 640, 448);
                render_frame(f, &o1, pic_b, 640);
                snprintf(p, sizeof(p), "%s-f%ld-after.png", s_df_shots[i].prefix, frame);
                save(p, pic_b, 640, 448);
                fprintf(stderr, "[deflicker] shot frame %ld -> %s-f%ld-{before,after}.png\n",
                        frame, s_df_shots[i].prefix, frame);
            }
        }
        if (s_raw_fp && frame >= s_raw_from && frame <= s_raw_to) {
            render_opts_t o0 = { 2, RENDER_SHRINK_TRUE, 0, 0, 0, 0 };
            render_opts_t o1 = { 2, RENDER_SHRINK_TRUE, 0, 1, 0, 0 };
            if (s_raw_mode == 0) {
                render_frame(f, &o0, pic_a, 640);
                fwrite(pic_a, 4, 640 * 448, s_raw_fp);
            } else if (s_raw_mode == 1) {
                render_frame(f, &o1, pic_b, 640);
                fwrite(pic_b, 4, 640 * 448, s_raw_fp);
            } else {
                render_frame(f, &o0, pic_a, 640);
                render_frame(f, &o1, pic_b, 640);
                for (int y = 0; y < 448; y++) {
                    memcpy(split + (size_t)y * 1280, pic_a + (size_t)y * 640, 640 * 4);
                    memcpy(split + (size_t)y * 1280 + 640, pic_b + (size_t)y * 640, 640 * 4);
                }
                fwrite(split, 4, 1280 * 448, s_raw_fp);
            }
        }
        if (!s_check_line_on && !s_bench_scale && s_shot_frame < 0 && s_motion_shot_frame < 0 && !s_nsp_shots && !s_sp_raw_fp && !s_nscale_shots) return;
    }
    if (s_nscale_shots) {
        if (!s_ndf_shots && !s_raw_fp) render_deflicker_push(f);
        for (int i = 0; i < s_nscale_shots; i++) {
            if (frame != s_scale_shots[i].frame) continue;
            int sc = s_scale_shots[i].scale;
            int wide_opt = widescreen_on() ? (widescreen_scene_wide() ? 1 : 2) : 0;
            int gw = widescreen_on() ? WIDE_W : 320;
            int pw = gw * sc, ph = 224 * sc;
            uint32_t *pic = (uint32_t *)malloc((size_t)pw * (size_t)ph * 4);
            if (!pic) { fprintf(stderr, "[scale-shot] OOM for %dx%d\n", pw, ph); continue; }
            render_opts_t o = { sc, RENDER_SHRINK_TRUE, 0, 1, wide_opt, wide_opt == 1 ? widescreen_hud_mask() : 0 };
            render_frame(f, &o, pic, pw);
            if (s_sp_radar) {
                radar_state_t rs;
                memset(&rs, 0, sizeof(rs));
                radar_snapshot(&rs);
                if (rs.active) radar_draw(pic, pw, sc, &rs);
            }
            save(s_scale_shots[i].file, pic, pw, ph);
            fprintf(stderr, "[scale-shot] frame %ld at %dx (%dx%d wide=%d) -> %s\n",
                    frame, sc, pw, ph, wide_opt, s_scale_shots[i].file);
            free(pic);
        }
        if (!s_check_line_on && !s_bench_scale && s_shot_frame < 0 && s_motion_shot_frame < 0 && !s_nsp_shots && !s_sp_raw_fp) return;
    }
    if (s_nsp_shots || s_sp_raw_fp) {
        if (!s_ndf_shots && !s_raw_fp && !s_nscale_shots) render_deflicker_push(f);
        static uint32_t sp_a[WIDE_W * 2 * 448], sp_b[WIDE_W * 2 * 448], sp_split[WIDE_W * 4 * 448];
        int wide_opt = widescreen_on() ? (widescreen_scene_wide() ? 1 : 2) : 0;
        int gw = widescreen_on() ? WIDE_W : 320;
        int pw = gw * 2, ph = 448;
        render_opts_t o1 = { 2, RENDER_SHRINK_TRUE, 0, 1, wide_opt, wide_opt == 1 ? widescreen_hud_mask() : 0 };
        int need_shot = 0;
        for (int i = 0; i < s_nsp_shots; i++) if (frame == s_sp_shots[i].frame) need_shot = 1;
        int need_raw = s_sp_raw_fp && frame >= s_sp_raw_from && frame <= s_sp_raw_to;
        if (need_shot || need_raw) {
            radar_state_t rs;
            memset(&rs, 0, sizeof(rs));
            radar_snapshot(&rs);
            if (need_shot) {
                render_frame(f, &o1, sp_a, pw);
                memcpy(sp_b, sp_a, (size_t)pw * (size_t)ph * 4);
                if (rs.active) radar_draw(sp_b, pw, 2, &rs);
                for (int i = 0; i < s_nsp_shots; i++) {
                    if (frame != s_sp_shots[i].frame) continue;
                    char p[1200];
                    if (s_sp_radar) {
                        snprintf(p, sizeof(p), "%s-f%ld.png", s_sp_shots[i].prefix, frame);
                        save(p, sp_b, pw, ph);
                    } else {
                        snprintf(p, sizeof(p), "%s-f%ld-before.png", s_sp_shots[i].prefix, frame);
                        save(p, sp_a, pw, ph);
                        snprintf(p, sizeof(p), "%s-f%ld-after.png", s_sp_shots[i].prefix, frame);
                        save(p, sp_b, pw, ph);
                    }
                    fprintf(stderr, "[sprint] shot frame %ld (%dx%d wide=%d radar_active=%d ctrl=%d) -> %s\n",
                            frame, pw, ph, wide_opt, rs.active, rs.controlled_idx, s_sp_shots[i].prefix);
                }
            }
            if (need_raw) {
                render_frame(f, &o1, sp_a, pw);
                if (s_sp_raw_mode == 0) {
                    if (s_sp_radar && rs.active) radar_draw(sp_a, pw, 2, &rs);
                    fwrite(sp_a, 4, (size_t)pw * (size_t)ph, s_sp_raw_fp);
                } else if (s_sp_raw_mode == 1) {
                    if (rs.active) radar_draw(sp_a, pw, 2, &rs);
                    fwrite(sp_a, 4, (size_t)pw * (size_t)ph, s_sp_raw_fp);
                } else {
                    memcpy(sp_b, sp_a, (size_t)pw * (size_t)ph * 4);
                    if (rs.active) radar_draw(sp_b, pw, 2, &rs);
                    for (int y = 0; y < ph; y++) {
                        memcpy(sp_split + (size_t)y * (size_t)(pw * 2), sp_a + (size_t)y * (size_t)pw, (size_t)pw * 4);
                        memcpy(sp_split + (size_t)y * (size_t)(pw * 2) + pw, sp_b + (size_t)y * (size_t)pw, (size_t)pw * 4);
                    }
                    fwrite(sp_split, 4, (size_t)pw * 2 * (size_t)ph, s_sp_raw_fp);
                }
            }
        }
        if (!s_check_line_on && !s_bench_scale && s_shot_frame < 0 && s_motion_shot_frame < 0) return;
    }
    if (s_bench_scale) {
        uint64_t t = SDL_GetTicksNS();
        render_opts_t o = { s_bench_scale, RENDER_SHRINK_TRUE, getenv("SB2020_BENCH_CRT") != NULL, 0, 0, 0 };
        render_frame(f, &o, s_buf, 320 * s_bench_scale);
        s_bench_ns += SDL_GetTicksNS() - t;
        s_frames++;
        return;
    }
    s_frames++;
    if (frame == s_shot_frame) {
        static uint32_t big[320 * 4 * 224 * 4];
        char p[1200];
        render_opts_t o = { 4, RENDER_SHRINK_ORIGINAL, 0, 0, 0, 0 };
        render_frame(f, &o, big, 1280);
        snprintf(p, sizeof(p), "%s-original.png", s_shot_file);
        save(p, big, 1280, 896);
        o.shrink = RENDER_SHRINK_TRUE;
        render_frame(f, &o, big, 1280);
        snprintf(p, sizeof(p), "%s-true.png", s_shot_file);
        save(p, big, 1280, 896);
        o.crt = 1;
        render_frame(f, &o, big, 1280);
        snprintf(p, sizeof(p), "%s-crt.png", s_shot_file);
        save(p, big, 1280, 896);
    }
    motion_push(f);
    if (motion_ready()) {
        static render_geom_t geom[381];
        static uint32_t a[640 * 448], b[640 * 448];
        const ng_video_frame_t *prev = motion_frame(0.0f, geom);
        for (int m = 0; m < 2; m++) {
            render_opts_t o = { m + 1, m ? RENDER_SHRINK_TRUE : RENDER_SHRINK_ORIGINAL, 0, 0, 0, 0 };
            render_frame(prev, &o, a, 320 * o.scale);
            render_frame_geom(prev, geom, &o, b, 320 * o.scale);
            s_motion_checked++;
            if (memcmp(a, b, (size_t)320 * 224 * o.scale * o.scale * 4)) s_motion_bad++;
        }
        if (frame == s_motion_shot_frame) {
            static uint32_t big[1280 * 896];
            for (int i = 0; i < 4; i++) {
                const ng_video_frame_t *v = motion_frame(i * 0.25f, geom);
                render_opts_t o = { 4, RENDER_SHRINK_TRUE, 0, 0, 0, 0 };
                render_frame_geom(v, geom, &o, big, 1280);
                char p[1200];
                snprintf(p, sizeof(p), "%s-%d.png", s_motion_shot_file, i);
                save(p, big, 1280, 896);
            }
        }
    }
    int shrunk = count_shrunk(f);
    if (shrunk) s_shrunk_frames++;
    if (shrunk > s_shrunk_max) { s_shrunk_max = shrunk; s_shrunk_max_frame = frame; }
    static const render_opts_t one = { 1, RENDER_SHRINK_ORIGINAL, 0, 0, 0, 0 };
    render_frame(f, &one, s_buf, 320);
    if (memcmp(s_buf, fb, 320 * 224 * 4)) s_torn++;
    for (int m = 0; m < 2; m++) {
        if (m == 1 && shrunk) continue;
        render_opts_t o = { 3, m ? RENDER_SHRINK_TRUE : RENDER_SHRINK_ORIGINAL, 0, 0, 0, 0 };
        render_frame(f, &o, s_big, 960);
        s_scaled_checked[m]++;
        if (!blocks_match(s_buf, s_big)) {
            s_scaled_bad[m]++;
            if (getenv("SB2020_CHECK_DEBUG")) {
                int n = 0, x0 = 9999, x1 = -1, y0 = 9999, y1 = -1;
                for (int y = 0; y < 672; y++)
                    for (int x = 0; x < 960; x++)
                        if (s_big[y * 960 + x] != s_buf[(y / 3) * 320 + x / 3]) {
                            n++; if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y;
                        }
                fprintf(stderr, "[check] frame %ld, %s shrink at 3x: %d pixels differ in x %d-%d, y %d-%d\n",
                        frame, m ? "true" : "original", n, x0, x1, y0, y1);
            }
        }
    }

    long bad = 0;
    for (int i = 0; i < 320 * 224; i++) bad += s_lines[i] != fb[i];
    if (!bad) return;
    if (s_first_bad < 0) s_first_bad = frame;
    if (s_range_start >= 0 && frame == s_range_end + 1) s_range_end = frame;
    else { flush_range(); s_range_start = s_range_end = frame; }
    s_bad_frames++;
    s_bad_pixels += bad;
    if (s_dump_dir && s_dumped < 8) {
        char p[1200];
        snprintf(p, sizeof(p), "%s/frame%06ld-scanline.png", s_dump_dir, frame);
        save(p, fb, 320, 224);
        snprintf(p, sizeof(p), "%s/frame%06ld-frame.png", s_dump_dir, frame);
        save(p, s_lines, 320, 224);
        s_dumped++;
    }
}

int render_check_args(int *argc, char **argv) {
    int n = 0, on = 0;
    for (int i = 0; i < *argc; i++) {
        if (!strcmp(argv[i], "--render-check")) { on = 1; s_check_line_on = 1; continue; }
        if (!strcmp(argv[i], "--render-check-dump") && i + 1 < *argc) { on = 1; s_check_line_on = 1; s_dump_dir = argv[++i]; continue; }
        if (!strcmp(argv[i], "--render-bench") && i + 1 < *argc) { on = 1; s_bench_scale = atoi(argv[++i]); continue; }
        if (!strcmp(argv[i], "--motion-shot") && i + 1 < *argc && strchr(argv[i + 1], ':')) {
            on = 1; s_check_line_on = 1; s_motion_shot_frame = atol(argv[++i]); s_motion_shot_file = strchr(argv[i], ':') + 1; continue;
        }
        if (!strcmp(argv[i], "--render-shot") && i + 1 < *argc && strchr(argv[i + 1], ':')) {
            on = 1; s_check_line_on = 1; s_shot_frame = atol(argv[++i]); s_shot_file = strchr(argv[i], ':') + 1; continue;
        }
        if (!strcmp(argv[i], "--deflicker-shot") && i + 1 < *argc && strchr(argv[i + 1], ':') && s_ndf_shots < 32) {
            on = 1;
            const char *arg = argv[++i];
            s_df_shots[s_ndf_shots].frame = atol(arg);
            s_df_shots[s_ndf_shots].prefix = strchr(arg, ':') + 1;
            s_ndf_shots++;
            continue;
        }
        if (!strcmp(argv[i], "--deflicker-raw") && i + 1 < *argc) {
            const char *arg = argv[++i];
            const char *c1 = strchr(arg, ':');
            const char *c2 = c1 ? strchr(c1 + 1, ':') : NULL;
            if (c1 && c2 && sscanf(arg, "%ld-%ld", &s_raw_from, &s_raw_to) == 2) {
                s_raw_mode = !strncmp(c1 + 1, "after:", 6) ? 1 : !strncmp(c1 + 1, "split:", 6) ? 2 : 0;
                s_raw_fp = fopen(c2 + 1, "wb");
                if (!s_raw_fp) fprintf(stderr, "[deflicker] cannot open %s\n", c2 + 1);
                on = 1;
            }
            continue;
        }
        if (!strcmp(argv[i], "--radar")) { s_sp_radar = 1; radar_set_enabled(1); continue; }
        if (!strcmp(argv[i], "--sprint-shot") && i + 1 < *argc && strchr(argv[i + 1], ':') && s_nsp_shots < 32) {
            on = 1;
            const char *arg = argv[++i];
            s_sp_shots[s_nsp_shots].frame = atol(arg);
            s_sp_shots[s_nsp_shots].prefix = strchr(arg, ':') + 1;
            s_nsp_shots++;
            continue;
        }
        if (!strcmp(argv[i], "--sprint-raw") && i + 1 < *argc) {
            const char *arg = argv[++i];
            const char *c1 = strchr(arg, ':');
            const char *c2 = c1 ? strchr(c1 + 1, ':') : NULL;
            if (c1 && c2 && sscanf(arg, "%ld-%ld", &s_sp_raw_from, &s_sp_raw_to) == 2) {
                s_sp_raw_mode = !strncmp(c1 + 1, "after:", 6) ? 1 : !strncmp(c1 + 1, "split:", 6) ? 2 : 0;
                s_sp_raw_fp = fopen(c2 + 1, "wb");
                if (!s_sp_raw_fp) fprintf(stderr, "[sprint] cannot open %s\n", c2 + 1);
                on = 1;
            }
            continue;
        }
        if (!strcmp(argv[i], "--scale-shot") && i + 1 < *argc && s_nscale_shots < 16) {
            const char *arg = argv[++i];
            const char *c1 = strchr(arg, ':');
            const char *c2 = c1 ? strchr(c1 + 1, ':') : NULL;
            if (c1 && c2) {
                long fr = atol(arg);
                int sc = atoi(c1 + 1);
                if (sc < 1) sc = 1;
                if (sc > RENDER_MAX_SCALE) sc = RENDER_MAX_SCALE;
                s_scale_shots[s_nscale_shots].frame = fr;
                s_scale_shots[s_nscale_shots].scale = sc;
                s_scale_shots[s_nscale_shots].file = c2 + 1;
                s_nscale_shots++;
                on = 1;
            }
            continue;
        }
        argv[n++] = argv[i];
    }
    *argc = n;
    if (!on) return 0;
    if (s_bench_scale < 0 || s_bench_scale > RENDER_MAX_SCALE) s_bench_scale = RENDER_MAX_SCALE;
    int scale = s_bench_scale ? s_bench_scale : 1;
    s_buf = (uint32_t *)calloc((size_t)320 * 224 * scale * scale, 4);
    s_lines = (uint32_t *)calloc((size_t)320 * 224, 4);
    s_big = (uint32_t *)calloc((size_t)960 * 672, 4);
    if (s_dump_dir) SDL_CreateDirectory(s_dump_dir);
    render_init(0);
    render_deflicker_reset();
    s_on = 1;
    if (s_check_line_on && !s_bench_scale) ng_set_line_observer(line, NULL);
    return 1;
}

void render_check_frame(long frame, const uint32_t *fb) {
    if (s_on) observe(frame, fb, NULL);
}

int render_check_report(void) {
    if (s_raw_fp) { fclose(s_raw_fp); s_raw_fp = NULL; }
    if (s_sp_raw_fp) { fclose(s_sp_raw_fp); s_sp_raw_fp = NULL; }
    if (!s_check_line_on && !s_bench_scale) return 0;
    if (s_bench_scale) {
        fprintf(stderr, "[render] %ld frames at %dx: %.3f ms a frame\n", s_frames, s_bench_scale,
                s_frames ? s_bench_ns / 1e6 / s_frames : 0.0);
        return 0;
    }
    flush_range();
    if (!s_bad_frames)
        fprintf(stderr, "[render] %ld frames: every line matches the scanline renderer\n", s_frames);
    else
        fprintf(stderr, "[render] %ld frames: %ld differ from the scanline renderer (first: frame %ld; %ld pixels)\n"
                        "[render] frames:%s\n", s_frames, s_bad_frames, s_first_bad, s_bad_pixels, s_ranges);
    fprintf(stderr, "[render] %ld frames changed while on screen (drawn whole from their end state, they "
                    "differ from the hardware's picture)\n", s_torn);
    fprintf(stderr, "[render] %ld frames show shrunk sprites (most: %ld, frame %ld)\n", s_shrunk_frames,
            s_shrunk_max, s_shrunk_max_frame);
    fprintf(stderr, "[render] at 3x: original shrink %ld of %ld frames are the 1x frame in blocks; "
                    "true shrink, without shrunk sprites, %ld of %ld\n",
            s_scaled_checked[0] - s_scaled_bad[0], s_scaled_checked[0], s_scaled_checked[1] - s_scaled_bad[1], s_scaled_checked[1]);
    motion_stats_t ms;
    motion_stats(&ms);
    fprintf(stderr, "[render] motion: %ld of %ld in-between frames at alpha 0 are the frame before; chains on screen: "
                    "%ld moved, %ld still; not matched: %ld (moved too far) %ld (slot holds another shape) %ld (slot free)\n",
            s_motion_checked - s_motion_bad, s_motion_checked, ms.moved, ms.still, ms.snapped_jump, ms.snapped_changed,
            ms.snapped_gone);
    return s_bad_frames || s_scaled_bad[0] || s_scaled_bad[1] || s_motion_bad ? 1 : 0;
}
