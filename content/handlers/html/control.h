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

#ifndef NETSURF_HTML_CONTROL_H
#define NETSURF_HTML_CONTROL_H

#include <stdbool.h>

struct box;
struct rect;
struct dom_node;
struct redraw_context;

/** Controls that are drawn as a picture. */
enum html_control {
	HTML_CONTROL_NONE,
	HTML_CONTROL_RANGE,
	HTML_CONTROL_RANGE_UP,	/**< slider that goes upwards */
	HTML_CONTROL_PROGRESS,
	HTML_CONTROL_METER
};

/** Find which picture an element needs. */
enum html_control html_control_of(struct dom_node *node);

/** Whether a control has the look of the browser. */
bool html_control_is_native(const struct box *box);

/** Tell if a box is a drop down list with the arrow of the browser. */
bool html_control_has_arrow(const struct box *box);

/**
 * Tell if the browser draws the background and the borders of a field, a list
 * or a button. It does not if the page sets one of them.
 */
bool html_control_has_frame(const struct box *box);

/**
 * Draw the background and the borders of a field, a list or a button.
 *
 * \param box    box of the control
 * \param area   its border box
 * \param scale  scale for redraw
 * \param ctx    current redraw context
 * \return false on error
 */
bool html_control_draw_frame(const struct box *box, const struct rect *area,
		float scale, const struct redraw_context *ctx);

/**
 * Draw the picture of a control.
 *
 * \param box   box of the control
 * \param area  its content on the screen
 * \param ctx   where to draw
 * \return true on success, false on failure
 */
bool html_control_draw(const struct box *box, const struct rect *area,
		const struct redraw_context *ctx);

/**
 * Move a slider to a place.
 *
 * \param box  box of the slider
 * \param x    distance from the left of its padding
 * \param y    distance from the top of its padding
 * \return true if its value changed
 */
bool html_control_slide(struct box *box, int x, int y);

#endif
