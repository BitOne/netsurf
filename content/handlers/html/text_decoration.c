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
 * Lines and marks drawn with a text (implementation).
 */

#include <math.h>
#include <utf8proc.h>
#include <stdlib.h>
#include <string.h>
#include <dom/dom.h>

#include "utils/utf8.h"
#include "utils/utils.h"
#include "utils/linebreak.h"
#include "netsurf/content.h"
#include "netsurf/layout.h"
#include "netsurf/plotters.h"
#include "netsurf/css.h"
#include "css/utils.h"
#include "css/value.h"

#include "html/private.h"
#include "html/box.h"
#include "html/font.h"
#include "html/layout_align.h"
#include "html/layout_internal.h"
#include "html/redraw_turn.h"
#include "html/text_decoration.h"

/** Shapes of a line */
enum line_shape { LINE_SOLID, LINE_DOUBLE, LINE_DOTTED, LINE_DASHED,
		LINE_WAVY };

/** The lines of an element. */
struct decoration {
	const html_content *html;
	const struct redraw_context *ctx;
	const struct rect *clip;
	float scale;
	uint8_t lines;		/**< bits of text-decoration-line */
	enum line_shape shape;
	css_color colour;
	int thickness;
	int offset;		/**< distance of the underline from its place */
	bool has_offset;
	int inset[2];		/**< what the lines leave out at their ends */
	const css_computed_style *style; /**< style of the element */
	const struct box *first; /**< first text with lines */
	const struct box *last;	/**< last text with lines */
	const struct box *start; /**< start of an inline element, or NULL */
	const struct box *end;	/**< end of an inline element, or NULL */
	bool under;		/**< the underline is below all letters */
	bool from_font;		/**< the font has a place for the underline */
	bool skips;		/**< lines have gaps where letters cross them */
	bool skips_all;		/**< also where ideographs cross them */
};

/** Whether a text has a left and a right side, not one above and below. */
static bool has_sides(const struct box *text)
{
	uint8_t mode = css_computed_writing_mode(text->style);

	return mode == CSS_WRITING_MODE_VERTICAL_RL ||
			mode == CSS_WRITING_MODE_VERTICAL_LR;
}

/** Whether a property that is kept as text has a word. */
static bool has_word(lwc_string *value, const char *word)
{
	return value != NULL && strstr(lwc_string_data(value), word) != NULL;
}

/** Get a distance in a text value. */
static bool read_distance(lwc_string *value, const css_computed_style *style,
		const css_unit_ctx *ctx, int em, int *out)
{
	struct css_amount amount;
	const char *s;

	if (value == NULL)
		return false;
	s = lwc_string_data(value);
	if (css_amount_read(&s, style, ctx, em, &amount) == false)
		return false;
	*out = lround(amount.value);
	return true;
}

/** Get the size of the letters of a style. */
static int letter_size(const css_computed_style *style,
		const css_unit_ctx *ctx)
{
	return FIXTOINT(css_unit_len2device_px(style, ctx, INTTOFIX(1),
			CSS_UNIT_EM));
}

/** Get a colour that is kept as text. */
static css_color text_colour(lwc_string *value,
		const css_computed_style *style)
{
	css_color colour = 0;

	if (value != NULL && lwc_string_data(value)[0] == '#')
		return strtoul(lwc_string_data(value) + 1, NULL, 16);
	css_computed_color(style, &colour);
	return colour;
}

/** Draw a rectangle of a line. The places are not scaled. */
static bool draw_part(const struct decoration *d, css_color colour, float x0,
		float y0, float x1, float y1)
{
	plot_style_t style = {
		.stroke_type = PLOT_OP_TYPE_NONE,
		.fill_type = PLOT_OP_TYPE_SOLID,
		.fill_colour = nscss_color_to_ns(colour)
	};
	struct rect r = { .x0 = x0 * d->scale, .y0 = y0 * d->scale,
			.x1 = x1 * d->scale, .y1 = y1 * d->scale };

	if (r.y1 <= r.y0)
		r.y1 = r.y0 + 1;
	if (r.x1 <= r.x0 || r.x1 <= d->clip->x0 || r.x0 >= d->clip->x1 ||
			r.y1 <= d->clip->y0 || r.y0 >= d->clip->y1)
		return true;
	return d->ctx->plot->rectangle(d->ctx, &style, &r) == NSERROR_OK;
}

