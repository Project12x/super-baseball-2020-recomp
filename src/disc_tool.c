/* sb2020_disc: what the runtime sees of a disc image.
 *   sb2020_disc IMAGE                 list the audio tracks
 *   sb2020_disc IMAGE --wav N OUT     write audio track N as a WAV file
 *   sb2020_disc IMAGE --file NAME OUT copy a file from the data track
 *   sb2020_disc IMAGE --iso OUT       write the data track as an ISO (2048-byte sectors)
 *   sb2020_disc IMAGE --seek-check    read each audio track in order, then as the CD audio
 *                                     player jumps about in it: every frame must be the same */
#include "disc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void put32(FILE *f, uint32_t v) { for (int i = 0; i < 4; i++) fputc((int)(v >> (8 * i)) & 0xFF, f); }
static void put16(FILE *f, uint16_t v) { fputc(v & 0xFF, f); fputc(v >> 8, f); }

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s IMAGE [--wav TRACK OUT.wav | --file NAME OUT | --iso OUT | --seek-check]\n", argv[0]);
        return 2;
    }
    ng_cd_disc_t d;
    if (disc_open(argv[1], &d)) return 1;
    int rc = 0;
    if (argc == 2) {
        uint32_t total = 0;
        for (int t = 1; t < 100; t++) {
            uint32_t n = d.audio_frames(d.user, t);
            if (!n) continue;
            total += n;
            printf("track %2d  %6u frames  %2u:%02u.%02u\n", t, n, n / 75 / 60, n / 75 % 60, n % 75 * 100 / 75);
        }
        printf("audio: %u:%02u\n", total / 75 / 60, total / 75 % 60);
    } else if (argc == 5 && !strcmp(argv[2], "--wav")) {
        int t = atoi(argv[3]);
        uint32_t n = d.audio_frames(d.user, t);
        FILE *f = n ? fopen(argv[4], "wb") : NULL;
        if (!f) { fprintf(stderr, "error: no audio track %d, or cannot write %s\n", t, argv[4]); rc = 1; }
        else {
            uint32_t bytes = n * 2352;
            fwrite("RIFF", 1, 4, f); put32(f, 36 + bytes); fwrite("WAVEfmt ", 1, 8, f);
            put32(f, 16); put16(f, 1); put16(f, 2); put32(f, 44100); put32(f, 44100 * 4); put16(f, 4); put16(f, 16);
            fwrite("data", 1, 4, f); put32(f, bytes);
            int16_t s[1176];
            for (uint32_t i = 0; i < n && !rc; i++) {
                if (d.read_audio(d.user, t, i, s)) { fprintf(stderr, "error: frame %u unreadable\n", i); rc = 1; }
                for (int k = 0; k < 1176; k++) put16(f, (uint16_t)s[k]);
            }
            fclose(f);
        }
    } else if (argc == 5 && !strcmp(argv[2], "--file")) {
        size_t size;
        uint8_t *data = d.read_file(d.user, argv[3], &size);
        FILE *f = data ? fopen(argv[4], "wb") : NULL;
        if (!f) { fprintf(stderr, "error: no file %s, or cannot write %s\n", argv[3], argv[4]); rc = 1; }
        else { fwrite(data, 1, size, f); fclose(f); }
        free(data);
    } else if (argc == 4 && !strcmp(argv[2], "--iso")) {
        uint8_t s[2048];
        FILE *f = NULL;
        if (disc_data_sector(&d, 16, s) || memcmp(s + 1, "CD001", 5)) { fprintf(stderr, "error: no ISO9660 data track\n"); rc = 1; }
        else if (!(f = fopen(argv[3], "wb"))) { fprintf(stderr, "error: cannot write %s\n", argv[3]); rc = 1; }
        else {                          /* the whole track: to where a sector can't be read */
            for (uint32_t i = 0; !disc_data_sector(&d, i, s); i++) fwrite(s, 1, sizeof(s), f);
            fclose(f);
        }
    } else if (argc == 3 && !strcmp(argv[2], "--seek-check")) {
        uint32_t bad = 0, reads = 0;
        for (int t = 1; t < 100; t++) {
            uint32_t n = d.audio_frames(d.user, t);
            if (!n) continue;
            int16_t *seq = (int16_t *)malloc((size_t)n * 1176 * sizeof(int16_t)), s[1176];
            if (!seq) { rc = 1; break; }
            for (uint32_t i = 0; i < n; i++)
                if (d.read_audio(d.user, t, i, seq + (size_t)i * 1176)) bad++;
            /* The player's order (it fades in from the last frame of a repeating track, then plays
             * from the start), the middle, the start again; then anywhere */
            uint32_t at[40] = { n - 1, 0, 1, n / 2, n / 2 + 1, n - 1, 0 }, k = 7, r = (uint32_t)t * 2654435761u;
            while (k < 40) { r = r * 1103515245u + 12345u; at[k++] = (r >> 8) % n; }
            for (uint32_t i = 0; i < k; i++, reads++)
                if (at[i] < n && (d.read_audio(d.user, t, at[i], s) || memcmp(s, seq + (size_t)at[i] * 1176, sizeof(s)))) bad++;
            free(seq);
        }
        printf("seek check: %u of %u frames differ\n", bad, reads);
        rc = rc || bad;
    } else {
        fprintf(stderr, "error: unknown arguments\n");
        rc = 2;
    }
    d.close(d.user);
    return rc;
}
