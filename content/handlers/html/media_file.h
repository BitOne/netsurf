/*
 * Copyright 2026 The NetSurf Browser Project
 *
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 *
 * NetSurf is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/**
 * \file
 * Reader for MP4 files with H.264 video and AAC sound.
 */

#ifndef NETSURF_HTML_MEDIA_FILE_H
#define NETSURF_HTML_MEDIA_FILE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** What is in a track */
enum media_kind { MEDIA_VIDEO, MEDIA_SOUND, MEDIA_KINDS };

/** How to decode the samples of a track. Shared, see media_format_drop(). */
struct media_format {
	int users;
	enum media_kind kind;
	int w, h;		/**< size of the pictures as they are shown */
	int rate, channels;	/**< of the sound */
	size_t size;
	uint8_t data[];		/**< settings for the decoder */
};

/** One picture or one piece of sound. All times are in microseconds. */
struct media_sample {
	int64_t pts;		/**< when it is shown */
	int64_t dts;		/**< its place in the order of decoding */
	int64_t length;
	bool key;		/**< it does not need earlier samples */
	struct media_format *format;
	size_t size;
	uint8_t data[];
};

/** Reads a file from pieces */
struct media_reader;

/** Gets the samples of a reader in the order of the file, and owns them */
typedef void (*media_take)(void *pw, struct media_sample *sample);

/** Make a reader, or return NULL. */
struct media_reader *media_reader_create(void);

/** Free a reader. */
void media_reader_destroy(struct media_reader *r);

/**
 * Read the next piece of a file.
 *
 * \param r     reader
 * \param p     the bytes, they are copied
 * \param size  number of bytes
 * \param take  gets each sample that is complete
 * \param pw    for take
 * \return false if this is no file that can be played, or without memory
 */
bool media_reader_add(struct media_reader *r, const uint8_t *p, size_t size,
		media_take take, void *pw);

/** Forget a piece that is not complete, but not the start of the file. */
void media_reader_reset(struct media_reader *r);

/** Get the format of a kind of track, or NULL if there is none so far. */
const struct media_format *media_reader_format(const struct media_reader *r,
		enum media_kind kind);

/** Get the length that the file tells, or -1. */
int64_t media_reader_length(const struct media_reader *r);

/** Free a sample. */
void media_sample_free(struct media_sample *s);

/** Stop using a format. All calls for one player are made with its lock. */
void media_format_drop(struct media_format *f);

#endif
