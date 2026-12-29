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
 * Lines of text: where they end, and how their spaces grow (implementation).
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dom/dom.h>

#include "utils/log.h"
#include "utils/talloc.h"
#include "utils/utf8.h"
#include "utils/utils.h"
#include "netsurf/inttypes.h"
#include "netsurf/content.h"
#include "netsurf/layout.h"
#include "netsurf/plot_style.h"
#include "netsurf/css.h"
#include "css/value.h"

#include "html/private.h"
#include "html/box.h"
#include "html/box_inspect.h"
#include "html/font.h"
#include "html/layout_internal.h"
#include "html/layout_text.h"

/** A place where a line can end. */
struct line_end {
	struct box *box;	/**< first box of the next line, or NULL */
	size_t offset;		/**< bytes of its text that stay on the line */
	int x;			/**< end of the text on the line */
	bool found;		/**< there is such a place */
	bool hyphen;		/**< a hyphen comes at the end of the line */
};

/** The search for the place where a line ends. */
struct line_search {
	const html_content *content;
	struct box *first;	/**< first box of the line */
	const struct box *stop;	/**< first box that has no place yet */
	int width;		/**< width of the line */
	bool quick;		/**< only look if there is a place */
	struct linebreak state;	/**< the text before */
	const struct box *before; /**< last box with text or a picture */
	bool placed;		/**< there is a float after some text */
	bool floats;		/**< floats make the line shorter */
	bool past;		/**< the search is at boxes without a place */
	bool hangs;		/**< the text so far ends with spaces that hang */
	struct box *cut;	/**< the next line can start with this box */
	struct box *restart;	/**< first box after the floats of the line */
	int cut_x;		/**< end of the line if it does */
	struct line_end best;	/**< last place that fits */
	struct line_end over;	/**< first place that does not fit */
};

/* exported function documented in html/layout_text.h */
bool layout_is_no_wrap(const css_computed_style *style)
{
	return css_computed_text_wrap_mode(style) == CSS_TEXT_WRAP_MODE_NOWRAP;
}

/* exported function documented in html/layout_text.h */
bool layout_keeps_spaces(const css_computed_style *style)
{
	uint8_t how = css_computed_white_space_collapse(style);

	return how == CSS_WHITE_SPACE_COLLAPSE_PRESERVE ||
			how == CSS_WHITE_SPACE_COLLAPSE_BREAK_SPACES;
}

/* exported function documented in html/layout_text.h */
bool layout_leaves_line(const struct box *b)
{
	return (b->type == BOX_INLINE_BLOCK || b->type == BOX_INLINE_FLEX) &&
			lh__box_is_absolute(b);
}

/** Look for a word in a list. */
static unsigned int find_word(lwc_string *value, const char *const *words,
		unsigned int count)
{
	unsigned int i;

	for (i = 1; value != NULL && i < count; i++)
		if (strcmp(lwc_string_data(value), words[i]) == 0)
			return i;
	return 0;
}

/** Get the rules of a text with a style. */
static void style_rules(const css_computed_style *style, uint8_t language,
		struct text_rules *rules)
{
	static const char *const strict[] = { "auto", "loose", "normal",
		"strict", "anywhere" };
	static const char *const words[] = { "normal", "break-all",
		"keep-all" };
	static const char *const wraps[] = { "normal", "break-word",
		"anywhere" };
	lwc_string *value = css_computed_word_break(style);

	memset(rules, 0, sizeof(*rules));
	rules->wrap = layout_is_no_wrap(style) == false;
	rules->keep = layout_keeps_spaces(style);
	rules->lines.break_spaces = css_computed_white_space_collapse(style) ==
			CSS_WHITE_SPACE_COLLAPSE_BREAK_SPACES;
	rules->lines.words = find_word(value, words, 3);
	rules->lines.strict = find_word(css_computed_line_break(style),
			strict, 5);
	rules->lines.east_asian = language == TEXT_JAPANESE ||
			language == TEXT_CHINESE;
	value = css_computed_hyphens(style);
	rules->lines.no_hyphens = value != NULL && strcmp(
			lwc_string_data(value), "none") == 0;
	rules->word = find_word(css_computed_overflow_wrap(style), wraps, 3);
	value = css_computed_word_break(style);
	if (value != NULL && strcmp(lwc_string_data(value), "break-word") == 0)
		rules->word = BREAK_SMALL;
}