/** Draw a line in its shape. */
static bool draw_shape(const struct decoration *d, css_color colour, int x0,
		int x1, int y, bool up)
{
	int t = d->thickness, x, step, left = d->clip->x0 / d->scale - 1;
	int right = d->clip->x1 / d->scale + 1;
	bool ok = true;
	float wave;

	switch (d->shape) {
	case LINE_DOUBLE:
		return draw_part(d, colour, x0, y, x1, y + t) && draw_part(d,
				colour, x0, up ? y - t - 1 : y + t + 1, x1,
				up ? y - 1 : y + t + t + 1);
	case LINE_DOTTED:
	case LINE_DASHED:
		step = d->shape == LINE_DOTTED ? 2 * t : 4 * t;
		x = x0 + max(left - x0, 0) / step * step;
		for (; x < x1 && x < right && ok; x += step)
			ok = draw_part(d, colour, x, y, min(x1, x + step -
					(d->shape == LINE_DOTTED ? t :
					3 * t / 2)), y + t);
		return ok;
	case LINE_WAVY:
		step = 4 * t + 2;
		for (x = max(x0, left); x < x1 && x < right && ok; x++) {
			wave = sinf((x - x0) * 2 * (float) M_PI / step) *
					(t + 0.5f) + (up ? -t : t);
			ok = draw_part(d, colour, x, y + lroundf(wave), x + 1,
					y + lroundf(wave) + t);
		}
		return ok;
	default:
		return draw_part(d, colour, x0, y, x1, y + t);
	}
}

/** Draw a line and its shadows. */
static bool draw_line(const struct decoration *d, const struct box *text,
		int x0, int x1, int y, bool up)
{
	int count = 0, x, down, blur;
	css_color colour;

	while (html_get_text_shadow(d->html, text->style, count, &x, &down,
			&blur, &colour))
		count++;
	while (count-- > 0) {
		html_get_text_shadow(d->html, text->style, count, &x, &down,
				&blur, &colour);
		if (blur < MAX_BLUR && colour >> 24 != 0 && draw_shape(d,
				colour, x0 + x, x1 + x, y + down, up) == false)
			return false;
	}
	return d->colour >> 24 == 0 || draw_shape(d, d->colour, x0, x1, y, up);
}

/**
 * Tell if the space after a text comes after the end of an element.
 *
 * \param c    the text
 * \param end  end of the element, or NULL for a block
 */
static bool space_is_outside(const struct box *c, const struct box *end)
{
	const struct box *b = c->next;

	if (end == NULL || c->space_style == NULL)
		return false;
	while (b != NULL && b != end && b->type == BOX_INLINE_END)
		b = b->next;
	return b == end;
}

/**
 * Find the text that gives a line of text its place.
 *
 * This is one of the element itself if there is one on the line, so that
 * letters that are higher or smaller do not move the line.
 */
static const struct box *place_text(const struct decoration *d,
		const struct box *c)
{
	const struct box *b;

	if (c->style == d->style)
		return c;
	for (b = c; b != NULL && b != d->start; b = b->prev) {
		if (b->type == BOX_TEXT && b->style == d->style)
			return b;
		if (b->flags & NEW_LINE)
			break;
	}
	for (b = c->next; b != NULL && b != d->end &&
			(b->flags & NEW_LINE) == 0; b = b->next)
		if (b->type == BOX_TEXT && b->style == d->style)
			return b;
	return c;
}

/** Tell if a text has ideographs, or other signs without a baseline. */
static bool has_ideographs(const struct box *text)
{
	size_t i;

	for (i = 0; i < text->length; i++)
		if ((uint8_t) text->text[i] >= 0xe3 &&
				(uint8_t) text->text[i] <= 0xed)
			return true;
	return false;
}

/**
 * Draw a line with gaps around the letters that cross it.
 *
 * \param d     the decoration
 * \param text  the text
 * \param left  start of the text
 * \param x0    start of the line
 * \param x1    end of the line
 * \param y     top of the line
 * \param base  baseline of the text
 * \param up    whether the line grows to the top
 */
