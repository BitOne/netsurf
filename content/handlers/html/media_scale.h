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
 * Pictures of videos for the screen.
 */

#ifndef NETSURF_HTML_MEDIA_SCALE_H
#define NETSURF_HTML_MEDIA_SCALE_H

#include <stdbool.h>
#include <stdint.h>

/** Changes pictures with brightness and two colours to red, green and blue */
struct media_scaler;

/** A picture with a quarter of the samples for each colour */
struct media_planes {
	const uint8_t *p[3];
	int stride[3];
	int w, h;
	bool hd;	/**< the colours are those of high definition */
	bool full;	/**< black is 0 and white is 255 */
};

/**
 * Make a picture for the screen.
 *
 * \param[in,out] s    scaler, which is made when it is NULL
 * \param[in]     in   picture from a decoder
 * \param[out]    out  pixels with red in the first byte, at a multiple of 16
 * \param[in]     w    width of the new picture, its rows follow each other
 * \param[in]     h    height of the new picture
 * \return false if there is not enough memory
 */
bool media_scale(struct media_scaler **s, const struct media_planes *in,
		uint32_t *out, int w, int h);

/**
 * Find how many lines a video can have to be played on this computer without
 * using most of the processor. Measures it on the first call.
 */
int media_scale_lines(void);

/** Free a scaler or nothing. */
void media_scaler_destroy(struct media_scaler *s);

#endif
