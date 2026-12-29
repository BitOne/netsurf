/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Pictures of form controls: arrows, check marks, sliders and bars.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dom/dom.h>
#include <dom/core/script.h>

#include "utils/corestrings.h"
#include "utils/errors.h"
#include "utils/utils.h"
#include "netsurf/content.h"
#include "netsurf/plotters.h"
#include "netsurf/plot_style.h"
#include "netsurf/css.h"
#include "css/utils.h"

#include "html/private.h"
#include "html/box.h"
#include "html/control.h"
#include "html/form_internal.h"
#include "html/states.h"

/** Colours, as blue, green, red */
#define ACCENT 0xdf6000
#define EDGE 0x9d8f8f
#define GROOVE 0xede9e9
#define THUMB 0x74676b
#define GOOD 0x60a600
#define FADED 0xc8c0c0
#define WHITE 0xffffff

/** Part of a radius for the points of a curve that is a quarter circle */
#define ROUND 0.5523f

/** Diameter of the button of a slider */
#define THUMB_SIZE 16

/** Limits and value of a control. */
struct amount {
	double min, max, value;
	bool known;
};

/** Draw a path with one colour. */
static bool draw_path(const struct redraw_context *ctx, const float *p,
		unsigned int n, colour c, float line)
{
	static const float still[6] = { 1, 0, 0, 1, 0, 0 };
	plot_style_t style = { 0 };

	if (line > 0) {
		style.stroke_type = PLOT_OP_TYPE_SOLID;
		style.stroke_colour = c;
		style.stroke_width = line * PLOT_STYLE_SCALE;
	} else {
		style.fill_type = PLOT_OP_TYPE_SOLID;
		style.fill_colour = c;
	}
	return ctx->plot->path(ctx, &style, p, n, still) == NSERROR_OK;
}

/** Draw a rectangle with round corners, as a line or filled. */
static bool draw_round(const struct redraw_context *ctx, float x, float y,
		float w, float h, float r, colour c, float line)
{
	float right = x + w, low = y + h, k;

	if (w <= 0 || h <= 0)
		return true;
	r = min(r, min(w, h) / 2);
	k = r * (1 - ROUND);
	{
		const float p[] = {
			PLOTTER_PATH_MOVE, x + r, y,
			PLOTTER_PATH_LINE, right - r, y,
			PLOTTER_PATH_BEZIER, right - k, y, right, y + k,
					right, y + r,
			PLOTTER_PATH_LINE, right, low - r,
			PLOTTER_PATH_BEZIER, right, low - k, right - k, low,
					right - r, low,
			PLOTTER_PATH_LINE, x + r, low,
			PLOTTER_PATH_BEZIER, x + k, low, x, low - k,
					x, low - r,
			PLOTTER_PATH_LINE, x, y + r,
			PLOTTER_PATH_BEZIER, x, y + k, x + k, y, x + r, y,
			PLOTTER_PATH_CLOSE
		};

		return draw_path(ctx, p, sizeof(p) / sizeof(*p), c, line);
	}
}

/** Read a number from an attribute. */
static bool read_number(dom_node *node, const char *name, double *out)
{
	dom_string *key = NULL, *s = NULL;
	char *end;
	bool found = false;
	double v;

	if (dom_string_create((const uint8_t *) name, strlen(name), &key) !=
			DOM_NO_ERR)
		return false;
	if (dom_element_get_attribute(node, key, &s) == DOM_NO_ERR &&
			s != NULL) {
		v = strtod(dom_string_data(s), &end);
		found = end != dom_string_data(s) && isfinite(v);
		if (found)
			*out = v;
		dom_string_unref(s);
	}
	dom_string_unref(key);
	return found;
}

/** Whether a control is a slider. */
static bool is_slider(const struct box *box)
{
	return box->control == HTML_CONTROL_RANGE ||
			box->control == HTML_CONTROL_RANGE_UP;
}