/* exported function documented in html/layout_text.h */
void layout_text_rules(const struct box *b, struct text_rules *rules)
{
	style_rules(b->style, b->language, rules);
}

/* exported function documented in html/layout_text.h */
int layout_space(const html_content *content, struct box *b)
{
	plot_font_style_t fstyle;

	if (b->space == UNKNOWN_WIDTH) {
		font_plot_style_from_css(&content->unit_len_ctx,
				b->space_style != NULL ? b->space_style :
				b->style, &fstyle);
		if (content->font_func->width(&fstyle, " ", 1, &b->space) !=
				NSERROR_OK)
			b->space = 0;
	}
	return b->space;
}

/* exported function documented in html/layout_text.h */
bool layout_is_tab(const struct box *b)
{
	return b->type == BOX_TEXT && b->length > 0 && b->text[0] == '\t';
}

/* exported function documented in html/layout_text.h */
int layout_tab_width(const html_content *content, const struct box *b, int x)
{
	lwc_string *size = css_computed_tab_size(b->style);
	plot_font_style_t fstyle;
	int space, digit, step, start = x;
	const char *s, *p;
	struct css_amount amount;
	size_t i;

	font_plot_style_from_css(&content->unit_len_ctx, b->parent->parent->style, &fstyle);
	content->font_func->width(&fstyle, " ", 1, &space);
	fstyle.letter_spacing = fstyle.word_spacing = 0;
	content->font_func->width(&fstyle, "0", 1, &digit);
	step = space * 8;
	if (size != NULL) {
		s = p = lwc_string_data(size);
		while ((*p >= '0' && *p <= '9') || *p == '.')
			p++;
		if (*p == '\0')
			step = strtof(s, NULL) * space;
		else if (css_amount_read(&s, b->style, &content->unit_len_ctx,
				0, &amount))
			step = amount.value;
	}
	if (step <= 0)
		return 0;
	for (i = 0; i < b->length; i++) {
		int next = (x / step + (x >= 0 ? 1 : 0)) * step;

		if (next - x < digit / 2)
			next += step;
		x = next;
	}
	return x - start;
}

/* exported function documented in html/layout_text.h */
const char *layout_hyphen(const struct box *b, size_t *length)
{
	lwc_string *value = css_computed_hyphenate_character(b->style);

	if (value == NULL || lwc_string_data(value)[0] != '"') {
		*length = 3;
		return "\xe2\x80\x90";
	}
	*length = lwc_string_length(value) - 2;
	return lwc_string_data(value) + 1;
}

/** Get the width of the hyphen after a box. */
static int hyphen_width(const html_content *content, const struct box *b)
{
	plot_font_style_t fstyle;
	const char *text;
	size_t length;
	int width = 0;

	font_plot_style_from_css(&content->unit_len_ctx, b->style, &fstyle);
	text = layout_hyphen(b, &length);
	content->font_func->width(&fstyle, text, length, &width);
	return width;
}

/* exported function documented in html/layout_text.h */
void layout_reset_text(struct box *b)
{
	if (b->hyphen == false && b->fitted == false)
		return;
	b->hyphen = b->fitted = false;
	b->flags &= ~MEASURED;
	b->stretch = 0;
	if (b->type == BOX_TEXT)
		b->width = UNKNOWN_WIDTH;
	if (b->space != 0)
		b->space = UNKNOWN_WIDTH;
}

