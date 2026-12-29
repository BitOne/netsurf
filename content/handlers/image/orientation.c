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

#include <stdbool.h>
#include <string.h>

#include "utils/errors.h"
#include "netsurf/bitmap.h"
#include "desktop/gui_internal.h"

#include "image/orientation.h"

/** Read a number of the EXIF data. */
static uint32_t read_number(const uint8_t *data, int bytes, bool big)
{
	uint32_t value = 0;
	int i;

	for (i = 0; i < bytes; i++)
		value = value << 8 | data[big ? i : bytes - 1 - i];
	return value;
}

/** Find the orientation in EXIF data, which has the form of a TIFF file. */
static int read_exif(const uint8_t *data, size_t size)
{
	uint32_t at, count, value;
	bool big;

	if (size < 14 || (memcmp(data, "MM\0*", 4) != 0 &&
			memcmp(data, "II*\0", 4) != 0))
		return 1;
	big = data[0] == 'M';
	at = read_number(data + 4, 4, big);
	if (at > size - 2)
		return 1;
	count = read_number(data + at, 2, big);
	for (at += 2; count > 0 && at <= size && size - at >= 12;
			count--, at += 12) {
		if (read_number(data + at, 2, big) != 0x112)
			continue;
		value = read_number(data + at + 8, 2, big);
		return value >= 1 && value <= 8 &&
				read_number(data + at + 2, 2, big) == 3 ?
				(int) value : 1;
	}
	return 1;
}

/* exported function documented in image/orientation.h */
int orientation_of_jpeg(const uint8_t *data, size_t size)
{
	size_t at = 2, length;

	while (at + 4 <= size && data[at] == 0xff && data[at + 1] != 0xda) {
		if (data[at + 1] == 0xff) {
			at++;
			continue;
		}
		length = read_number(data + at + 2, 2, true);
		if (length < 2 || length > size - at - 2)
			break;
		if (data[at + 1] == 0xe1 && length >= 8 && memcmp(data + at +
				4, "Exif\0", 6) == 0)
			return read_exif(data + at + 10, length - 8);
		at += 2 + length;
	}
	return 1;
}

/* exported function documented in image/orientation.h */
int orientation_of_png(const uint8_t *data, size_t size)
{
	size_t at = 8, length;

	while (at < size && size - at >= 12) {
		length = read_number(data + at, 4, true);
		if (length > size - at - 12 ||
				memcmp(data + at + 4, "IDAT", 4) == 0)
			break;
		if (memcmp(data + at + 4, "eXIf", 4) == 0)
			return read_exif(data + at + 8, length);
		at += 12 + length;
	}
	return 1;
}

/* exported function documented in image/orientation.h */
struct bitmap *orientation_apply(struct bitmap *bitmap, int orientation)
{
	const bool swaps = orientation_swaps(orientation);
	const bool turns_x = orientation == 2 || orientation == 3 ||
			orientation == 7 || orientation == 8;
	const bool turns_y = orientation == 3 || orientation == 4 ||
			orientation == 6 || orientation == 7;
	const uint32_t *from;
	struct bitmap *turned;
	uint32_t *to;
	size_t from_row, to_row;
	int width, height, x, y, u, v;
	bool opaque;

	if (bitmap == NULL || orientation <= 1)
		return bitmap;
	width = guit->bitmap->get_width(bitmap);
	height = guit->bitmap->get_height(bitmap);
	opaque = guit->bitmap->get_opaque(bitmap);
	turned = guit->bitmap->create(swaps ? height : width,
			swaps ? width : height,
			opaque ? BITMAP_OPAQUE : BITMAP_NONE);
	if (turned == NULL)
		return bitmap;
	from = (const uint32_t *) guit->bitmap->get_buffer(bitmap);
	to = (uint32_t *) guit->bitmap->get_buffer(turned);
	if (from == NULL || to == NULL) {
		guit->bitmap->destroy(turned);
		return bitmap;
	}
	from_row = guit->bitmap->get_rowstride(bitmap) / 4;
	to_row = guit->bitmap->get_rowstride(turned) / 4;
	for (y = 0; y < height; y++) {
		for (x = 0; x < width; x++) {
			u = turns_x ? width - 1 - x : x;
			v = turns_y ? height - 1 - y : y;
			to[swaps ? u * to_row + v : v * to_row + u] = from[x];
		}
		from += from_row;
	}
	guit->bitmap->set_opaque(turned, opaque);
	guit->bitmap->modified(turned);
	guit->bitmap->destroy(bitmap);
	return turned;
}