static bool draw_with_gaps(const struct decoration *d, const struct box *text,
		int left, int x0, int x1, int y, int base, bool up)
{
	const int t = d->thickness, pad = min(max(t, 1), 13);
	const int width = x1 - x0 + 2 * pad;
	plot_font_style_t fstyle;
	uint8_t *ink;
	int i, start = 0, last = -1;
	bool ok = true;

	if (d->skips == false || text->mode != 0 || d->html->font_func->ink == NULL ||
			width > 20000 || (d->skips_all == false &&
			has_ideographs(text)) ||
			(ink = calloc(width, 1)) == NULL)
		return draw_line(d, text, x0, x1, y, up);
	font_plot_style_from_box(&d->html->unit_len_ctx, text, &fstyle);
	i = left - x0 + pad;
	if (i >= 0)
		d->html->font_func->ink(&fstyle, text->text, text->length,
				y - base, y - base + (d->shape == LINE_DOUBLE ?
				2 * t + 1 : t), ink + i, width - i);
	for (i = 0; i < width && ok; i++) {
		if (ink[i] == 0)
			continue;
		if (i - 2 * pad > start)
			ok = draw_line(d, text, x0 + start, x0 + i - 2 * pad,
					y, up);
		last = i;
		start = max(start, last + 1);
	}
	free(ink);
	return ok && (x0 + start >= x1 || draw_line(d, text, x0 + start, x1,
			y, up));
}

/** Draw the lines of a piece of text. */
static bool draw_text_lines(const struct decoration *d, const struct box *c,
		int x, int y)
{
	struct html_line_place at, other;
	const css_unit_ctx *ctx = &d->html->unit_len_ctx;
	int base, ascent, descent, line, left, own, x0, x1;
	int t = d->thickness, place;
	bool under = d->under, right = false;
	lwc_string *side;
	const struct box *from;
	plot_font_style_t fstyle;
	struct decoration turned;
	struct html_turned plot;
	bool ok = true;

	if (c->mode != 0) {
		html_turn_plotters(&plot, c->mode, d->clip, d->ctx);
		turned = *d;
		turned.ctx = &plot.ctx;
		turned.clip = &plot.clip;
		d = &turned;
	}
	html_turn_place(c->mode, x + c->x, y + c->y, c->width, c->height, &at);
	x0 = at.x;
	x1 = x0 + at.width;
	left = x0;
	own = at.y + layout_baseline(ctx, c->style, at.height);
	if (c->next != NULL && (c->next->flags & NEW_LINE) == 0 &&
			c->next->type != BOX_BR && c->space > 0 &&
			space_is_outside(c, d->end) == false)
		*(c->space_left ? &x0 : &x1) += c->space_left ? -c->space :
				c->space;
	if (c == d->first)
		x0 += d->inset[0];
	if (c == d->last)
		x1 -= d->inset[1];
	if (x1 <= x0)
		return true;
	from = place_text(d, c);
	font_plot_style_from_css(ctx, from->style, &fstyle);
	if (d->html->font_func->metrics == NULL ||
			d->html->font_func->metrics(&fstyle, &ascent, &descent,
			&line) != NSERROR_OK) {
		ascent = letter_size(from->style, ctx);
		descent = ascent / 5;
	}
	html_turn_place(c->mode, x + from->x, y + from->y, from->width,
			from->height, &other);
	base = other.y + layout_baseline(ctx, from->style, other.height);
	if (has_sides(c)) {
		side = css_computed_text_underline_position(d->style);
		under = true;
		right = has_word(side, "right") || (has_word(side, "left") ==
				false && (c->language == TEXT_JAPANESE ||
				c->language == TEXT_KOREAN));
	}
	if (right && d->lines & CSS_TEXT_DECORATION_UNDERLINE)
		ok = draw_line(d, c, x0, x1, base - ascent - d->offset - t,
				true);
	else if (d->lines & CSS_TEXT_DECORATION_UNDERLINE) {
		place = under ? base + descent + d->offset :
				d->has_offset || d->from_font ?
				base + d->offset :
				base + max(1, (t + 1) / 2);
		ok = draw_with_gaps(d, c, left, x0, x1, place, own, false);
	}
	if (ok && d->lines & CSS_TEXT_DECORATION_OVERLINE)
		ok = draw_with_gaps(d, c, left, x0, x1, right ? base +
				descent : base - ascent - t + 1, own,
				right == false);
	if (ok && d->lines & CSS_TEXT_DECORATION_LINE_THROUGH)
		ok = draw_line(d, c, x0, x1, base - ascent / 3 - t / 2, false);
	return ok;
}

