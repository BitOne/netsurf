/*
 * Copyright 2009 John-Mark Bell <jmb@netsurf-browser.org>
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

#ifndef NETSURF_CSS_DUMP_H_
#define NETSURF_CSS_DUMP_H_

#include <stdio.h>

#include <libcss/libcss.h>

/**
 * Dump a computed style \a style to the give file handle \a stream.
 *
 * \param stream  Stream to write to
 * \param unit_ctx  Length conversion context
 * \param style   Computed style to dump
 */
void nscss_dump_computed_style(FILE *stream, const css_computed_style *style,
		const css_unit_ctx *unit_ctx);

/**
 * Write the names of fonts as in a style sheet.
 *
 * \param stream  Stream to write to
 * \param kind    a value of enum css_font_family_e
 * \param names   the names up to a NULL, or NULL
 */
void nscss_dump_families(FILE *stream, uint8_t kind, lwc_string **names);

/**
 * Write the list of a drawing property, with its expressions written out.
 *
 * \param s       the list as libcss keeps it
 * \param length  length of the list
 */
void nscss_dump_list(FILE *stream, const char *s, size_t length);

#endif