/**
 * Split a text box.
 *
 * A new box comes after it, with the text that follows.
 *
 * \param content    memory pool for any new boxes
 * \param fstyle     style for text in text box
 * \param b          box with text to split
 * \param end        new length of the text
 * \param offset     start of the text of the new box
 * \return true on success, false on memory exhaustion
 */
static bool split_text(html_content *content, const plot_font_style_t *fstyle,
		struct box *b, size_t end, size_t offset)
{
	struct box *c = talloc_memdup(content->bctx, b, sizeof(*c));
	int width, space = 0;

	if (c == NULL)
		return false;
	content->font_func->width(fstyle, b->text, end, &width);
	if (offset > end)
		content->font_func->width(fstyle, " ", 1, &space);
	c->flags |= CLONE;
	c->text += offset;
	c->length = b->length - offset;
	c->width = max(b->width - width - space, 0);
	c->flags &= ~MEASURED;
	b->width = width;
	b->flags |= MEASURED;
	b->length = end;
	b->space = space;
	b->space_style = NULL;

	c->next = b->next;
	c->prev = b;
	b->next = c;
	if (c->next != NULL)
		c->next->prev = c;
	else
		c->parent->last = c;
	return true;
}

/** Whether a box is a start or an end of an element that is not a box. */
static bool is_edge(const struct box *b)
{
	return b->type == BOX_INLINE_END || (b->type == BOX_INLINE &&
			lh__box_is_replace(b) == false && b->text == NULL);
}

/** Whether a box is something on a line that is not text. */
static bool is_object(const struct box *b)
{
	return b->type == BOX_INLINE_BLOCK || b->type == BOX_INLINE_FLEX ||
			lh__box_is_replace(b);
}

/** Get the end of a box that has its place. */
static int box_end(const struct box *b)
{
	switch (b->type) {
	case BOX_TEXT:
		return b->x + b->width;
	case BOX_INLINE_END:
		return b->x + b->padding[RIGHT] + b->border[RIGHT].width +
				b->margin[RIGHT];
	case BOX_INLINE:
		if (b->inline_end != NULL)
			return b->x + b->padding[LEFT] + b->width;
		break;
	default:
		break;
	}
	return b->x + b->padding[LEFT] + b->width + b->padding[RIGHT] +
			b->border[RIGHT].width + b->margin[RIGHT];
}

/**
 * Find the style of the element that two boxes of a line are both in.
 *
 * \param a  the first box
 * \param b  the second box
 */
static const css_computed_style *common_style(const struct box *a,
		const struct box *b)
{
	const struct box *c;
	int depth = 0, least = 0;

	for (c = b->prev; c != NULL; c = c->prev) {
		if (c == a)
			break;
		if (c->type == BOX_INLINE_END)
			depth++;
		else if (c->type == BOX_INLINE && c->inline_end != NULL)
			depth--;
		least = min(least, depth);
	}
	for (; c != NULL; c = c->prev) {
		if (c->type == BOX_INLINE_END)
			depth++;
		else if (c->type == BOX_INLINE && c->inline_end != NULL &&
				--depth < least)
			return c->style;
	}
	return b->parent->parent->style;
}

/** Whether a line can end between two boxes, by their styles. */
static bool wraps_between(const struct box *a, const struct box *b)
{
	const struct box *c;
	bool nowrap = false;

	if (a == NULL)
		return true;
	for (c = a; c != NULL; c = c->next) {
		if (c->style != NULL && layout_is_no_wrap(c->style))
			nowrap = true;
		if (c == b)
			break;
	}
	if (nowrap == false && is_object(a) == false && is_object(b) == false)
		return true;
	return layout_is_no_wrap(common_style(a, b)) == false;
}

/** Remember a place where a line can end. Returns false to stop there. */
static bool add_end(struct line_search *s, struct box *box,
		size_t offset, int x, bool hyphen)
{
	struct line_end *place = x <= s->width ? &s->best : &s->over;

	place->box = box;
	place->offset = offset;
	place->x = x;
	place->found = true;
	place->hyphen = hyphen;
	return s->quick == false && x <= s->width;
}