/** Draw the lines of all texts in a block. */
static bool draw_block(const struct decoration *d, const struct box *box,
		int x, int y)
{
	const struct box *c;

	for (c = box->children; c != NULL; c = c->next) {
		if (c->ruby == RUBY_NOTE)
			continue;
		switch (c->type) {
		case BOX_TEXT:
			if (c->length > 0 && draw_text_lines(d, c, x, y) ==
					false)
				return false;
			break;
		case BOX_BLOCK:
		case BOX_FLEX:
		case BOX_TABLE:
		case BOX_TABLE_ROW_GROUP:
		case BOX_TABLE_ROW:
		case BOX_TABLE_CELL:
		case BOX_INLINE_CONTAINER:
			if ((c->style == NULL || lh__box_is_absolute(c) ==
					false) && draw_block(d, c, x + c->x, y + c->y) == false)
				return false;
			break;
		case BOX_INLINE_BLOCK:
			if (c->ruby == RUBY_PAIR && draw_block(d, c, x + c->x,
					y + c->y) == false)
				return false;
			break;
		default:
			break;
		}
	}
	return true;
}

/**
 * Read text-decoration-inset of an inline element.
 *
 * \param d    updated with the insets and the texts that have them
 * \param box  start of the element
 */
static void read_inset(struct decoration *d, const struct box *box)
{
	lwc_string *value = css_computed_text_decoration_inset(box->style);
	const css_unit_ctx *ctx = &d->html->unit_len_ctx;
	struct css_amount amount;
	const struct box *c;
	const char *s;
	int em, width = 0;

	if (value == NULL)
		return;
	for (c = box->next; c != NULL && c != box->inline_end; c = c->next) {
		if (c->type != BOX_TEXT || c->length == 0)
			continue;
		if (d->first == NULL)
			d->first = c;
		d->last = c;
		width += c->width;
		if (space_is_outside(c, box->inline_end) == false)
			width += max(c->space, 0);
	}
	s = lwc_string_data(value);
	if (strcmp(s, "auto") == 0) {
		em = letter_size(box->style, ctx);
		d->inset[0] = d->inset[1] = max(em / 16, 1);
	} else if (css_amount_read(&s, box->style, ctx, width, &amount)) {
		d->inset[0] = d->inset[1] = lround(amount.value);
		if (css_amount_read(&s, box->style, ctx, width, &amount))
			d->inset[1] = lround(amount.value);
	}
}

/** Get a measure of the font of a style, in parts of its size. */
static float font_part(const html_content *html,
		const css_computed_style *style, uint8_t measure)
{
	plot_font_style_t fstyle;

	if (html->font_func->measure == NULL)
		return 0;
	font_plot_style_from_css(&html->unit_len_ctx, style, &fstyle);
	return html->font_func->measure(&fstyle, measure);
}

/** Read how the lines of an element look. */
static void read_decoration(struct decoration *d,
		const css_computed_style *style)
{
	static const char *const names[] = { "solid", "double", "dotted",
		"dashed", "wavy" };
	const css_unit_ctx *ctx = &d->html->unit_len_ctx;
	int em = letter_size(style, ctx);
	struct css_amount amount;
	lwc_string *value;
	const char *s;
	float size;
	size_t i;

	d->colour = text_colour(css_computed_text_decoration_color(style),
			style);
	value = css_computed_text_decoration_style(style);
	for (i = 0; value != NULL && i < NOF_ELEMENTS(names); i++)
		if (strcmp(lwc_string_data(value), names[i]) == 0)
			d->shape = i;
	value = css_computed_text_decoration_thickness(style);
	if (read_distance(value, style, ctx, em, &d->thickness) == false)
		d->thickness = (em + 10) / 20;
	if (value != NULL && strcmp(lwc_string_data(value), "from-font") == 0 &&
			(size = font_part(d->html, style,
			PLOT_FONT_MEASURE_UNDERLINE_SIZE)) > 0)
		d->thickness = lroundf(size * em);
	d->thickness = max(d->thickness, 1);
	d->has_offset = read_distance(css_computed_text_underline_offset(style),
			style, ctx, em, &d->offset);
	value = css_computed_text_underline_position(style);
	d->under = has_word(value, "under");
	if (value != NULL && strstr(lwc_string_data(value), "from-font") !=
			NULL && (size = font_part(d->html, style,
			PLOT_FONT_MEASURE_UNDERLINE_PLACE)) != 0) {
		size -= font_part(d->html, style,
				PLOT_FONT_MEASURE_UNDERLINE_SIZE) / 2;
		d->from_font = true;
		value = css_computed_text_underline_offset(style);
		s = value == NULL ? NULL : lwc_string_data(value);
		d->offset = lroundf(size * em + (value != NULL &&
				css_amount_read(&s, style, ctx, em, &amount) ?
				amount.value : 0));
	}
	value = css_computed_text_decoration_skip_ink(style);
	d->skips = value == NULL || strcmp(lwc_string_data(value), "none") != 0;
	d->skips_all = value != NULL && strcmp(lwc_string_data(value), "all") ==
			0;
}

