/*
 * disc.c — the player's disc image, as neogeorecomp's ng_cd_disc_t.
 *
 * Every format comes down to a list of tracks, each a run of frames
 * (1/75 s; 2352 bytes of sector or audio) somewhere in a file:
 *   - CHD (MAME): frames of 2352 + 96 bytes of subcode, 8 to a hunk;
 *     tracks follow each other, each padded to a multiple of 4 frames; a
 *     pregap is stored only when its type starts with 'V'. Audio is
 *     big-endian.
 *   - CUE/BIN: one or more BIN files; INDEX 01 is where a track's audio
 *     starts. Audio is little-endian (MOTOROLA files: big-endian). A FILE
 *     may be a sound file instead (WAV, FLAC, MP3, Ogg Vorbis: disc_audio.c),
 *     read as the frames it decodes to.
 *   - ISO: 2048-byte sectors of the data track only.
 * Files come from the data track's ISO9660 root directory.
 */
#include "disc.h"
#include "disc_audio.h"
#include <libchdr/chd.h>
#include <libchdr/cdrom.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FRAME_BYTES 2352
#define MAX_TRACKS 100

typedef struct {
    int      present, audio, swap;  /* swap: audio stored big-endian */
    int      file;                  /* CUE/ISO: index into files[] */
    long long offset;               /* CUE/ISO: byte offset of the first playable frame */
    int      sector;                /* CUE/ISO: bytes per frame in the file (2352 or 2048) */
    int      data_at;               /* where a data sector's 2048 bytes start in its frame */
    uint32_t chd_frame;             /* CHD: first playable frame */
    uint32_t frames;                /* playable frames */
} track_t;

typedef struct {
    chd_file *chd;
    uint32_t  hunk_bytes, hunk_frames, cached_hunk;
    uint8_t  *hunk;
    FILE     *files[MAX_TRACKS];
    audio_file_t *sound[MAX_TRACKS];    /* CUE: the FILE is a sound file, decoded */
    char      mute[MAX_TRACKS];         /* CUE: a sound file that can't be decoded */
    int       nfiles;
    track_t   t[MAX_TRACKS];
    int       data_track;
} disc_t;

/* ---- frames ---- */

static int read_frame(disc_t *d, const track_t *t, uint32_t frame, uint8_t *out, int bytes, int at) {
    if (frame >= t->frames) return -1;
    if (d->chd) {
        uint32_t f = t->chd_frame + frame, h = f / d->hunk_frames;
        if (h != d->cached_hunk) {
            if (chd_read(d->chd, h, d->hunk) != CHDERR_NONE) return -1;
            d->cached_hunk = h;
        }
        memcpy(out, d->hunk + (size_t)(f % d->hunk_frames) * CD_FRAME_SIZE + at, (size_t)bytes);
        return 0;
    }
    long long pos = t->offset + (long long)frame * t->sector + (t->sector == 2048 ? 0 : at);
    if (t->audio && d->sound[t->file])          /* decoded: 4 bytes a stereo sample pair */
        return audio_file_read(d->sound[t->file], (uint64_t)pos / 4, out, (uint32_t)bytes / 4);
    FILE *fp = d->files[t->file];
#ifdef _WIN32
    if (_fseeki64(fp, pos, SEEK_SET)) return -1;
#else
    if (fseeko(fp, (off_t)pos, SEEK_SET)) return -1;
#endif
    return fread(out, 1, (size_t)bytes, fp) == (size_t)bytes ? 0 : -1;
}

static uint32_t audio_frames(void *user, int track) {
    disc_t *d = (disc_t *)user;
    if (track < 1 || track >= MAX_TRACKS || !d->t[track].present || !d->t[track].audio) return 0;
    return d->t[track].frames;
}

static int read_audio(void *user, int track, uint32_t frame, int16_t *out) {
    disc_t *d = (disc_t *)user;
    if (!audio_frames(user, track)) return -1;
    const track_t *t = &d->t[track];
    uint8_t raw[FRAME_BYTES];
    if (read_frame(d, t, frame, raw, FRAME_BYTES, 0)) return -1;
    for (int i = 0; i < FRAME_BYTES / 2; i++) {
        uint8_t a = raw[i * 2], b = raw[i * 2 + 1];
        out[i] = (int16_t)(t->swap ? (a << 8 | b) : (b << 8 | a));
    }
    return 0;
}

