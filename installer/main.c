/* super-baseball-2020-recomp: the one program players start. The first time, it builds
 * 2020 Super Baseball from their own disc image: it checks the image (the data files' SHA-1s),
 * keeps it beside the build (the music is read from it as the game plays), recompiles the
 * program into C and compiles and links that with the toolchain and runtime kit it carries.
 * Then, and every time after, it starts the game. Nothing of the game is in this program or its
 * bundle; what's built stays on the player's PC.
 *
 * RecompLauncher runs "--prepare" as its setup step (recomplauncher.json), and the program with
 * no arguments for Play. See --help and docs/release.md.
 *
 * The bundle, beside the program (bundle/ on Windows and in a build tree, ../lib/<name> in the
 * AppImage and the tarball):
 *   kit/       the runtime as static libraries, the headers the generated C needs, and
 *              share/sb2020/{compile,link}.args (one argument a line, @KIT@ and @GEN@ filled in)
 *   toolchain/ clang and lld (no toolchain/: clang from PATH, for a build tree)
 *   sysroot/   Linux: the glibc, libstdc++ and libgcc the game links with (none: the system's)
 *   VERSION    what the bundle is; a build made from another one is built again
 * The build, in DATA/build (DATA: --data, else RECOMPLAUNCHER_DATA, else the per-user folder):
 *   disc/      the kept image: sb2020.chd, or sb2020.cue with its tracks, or sb2020.iso
 *   bin/       the game: sb2020 (sb2020.exe)
 *   build.txt  the bundle it was built with: written last, removed first
 *   build.log  what the last build's steps printed */
#include "sha1.h"
#include "sys.h"
#include "../src/disc.h"
#include "../src/game.h"
#include <neogeorecomp/recomp.h>
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef SB2020_VERSION
#define SB2020_VERSION "dev"
#endif
#define APP       "super-baseball-2020-recomp"
#define TITLE     "2020 Super Baseball"
#define GAME_EXE  "sb2020" SYS_EXE
#define GEN_FILES 8            /* CMakeLists.txt's SB2020_FILES */
#define PATH_MAX_ 4096

/* Exit codes: stable, recomplauncher.json's exit_codes names some */
enum { X_OK = 0, X_FAILED = 1, X_USAGE = 2, X_UNREADABLE = 3, X_OTHER_GAME = 5, X_DAMAGED = 6,
       X_NOT_BUILT = 7, X_BUILD_FAILED = 8 };

/* 2020 Super Baseball (Japan), Neo Geo CD: every file IPL.TXT loads, and IPL.TXT */
static const struct { const char *name, *sha1; } k_files[] = {
    { "030_P1.PRG", "bb1341b2ff99bf2492d659f0445afeac29a8201d" },
    { "030_C1.SPR", "2a52b73b3422e28b9480da3d38bba7377b177a1c" },
    { "030_C2.SPR", "d5a523aebd9c0ce2729f770c601f52cb5f831cb7" },
    { "030_C3.SPR", "04bf0cb85894deabd27bd5677a58b757524a9d13" },
    { "030_C4.SPR", "bf0b121670df23f2cc64302d9f215e7c81187bbb" },
    { "030_S1.FIX", "8c09bc3e6c62e0f7c9557c1e10c901be325bae7f" },
    { "J_030.PCM",  "cd1206b7190e543f31eb878f645f3be841c5a4ed" },
    { "SOUND3.Z80", "a3a1e5e6c90491bfb55da20bfb0f7c6cd3ef3310" },
    { "IPL.TXT",    "6b320ccd5c38768f347f87e92f20c7cff9de294d" },
};
#define N_FILES (int)(sizeof(k_files) / sizeof(k_files[0]))

static const char *const k_kept[] = { "sb2020.chd", "sb2020.cue", "sb2020.iso" };

static int s_lines;            /* --progress: "progress <0-1> <text>" lines for RecompLauncher */
static int s_jobs;             /* -j */
static char s_self[PATH_MAX_];

/* ---- messages ---- */

static void progress(double f, const char *fmt, ...) {
    char text[600];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    if (s_lines) printf("progress %.3f %s\n", f, text);
    else printf("[%3d%%] %s\n", (int)(f * 100 + 0.5), text);
    fflush(stdout);
}