/** Find the limits and the value of a control. */
static struct amount find_amount(const struct box *box)
{
	bool slides = is_slider(box);
	struct amount a = { 0, slides ? 100 : 1, 0, false };
	dom_string *s = NULL;
	char *end;

	if (box->control != HTML_CONTROL_PROGRESS)
		read_number(box->node, "min", &a.min);
	read_number(box->node, "max", &a.max);
	if (a.max < a.min || (a.max <= 0 && slides == false && a.min == 0))
		a.max = a.min + (slides ? 0 : 1);
	if (slides) {
		a.value = (a.min + a.max) / 2;
		if (dom_html_input_element_get_value((dom_html_input_element *)
				box->node, &s) == DOM_NO_ERR && s != NULL) {
			double v = strtod(dom_string_data(s), &end);

			a.known = end != dom_string_data(s) && isfinite(v);
			if (a.known)
				a.value = v;
			dom_string_unref(s);
		}
	} else {
		a.known = read_number(box->node, "value", &a.value);
	}
	a.value = max(a.min, min(a.max, a.value));
	return a;
}

/** Get how far a value is between its limits, from 0 to 1. */
static float part_of(const struct amount *a)
{
	return a->max > a->min ? (a->value - a->min) / (a->max - a->min) : 0;
}

/** Whether a control goes from right to left. */
static bool is_rtl(const struct box *box)
{
	return css_computed_direction(box->style) == CSS_DIRECTION_RTL;
}

/** Draw a bar that is filled up to a part of its width. */
static bool draw_bar(const struct box *box, const struct rect *area,
		int height, float part, colour full, bool edge,
		const struct redraw_context *ctx)
{
	float w = area->x1 - area->x0, h = min(height, area->y1 - area->y0);
	float y = area->y0 + (area->y1 - area->y0 - h) / 2;
	float used = w * part;

	return draw_round(ctx, area->x0, y, w, h, h / 2, GROOVE, 0) &&
			draw_round(ctx, is_rtl(box) ? area->x1 - used :
			area->x0, y, used, h, h / 2, full, 0) &&
			(edge == false || draw_round(ctx, area->x0 + .5f,
			y + .5f, w - 1, h - 1, h / 2, EDGE, 1));
}

/** Draw a slider. */
static bool draw_range(const struct box *box, const struct rect *area,
		const struct redraw_context *ctx)
{
	struct amount a = find_amount(box);
	float w = area->x1 - area->x0, h = area->y1 - area->y0;
	float size = min(THUMB_SIZE, w), part = part_of(&a);
	float x = area->x0 + (w - size) * (is_rtl(box) ? 1 - part : part);
	float y = (area->y0 + area->y1 - size) / 2.f, line;
	bool off = html_node_is_disabled(box->node);
	bool up = box->control == HTML_CONTROL_RANGE_UP;

	if (up) {
		x = (area->x0 + area->x1 - size) / 2.f;
		y = area->y0 + (h - size) * (1 - part);
		line = min(6, w);
		if (html_control_is_native(box) && (draw_round(ctx, area->x0 +
				(w - line) / 2, area->y0, line, h, 3, GROOVE,
				0) == false || draw_round(ctx, area->x0 +
				(w - line) / 2, y, line, area->y1 - y, 3,
				off ? FADED : ACCENT, 0) == false))
			return false;
	} else if (html_control_is_native(box) && draw_bar(box, area, 6, part,
			off ? FADED : ACCENT, true, ctx) == false)
		return false;
	return draw_round(ctx, x, y, size, size, size / 2, WHITE, 0) &&
			draw_round(ctx, x + 1, y + 1, size - 2, size - 2,
			size / 2, off ? FADED : THUMB, 0);
}