/** Look at the place before a box with a text or a picture. */
static bool search_before(struct line_search *s, const struct box *b,
		const struct text_rules *rules, uint32_t c)
{
	bool spaces = s->state.space, shy = s->state.real == 0xad;
	bool wraps;

	if (linebreak_next(&s->state, &rules->lines, c) == false)
		return true;
	if (spaces == false)
		wraps = wraps_between(s->before, b);
	else if (s->before != NULL && s->before->space != 0)
		wraps = layout_is_no_wrap(s->before->space_style != NULL ?
				s->before->space_style :
				s->before->style) == false;
	else
		wraps = s->before == NULL || layout_is_no_wrap(
				s->before->style) == false;
	return wraps == false || s->cut == s->first || add_end(s, s->cut, 0,
			s->cut_x + (shy && s->quick == false ? hyphen_width(
			s->content, s->before) : 0), shy);
}

/** Go to the end of a text that no line ends in. */
static void skip_text(struct linebreak *state,
		const struct linebreak_rules *rules, const struct box *b)
{
	size_t at = b->length;

	do {
		at = utf8_prev(b->text, at);
	} while (at > 0 && b->text[at] == ' ');
	for (; at < b->length; at = utf8_next(b->text, b->length, at))
		linebreak_next(state, rules, utf8_to_ucs4(b->text + at,
				b->length - at));
}

/** Look for places in a text. */
static bool search_text(struct line_search *s, struct box *b)
{
	struct text_rules rules;
	plot_font_style_t fstyle;
	size_t at, next, from = 0;
	int x = b->x, w, end_x = b->x;
	bool hangs, shy, measure = s->quick == false;
	uint32_t c;

	layout_text_rules(b, &rules);
	if (search_before(s, b, &rules, utf8_to_ucs4(b->text, b->length)) ==
			false || s->past)
		return false;
	hangs = rules.wrap && rules.lines.break_spaces == false;
	if (rules.wrap == false || layout_is_tab(b)) {
		skip_text(&s->state, &rules.lines, b);
		s->hangs = hangs && (s->hangs || layout_is_tab(b));
		if (s->hangs == false)
			s->cut_x = x + b->width;
		else if (s->state.last == 0)
			s->cut_x = x;
		return true;
	}
	if (s->hangs)
		end_x = s->cut_x;
	if (measure)
		font_plot_style_from_css(&s->content->unit_len_ctx, b->style,
				&fstyle);
	for (at = 0; at < b->length; at = next) {
		c = (uint8_t) b->text[at];
		next = at + 1;
		if (c >= 0x80) {
			c = utf8_to_ucs4(b->text + at, b->length - at);
			next = utf8_next(b->text, b->length, at);
		}
		shy = s->state.real == 0xad;
		if (at > 0 && linebreak_next(&s->state, &rules.lines, c)) {
			if (measure && s->hangs == false) {
				s->content->font_func->width(&fstyle, b->text +
						from, at - from, &w);
				x += w;
				from = at;
				end_x = x;
			}
			if (add_end(s, b, at, end_x + (shy && measure ?
					hyphen_width(s->content, b) : 0),
					shy) == false)
				return false;
		}
		if (hangs == false || linebreak_is_space(c) == false) {
			s->hangs = false;
		} else if (measure && s->hangs == false) {
			s->content->font_func->width(&fstyle, b->text + from,
					at - from, &w);
			x += w;
			from = at;
			end_x = x;
			s->hangs = true;
		}
	}
	if (measure && s->hangs)
		s->cut_x = end_x;
	else if (measure)
		s->cut_x = b->x + b->width;
	return true;
}

