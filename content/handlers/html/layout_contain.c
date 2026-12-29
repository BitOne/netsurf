/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Containment of boxes: contain and contain-intrinsic-size.
 */

#include <stdlib.h>
#include <string.h>

#include "utils/utils.h"
#include "netsurf/css.h"
#include "css/utils.h"

#include "html/box.h"
#include "html/layout_contain.h"
#include "html/layout_turn.h"

/** Get the kinds of containment of a box. */
static uint32_t kinds(const struct box *box)
{
	return box->style == NULL ? 0 : css_computed_containment(box->style);
}

/** Whether a box can hold its layout and paint. */
static bool can_hold(const struct box *box)
{
	switch (box->type) {
	case BOX_TABLE_ROW:
	case BOX_TABLE_ROW_GROUP:
	case BOX_TEXT:
	case BOX_INLINE_END:
	case BOX_BR:
		return false;
	case BOX_INLINE:
		return box->object != NULL ||
				(box->flags & (REPLACE_DIM | IFRAME)) != 0;
	default:
		return true;
	}
}

/* exported function documented in html/layout_contain.h */
bool layout_contain_layout(const struct box *box)
{
	return (kinds(box) & CSS_CONTAINS_LAYOUT) != 0 && can_hold(box);
}

/* exported function documented in html/layout_contain.h */
bool layout_contain_any(const struct box *box)
{
	return kinds(box) != 0;
}

/* exported function documented in html/layout_contain.h */
bool layout_contain_hides(const struct box *box)
{
	lwc_string *text = box->style == NULL ? NULL :
			css_computed_content_visibility(box->style);

	return text != NULL && lwc_string_data(text)[0] == 'h' &&
			can_hold(box);
}

/* exported function documented in html/layout_contain.h */
bool layout_contain_style(const css_computed_style *style)
{
	lwc_string *type = css_computed_container_type(style);

	return (css_computed_containment(style) & CSS_CONTAINS_STYLE) != 0 ||
			(type != NULL && strstr(lwc_string_data(type), "size")
			!= NULL);
}

/* exported function documented in html/layout_contain.h */
bool layout_contain_is_root(const struct box *box)
{
	return (kinds(box) & (CSS_CONTAINS_LAYOUT | CSS_CONTAINS_PAINT)) != 0
			&& can_hold(box);
}

/** Whether contain takes the content out of a side of a box. */
static bool has_side(const struct box *box, bool wide)
{
	if (box->type == BOX_TABLE || box->type == BOX_TABLE_CELL ||
			box->type == BOX_TABLE_ROW ||
			box->type == BOX_TABLE_ROW_GROUP)
		return false;
	return (kinds(box) & (CSS_CONTAINS_SIZE | (wide !=
			layout_is_across(box) ?
			CSS_CONTAINS_INLINE_SIZE : 0))) != 0;
}

/* exported function documented in html/layout_contain.h */
bool layout_contain_has_size(const struct box *box)
{
	return has_side(box, false);
}

/** Read a length in pixels. */
static int read_length(const css_unit_ctx *ctx, const struct box *box,
		const char *s)
{
	static const struct {
		const char *name;
		css_unit unit;
	} units[] = {
		{ "px", CSS_UNIT_PX }, { "em", CSS_UNIT_EM },
		{ "ex", CSS_UNIT_EX }, { "in", CSS_UNIT_IN },
		{ "cm", CSS_UNIT_CM }, { "mm", CSS_UNIT_MM },
		{ "pt", CSS_UNIT_PT }, { "pc", CSS_UNIT_PC },
		{ "ch", CSS_UNIT_CH }, { "rem", CSS_UNIT_REM },
		{ "lh", CSS_UNIT_LH }, { "vh", CSS_UNIT_VH },
		{ "vw", CSS_UNIT_VW }, { "vi", CSS_UNIT_VI },
		{ "vb", CSS_UNIT_VB }, { "vmin", CSS_UNIT_VMIN },
		{ "vmax", CSS_UNIT_VMAX }, { "q", CSS_UNIT_Q }
	};
	char *end;
	float value;
	size_t i;

	if (strncmp(s, "calc#", 5) == 0)
		return max(FIXTOINT(css_unit_len2device_px_of(box->style, ctx,
				strtol(s + 5, NULL, 10), CSS_UNIT_CALC, 0)),
				0);
	value = strtof(s, &end);
	for (i = 0; i < NOF_ELEMENTS(units); i++)
		if (strcmp(units[i].name, end) == 0)
			return value * FIXTOFLT(css_unit_len2device_px(
					box->style, ctx, INTTOFIX(64),
					units[i].unit)) / 64 + 0.5f;
	return 0;
}

/* exported function documented in html/layout_contain.h */
int layout_contain_size(const css_unit_ctx *unit, const struct box *box,
		bool wide, int size)
{
	lwc_string *text;
	const char *s;

	if (has_side(box, wide) == false)
		return size;
	text = wide ? css_computed_contain_intrinsic_width(box->style) :
			css_computed_contain_intrinsic_height(box->style);
	if (text == NULL)
		return 0;
	s = lwc_string_data(text);
	if (strncmp(s, "auto ", 5) == 0)
		s += 5;
	return strcmp(s, "none") == 0 ? 0 : read_length(unit, box, s);
}

/* exported function documented in html/layout_contain.h */
bool layout_contain_height(const struct box *box)
{
	return has_side(box, false);
}