/* exported function documented in html/text_decoration.h */
bool html_draw_decoration(const html_content *html, struct box *box,
		int x_parent, int y_parent, const struct rect *clip,
		float scale, bool over, const struct redraw_context *ctx)
{
	struct decoration d = { .html = html, .ctx = ctx, .clip = clip,
			.scale = scale, .style = box->style };
	const struct box *c;

	d.lines = css_computed_text_decoration(box->style) & (over ?
			CSS_TEXT_DECORATION_LINE_THROUGH :
			CSS_TEXT_DECORATION_UNDERLINE |
			CSS_TEXT_DECORATION_OVERLINE);
	if (d.lines == 0)
		return true;
	read_decoration(&d, box->style);
	if (box->type != BOX_INLINE)
		return draw_block(&d, box, x_parent + box->x, y_parent +
				box->y);
	if (box->inline_end == NULL)
		return true;
	d.start = box;
	d.end = box->inline_end;
	read_inset(&d, box);
	for (c = box->next; c != NULL && c != box->inline_end; c = c->next)
		if (c->type == BOX_TEXT && c->length > 0 && draw_text_lines(&d,
				c, x_parent, y_parent) == false)
			return false;
		else if (c->ruby == RUBY_PAIR && draw_block(&d, c, x_parent +
				c->x, y_parent + c->y) == false)
			return false;
	return true;
}

/* exported function documented in html/text_decoration.h */
bool html_get_text_shadow(const html_content *html,
		const css_computed_style *style, int index, int *x, int *y,
		int *blur, css_color *colour)
{
	lwc_string *value = css_computed_text_shadow(style);
	struct css_amount amount[3];
	const char *s;
	char *end;
	int i;

	if (value == NULL)
		return false;
	for (s = lwc_string_data(value); index > 0 && s != NULL; index--) {
		s = strchr(s, ',');
		if (s != NULL)
			s += 2;
	}
	if (s == NULL || strcmp(s, "none") == 0)
		return false;
	if (*s == '#') {
		*colour = strtoul(s + 1, &end, 16);
		s = end;
	} else {
		css_computed_color(style, colour);
		s += strlen("currentcolor");
	}
	while (*s == ' ')
		s++;
	for (i = 0; i < 3; i++)
		if (css_amount_read(&s, style, &html->unit_len_ctx, 0,
				&amount[i]) == false)
			return false;
	*x = lround(amount[0].value);
	*y = lround(amount[1].value);
	*blur = lround(max(amount[2].value, 0));
	return true;
}

/** Get the mark that text-emphasis-style names. */
static const char *emphasis_mark(lwc_string *value, size_t *length)
{
	static const struct {
		const char *name;
		const char *filled;
		const char *open;
	} marks[] = {
		{ "double-circle", "\xe2\x97\x89", "\xe2\x97\x8e" },
		{ "circle", "\xe2\x97\x8f", "\xe2\x97\x8b" },
		{ "dot", "\xe2\x80\xa2", "\xe2\x97\xa6" },
		{ "triangle", "\xe2\x96\xb2", "\xe2\x96\xb3" },
		{ "sesame", "\xef\xb9\x85", "\xef\xb9\x86" }
	};
	const char *s = lwc_string_data(value);
	bool open = strncmp(s, "open", 4) == 0;
	size_t i;

	if (s[0] == '"') {
		*length = lwc_string_length(value) > 2 ? linebreak_cluster(
				s + 1, lwc_string_length(value) - 2, 0) : 0;
		return s + 1;
	}
	for (i = 0; i < NOF_ELEMENTS(marks); i++) {
		if (strstr(s, marks[i].name) == NULL)
			continue;
		*length = strlen(marks[i].filled);
		return open ? marks[i].open : marks[i].filled;
	}
	return NULL;
}