/** Look for all places where a line can end. */
static void search_line(struct line_search *s)
{
	struct box *b;
	struct text_rules rules;

	s->cut = s->restart = s->first;
	s->cut_x = 0;
	for (b = s->first; b != NULL && b->type != BOX_BR; b = b->next) {
		if (b == s->stop)
			s->past = true;
		if (layout_leaves_line(b))
			continue;
		if (lh__box_is_float_box(b)) {
			if (s->past)
				break;
			if (s->state.real == 0) {
				s->floats = true;
			} else if (s->before != NULL && layout_is_no_wrap(
					common_style(s->before, b))) {
				s->placed = true;
				s->best.found = false;
				s->cut = b->next;
				continue;
			} else {
				s->placed = true;
				s->best.found = false;
				if (add_end(s, b->next, 0, s->cut_x, false) ==
						false)
					return;
			}
			memset(&s->state, 0, sizeof(s->state));
			s->before = NULL;
			s->hangs = false;
			s->cut = s->restart = b->next;
			continue;
		}
		if (is_edge(b)) {
			if (b->type == BOX_INLINE_END && s->cut == b &&
					s->past == false) {
				s->cut = b->next;
				if (s->quick == false && s->state.real != 0)
					s->cut_x += b->padding[RIGHT] +
							b->border[RIGHT].width +
							b->margin[RIGHT];
			}
		} else if (is_object(b)) {
			style_rules(b->parent->parent->style, b->language,
					&rules);
			if (search_before(s, b, &rules, LINEBREAK_OBJECT) ==
					false || s->past)
				return;
			s->before = b;
			s->hangs = false;
			s->cut = b->next;
			s->cut_x = s->quick ? 0 : box_end(b);
		} else if (b->text != NULL) {
			if (b->length > 0) {
				if (search_text(s, b) == false)
					return;
				s->before = b;
			}
			if (s->past == false)
				s->cut = b->next;
		}
		if (b->space != 0 && s->state.real != 0) {
			layout_text_rules(b, &rules);
			linebreak_next(&s->state, &rules.lines, ' ');
			if (s->before != NULL && s->before != b &&
					s->before->space == 0)
				s->before = b;
		}
	}
	if (s->quick == false)
		add_end(s, b, 0, s->cut_x, false);
}

/* exported function documented in html/layout_text.h */
bool layout_has_break(struct box *first, const struct box *end)
{
	struct line_search s = { .first = first, .stop = end, .quick = true };
	struct text_rules rules;
	const struct box *b;
	bool before = false;

	if (first == end)
		return false;
	for (b = first; b != end; b = b->next) {
		if (b->type != BOX_TEXT || b->length == 0)
			continue;
		layout_text_rules(b, &rules);
		if (rules.wrap && rules.word != BREAK_NEVER && (before ||
				linebreak_cluster(b->text, b->length, 0) <
				b->length))
			return true;
		before = true;
	}
	search_line(&s);
	return s.best.found || s.over.found;
}

/**
 * Look for a place inside a word, for a line without any other place.
 *
 * \param s     the search
 * \param from  first box to look at
 * \param end   updated to the place
 */
static void search_letters(const struct line_search *s, struct box *from,
		struct line_end *end)
{
	const html_content *content = s->content;
	struct text_rules rules;
	plot_font_style_t fstyle;
	struct box *b, *start = NULL;
	size_t n, at, next;
	int w;

	for (b = from; b != NULL && b != s->stop && b->type != BOX_BR;
			b = b->next) {
		if (is_object(b) && layout_leaves_line(b) == false)
			return;
		if (b->type != BOX_TEXT || b->length == 0)
			continue;
		layout_text_rules(b, &rules);
		if (rules.wrap == false || rules.word == BREAK_NEVER) {
			start = b;
			continue;
		}
		if (start != NULL && (b->x <= s->width ||
				end->found == false)) {
			for (next = 0; b->prev != NULL && is_edge(b->prev) &&
					b->prev->type == BOX_INLINE && next <
					8; next++)
				b = b->prev;
			*end = (struct line_end) { .box = b, .x = b->x,
					.found = true };
			while (b->type != BOX_TEXT)
				b = b->next;
		}
		font_plot_style_from_css(&content->unit_len_ctx, b->style,
				&fstyle);
		n = 0;
		if (b->x <= s->width)
			content->font_func->position(&fstyle, b->text,
					b->length, s->width - b->x, &n, &w);
		for (at = 0; at < b->length; at = next) {
			next = linebreak_cluster(b->text, b->length, at);
			if (next > n)
				break;
		}
		if (at == 0 && start == NULL)
			at = linebreak_cluster(b->text, b->length, 0);
		if (at > 0 && at < b->length) {
			content->font_func->width(&fstyle, b->text, at, &w);
			*end = (struct line_end) { .box = b,
					.offset = at, .x = b->x + w,
					.found = true };
			return;
		}
		if (at == 0)
			return;
		start = b;
	}
}

