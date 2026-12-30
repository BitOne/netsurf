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
 * Pictures with exact colours, and what filters and blend modes do to them.
 */

#ifndef NETSURF_HTML_PICTURE_H
#define NETSURF_HTML_PICTURE_H

#include <stdint.h>

/** Pixel with parts from 0 to 1, multiplied by the opacity */
struct dot {
	float r, g, b, a;
};

/** The four parts of a pixel for calculations with all of them */
typedef float dot_vector __attribute__((vector_size(16)));

/** Get the parts of a pixel. */
static inline dot_vector dot_load(const struct dot *d)
{
	return (dot_vector) { d->r, d->g, d->b, d->a };
}

/** Pixels of a group */
struct picture {
	int w, h;
	struct dot *dot;
};

/** What a blur sees outside of a picture */
enum picture_edge {
	PICTURE_CLEAR,
	PICTURE_MIRROR,
	PICTURE_DUPLICATE,
	PICTURE_WRAP
};

/** Get the pixel for a colour with its opacity in the highest byte. */
struct dot picture_colour(uint32_t colour);

/** Blur a picture, with a deviation for each direction. */
void picture_blur(struct picture *p, float x, float y, enum picture_edge edge);

/**
 * Add a shadow of its own shape below a picture.
 *
 * \param p       picture
 * \param colour  colour of the shadow
 * \param dx,dy   distance of the shadow
 * \param x,y     deviations of the blur
 */
void picture_shadow(struct picture *p, struct dot colour, float dx, float dy,
		float x, float y);

/**
 * Use a filter function of CSS that has one number, but not blur.
 *
 * \param p     picture
 * \param name  text that starts with the name of the function
 * \param v     number, an angle is in radians
 */
void picture_function(struct picture *p, const char *name, float v);

/** Put a picture above another one of the same size, and keep it in the first. */
void picture_put_above(struct picture *top, const struct picture *below);

/** Blend two colours: b is below, s is above and gets the result. */
void picture_blend(const char *mode, const float b[3], float s[3]);

/** Find the matrix that turns the hues. */
void picture_hue_matrix(float angle, float m[9]);

#endif
