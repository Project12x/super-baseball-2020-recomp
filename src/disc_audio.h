/* A cue sheet's music track kept as a sound file (WAV or AIFF, FLAC, MP3, Ogg Vorbis) rather
 * than as raw CD frames, read as the 44.1 kHz stereo 16-bit stream a CD track is. */
#pragma once
#include <stdint.h>
#include <stdio.h>

typedef struct audio_file audio_file_t;

/* Tells what `f` (a cue sheet's FILE, `type` its type word: BINARY, MOTOROLA, WAVE, MP3...;
 * `name` its file name) holds. Raw CD frames: NULL, *sound = 0. A sound file it decodes: the
 * decoder (it reads `f`, which stays the caller's to close). A sound file it can't decode:
 * NULL, *sound = 1, and `why` says why. A decoder's `note` is set when it plays, but not as
 * the disc did (its sample rate is not 44.1 kHz), else empty. */
audio_file_t *audio_file_open(FILE *f, const char *type, const char *name, int *sound,
                              char *why, size_t why_n, char *note, size_t note_n);
const char *audio_file_kind(const audio_file_t *a);     /* "WAV", "FLAC", "MP3", "Ogg Vorbis" */
uint64_t audio_file_frames(const audio_file_t *a);      /* stereo sample pairs */
/* `n` stereo sample pairs from `frame` on, as little-endian 16-bit (4 bytes a pair) in `out`;
 * past the end, silence. 0 = ok; -1 = the file can't be read there (`out` is silence). */
int audio_file_read(audio_file_t *a, uint64_t frame, uint8_t *out, uint32_t n);
void audio_file_close(audio_file_t *a);
