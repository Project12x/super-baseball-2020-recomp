/*
 * disc_audio.c — a cue sheet's music track kept as a sound file.
 *
 * Many images of Neo Geo CD discs keep the data track as a .bin or .iso and each music track
 * as a .wav, .flac, .mp3 or .ogg, named on the cue sheet's FILE lines. Read as raw CD frames,
 * those play as white noise; this decodes them instead, to the 44.1 kHz stereo 16-bit stream
 * the disc had. What a file holds is told by its first bytes, not its name or its FILE type
 * (sheets get those wrong): RIFF/RIFX/RF64/Wave64 or AIFF (dr_wav), fLaC (dr_flac), OggS with
 * Vorbis (stb_vorbis), MP3 frames (dr_mp3). Their implementations are built here, static, so
 * they never meet libchdr's own dr_flac.
 *
 * The CD audio player reads a track 1/75 s at a time, in order, and goes back to its start when
 * it repeats (reading its last frame first, as it fades in): a decoder carries on from where it
 * stopped, and seeks otherwise. An MP3 has no index, so the first seek away from its start
 * builds one (a quick pass over the frame headers).
 */
#include "disc_audio.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wshadow"
#if defined(__clang__)
#pragma GCC diagnostic ignored "-Wunknown-warning-option"
#endif
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif
#define DRWAV_API static
#define DRWAV_PRIVATE static
#define DR_WAV_IMPLEMENTATION
#define DR_WAV_NO_STDIO
#define DR_WAV_NO_WCHAR
#include "dr_wav.h"
#define DRFLAC_API static
#define DRFLAC_PRIVATE static
#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_WCHAR
#include "dr_flac.h"
#define DRMP3_API static
#define DRMP3_PRIVATE static
#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_STDIO
#include "dr_mp3.h"
#define STB_VORBIS_NO_PUSHDATA_API
#include "stb_vorbis.c"
#undef L                                /* stb_vorbis's own short names */
#undef C
#undef R
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

enum { K_WAV, K_FLAC, K_MP3, K_VORBIS };
static const char *const k_kind[] = { "WAV", "FLAC", "MP3", "Ogg Vorbis" };

#define CHUNK 588                       /* pairs decoded at a time: one CD frame */
#define MAX_CHANNELS 8

struct audio_file {
    int        kind, channels;
    FILE      *f;
    long long  base;                    /* where the stream starts in the file (past an ID3 tag) */
    uint64_t   frames;                  /* stereo sample pairs */
    uint64_t   next;                    /* the pair the decoder gives next; UINT64_MAX = unknown */
    drwav     *wav;
    drflac    *flac;
    drmp3     *mp3;
    stb_vorbis *vorbis;
    drmp3_seek_point *index;            /* MP3: built on the first seek */
    int        indexed;
};

/* ---- the file, for the decoders ---- */

static int seek64(FILE *f, long long at, int whence) {
#ifdef _WIN32
    return _fseeki64(f, at, whence);
#else
    return fseeko(f, (off_t)at, whence);
#endif
}

static long long tell64(FILE *f) {
#ifdef _WIN32
    return _ftelli64(f);
#else
    return (long long)ftello(f);
#endif
}

static size_t on_read(void *user, void *out, size_t n) {
    return fread(out, 1, n, ((audio_file_t *)user)->f);
}

/* The decoders' seek origins are each start, current, end (0, 1, 2) */
static int on_seek(audio_file_t *a, int offset, int origin) {
    if (origin == 0) return !seek64(a->f, a->base + offset, SEEK_SET);
    return !seek64(a->f, offset, origin == 1 ? SEEK_CUR : SEEK_END);
}

static int on_tell(audio_file_t *a, long long *at) {
    long long p = tell64(a->f);
    if (p < 0) return 0;
    *at = p - a->base;
    return 1;
}

