/* Reading the player's disc image: MAME CHD (via libchdr), CUE with its
 * BIN files (or sound files for the music: WAV, FLAC, MP3, Ogg Vorbis), or a
 * plain ISO of the data track (no CD audio then). */
#pragma once
#include <neogeorecomp/neogeo.h>

/* Fills `out` (ng_cd_disc_t's callbacks) for the image at `path`; 0 = ok,
 * otherwise a message is on stderr. */
int disc_open(const char *path, ng_cd_disc_t *out);

/* The data track's 2048-byte sector `lba` of a disc disc_open opened; 0 = ok. */
int disc_data_sector(const ng_cd_disc_t *disc, uint32_t lba, uint8_t *out);