/* The reason something failed, printed last so the player reads it first */
static int fail(int code, const char *fmt, ...) {
    char text[1200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    fflush(stdout);
    fprintf(stderr, "%s\n", text);
    fflush(stderr);
    return code;
}

/* A wrong disc image: RecompLauncher reopens its row with the reason (its "wrong-input" line) */
static int wrong_disc(int code, const char *reason) {
    if (s_lines) { printf("wrong-input game %s\n", reason); fflush(stdout); }
    return fail(code, "%s", reason);
}

/* ---- paths ---- */

static void join(char *out, size_t n, const char *a, const char *b) {
    size_t la = strlen(a);
    int sep = la && (a[la - 1] == '/' || a[la - 1] == '\\');
    snprintf(out, n, "%s%s%s", a, sep ? "" : "/", b);
}

static void dir_of(const char *path, char *out, size_t n) {
    snprintf(out, n, "%s", path);
    char *s = strrchr(out, '/');
#ifdef _WIN32
    char *b = strrchr(out, '\\');
    if (b && (!s || b > s)) s = b;
#endif
    if (s) *s = 0; else snprintf(out, n, ".");
}

static const char *base_of(const char *path) {
    const char *s = strrchr(path, '/');
#ifdef _WIN32
    const char *b = strrchr(path, '\\');
    if (b && (!s || b > s)) s = b;
#endif
    return s ? s + 1 : path;
}

static void ext_of(const char *path, char *out, size_t n) {
    const char *b = base_of(path), *dot = strrchr(b, '.');
    snprintf(out, n, "%s", dot ? dot + 1 : "");
    for (char *p = out; *p; p++) *p = (char)tolower((unsigned char)*p);
}

static int has_kit(const char *dir) {
    char p[PATH_MAX_];
    join(p, sizeof(p), dir, "kit/share/sb2020/link.args");
    return sys_exists(p);
}

static int find_bundle(const char *given, char *out, size_t n) {
    const char *env = getenv("SB2020_BUNDLE");
    if (given || (env && *env)) {
        snprintf(out, n, "%s", given ? given : env);
        return has_kit(out) ? 0 : -1;
    }
    char here[PATH_MAX_];
    dir_of(s_self, here, sizeof(here));
    join(out, n, here, "bundle");                                  /* Windows, a build tree */
    if (has_kit(out)) return 0;
    char up[PATH_MAX_];
    join(up, sizeof(up), here, "../lib/" APP);                     /* the AppImage, the tarball */
    if (has_kit(up)) { snprintf(out, n, "%s", up); return 0; }
    return -1;
}

/* ---- the bundle's version ---- */

static void hash_entry(const char *dir, const char *name, int is_dir, void *user) {
    char p[PATH_MAX_];
    join(p, sizeof(p), dir, name);
    if (is_dir) { sys_list(p, hash_entry, user); return; }
    size_t n = 0;
    char *data = sys_read(p, &n);
    sha1_add((sha1_t *)user, name, strlen(name) + 1);
    if (data) sha1_add((sha1_t *)user, data, n);
    free(data);
}

/* VERSION, or (a build tree's bundle has none) a hash of the kit and this program */
static void bundle_version(const char *bundle, char *out, size_t n) {
    char p[PATH_MAX_];
    join(p, sizeof(p), bundle, "VERSION");
    char *v = sys_read(p, NULL);
    if (v) {
        v[strcspn(v, "\r\n")] = 0;
        snprintf(out, n, "%s", v);
        free(v);
        return;
    }
    sha1_t s;
    sha1_init(&s);
    join(p, sizeof(p), bundle, "kit");
    sys_list(p, hash_entry, &s);
    size_t sz = 0;
    char *self = sys_read(s_self, &sz);
    if (self) sha1_add(&s, self, sz);
    free(self);
    char hex[41];
    sha1_hex(&s, hex);
    snprintf(out, n, "dev-%s", hex);
}

/* ---- the build folder ---- */

typedef struct {
    char data[PATH_MAX_];      /* DATA */
    char build[PATH_MAX_];     /* DATA/build */
    char bundle[PATH_MAX_];
    char version[200];
} where_t;

static int find_kept(const where_t *w, char *out, size_t n) {
    char disc[PATH_MAX_];
    join(disc, sizeof(disc), w->build, "disc");
    for (int i = 0; i < 3; i++) {
        join(out, n, disc, k_kept[i]);
        if (sys_exists(out)) return 0;
    }
    return -1;
}

static void stamp_text(const where_t *w, char *out, size_t n) {
    snprintf(out, n, "built with %s\n", w->version);
}

/* The game is there, built with this bundle, with its image */
static int is_built(const where_t *w) {
    char p[PATH_MAX_], want[300], kept[PATH_MAX_];
    join(p, sizeof(p), w->build, "build.txt");
    char *have = sys_read(p, NULL);
    stamp_text(w, want, sizeof(want));
    int ok = have && !strcmp(have, want);
    free(have);
    join(p, sizeof(p), w->build, "bin/" GAME_EXE);
    return ok && sys_exists(p) && !find_kept(w, kept, sizeof(kept));
}

/* ---- checking the image ---- */

static int check_disc(const char *image, int quiet) {
    ng_cd_disc_t d;
    memset(&d, 0, sizeof(d));
    if (!sys_exists(image)) return wrong_disc(X_UNREADABLE, "That disc image isn't there any more.");
    if (disc_open(image, &d))
        return wrong_disc(X_UNREADABLE, "That file can't be read as a disc image. Give a .chd, or a .cue "
                          "with its track files beside it.");
    size_t n;
    uint8_t *ipl = d.read_file(d.user, "IPL.TXT", &n);
    if (!ipl) {
        if (d.close) d.close(d.user);
        return wrong_disc(X_OTHER_GAME, "That isn't a Neo Geo CD disc. This needs 2020 Super Baseball "
                          "for the Neo Geo CD (Japan).");
    }
    free(ipl);
    char damaged[400] = "";
    int other = 0;
    for (int i = 0; i < N_FILES; i++) {
        uint8_t *data = d.read_file(d.user, k_files[i].name, &n);
        char hex[41] = "";
        if (data) sha1_of(data, n, hex);
        free(data);
        if (!strcmp(hex, k_files[i].sha1)) continue;
        if (i == 0) { other = 1; break; }                   /* the program: another game, or release */
        size_t l = strlen(damaged);
        snprintf(damaged + l, sizeof(damaged) - l, "%s%s", l ? ", " : "", k_files[i].name);
    }
    int music = d.audio_frames && d.audio_frames(d.user, 2) > 0;
    if (d.close) d.close(d.user);
    if (other)
        return wrong_disc(X_OTHER_GAME, "That's another Neo Geo CD game, or another release of it. "
                          "This needs 2020 Super Baseball for the Neo Geo CD (Japan).");
    if (damaged[0]) {
        char why[600];
        snprintf(why, sizeof(why), "Some of the disc's files don't match the known release (%s): the image "
                 "may be damaged. Make it again from your disc.", damaged);
        return wrong_disc(X_DAMAGED, why);
    }
    if (!music && !quiet)
        fprintf(stderr, "The image has no music tracks the game can play (an .iso of the data track, or "
                        "music in a format it doesn't read: see above): the game plays without its "
                        "music. A .chd, or a .cue with its .bin, .wav, .flac, .mp3 or .ogg tracks, has it.\n");
    return X_OK;
}

/* ---- keeping the image ---- */

typedef struct { long long before, total; double from, to; } copying_t;

static void copied(long long done, long long total, void *user) {
    copying_t *c = (copying_t *)user;
    (void)total;
    double f = c->total ? (double)(c->before + done) / (double)c->total : 1;
    progress(c->from + (c->to - c->from) * f, "Keeping your disc image with the game (%lld of %lld MB)",
             (c->before + done) >> 20, c->total >> 20);
}

/* The FILE lines' names in a cue sheet; the rest as it is */
typedef struct { char *line[400]; int file[400]; char name[64][PATH_MAX_]; int nlines, nfiles; } sheet_t;

static int read_sheet(const char *cue, sheet_t *s) {
    char *text = sys_read(cue, NULL);
    if (!text) return -1;
    memset(s, 0, sizeof(*s));
    for (char *p = text; *p && s->nlines < 400;) {
        char *end = p + strcspn(p, "\r\n");
        char c = *end;
        *end = 0;
        s->file[s->nlines] = -1;
        char *t = p;
        while (isspace((unsigned char)*t)) t++;
        char *q1, *q2;
        if (!strncmp(t, "FILE", 4) && (q1 = strchr(t, '"')) && (q2 = strchr(q1 + 1, '"')) && s->nfiles < 64) {
            snprintf(s->name[s->nfiles], PATH_MAX_, "%.*s", (int)(q2 - q1 - 1), q1 + 1);
            s->file[s->nlines] = s->nfiles++;
            s->line[s->nlines++] = strdup(q2 + 1);           /* what follows the name: its type */
        } else {
            s->line[s->nlines++] = strdup(p);
        }
        p = end;
        if (c == '\r' && p[1] == '\n') p++;
        if (c) p++;
    }
    free(text);
    return 0;
}

static int keep_image(const where_t *w, const char *image, char *kept, size_t kept_n, double from, double to) {
    char disc[PATH_MAX_], tmp[PATH_MAX_], ext[16], src_dir[PATH_MAX_];
    join(disc, sizeof(disc), w->build, "disc");
    join(tmp, sizeof(tmp), w->build, "disc.new");
    ext_of(image, ext, sizeof(ext));
    dir_of(image, src_dir, sizeof(src_dir));
    sys_remove_tree(tmp);
    if (sys_mkdirs(tmp)) return fail(X_FAILED, "Can't make the folder %s.", tmp);

    copying_t c = { 0, 0, from, to };
    int rc = 0;
    if (!strcmp(ext, "cue")) {
        static sheet_t s;
        if (read_sheet(image, &s)) return fail(X_UNREADABLE, "Can't read the cue sheet.");
        char src[64][PATH_MAX_], *out = (char *)calloc(1, 64 * 1024 + 64 * 128);
        size_t used = 0;
        for (int i = 0; i < s.nfiles; i++) {
            const char *nm = s.name[i];
            int absolute = nm[0] == '/' || nm[0] == '\\' || (nm[0] && nm[1] == ':');
            if (absolute) snprintf(src[i], PATH_MAX_, "%s", nm);
            else join(src[i], PATH_MAX_, src_dir, nm);
            c.total += sys_file_size(src[i]) > 0 ? sys_file_size(src[i]) : 0;
        }
        for (int i = 0; i < s.nfiles && !rc; i++) {
            char ext2[16], name[64], dst[PATH_MAX_];
            ext_of(s.name[i], ext2, sizeof(ext2));
            snprintf(name, sizeof(name), "sb2020-%02d.%s", i + 1, ext2[0] ? ext2 : "bin");
            snprintf(s.name[i], PATH_MAX_, "%s", name);
            join(dst, sizeof(dst), tmp, name);
            if (sys_link_or_copy(src[i], dst, copied, &c)) rc = fail(X_FAILED, "Can't copy the disc image's %s.", base_of(src[i]));
            c.before += sys_file_size(dst) > 0 ? sys_file_size(dst) : 0;
        }
        for (int i = 0; i < s.nlines; i++) {
            if (s.file[i] >= 0)
                used += (size_t)snprintf(out + used, 64 * 1024 + 64 * 128 - used, "FILE \"%s\"%s\n", s.name[s.file[i]], s.line[i]);
            else
                used += (size_t)snprintf(out + used, 64 * 1024 + 64 * 128 - used, "%s\n", s.line[i]);
            free(s.line[i]);
        }
        char sheet[PATH_MAX_];
        join(sheet, sizeof(sheet), tmp, "sb2020.cue");
        if (!rc && sys_write(sheet, out, used)) rc = fail(X_FAILED, "Can't write %s.", sheet);
        free(out);
    } else {
        char dst[PATH_MAX_], name[32];
        snprintf(name, sizeof(name), "sb2020.%s", !strcmp(ext, "iso") ? "iso" : "chd");
        join(dst, sizeof(dst), tmp, name);
        c.total = sys_file_size(image);
        if (sys_link_or_copy(image, dst, copied, &c)) rc = fail(X_FAILED, "Can't copy the disc image to %s.", tmp);
    }
    if (rc) { sys_remove_tree(tmp); return rc; }
    if (sys_remove_tree(disc) || sys_rename(tmp, disc)) return fail(X_FAILED, "Can't replace %s.", disc);
    return find_kept(w, kept, kept_n) ? fail(X_FAILED, "The kept image went missing from %s.", disc) : X_OK;
}

/* ---- building ---- */

typedef struct { char **v; int n, cap; } args_t;

static void arg(args_t *a, const char *s) {
    if (a->n + 2 > a->cap) { a->cap = a->cap ? a->cap * 2 : 64; a->v = (char **)realloc(a->v, sizeof(char *) * (size_t)a->cap); }
    a->v[a->n++] = strdup(s);
    a->v[a->n] = NULL;
}

static void args_free(args_t *a) {
    for (int i = 0; i < a->n; i++) free(a->v[i]);
    free(a->v);
    memset(a, 0, sizeof(*a));
}

static char *replace(const char *s, const char *what, const char *with) {
    size_t lw = strlen(what), lt = strlen(with), n = 1;
    for (const char *p = s; (p = strstr(p, what)); p += lw) n += lt;
    char *out = (char *)malloc(strlen(s) + n), *o = out;
    for (const char *p = s;;) {
        const char *q = strstr(p, what);
        if (!q) { strcpy(o, p); break; }
        memcpy(o, p, (size_t)(q - p)); o += q - p;
        memcpy(o, with, lt); o += lt;
        p = q + lw;
    }
    return out;
}

/* A kit .args file: one argument a line, @KIT@ and @GEN@ filled in */
static int kit_args(const where_t *w, const char *file, const char *gen, args_t *a) {
    char kit[PATH_MAX_], p[PATH_MAX_], name[64];
    join(kit, sizeof(kit), w->bundle, "kit");
    snprintf(name, sizeof(name), "share/sb2020/%s", file);
    join(p, sizeof(p), kit, name);
    char *text = sys_read(p, NULL);
    if (!text) return -1;
    for (char *line = strtok(text, "\r\n"); line; line = strtok(NULL, "\r\n")) {
        if (!*line) continue;
        char *x = replace(line, "@KIT@", kit), *y = replace(x, "@GEN@", gen);
        arg(a, y);
        free(x);
        free(y);
    }
    free(text);
    return 0;
}

/* clang, and what it's told about the target; link: lld too. Without the bundle's toolchain (a
 * build tree), the system's clang and linker. */
static void compiler(const where_t *w, args_t *a, int link) {
    char cc[PATH_MAX_], sysroot[PATH_MAX_], opt[PATH_MAX_ + 16];
    join(cc, sizeof(cc), w->bundle, "toolchain/bin/clang" SYS_EXE);
    int bundled = sys_exists(cc);
    arg(a, bundled ? cc : "clang");
    if (link) {
        arg(a, "--driver-mode=g++");
        if (bundled) arg(a, "-fuse-ld=lld");
    }
#ifdef _WIN32
    arg(a, "--target=x86_64-w64-mingw32");
#else
    join(sysroot, sizeof(sysroot), w->bundle, "sysroot");
    if (sys_exists(sysroot)) {
        arg(a, "--target=x86_64-linux-gnu");
        snprintf(opt, sizeof(opt), "--sysroot=%s", sysroot);
        arg(a, opt);
    }
#endif
    (void)sysroot; (void)opt;
}

static int run_one(const char *const *argv, const char *log) {
    sys_proc_t *p = sys_start(argv, log);
    if (!p) return -2;
    int code = -1;
    sys_wait_any(&p, 1, &code);
    return code;
}

static void log_line(const char *log, const char *fmt, ...) {
    FILE *f = fopen(log, "ab");
    if (!f) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static void log_command(const char *log, char *const *argv) {
    FILE *f = fopen(log, "ab");
    if (!f) return;
    fputs("$", f);
    for (int i = 0; argv[i]; i++) fprintf(f, " %s", argv[i]);
    fputc('\n', f);
    fclose(f);
}

/* Linux: the bundle's clang and lld find their libraries (libLLVM, libclang-cpp...) in
 * toolchain/lib through LD_LIBRARY_PATH (they carry no RUNPATH), set only while the build runs:
 * the game must never get it, or the bundle's older libstdc++ would shadow the system's for the
 * graphics drivers SDL loads. */
#ifndef _WIN32
static char *s_old_ld_path;
static int s_ld_path_set;
#endif

static void toolchain_env(const where_t *w, int on) {
#ifndef _WIN32
    if (on) {
        char lib[PATH_MAX_];
        join(lib, sizeof(lib), w->bundle, "toolchain/lib");
        if (!sys_exists(lib)) return;
        const char *old = getenv("LD_LIBRARY_PATH");
        s_old_ld_path = old ? strdup(old) : NULL;
        setenv("LD_LIBRARY_PATH", lib, 1);
        s_ld_path_set = 1;
    } else if (s_ld_path_set) {
        if (s_old_ld_path) setenv("LD_LIBRARY_PATH", s_old_ld_path, 1);
        else unsetenv("LD_LIBRARY_PATH");
        free(s_old_ld_path);
        s_old_ld_path = NULL;
        s_ld_path_set = 0;
    }
#else
    (void)w; (void)on;
#endif
}

static int build_steps(const where_t *w, const char *kept, double from);

static int build(const where_t *w, const char *kept, double from) {
    toolchain_env(w, 1);
    int rc = build_steps(w, kept, from);
    toolchain_env(w, 0);
    return rc;
}

static int build_steps(const where_t *w, const char *kept, double from) {
    char stamp[PATH_MAX_], gen[PATH_MAX_], obj[PATH_MAX_], bin[PATH_MAX_], log[PATH_MAX_], game[PATH_MAX_],
         tmp[PATH_MAX_];
    join(stamp, sizeof(stamp), w->build, "build.txt");
    join(gen, sizeof(gen), w->build, "gen");
    join(obj, sizeof(obj), w->build, "obj");
    join(bin, sizeof(bin), w->build, "bin");
    join(log, sizeof(log), w->build, "build.log");
    join(game, sizeof(game), bin, GAME_EXE);
    join(tmp, sizeof(tmp), bin, "sb2020.new" SYS_EXE);
    sys_remove(stamp);
    sys_remove_tree(gen);
    sys_remove_tree(obj);
    if (sys_mkdirs(gen) || sys_mkdirs(obj) || sys_mkdirs(bin)) return fail(X_BUILD_FAILED, "Can't make the build's folders in %s.", w->build);
    sys_remove(log);
    log_line(log, "%s %s, bundle %s", APP, SB2020_VERSION, w->version);

    /* 1. The program into C: this program again, as the generator */
    progress(from, "Recompiling the game's program into C");
    const char *rec[] = { s_self, "--recompile", "--disc", kept, "--out", gen, "--files", "8", NULL };
    log_command(log, (char *const *)rec);
    int code = run_one(rec, log);
    if (code) return fail(X_BUILD_FAILED, "Recompiling the program failed (code %d). The details are in %s.", code, log);

    /* 2. Compiling it, several files at once */
    args_t cflags = { 0 };
    if (kit_args(w, "compile.args", gen, &cflags)) return fail(X_FAILED, "This program's kit is incomplete: download it again.");
    const int units = GEN_FILES + 1;
    char src[GEN_FILES + 1][64];
    for (int i = 0; i < GEN_FILES; i++) snprintf(src[i], sizeof(src[i]), "recomp_%02d", i);
    snprintf(src[GEN_FILES], sizeof(src[GEN_FILES]), "recomp_table");
    int jobs = s_jobs > 0 ? s_jobs : sys_cpus();
    if (jobs > units) jobs = units;
    if (jobs < 1) jobs = 1;
    sys_proc_t *running[16] = { 0 };
    int which[16], next = 0, done = 0, failed = 0;
    const double c0 = from + 0.05, c1 = 0.93;
    progress(c0, "Compiling the game (%d files, %d at a time)", units, jobs);
    while (done < units) {
        for (int slot = 0; slot < jobs && next < units && !failed; slot++) {
            if (running[slot]) continue;
            args_t a = { 0 };
            compiler(w, &a, 0);
            for (int i = 0; i < cflags.n; i++) arg(&a, cflags.v[i]);
            char s[PATH_MAX_], o[PATH_MAX_], name[80];
            snprintf(name, sizeof(name), "%s.c", src[next]);
            join(s, sizeof(s), gen, name);
            snprintf(name, sizeof(name), "%s.o", src[next]);
            join(o, sizeof(o), obj, name);
            arg(&a, "-c"); arg(&a, s); arg(&a, "-o"); arg(&a, o);
            log_command(log, a.v);
            running[slot] = sys_start((const char *const *)a.v, log);
            args_free(&a);
            if (!running[slot]) { failed = 1; log_line(log, "(clang could not be started)"); done += units - next; next = units; break; }
            which[slot] = next++;
        }
        int slot = sys_wait_any(running, jobs, &code);
        if (slot < 0) break;
        done++;
        if (code) { failed = 1; log_line(log, "(%s.c: clang ended with code %d)", src[which[slot]], code); }
        progress(c0 + (c1 - c0) * done / units, "Compiling the game (%d of %d files)", done, units);
    }
    while (sys_wait_any(running, jobs, &code) >= 0) {}
    args_free(&cflags);
    if (failed) return fail(X_BUILD_FAILED, "Compiling the game failed. The details are in %s.", log);

    /* 3. Linking it with the runtime */
    progress(c1, "Linking the game");
    args_t a = { 0 };
    compiler(w, &a, 1);
    for (int i = 0; i < units; i++) {
        char o[PATH_MAX_], name[80];
        snprintf(name, sizeof(name), "%s.o", src[i]);
        join(o, sizeof(o), obj, name);
        arg(&a, o);
    }
    if (kit_args(w, "link.args", gen, &a)) { args_free(&a); return fail(X_FAILED, "This program's kit is incomplete: download it again."); }
    arg(&a, "-o");
    arg(&a, tmp);
    log_command(log, a.v);
    code = run_one((const char *const *)a.v, log);
    args_free(&a);
    if (code || sys_rename(tmp, game)) { sys_remove(tmp); return fail(X_BUILD_FAILED, "Linking the game failed. The details are in %s.", log); }

    char text[300];
    stamp_text(w, text, sizeof(text));
    if (sys_write(stamp, text, strlen(text))) return fail(X_FAILED, "Can't write %s.", stamp);
    sys_remove_tree(gen);                 /* what's left is the game and its image */
    sys_remove_tree(obj);
    log_line(log, "built %s", game);
    progress(1, "The game is built");
    return X_OK;
}

/* ---- the steps players and RecompLauncher ask for ---- */

/* --prepare: check the image (if one is given), keep it, build; "Already built" when this bundle
 * built it before. Without an image it builds from the kept one (RecompLauncher's keeps_copy). */
static int prepare(const where_t *w, const char *image) {
    char lock_path[PATH_MAX_], kept[PATH_MAX_], abs_image[PATH_MAX_];
    if (sys_mkdirs(w->build)) return fail(X_FAILED, "Can't make the folder %s.", w->build);
    join(lock_path, sizeof(lock_path), w->build, ".lock");
    void *lock = sys_lock(lock_path, 0);
    if (!lock) {
        progress(0, "Waiting for the other build of the game to finish");
        lock = sys_lock(lock_path, 1);
        if (!lock) return fail(X_FAILED, "Can't lock %s.", lock_path);
    }
    int rc = X_OK;
    if (image) {
        sys_absolute(image, abs_image, sizeof(abs_image));
        image = abs_image;
        progress(0, "Checking your disc image");
        rc = check_disc(image, 0);
        if (rc) goto out;
    }
    if (is_built(w)) { progress(1, "Already built"); goto out; }
    if (image) {
        char disc[PATH_MAX_];
        join(disc, sizeof(disc), w->build, "disc");
        size_t l = strlen(disc);
        int inside = !strncmp(image, disc, l) && (image[l] == '/' || image[l] == '\\');
        if (inside) snprintf(kept, sizeof(kept), "%s", image);
        else if ((rc = keep_image(w, image, kept, sizeof(kept), 0.03, 0.18))) goto out;
    } else {
        if (find_kept(w, kept, sizeof(kept))) {
            rc = wrong_disc(X_NOT_BUILT, "No disc image to build the game from: choose your 2020 Super Baseball "
                            "disc image (.chd, or .cue with its track files).");
            goto out;
        }
        progress(0, "Checking the kept disc image");
        if ((rc = check_disc(kept, 1))) goto out;
    }
    rc = build(w, kept, 0.18);
out:
    sys_unlock(lock);
    return rc;
}

static int play(const where_t *w, const char *image, int data_given, int nargs, char **args) {
    char kept[PATH_MAX_], game[PATH_MAX_];
    if (!is_built(w)) {
        int have_kept = !find_kept(w, kept, sizeof(kept));
        if (!image && !have_kept) {
            sys_message(TITLE,
                "The game isn't built yet. It's built from your own disc image of 2020 Super Baseball "
                "(Neo Geo CD, Japan): a .chd, or a .cue with its track files.\n\n"
#ifdef _WIN32
                "Drop the image on " APP ".exe, or start it as:\n  " APP ".exe \"C:\\path\\to\\your image.chd\"\n\n"
#else
                "Start this program with the image:\n  ./" APP " \"/path/to/your image.chd\"\n\n"
#endif
                "Or add it to RecompLauncher, which sets it up for you.");
            return X_NOT_BUILT;
        }
        sys_console(1);
        printf("%s\n", have_kept && !image ? "Building the game again for this version of the program."
                                           : "Building the game from your disc image: about a minute.");
        int rc = prepare(w, image);
        if (rc) {
            fflush(NULL);
            sys_message(TITLE, rc == X_BUILD_FAILED ? "Building the game failed: the details are in build.log, in the "
                               "game's build folder." : "The game couldn't be built from that disc image: the reason is above.");
            return rc;
        }
        sys_console_close();
    }
    if (find_kept(w, kept, sizeof(kept))) return fail(X_NOT_BUILT, "The kept disc image is missing: set the game up again.");
    join(game, sizeof(game), w->build, "bin/" GAME_EXE);
    args_t a = { 0 };
    arg(&a, game);
    arg(&a, "--disc");
    arg(&a, kept);
    if (data_given) { arg(&a, "--user-dir"); arg(&a, w->data); }
    for (int i = 0; i < nargs; i++) arg(&a, args[i]);
    int rc = sys_exec((const char *const *)a.v);
    if (rc < 0) rc = fail(X_NOT_BUILT, "Can't start %s: set the game up again.", game);
    args_free(&a);
    return rc;
}

static void usage(FILE *to) {
    fprintf(to,
        "%s %s: 2020 Super Baseball (Neo Geo CD), recompiled for this PC.\n"
        "\n"
        "  %s [IMAGE] [game options]\n"
        "      Plays. The first time (and after an update of this program) it builds the game\n"
        "      from your disc image, IMAGE: a .chd, or a .cue with its track files (.bin, or\n"
        "      .wav, .flac, .mp3 or .ogg for the music). The image is kept with the game,\n"
        "      which reads its music from it.\n"
        "  %s --prepare [--disc=IMAGE] [--progress] [-j N]\n"
        "      Only builds it (RecompLauncher's setup step); without IMAGE, from the kept one.\n"
        "  %s --check IMAGE\n"
        "      Only checks the image.\n"
        "\n"
        "  --disc=IMAGE   the disc image (or IMAGE alone, before any other option)\n"
        "  --data=DIR     your files (settings, saves, screenshots, logs) and the build in DIR\n"
        "                 (default: RECOMPLAUNCHER_DATA, else %s)\n"
        "  --progress     'progress <0-1> <step>' lines, for a launcher\n"
        "  -j N           compile N files at once (default: one per processor)\n"
        "  --bundle=DIR   the toolchain and runtime kit (default: beside this program)\n"
        "Other options go to the game: --help-game lists them.\n"
        "Exit codes: 0 done, 1 failed, 2 usage, 3 the image can't be read, 5 another game,\n"
        "6 a damaged image, 7 not built yet, 8 the build failed; otherwise the game's.\n",
        APP, SB2020_VERSION, APP, APP, APP,
#ifdef _WIN32
        "%LOCALAPPDATA%\\" APP
#else
        "~/.local/share/" APP
#endif
        );
}

static const char *opt_value(int argc, char **argv, int *i, const char *name) {
    size_t l = strlen(name);
    if (!strncmp(argv[*i], name, l) && argv[*i][l] == '=') return argv[*i] + l + 1;
    if (!strcmp(argv[*i], name) && *i + 1 < argc) return argv[++*i];
    return NULL;
}

int main(int argc, char **argv) {
    /* The generator, run by build() as a program of its own */
    if (argc > 1 && !strcmp(argv[1], "--recompile")) {
        ng_cd_game_t game = k_sb2020;
        game.open_disc = disc_open;
        argv[1] = argv[0];
        return ng_recomp_main_cd(argc - 1, argv + 1, &game);
    }
    if (sys_self_path(s_self, sizeof(s_self))) snprintf(s_self, sizeof(s_self), "%s", argv[0]);

    enum { PLAY, PREPARE, CHECK } mode = PLAY;
    const char *image = NULL, *data = NULL, *bundle = NULL;
    char **game_args = (char **)calloc((size_t)argc + 1, sizeof(char *));
    int ngame = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v;
        if (!strcmp(a, "--prepare")) mode = PREPARE;
        else if (!strcmp(a, "--check")) mode = CHECK;
        else if (!strcmp(a, "--progress")) s_lines = 1;
        else if (!strcmp(a, "--help") || !strcmp(a, "-h") || !strcmp(a, "/?")) { sys_console(0); usage(stdout); return X_OK; }
        else if (!strcmp(a, "--version")) { sys_console(0); printf("%s %s\n", APP, SB2020_VERSION); return X_OK; }
        else if (!strcmp(a, "--help-game")) game_args[ngame++] = (char *)"--help";
        else if ((v = opt_value(argc, argv, &i, "--disc"))) image = v;
        else if ((v = opt_value(argc, argv, &i, "--data"))) data = v;
        else if ((v = opt_value(argc, argv, &i, "--bundle"))) bundle = v;
        else if ((v = opt_value(argc, argv, &i, "--jobs"))) s_jobs = atoi(v);
        else if (!strncmp(a, "-j", 2) && a[2]) s_jobs = atoi(a + 2);
        else if (!strcmp(a, "-j") && i + 1 < argc) s_jobs = atoi(argv[++i]);
        else if (i == 1 && a[0] != '-' && sys_file_size(a) >= 0) image = a;   /* a file dropped on the program */
        else if (mode == CHECK && !image && a[0] != '-') image = a;
        else game_args[ngame++] = argv[i];
    }
    if (mode != PLAY && ngame) {
        sys_console(0);
        fprintf(stderr, "unknown option: %s\n", game_args[0]);
        usage(stderr);
        return X_USAGE;
    }
    if (mode == CHECK) {
        sys_console(0);
        if (!image) { usage(stderr); return X_USAGE; }
        int rc = check_disc(image, 0);
        if (!rc) printf("That's 2020 Super Baseball (Neo Geo CD, Japan): every file matches.\n");
        return rc;
    }

    where_t w;
    memset(&w, 0, sizeof(w));
    if (data) {
        sys_absolute(data, w.data, sizeof(w.data));
    } else {
        const char *rl = getenv("RECOMPLAUNCHER_DATA");
        if (rl && *rl) snprintf(w.data, sizeof(w.data), "%s", rl);
        else { char home[PATH_MAX_]; sys_data_home(home, sizeof(home)); join(w.data, sizeof(w.data), home, APP); }
    }
    join(w.build, sizeof(w.build), w.data, "build");
    if (mode == PREPARE) sys_console(0);
    if (find_bundle(bundle, w.bundle, sizeof(w.bundle))) {
        sys_console(0);
        return fail(X_FAILED, "This program's bundle (its toolchain and runtime kit) isn't beside it: "
                    "unpack the whole download again.");
    }
    bundle_version(w.bundle, w.version, sizeof(w.version));
    int rc = mode == PREPARE ? prepare(&w, image) : play(&w, image, data != NULL, ngame, game_args);
    free(game_args);
    return rc;
}