static drwav_bool32 wav_seek(void *u, int o, drwav_seek_origin w) { return (drwav_bool32)on_seek((audio_file_t *)u, o, (int)w); }
static drwav_bool32 wav_tell(void *u, drwav_int64 *p) { long long v = 0; int ok = on_tell((audio_file_t *)u, &v); *p = v; return (drwav_bool32)ok; }
static drflac_bool32 flac_seek(void *u, int o, drflac_seek_origin w) { return (drflac_bool32)on_seek((audio_file_t *)u, o, (int)w); }
static drflac_bool32 flac_tell(void *u, drflac_int64 *p) { long long v = 0; int ok = on_tell((audio_file_t *)u, &v); *p = v; return (drflac_bool32)ok; }
static drmp3_bool32 mp3_seek(void *u, int o, drmp3_seek_origin w) { return (drmp3_bool32)on_seek((audio_file_t *)u, o, (int)w); }
static drmp3_bool32 mp3_tell(void *u, drmp3_int64 *p) { long long v = 0; int ok = on_tell((audio_file_t *)u, &v); *p = v; return (drmp3_bool32)ok; }

/* ---- opening ---- */

static int has(const uint8_t *h, size_t n, const char *what) {
    size_t l = strlen(what);
    for (size_t i = 0; i + l <= n; i++)
        if (!memcmp(h + i, what, l)) return 1;
    return 0;
}

static void lower_ext(const char *name, char *ext, size_t n) {
    const char *dot = strrchr(name, '.');
    const char *sep = strrchr(name, '/'), *bsep = strrchr(name, '\\');
    if (bsep > sep) sep = bsep;
    ext[0] = 0;
    if (!dot || (sep && dot < sep)) return;
    size_t i = 0;
    for (dot++; *dot && i + 1 < n; dot++) ext[i++] = (char)tolower((unsigned char)*dot);
    ext[i] = 0;
}

void audio_file_close(audio_file_t *a) {
    if (!a) return;
    if (a->wav) { drwav_uninit(a->wav); free(a->wav); }
    if (a->flac) drflac_close(a->flac);
    if (a->mp3) { drmp3_uninit(a->mp3); free(a->mp3); }
    if (a->vorbis) stb_vorbis_close(a->vorbis);
    free(a->index);
    free(a);
}