/* ---- ISO9660 on the data track ---- */

static int data_sector(disc_t *d, uint32_t lba, uint8_t *out) {
    const track_t *t = &d->t[d->data_track];
    return read_frame(d, t, lba, out, 2048, t->data_at);
}

int disc_data_sector(const ng_cd_disc_t *disc, uint32_t lba, uint8_t *out) {
    return data_sector((disc_t *)disc->user, lba, out);
}

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static uint8_t *read_file(void *user, const char *name, size_t *size) {
    disc_t *d = (disc_t *)user;
    if (!d->data_track) return NULL;
    uint8_t s[2048];
    if (data_sector(d, 16, s) || memcmp(s + 1, "CD001", 5)) return NULL;
    uint32_t dir = le32(s + 156 + 2), dir_size = le32(s + 156 + 10);
    size_t nlen = strlen(name);
    for (uint32_t off = 0; off < dir_size; off += 2048) {
        if (data_sector(d, dir + off / 2048, s)) return NULL;
        for (int p = 0; p < 2048 && s[p];) {
            const uint8_t *r = s + p;
            int len = r[0], flen = r[32];
            if (p + len > 2048 || len < 34) break;
            const char *fn = (const char *)r + 33;
            int match = !(r[25] & 2) && (int)nlen <= flen && (flen == (int)nlen || fn[nlen] == ';');
            for (size_t i = 0; match && i < nlen; i++) match = toupper((unsigned char)fn[i]) == toupper((unsigned char)name[i]);
            if (match) {
                uint32_t lba = le32(r + 2), bytes = le32(r + 10);
                uint8_t *data = (uint8_t *)malloc(bytes ? bytes : 1);
                if (!data) return NULL;
                for (uint32_t k = 0; k < bytes; k += 2048) {
                    if (data_sector(d, lba + k / 2048, s)) { free(data); return NULL; }
                    memcpy(data + k, s, bytes - k < 2048 ? bytes - k : 2048);
                }
                *size = bytes;
                return data;
            }
            p += len;
        }
    }
    return NULL;
}

/* ---- opening ---- */

static void disc_close(void *user) {
    disc_t *d = (disc_t *)user;
    if (d->chd) chd_close(d->chd);
    for (int i = 0; i < d->nfiles; i++) {
        audio_file_close(d->sound[i]);
        fclose(d->files[i]);
    }
    free(d->hunk);
    free(d);
}

static int open_chd(disc_t *d, const char *path) {
    chd_error err = chd_open(path, CHD_OPEN_READ, NULL, &d->chd);
    if (err != CHDERR_NONE) {
        fprintf(stderr, "error: %s: %s\n", path, chd_error_string(err));
        return -1;
    }
    const chd_header *h = chd_get_header(d->chd);
    d->hunk_bytes = h->hunkbytes;
    d->hunk_frames = h->hunkbytes / CD_FRAME_SIZE;
    if (!d->hunk_frames || h->hunkbytes % CD_FRAME_SIZE) {
        fprintf(stderr, "error: %s is not a CD image\n", path);
        return -1;
    }
    d->hunk = (uint8_t *)malloc(d->hunk_bytes);
    d->cached_hunk = UINT32_MAX;
    uint32_t chd_frame = 0;
    for (uint32_t i = 0; i < MAX_TRACKS; i++) {
        char meta[256] = "", type[32] = "", sub[32] = "", pgtype[32] = "", pgsub[32] = "";
        int num = 0, frames = 0, pregap = 0, postgap = 0;
        uint32_t len = 0;
        if (chd_get_metadata(d->chd, CDROM_TRACK_METADATA2_TAG, i, meta, sizeof(meta) - 1, &len, NULL, NULL) == CHDERR_NONE) {
            if (sscanf(meta, CDROM_TRACK_METADATA2_FORMAT, &num, type, sub, &frames, &pregap, pgtype, pgsub, &postgap) != 8) break;
        } else if (chd_get_metadata(d->chd, CDROM_TRACK_METADATA_TAG, i, meta, sizeof(meta) - 1, &len, NULL, NULL) == CHDERR_NONE) {
            if (sscanf(meta, CDROM_TRACK_METADATA_FORMAT, &num, type, sub, &frames) != 4) break;
        } else {
            break;
        }
        if (num < 1 || num >= MAX_TRACKS || frames < 0) break;
        track_t *t = &d->t[num];
        int stored_pregap = pgtype[0] == 'V' ? pregap : 0;
        t->present = 1;
        t->audio = !strcmp(type, "AUDIO");
        t->swap = 1;
        t->chd_frame = chd_frame + (uint32_t)stored_pregap;
        t->frames = (uint32_t)(frames - stored_pregap);
        t->data_at = (!strcmp(type, "MODE1_RAW") || !strcmp(type, "MODE2_RAW")) ? 16 : 0;
        if (!t->audio && !d->data_track) d->data_track = num;
        chd_frame += (uint32_t)((frames + CD_TRACK_PADDING - 1) / CD_TRACK_PADDING * CD_TRACK_PADDING);
    }
    return 0;
}