/* exported function documented in html/layout_text.h */
bool layout_break_line(html_content *content, struct box *first,
		struct box *stop, int width, bool floats, struct box **next,
		int *x, bool *below, bool *whole)
{
	struct line_search s = { .content = content, .first = first,
			.stop = stop, .width = width, .floats = floats };
	struct line_end end;
	plot_font_style_t fstyle;
	struct box *text = first;
	size_t length;

	search_line(&s);
	end = s.best;
	if (end.found == false && s.floats && s.placed == false &&
			layout_is_no_wrap(first->parent->parent->style) ==
			false) {
		*below = true;
		*next = s.restart;
		*x = 0;
		return true;
	}
	*whole = end.found;
	if (end.found == false) {
		search_letters(&s, s.restart, &end);
		if (end.found == false)
			end = s.over;
	}
	*x = end.x;
	*next = end.box;
	if (end.offset > 0) {
		text = end.box;
		font_plot_style_from_css(&content->unit_len_ctx, text->style,
				&fstyle);
		length = end.offset;
		if (layout_keeps_spaces(text->style) == false &&
				text->text[length - 1] == ' ')
			length--;
		if (split_text(content, &fstyle, text, length, end.offset) ==
				false)
			return false;
		*next = text->next;
	} else if (end.hyphen) {
		for (text = end.box->prev; text != first &&
				text->type != BOX_TEXT; text = text->prev)
			;
	}
	if (end.hyphen && text->type == BOX_TEXT) {
		text->hyphen = text->fitted = true;
		text->width += hyphen_width(content, text);
	}
	return true;
}

/** Get the width of the spaces at the end of a text that is on a line. */
static int spaces_at_end(const html_content *content, const struct box *b)
{
	plot_font_style_t fstyle;
	size_t at, before;
	uint32_t c;
	int w;

	if (css_computed_white_space_collapse(b->style) ==
			CSS_WHITE_SPACE_COLLAPSE_BREAK_SPACES ||
			layout_is_no_wrap(b->style))
		return 0;
	if (layout_is_tab(b))
		return b->width;
	for (at = b->length; at > 0; at = before) {
		before = utf8_prev(b->text, at);
		c = utf8_to_ucs4(b->text + before, b->length - before);
		if (linebreak_is_space(c) == false)
			break;
	}
	if (at == b->length)
		return 0;
	font_plot_style_from_css(&content->unit_len_ctx, b->style, &fstyle);
	content->font_func->width(&fstyle, b->text + at, b->length - at, &w);
	return w;
}