audio_file_t *audio_file_open(FILE *f, const char *type, const char *name, int *sound,
                              char *why, size_t why_n, char *note, size_t note_n) {
    *sound = 0;
    why[0] = note[0] = 0;
    uint8_t h[48];
    memset(h, 0, sizeof(h));
    long long base = 0;
    if (seek64(f, 0, SEEK_SET)) return NULL;
    size_t got = fread(h, 1, sizeof(h), f);
    /* An ID3v2 tag before the stream (MP3s have them; some FLACs too) */
    if (got >= 10 && !memcmp(h, "ID3", 3) && h[3] < 0xFF && !((h[6] | h[7] | h[8] | h[9]) & 0x80)) {
        base = 10 + ((long long)h[6] << 21 | h[7] << 14 | h[8] << 7 | h[9]) + (h[5] & 0x10 ? 10 : 0);
        memset(h, 0, sizeof(h));
        if (seek64(f, base, SEEK_SET)) return NULL;
        got = fread(h, 1, sizeof(h), f);
    }
    char t[16] = "", ext[16];
    for (size_t i = 0; type && type[i] && i + 1 < sizeof(t); i++) t[i] = (char)toupper((unsigned char)type[i]);
    lower_ext(name, ext, sizeof(ext));
    int raw_type = !strcmp(t, "BINARY") || !strcmp(t, "MOTOROLA");
    int mp3_sync = got >= 4 && h[0] == 0xFF && (h[1] & 0xE0) == 0xE0 && (h[1] & 0x06) && (h[2] & 0xF0) != 0xF0;

    int kind = -1;
    const char *other = NULL;           /* a sound file this can't decode */
    if (got >= 12 && (!memcmp(h, "RIFF", 4) || !memcmp(h, "RIFX", 4) || !memcmp(h, "RF64", 4)) && !memcmp(h + 8, "WAVE", 4))
        kind = K_WAV;
    else if (got >= 12 && !memcmp(h, "FORM", 4) && (!memcmp(h + 8, "AIFF", 4) || !memcmp(h + 8, "AIFC", 4)))
        kind = K_WAV;
    else if (got >= 16 && !memcmp(h, "riff\x2E\x91\xCF\x11\xA5\xD6\x28\xDB\x04\xC1\x00\x00", 16))
        kind = K_WAV;                   /* Sony Wave64 */
    else if (got >= 4 && !memcmp(h, "fLaC", 4))
        kind = K_FLAC;
    else if (got >= 4 && !memcmp(h, "OggS", 4)) {
        if (has(h, got, "\x01vorbis")) kind = K_VORBIS;
        else other = has(h, got, "OpusHead") ? "an Ogg Opus file" : has(h, got, "FLAC") ? "an Ogg FLAC file" : "an Ogg file that isn't Vorbis";
    } else if (got >= 4 && !memcmp(h, "MAC ", 4)) other = "a Monkey's Audio (APE) file";
    else if (got >= 4 && !memcmp(h, "wvpk", 4)) other = "a WavPack file";
    else if (got >= 4 && !memcmp(h, "TTA1", 4)) other = "a TTA file";
    else if (mp3_sync && (base || !strcmp(t, "MP3") || !strcmp(ext, "mp3")))
        kind = K_MP3;
    else if (!raw_type && strcmp(ext, "bin") && strcmp(ext, "raw") && strcmp(ext, "img"))
        other = "not a sound file this reads";
    if (kind < 0 && !other) return NULL;          /* raw CD frames */

    *sound = 1;
    if (other) {
        snprintf(why, why_n, "%s (WAV, FLAC, MP3 and Ogg Vorbis play)", other);
        return NULL;
    }
    audio_file_t *a = (audio_file_t *)calloc(1, sizeof(*a));
    if (!a) { snprintf(why, why_n, "out of memory"); return NULL; }
    a->kind = kind;
    a->f = f;
    a->base = base;
    unsigned rate = 0;
    int ok = 0;
    if (seek64(f, base, SEEK_SET) == 0) {
        switch (kind) {
        case K_WAV:
            a->wav = (drwav *)malloc(sizeof(drwav));
            if (a->wav && drwav_init(a->wav, on_read, wav_seek, wav_tell, a, NULL)) {
                a->channels = a->wav->channels; rate = a->wav->sampleRate;
                a->frames = a->wav->totalPCMFrameCount;
                ok = 1;
            } else { free(a->wav); a->wav = NULL; }
            break;
        case K_FLAC:
            a->flac = drflac_open(on_read, flac_seek, flac_tell, a, NULL);
            if (a->flac) {
                a->channels = a->flac->channels; rate = a->flac->sampleRate;
                a->frames = a->flac->totalPCMFrameCount;
                ok = a->frames > 0;
                if (!ok) snprintf(why, why_n, "a FLAC file that doesn't say how long it is");
            }
            break;
        case K_MP3:
            a->mp3 = (drmp3 *)malloc(sizeof(drmp3));
            if (a->mp3 && drmp3_init(a->mp3, on_read, mp3_seek, mp3_tell, NULL, a, NULL)) {
                a->channels = (int)a->mp3->channels; rate = a->mp3->sampleRate;
                a->frames = drmp3_get_pcm_frame_count(a->mp3);   /* the LAME tag's, else a pass over it */
                ok = a->frames > 0 && drmp3_seek_to_pcm_frame(a->mp3, 0);
            } else { free(a->mp3); a->mp3 = NULL; }
            break;
        case K_VORBIS: {
            int err = 0;
            a->vorbis = stb_vorbis_open_file(f, 0, &err, NULL);
            if (a->vorbis) {
                stb_vorbis_info info = stb_vorbis_get_info(a->vorbis);
                a->channels = info.channels; rate = info.sample_rate;
                a->frames = stb_vorbis_stream_length_in_samples(a->vorbis);
                ok = a->frames > 0 && stb_vorbis_seek_start(a->vorbis);
            }
            break;
        }
        }
    }
    if (ok && (a->channels < 1 || a->channels > MAX_CHANNELS)) {
        snprintf(why, why_n, "a %s file with %d channels", k_kind[kind], a->channels);
        ok = 0;
    }
    if (!ok) {
        if (!why[0]) snprintf(why, why_n, "a %s file that can't be decoded", k_kind[kind]);
        audio_file_close(a);
        return NULL;
    }
    if (rate != 44100)
        snprintf(note, note_n, "its sample rate is %u Hz, not the CD's 44100: it plays %s", rate,
                 rate > 44100 ? "slow and low" : "fast and high");
    a->next = 0;
    return a;
}

