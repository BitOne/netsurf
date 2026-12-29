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
 * Drawing of smooth paths on a libnsfb surface.
 */

#ifndef NETSURF_FB_PATH_H
#define NETSURF_FB_PATH_H

#include "netsurf/plot_style.h"
#include "netsurf/bitmap.h"

struct nsfb_s;

/**
 * Draw a path inside the clipping area of a surface.
 *
 * \param nsfb       surface
 * \param style      fill and stroke
 * \param p          commands of enum path_command and their coordinates
 * \param n          number of elements in p
 * \param transform  matrix for the coordinates
 * \return false if memory is exhausted
 */
bool fb_path_draw(struct nsfb_s *nsfb, const plot_style_t *style,
		const float *p, unsigned int n, const float transform[6]);

/** Find the pixels of a path, see struct gui_bitmap_table. */
bool fb_path_rows(const plot_style_t *style, const float *p, unsigned int n,
		const float transform[6], const struct rect *area,
		bitmap_row row, void *pw);

#endif