static int msf(const char *s) {
    int m = 0, sec = 0, f = 0;
    return sscanf(s, "%d:%d:%d", &m, &sec, &f) == 3 ? (m * 60 + sec) * 75 + f : -1;
}

static long long file_size(FILE *f) {
#ifdef _WIN32
    _fseeki64(f, 0, SEEK_END);
    return _ftelli64(f);
#else
    fseeko(f, 0, SEEK_END);
    return (long long)ftello(f);
#endif
}

static int open_cue(disc_t *d, const char *path) {
    FILE *cue = fopen(path, "r");
    if (!cue) { fprintf(stderr, "error: cannot open %s\n", path); return -1; }
    char dir[1024];
    snprintf(dir, sizeof(dir), "%s", path);
    char *slash = strrchr(dir, '/');
#ifdef _WIN32
    char *bslash = strrchr(dir, '\\');
    if (bslash && (!slash || bslash > slash)) slash = bslash;
#endif
    if (slash) slash[1] = 0; else dir[0] = 0;

    int idx00[MAX_TRACKS], idx01[MAX_TRACKS], file_of[MAX_TRACKS], swap = 0, cur = -1, rc = 0;
    for (int i = 0; i < MAX_TRACKS; i++) idx00[i] = idx01[i] = -1;
    int order[MAX_TRACKS], n = 0;
    char line[1200];
    while (fgets(line, sizeof(line), cue)) {
        char *p = line;
        while (isspace((unsigned char)*p)) p++;
        if (!strncmp(p, "FILE", 4)) {
            char *q1 = strchr(p, '"'), *q2 = q1 ? strchr(q1 + 1, '"') : NULL;
            if (!q1 || !q2 || d->nfiles >= MAX_TRACKS) { rc = -1; break; }
            *q2 = 0;
            char ftype[32] = "";
            sscanf(q2 + 1, "%31s", ftype);
            for (char *c = ftype; *c; c++) *c = (char)toupper((unsigned char)*c);
            swap = !strcmp(ftype, "MOTOROLA");
            char full[2300];
            snprintf(full, sizeof(full), "%s%s", dir, q1 + 1);
            FILE *f = fopen(full, "rb");
            if (!f) { fprintf(stderr, "error: cannot open %s\n", full); rc = -1; break; }
            int is_sound = 0;
            char why[160], note[160];
            audio_file_t *a = audio_file_open(f, ftype, q1 + 1, &is_sound, why, sizeof(why), note, sizeof(note));
            if (is_sound && !a) fprintf(stderr, "[disc] %s is %s: its track plays no music\n", q1 + 1, why);
            if (note[0]) fprintf(stderr, "[disc] %s: %s\n", q1 + 1, note);
            d->sound[d->nfiles] = a;
            d->mute[d->nfiles] = (char)(is_sound && !a);
            if (a) swap = 0;
            d->files[d->nfiles++] = f;
        } else if (!strncmp(p, "TRACK", 5)) {
            char type[32] = "";
            if (sscanf(p, "TRACK %d %31s", &cur, type) != 2 || cur < 1 || cur >= MAX_TRACKS || !d->nfiles) { rc = -1; break; }
            track_t *t = &d->t[cur];
            t->present = 1;
            t->audio = !strcmp(type, "AUDIO");
            t->swap = swap;
            t->file = d->nfiles - 1;
            t->sector = strstr(type, "/2048") ? 2048 : FRAME_BYTES;
            t->data_at = t->audio ? 0 : 16;
            if (!t->audio && !d->data_track) d->data_track = cur;
            file_of[cur] = t->file;
            order[n++] = cur;
        } else if (!strncmp(p, "INDEX", 5) && cur > 0) {
            int no = -1;
            char when[32] = "";
            if (sscanf(p, "INDEX %d %31s", &no, when) == 2) {
                if (no == 0) idx00[cur] = msf(when);
                if (no == 1) idx01[cur] = msf(when);
            }
        }
    }
    fclose(cue);
    if (rc || !n) { fprintf(stderr, "error: %s: not a CUE sheet this reader understands\n", path); return -1; }
    for (int k = 0; k < n; k++) {
        track_t *t = &d->t[order[k]];
        int start = idx01[order[k]] < 0 ? 0 : idx01[order[k]];
        long long end;
        if (k + 1 < n && file_of[order[k + 1]] == t->file) {
            int nt = order[k + 1];
            end = (long long)(idx00[nt] >= 0 ? idx00[nt] : idx01[nt]) * t->sector;
        } else {
            end = !t->audio ? file_size(d->files[t->file])
                : d->sound[t->file] ? (long long)audio_file_frames(d->sound[t->file]) * 4
                : d->mute[t->file] ? 0 : file_size(d->files[t->file]);
        }
        t->offset = (long long)start * t->sector;
        t->frames = end > t->offset ? (uint32_t)((end - t->offset) / t->sector) : 0;
    }
    return 0;
}