/** Draw the arrow of a list of choices. */
static bool draw_arrow(const struct box *box, const struct rect *area,
		const struct redraw_context *ctx)
{
	css_color c = 0;
	float x = is_rtl(box) ? area->x0 + 7 : area->x1 - 7;
	float y = (area->y0 + area->y1) / 2.f;
	const float p[] = {
		PLOTTER_PATH_MOVE, x - 4, y - 2,
		PLOTTER_PATH_LINE, x, y + 2,
		PLOTTER_PATH_LINE, x + 4, y - 2
	};

	css_computed_color(box->style, &c);
	return draw_path(ctx, p, sizeof(p) / sizeof(*p), nscss_color_to_ns(c),
			1.5f);
}

/** Draw a check box or a radio button. */
static bool draw_check(const struct box *box, const struct rect *area,
		const struct redraw_context *ctx)
{
	bool radio = box->gadget->type == GADGET_RADIO;
	bool on = box->gadget->selected;
	bool off = html_node_is_disabled(box->node);
	float size = min(area->x1 - area->x0, area->y1 - area->y0);
	float x = (area->x0 + area->x1 - size) / 2.f;
	float y = (area->y0 + area->y1 - size) / 2.f;
	float r = radio ? size / 2 : 2, k = size / 13;
	colour c = off ? FADED : on ? ACCENT : EDGE;
	const float mark[] = {
		PLOTTER_PATH_MOVE, x + 3 * k, y + 6.8f * k,
		PLOTTER_PATH_LINE, x + 5.4f * k, y + 9.2f * k,
		PLOTTER_PATH_LINE, x + 10 * k, y + 4 * k
	};

	if (draw_round(ctx, x, y, size, size, r, on && radio == false ? c :
			WHITE, 0) == false || draw_round(ctx, x + .5f,
			y + .5f, size - 1, size - 1, r, c, on ? 1.5f : 1) ==
			false)
		return false;
	if (on == false)
		return true;
	if (radio)
		return draw_round(ctx, x + 3 * k, y + 3 * k, size - 6 * k,
				size - 6 * k, r, c, 0);
	return draw_path(ctx, mark, sizeof(mark) / sizeof(*mark), WHITE,
			1.8f * k);
}

/* exported function documented in html/control.h */
enum html_control html_control_of(dom_node *node)
{
	const char *name = dom_string_data(dom_script_name(node));
	dom_string *type = NULL;
	bool range = false, up = false;

	if (strcasecmp(name, "progress") == 0)
		return HTML_CONTROL_PROGRESS;
	if (strcasecmp(name, "meter") == 0)
		return HTML_CONTROL_METER;
	if (strcasecmp(name, "input") != 0)
		return HTML_CONTROL_NONE;
	if (dom_element_get_attribute(node, corestring_dom_type, &type) ==
			DOM_NO_ERR && type != NULL) {
		range = strcasecmp(dom_string_data(type), "range") == 0;
		dom_string_unref(type);
	}
	if (range && dom_element_get_attribute(node, corestring_dom_orient,
			&type) == DOM_NO_ERR && type != NULL) {
		up = strcasecmp(dom_string_data(type), "vertical") == 0;
		dom_string_unref(type);
	}
	return up ? HTML_CONTROL_RANGE_UP : range ? HTML_CONTROL_RANGE :
			HTML_CONTROL_NONE;
}

/* exported function documented in html/control.h */
bool html_control_is_native(const struct box *box)
{
	lwc_string *look = box->style != NULL ?
			css_computed_appearance(box->style) : NULL;

	if (look == NULL || strcasecmp(lwc_string_data(look), "none") == 0)
		return false;
	return strcmp(lwc_string_data(look), "plain") != 0 ||
			(box->control != HTML_CONTROL_METER &&
			box->control != HTML_CONTROL_PROGRESS);
}

