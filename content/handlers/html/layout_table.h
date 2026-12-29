/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Layout of tables.
 */

#ifndef NETSURF_HTML_LAYOUT_TABLE_H
#define NETSURF_HTML_LAYOUT_TABLE_H

struct box;
struct gui_layout_table;
struct html_content;

/**
 * Find the widths that the columns of a table want.
 *
 * \param table      box of type TABLE
 * \param font_func  font functions
 * \param content    content of the box
 * \post  table->min_width and table->max_width filled in,
 *        0 <= table->min_width <= table->max_width
 */
void layout_minmax_table(struct box *table,
		const struct gui_layout_table *font_func,
		const struct html_content *content);

#endif