const char *audio_file_kind(const audio_file_t *a) { return k_kind[a->kind]; }
uint64_t audio_file_frames(const audio_file_t *a) { return a->frames; }

/* ---- reading ---- */

static int seek_to(audio_file_t *a, uint64_t frame) {
    switch (a->kind) {
    case K_WAV:    return drwav_seek_to_pcm_frame(a->wav, frame) ? 0 : -1;
    case K_FLAC:   return drflac_seek_to_pcm_frame(a->flac, frame) ? 0 : -1;
    case K_VORBIS: return stb_vorbis_seek(a->vorbis, (unsigned int)frame) ? 0 : -1;
    case K_MP3:
        if (frame && !a->indexed) {
            a->indexed = 1;
            drmp3_uint32 n = (drmp3_uint32)(a->frames / 44100 + 2);   /* one a second */
            a->index = (drmp3_seek_point *)malloc(n * sizeof(drmp3_seek_point));
            if (a->index && drmp3_calculate_seek_points(a->mp3, &n, a->index))
                drmp3_bind_seek_table(a->mp3, n, a->index);
        }
        return drmp3_seek_to_pcm_frame(a->mp3, frame) ? 0 : -1;
    }
    return -1;
}

int audio_file_read(audio_file_t *a, uint64_t frame, uint8_t *out, uint32_t n) {
    memset(out, 0, (size_t)n * 4);
    if (frame >= a->frames) return 0;
    if (n > a->frames - frame) n = (uint32_t)(a->frames - frame);
    if (frame != a->next && seek_to(a, frame)) { a->next = UINT64_MAX; return -1; }
    int16_t buf[CHUNK * MAX_CHANNELS];
    int ch = a->kind == K_VORBIS ? 2 : a->channels;   /* stb_vorbis makes stereo itself */
    uint32_t done = 0;
    while (done < n) {
        uint32_t want = n - done < CHUNK ? n - done : CHUNK;
        uint64_t got = 0;
        switch (a->kind) {
        case K_WAV:    got = drwav_read_pcm_frames_s16(a->wav, want, buf); break;
        case K_FLAC:   got = drflac_read_pcm_frames_s16(a->flac, want, buf); break;
        case K_MP3:    got = drmp3_read_pcm_frames_s16(a->mp3, want, buf); break;
        case K_VORBIS: got = (uint64_t)stb_vorbis_get_samples_short_interleaved(a->vorbis, 2, buf, (int)want * 2); break;
        }
        if (!got) break;                /* shorter than it said: the rest is silence */
        for (uint64_t i = 0; i < got; i++) {
            int16_t l = buf[i * ch], r = ch > 1 ? buf[i * ch + 1] : l;
            uint8_t *o = out + (size_t)(done + i) * 4;
            o[0] = (uint8_t)l; o[1] = (uint8_t)((uint16_t)l >> 8);
            o[2] = (uint8_t)r; o[3] = (uint8_t)((uint16_t)r >> 8);
        }
        done += (uint32_t)got;
    }
    a->next = frame + done;
    return 0;
}
