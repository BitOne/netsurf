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
 * Output of sound.
 */

#ifndef NETSURF_HTML_MEDIA_SOUND_H
#define NETSURF_HTML_MEDIA_SOUND_H

#include <stdbool.h>
#include <stdint.h>

/** A sound output. Its samples have 16 bits for left and for right. */
struct media_sound {
	int file;	/**< the device, or -1 if there is none */
	int rate;	/**< samples in a second */
	int64_t start;	/**< without a device: when its first sample was played */
	int64_t written;	/**< without a device: samples written since */
};

/** Get the time in microseconds. It only moves forward. */
int64_t media_now(void);

/** Open the output. It works without a device too, but then it is silent. */
void media_sound_open(struct media_sound *s, int rate);

/** Close the output at once. */
void media_sound_close(struct media_sound *s);

/** Forget all samples that were not heard yet. */
void media_sound_reset(struct media_sound *s);

/** Write samples without waiting. Returns how many were taken. */
int media_sound_write(struct media_sound *s, const int16_t *p, int count);

/** Get how many samples were written but not heard yet. */
int media_sound_waiting(struct media_sound *s);

#endif