/* exported function documented in html/control.h */
bool html_control_has_frame(const struct box *box)
{
	lwc_string *look;

	if (box->gadget == NULL || box->style == NULL ||
			box->control != HTML_CONTROL_NONE ||
			box->type == BOX_TEXT)
		return false;
	switch (box->gadget->type) {
	case GADGET_TEXTBOX:
	case GADGET_PASSWORD:
	case GADGET_TEXTAREA:
	case GADGET_SELECT:
	case GADGET_FILE:
	case GADGET_SUBMIT:
	case GADGET_RESET:
	case GADGET_BUTTON:
		break;
	default:
		return false;
	}
	look = css_computed_appearance(box->style);
	return look != NULL && strcasecmp(lwc_string_data(look), "none") !=
			0 && strcmp(lwc_string_data(look), "plain") != 0 &&
			(box->gadget->type != GADGET_SELECT ||
			box->gadget->data.select.multiple ||
			strcasecmp(lwc_string_data(look), "menulist-button") !=
			0);
}

/* exported function documented in html/control.h */
bool html_control_draw_frame(const struct box *box, const struct rect *area,
		float scale, const struct redraw_context *ctx)
{
	css_color back = 0;
	float w = area->x1 - area->x0, h = area->y1 - area->y0;

	if (ctx->plot->path == NULL)
		return true;
	css_computed_background_color(box->style, &back);
	return draw_round(ctx, area->x0, area->y0, w, h, 4 * scale,
			nscss_color_to_ns(back), 0) &&
			draw_round(ctx, area->x0 + scale / 2,
			area->y0 + scale / 2, w - scale, h - scale,
			3.5f * scale, html_node_is_disabled(box->node) ?
			FADED : EDGE, scale);
}

/* exported function documented in html/control.h */
bool html_control_has_arrow(const struct box *box)
{
	return box->gadget != NULL && box->gadget->type == GADGET_SELECT &&
			box->gadget->data.select.multiple == false &&
			html_control_is_native(box);
}

/* exported function documented in html/control.h */
bool html_control_draw(const struct box *box, const struct rect *area,
		const struct redraw_context *ctx)
{
	bool native = html_control_is_native(box);
	struct amount a;

	if (area->x1 <= area->x0 || area->y1 <= area->y0 ||
			ctx->plot->path == NULL)
		return true;
	if (is_slider(box))
		return draw_range(box, area, ctx);
	if (box->control != HTML_CONTROL_NONE) {
		a = find_amount(box);
		return draw_bar(box, area, native ? box->control ==
				HTML_CONTROL_METER ? 12 : 6 : INT_MAX,
				part_of(&a), box->control ==
				HTML_CONTROL_METER ? GOOD : ACCENT, native,
				ctx);
	}
	if (native == false || box->gadget == NULL)
		return true;
	if (box->gadget->type == GADGET_SELECT)
		return html_control_has_arrow(box) == false ||
				draw_arrow(box, area, ctx);
	return draw_check(box, area, ctx);
}

/* exported function documented in html/control.h */
bool html_control_slide(struct box *box, int x, int y)
{
	struct amount a = find_amount(box);
	double part, step = 1, old = a.value;
	bool up = box->control == HTML_CONTROL_RANGE_UP;
	int room = (up ? box->height : box->width) - THUMB_SIZE;
	dom_string *s = NULL;
	char text[40];

	if (room <= 0 || html_node_is_disabled(box->node))
		return false;
	part = (double) ((up ? y - box->padding[TOP] : x -
			box->padding[LEFT]) - THUMB_SIZE / 2) / room;
	part = max(0, min(1, part));
	if (up || is_rtl(box))
		part = 1 - part;
	a.value = a.min + part * (a.max - a.min);
	read_number(box->node, "step", &step);
	if (step > 0)
		a.value = a.min + floor((a.value - a.min) / step + .5) * step;
	if (a.value > a.max)
		a.value -= step;
	if (a.known && a.value == old)
		return false;
	snprintf(text, sizeof(text), "%.10g", a.value);
	if (dom_string_create((const uint8_t *) text, strlen(text), &s) !=
			DOM_NO_ERR)
		return false;
	dom_html_input_element_set_value((dom_html_input_element *) box->node,
			s);
	dom_string_unref(s);
	form_gadget_sync_with_dom(box->gadget);
	return true;
}