static int open_iso(disc_t *d, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "error: cannot open %s\n", path); return -1; }
    d->files[d->nfiles++] = f;
    track_t *t = &d->t[1];
    t->present = 1; t->sector = 2048; t->data_at = 0;
    t->frames = (uint32_t)(file_size(f) / 2048);
    d->data_track = 1;
    return 0;
}

int disc_open(const char *path, ng_cd_disc_t *out) {
    disc_t *d = (disc_t *)calloc(1, sizeof(disc_t));
    if (!d) return -1;
    const char *ext = strrchr(path, '.');
    char e[8] = "";
    for (int i = 0; ext && ext[i + 1] && i < 7; i++) e[i] = (char)tolower((unsigned char)ext[i + 1]);
    int rc = !strcmp(e, "chd") ? open_chd(d, path) : !strcmp(e, "cue") ? open_cue(d, path) : open_iso(d, path);
    if (!rc && !d->data_track) { fprintf(stderr, "error: %s has no data track\n", path); rc = -1; }
    if (rc) { disc_close(d); return -1; }
    int naudio = 0, nsound = 0, nmute = 0;
    char kinds[48] = "";
    for (int i = 1; i < MAX_TRACKS; i++) {
        const track_t *t = &d->t[i];
        if (!t->present || !t->audio) continue;
        naudio++;
        if (d->chd) continue;
        if (d->mute[t->file]) { nmute++; continue; }
        if (!d->sound[t->file]) continue;
        nsound++;
        const char *k = audio_file_kind(d->sound[t->file]);
        size_t l = strlen(kinds);
        if (!strstr(kinds, k)) snprintf(kinds + l, sizeof(kinds) - l, "%s%s", l ? "/" : "", k);
    }
    if (!naudio) fprintf(stderr, "[disc] %s has no audio tracks: no music\n", path);
    static int said;                    /* what the image is, once: the log of a report shows it */
    if (naudio && !said) {
        said = 1;
        char how[96] = "";
        if (nsound) snprintf(how, sizeof(how), ", %d from %s files", nsound, kinds);
        const char *base = strrchr(path, '/');
#ifdef _WIN32
        const char *bbase = strrchr(path, '\\');
        if (bbase && (!base || bbase > base)) base = bbase;
#endif
        fprintf(stderr, "[disc] %s: %s, %d music tracks%s%s\n", base ? base + 1 : path,
                d->chd ? "CHD" : !strcmp(e, "cue") ? "cue sheet" : "image", naudio, how,
                nmute ? " (some can't be played: see above)" : "");
    }
    out->user = d;
    out->read_file = read_file;
    out->audio_frames = audio_frames;
    out->read_audio = read_audio;
    out->close = disc_close;
    return 0;
}