/** Whether a character has no mark of text-emphasis. */
static bool has_no_mark(uint32_t c)
{
	static const uint16_t marked[] = { '#', '%', '&', '@', 0xa7, 0xb6,
		0x0609, 0x060a, 0x066a, 0x2030, 0x2031, 0x204a, 0x204b,
		0x204e, 0x2051, 0x203b, 0x303d, 0xfe5f, 0xfe60, 0xfe6a,
		0xfe6b, 0xff03, 0xff05, 0xff06, 0xff20 };
	size_t i;

	for (i = 0; i < NOF_ELEMENTS(marked); i++)
		if (marked[i] == c)
			return false;
	switch (utf8proc_category(c)) {
	case UTF8PROC_CATEGORY_PC:
	case UTF8PROC_CATEGORY_PD:
	case UTF8PROC_CATEGORY_PS:
	case UTF8PROC_CATEGORY_PE:
	case UTF8PROC_CATEGORY_PI:
	case UTF8PROC_CATEGORY_PF:
	case UTF8PROC_CATEGORY_PO:
	case UTF8PROC_CATEGORY_ZS:
	case UTF8PROC_CATEGORY_ZL:
	case UTF8PROC_CATEGORY_ZP:
	case UTF8PROC_CATEGORY_CC:
	case UTF8PROC_CATEGORY_CF:
	case UTF8PROC_CATEGORY_CN:
		return true;
	default:
		return false;
	}
}

/* exported function documented in html/text_decoration.h */
int html_text_reach(const html_content *html,
		const css_computed_style *style)
{
	struct decoration d = { .html = html };
	int x, y, blur, i, reach = 0;
	css_color colour;

	for (i = 0; html_get_text_shadow(html, style, i, &x, &y, &blur,
			&colour); i++)
		reach = max(reach, max(abs(x), abs(y)));
	if (css_computed_text_decoration(style) != CSS_TEXT_DECORATION_NONE &&
			(css_computed_text_decoration_thickness(style) !=
			NULL || css_computed_text_underline_offset(style) !=
			NULL)) {
		read_decoration(&d, style);
		reach += 2 * d.thickness + abs(d.offset);
	}
	if (css_computed_text_emphasis_style(style) != NULL)
		reach = max(reach, letter_size(style, &html->unit_len_ctx));
	return min(reach, 4000);
}

/* exported function documented in html/text_decoration.h */
bool html_draw_emphasis(const html_content *html, const struct box *box,
		const plot_font_style_t *fstyle, size_t length, int x, int y,
		float scale, const struct redraw_context *ctx)
{
	lwc_string *value = css_computed_text_emphasis_style(box->style);
	lwc_string *where;
	plot_font_style_t sign = *fstyle;
	const char *mark;
	size_t count, at, next;
	int width = 0, start, end, ascent, descent, line, own, below, base;

	if (value == NULL || (mark = emphasis_mark(value, &count)) == NULL ||
			html->font_func->metrics == NULL)
		return true;
	sign.size = fstyle->size / 2;
	sign.letter_spacing = sign.word_spacing = sign.stretch = 0;
	sign.foreground = nscss_color_to_ns(text_colour(
			css_computed_text_emphasis_color(box->style),
			box->style));
	html->font_func->width(&sign, mark, count, &width);
	html->font_func->metrics(fstyle, &ascent, &descent, &line);
	html->font_func->metrics(&sign, &own, &below, &line);
	where = css_computed_text_emphasis_position(box->style);
	base = layout_baseline(&html->unit_len_ctx, box->style, box->height);
	if (has_word(where, has_sides(box) ? "left" : "under"))
		base += descent + own;
	else
		base -= ascent + below;
	plot_font_style_scale(&sign, scale);
	for (at = start = 0; at < length; at = next, start = end) {
		next = linebreak_cluster(box->text, box->length, at);
		html->font_func->width(fstyle, box->text, next, &end);
		if (has_no_mark(utf8_to_ucs4(box->text + at, length - at)))
			continue;
		if (ctx->plot->text(ctx, &sign, x + (int) (((start + end -
				fstyle->letter_spacing / 1024 - width) / 2) *
				scale), y + (int) (base * scale), mark, count)
				!= NSERROR_OK)
			return false;
	}
	return true;
}
