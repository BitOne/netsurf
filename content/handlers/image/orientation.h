/*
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
 * The way up of a photo, from the EXIF data that a camera writes.
 */

#ifndef NETSURF_IMAGE_ORIENTATION_H
#define NETSURF_IMAGE_ORIENTATION_H

#include <stddef.h>
#include <stdint.h>

struct bitmap;

/**
 * Find the orientation of a JPEG file.
 *
 * \param data  the file
 * \param size  size of the file
 * \return number from 1 (as stored) to 8, like in EXIF
 */
int orientation_of_jpeg(const uint8_t *data, size_t size);

/** Find the orientation of a PNG file, like orientation_of_jpeg(). */
int orientation_of_png(const uint8_t *data, size_t size);

/** Whether an orientation swaps the width and the height. */
static inline int orientation_swaps(int orientation)
{
	return orientation >= 5;
}

/**
 * Turn a bitmap the right way up.
 *
 * \param bitmap       the bitmap, it is destroyed if a new one is made
 * \param orientation  the orientation of the file
 * \return the turned bitmap, or the same one if nothing is to do or there is
 *         no memory for another
 */
struct bitmap *orientation_apply(struct bitmap *bitmap, int orientation);

#endif