/* exported function documented in html/layout_text.h */
int layout_trim_line(html_content *content, struct box *first,
		const struct box *end, int width, int x, bool forced)
{
	struct box *b = end != NULL ? end->prev : first->parent->last, *text;
	struct box *last;
	int w, spare = 0, all = 0;

	if (b != NULL && b->type == BOX_BR && b != first)
		b = b->prev;
	last = b;
	for (text = b; text != NULL; text = text->prev) {
		if (text->type == BOX_TEXT && text->length > 0) {
			w = spaces_at_end(content, text);
			all += w;
			if (w > 0 && text->x + text->width > width) {
				text->fitted = true;
				text->width = max(width - text->x, 0);
			}
			if (w == 0 || text->x + w < box_end(text))
				break;
		} else if (text->type != BOX_INLINE_END && (text->type !=
				BOX_INLINE || is_edge(text) == false) &&
				layout_leaves_line(text) == false) {
			break;
		}
		if (text == first)
			break;
	}
	if (all > 0 && forced)
		x = min(x, max(width, x - all));
	else if (all > 0)
		x -= all;

	for (text = last; text != NULL && text != first &&
			(is_edge(text) || layout_leaves_line(text));
			text = text->prev)
		;
	if (text == last || text == NULL || text->type != BOX_TEXT ||
			text->space <= 0)
		return x;
	spare = text->space;
	for (b = last; b != text; b = b->prev)
		b->x -= spare;
	return x - spare;
}

/** How the spaces of a text grow. */
enum stretch { STRETCH_NONE, STRETCH_SPACES, STRETCH_ALL };

/** Get how the spaces of a text grow. */
static enum stretch text_stretch(const css_computed_style *style)
{
	static const char *const words[] = { "auto", "none",
		"inter-character" };
	static const enum stretch how[] = { STRETCH_SPACES, STRETCH_NONE,
		STRETCH_ALL };

	return how[find_word(css_computed_text_justify(style), words, 3)];
}

/**
 * Count the places in a text that can grow.
 *
 * \param b     the text
 * \param how   which places grow
 * \param last  updated to whether there is one after the last character
 */
static int count_places(const struct box *b, enum stretch how, bool *last)
{
	size_t at = 0;
	uint32_t c;
	int count = 0;

	*last = false;
	while (at < b->length) {
		size_t next = linebreak_cluster(b->text, b->length, at);

		c = utf8_to_ucs4(b->text + at, b->length - at);
		*last = linebreak_stretches(c, how == STRETCH_ALL);
		count += *last;
		at = next;
	}
	return count;
}

/* exported function documented in html/layout_text.h */
bool layout_justify_line(const html_content *content, struct box *first,
		const struct box *end, int extra)
{
	struct box *b, *start = first, *stop = NULL;
	int64_t done = 0;
	int count = 0, n = 0, from, to, hung = 0;
	bool last = false;
	css_fixed each;
	enum stretch how;

	for (b = first; b != end; b = b->next) {
		if (b->type == BOX_TEXT && b->length > 0)
			stop = b;
		else if (is_edge(b) == false && b->type != BOX_BR &&
				layout_leaves_line(b) == false &&
				lh__box_is_float_box(b) == false)
			stop = b;
		if (layout_is_tab(b))
			start = b->next;
	}
	if (stop == NULL)
		return false;
	for (b = start; b != end; b = b->next) {
		if (b->style == NULL)
			continue;
		how = text_stretch(b->style);
		if (how == STRETCH_NONE)
			continue;
		if (b->type == BOX_TEXT && b->length > 0) {
			count += count_places(b, how, &last);
		} else if (is_object(b)) {
			last = false;
		}
		if (b->space > 0 && b != stop)
			count++;
		if (b == stop) {
			size_t at = b->type == BOX_TEXT ? b->length : 0;

			while (at > 0 && b->text[at - 1] == ' ' && last) {
				at--;
				hung++;
			}
			count -= hung > 0 ? hung : last;
			break;
		}
	}
	if (count <= 0)
		return false;
	each = ((int64_t) extra << CSS_RADIX_POINT) / count;
	for (b = start; b != end; b = b->next) {
		from = (done * each + F_0_5) >> CSS_RADIX_POINT;
		if (layout_leaves_line(b) == false &&
				lh__box_is_float_box(b) == false)
			b->x += from;
		if (b->style == NULL || (how = text_stretch(b->style)) ==
				STRETCH_NONE)
			continue;
		if (b->type == BOX_TEXT && b->length > 0 && b != stop) {
			n = count_places(b, how, &last);
		} else if (b == stop && b->type == BOX_TEXT) {
			n = count - done;
		} else {
			n = 0;
		}
		if (n > 0 || (b == stop && b->type == BOX_TEXT)) {
			done += n;
			to = (done * each + F_0_5) >> CSS_RADIX_POINT;
			b->stretch = n > 0 ? each : 0;
			b->width += to - from;
			b->fitted = true;
		}
		if (b->space > 0 && b != stop) {
			from = (done * each + F_0_5) >> CSS_RADIX_POINT;
			done++;
			to = (done * each + F_0_5) >> CSS_RADIX_POINT;
			b->space += to - from;
			b->fitted = true;
		}
	}
	return true;
}

/** End the widest part so far if a line can end here. */
static void min_break(struct text_min *min, int hyphen)
{
	min->min = max(min->min, min->run + hyphen);
	min->run = min->spaces = 0;
}

/** Add a width to the part of a line that has no end in it. */
static void min_add(struct text_min *min, int width)
{
	min->run += min->spaces + width;
	min->spaces = 0;
}

/* exported function documented in html/layout_text.h */
void layout_min_text(const html_content *content, struct box *b,
		const plot_font_style_t *fstyle, struct text_min *min)
{
	struct text_rules rules;
	size_t at, next, from = 0;
	bool letters, spaces = false, shy, can, space;
	bool after_space = min->state.space;
	uint32_t c;
	int w;

	layout_text_rules(b, &rules);
	letters = rules.wrap && rules.word == BREAK_SMALL;
	for (at = 0; at < b->length; at = next) {
		c = utf8_to_ucs4(b->text + at, b->length - at);
		next = letters ? linebreak_cluster(b->text, b->length, at) :
				utf8_next(b->text, b->length, at);
		shy = min->state.real == 0xad;
		can = linebreak_next(&min->state, &rules.lines, c);
		if (letters)
			can = true;
		can = can && (at > 0 ? rules.wrap : after_space ||
				(min->before != NULL &&
				wraps_between(min->before, b)));
		space = linebreak_is_space(c) &&
				rules.lines.break_spaces == false;
		if (at > from && (can || space != spaces)) {
			content->font_func->width(fstyle, b->text + from,
					at - from, &w);
			if (spaces)
				min->spaces += w;
			else
				min_add(min, w);
			from = at;
		}
		if (can)
			min_break(min, shy && !letters ? hyphen_width(content,
					b) : 0);
		spaces = space;
	}
	if (b->length > from) {
		if (from == 0 && spaces == false)
			w = b->width;
		else
			content->font_func->width(fstyle, b->text + from,
					b->length - from, &w);
		if (spaces && rules.wrap)
			min->spaces += w;
		else
			min_add(min, w);
	}
	if (b->length > 0)
		min->before = b;
}

/* exported function documented in html/layout_text.h */
void layout_min_object(const html_content *content, struct box *b, int width,
		struct text_min *min)
{
	struct text_rules rules;

	bool space = min->state.space;

	style_rules(b->parent->parent->style, b->language, &rules);
	if (linebreak_next(&min->state, &rules.lines, LINEBREAK_OBJECT) &&
			(space || wraps_between(min->before, b)))
		min_break(min, 0);
	min_add(min, width);
	min->before = b;
}

/* exported function documented in html/layout_text.h */
void layout_min_space(const html_content *content, struct box *b,
		struct text_min *min)
{
	struct text_rules rules;

	if (b->space == 0 || min->state.real == 0)
		return;
	style_rules(b->space_style != NULL ? b->space_style : b->style,
			b->language, &rules);
	if (rules.wrap) {
		linebreak_next(&min->state, &rules.lines, ' ');
		min->spaces += layout_space(content, b);
	} else {
		linebreak_next(&min->state, &rules.lines, 0xa0);
		min_add(min, layout_space(content, b));
	}
}

/* exported function documented in html/layout_text.h */
int layout_min_end(struct text_min *min)
{
	min_break(min, 0);
	return min->min;
}
