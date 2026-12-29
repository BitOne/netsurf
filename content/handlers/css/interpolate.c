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
 * Computed values as text and values between two of them.
 *
 * A value is cut into pieces: numbers with units, colours, words and functions
 * with pieces of their own. Two values of the same form are put together piece
 * by piece. Transforms, shadows and a few others have their own rules.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <libcss/libcss.h>

#include "css/dump.h"
#include "css/interpolate.h"
#include "css/utils.h"
#include "css/value.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define MAX_PIECES 512

#define LARGEST 1e6

/** A computed value */
struct value {
	const char *name; /**< name of the property, ends with a zero */
	char *text; /**< the value, or NULL if it was not asked for yet */
	const char *raw; /**< the value as it was dumped */
	size_t length; /**< length of the dumped value */
};

struct css_snapshot {
	const css_computed_style *style;
	const css_unit_ctx *ctx;
	char *dump; /**< text with all values */
	struct value *list;
	size_t count;
	int refs; /**< number of others that hold it */
};

static const struct {
	const char *name;
	lwc_string *(*get)(const css_computed_style *style);
	const char *initial;
} texts[] = {
	{ "transform", css_computed_transform, "none" },
	{ "transform-origin", css_computed_transform_origin, "50% 50%" },
	{ "perspective-origin", css_computed_perspective_origin, "50% 50%" }
};

static const struct {
	const char *name;
	const char *value;
} missing[] = {
	{ "box-shadow", "none" }, { "background-size", "auto" },
	{ "background-attachment", "scroll" },
	{ "background-origin", "padding-box" },
	{ "background-clip", "border-box" },
	{ "border-top-left-radius", "0px" },
	{ "border-top-right-radius", "0px" },
	{ "border-bottom-right-radius", "0px" },
	{ "border-bottom-left-radius", "0px" },
	{ "font-kerning", "auto" },
	{ "font-feature-settings", "normal" },
	{ "font-variation-settings", "normal" },
	{ "font-optical-sizing", "auto" },
	{ "font-variant-ligatures", "normal" },
	{ "font-variant-caps", "normal" },
	{ "font-variant-alternates", "normal" },
	{ "font-variant-numeric", "normal" },
	{ "font-variant-east-asian", "normal" },
	{ "font-variant-position", "normal" },
	{ "font-variant-emoji", "normal" },
	{ "font-stretch", "100%" },
	{ "font-size-adjust", "none" },
	{ "font-language-override", "normal" },
	{ "font-synthesis-weight", "auto" },
	{ "font-synthesis-style", "auto" },
	{ "font-synthesis-small-caps", "auto" },
	{ "font-synthesis-position", "auto" },
	{ "font-palette", "normal" }
};

/** Whether a character can be in the name of a property. */
static bool is_name(char c)
{
	return (c >= 'a' && c <= 'z') || c == '-';
}

/** Find the next property in a dump. Returns NULL at the end. */
static char *next_property(char *s, char **name_end)
{
	char *p;
	char quote = 0;

	for (; *s != '\0'; s++) {
		if (quote != 0) {
			if (*s == '\\' && s[1] != '\0')
				s++;
			else if (*s == quote)
				quote = 0;
			continue;
		}
		if (*s == '"' || *s == '\'')
			quote = *s;
		if (*s != ' ' || is_name(s[1]) == false)
			continue;
		for (p = s + 1; is_name(*p); p++)
			;
		if ((*p == ':' && (p[1] == ' ' || p[1] == '\0')) ||
				(*p == ' ' && strncmp(s + 1, "overflow-", 9) ==
				0)) {
			*name_end = p;
			return s + 1;
		}
	}
	return NULL;
}

/** Cut a dump into values. */
static bool cut_dump(struct css_snapshot *s)
{
	char *name, *next, *end = NULL, *after = NULL;
	struct value *list;
	const char *value;
	size_t i;

	for (name = next_property(s->dump, &end); name != NULL;
			name = next, end = after) {
		if ((s->count & 63) == 0) {
			list = realloc(s->list, (s->count + 64 +
					sizeof(texts) / sizeof(texts[0]) +
					sizeof(missing) / sizeof(missing[0])) *
					sizeof(*list));
			if (list == NULL)
				return false;
			s->list = list;
		}
		next = next_property(end, &after);
		value = *end == ':' && end[1] == ' ' ? end + 2 : end + 1;
		*end = '\0';
		s->list[s->count].name = name;
		s->list[s->count].text = NULL;
		s->list[s->count].raw = value;
		s->list[s->count].length = next == NULL ? strlen(value) :
				next > value ? (size_t)(next - value) : 0;
		for (i = 0; i < sizeof(texts) / sizeof(texts[0]); i++)
			if (strcmp(name, texts[i].name) == 0)
				break;
		if (i == sizeof(texts) / sizeof(texts[0]))
			s->count++;
	}
	if (s->list == NULL)
		return false;
	for (i = 0; i < sizeof(missing) / sizeof(missing[0]); i++) {
		size_t k = 0;

		while (k < s->count && (s->list[k].name[0] !=
				missing[i].name[0] || strcmp(s->list[k].name,
				missing[i].name) != 0))
			k++;
		if (k < s->count)
			continue;
		s->list[k].name = missing[i].name;
		s->list[k].text = NULL;
		s->list[k].raw = missing[i].value;
		s->list[k].length = strlen(missing[i].value);
		s->count++;
	}
	for (i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
		s->list[s->count].name = texts[i].name;
		s->list[s->count].text = NULL;
		s->list[s->count].raw = NULL;
		s->list[s->count++].length = i;
	}
	return true;
}

/* exported function documented in css/interpolate.h */
struct css_snapshot *css_snapshot_make(const css_computed_style *style,
		const css_unit_ctx *ctx)
{
	struct css_snapshot *s = calloc(1, sizeof(*s));
	size_t length = 0;
	FILE *f;

	if (s == NULL)
		return NULL;
	s->style = style;
	s->ctx = ctx;
	f = open_memstream(&s->dump, &length);
	if (f != NULL) {
		nscss_dump_computed_style(f, style, ctx);
		css_value_dump(f, style, ctx);
		fclose(f);
	}
	if (s->dump == NULL || cut_dump(s) == false) {
		css_snapshot_free(s);
		return NULL;
	}
	return s;
}

/* exported function documented in css/interpolate.h */
struct css_snapshot *css_snapshot_ref(struct css_snapshot *s)
{
	s->refs++;
	return s;
}

/* exported function documented in css/interpolate.h */
void css_snapshot_free(struct css_snapshot *s)
{
	size_t i;

	if (s == NULL || s->refs-- > 0)
		return;
	for (i = 0; i < s->count; i++)
		free(s->list[i].text);
	free(s->list);
	free(s->dump);
	free(s);
}

/** Write a number without noise in its last digits. */
static void put_number(FILE *f, double v, const char *unit)
{
	if (isfinite(v) == false)
		v = 0;
	v = v > LARGEST ? LARGEST : v < -LARGEST ? -LARGEST : v;
	fprintf(f, "%.10g%s", fabs(v) < 1e-6 ? 0 : v, unit);
}

/** Write a length, which may have a percentage. */
static void put_length(FILE *f, double px, double percent)
{
	if (fabs(percent) < 1e-6) {
		put_number(f, px, "px");
	} else if (fabs(px) < 1e-6) {
		put_number(f, percent, "%");
	} else {
		fprintf(f, "calc(");
		put_number(f, percent, "%");
		fprintf(f, px < 0 ? " - " : " + ");
		put_number(f, fabs(px), "px)");
	}
}

/** Write a colour as rgb() or rgba(). */
static void put_color(FILE *f, const double c[4])
{
	int i, v[3];
	double alpha = fmax(0, fmin(1, c[3]));

	for (i = 0; i < 3; i++)
		v[i] = floor(fmax(0, fmin(255, c[i])) + 0.500001);
	alpha = floor(alpha * 255 + 0.500001);
	if (alpha >= 255)
		fprintf(f, "rgb(%d, %d, %d)", v[0], v[1], v[2]);
	else
		fprintf(f, "rgba(%d, %d, %d, %.5f)", v[0], v[1], v[2],
				alpha == 0 ? 0 : (alpha + 0.1) / 255);
}

/** Read a colour that was dumped with its alpha first. */
static bool read_hex(const char *s, double c[4])
{
	unsigned int v;
	int i;

	for (i = 1; i < 9; i++)
		if (strchr("0123456789abcdefABCDEF", s[i]) == NULL ||
				s[i] == '\0')
			return false;
	if (*s != '#' || sscanf(s + 1, "%8x", &v) != 1)
		return false;
	c[3] = (v >> 24) / 255.0;
	for (i = 0; i < 3; i++)
		c[i] = v >> (16 - i * 8) & 0xff;
	return true;
}

/** Write a dumped value in the form that the parser reads. */
static void write_value(FILE *f, struct css_snapshot *s, const char *name,
		const char *p, const char *end)
{
	struct css_amount none, all;
	const char *start, *stop;
	css_color color;
	double c[4];
	bool border = strncmp(name, "border-", 7) == 0 ||
			strncmp(name, "outline-w", 9) == 0 ||
			strncmp(name, "column-rule-w", 13) == 0;

	while (p < end) {
		if (*p == '"' || *p == '\'') {
			for (stop = p + 1; stop < end && *stop != *p; stop++)
				if (*stop == '\\' && stop + 1 < end)
					stop++;
			stop = stop < end ? stop + 1 : end;
			fwrite(p, 1, stop - p, f);
			p = stop;
			continue;
		}
		if (end - p >= 9 && read_hex(p, c)) {
			put_color(f, c);
			p += 9;
			continue;
		}
		start = p;
		if ((p == s->dump || p[-1] == '\0' || strchr(" ,(/*+[",
				p[-1]) != NULL) && css_amount_read(&p, s->style, s->ctx,
				0, &none)) {
			p = start;
			css_amount_read(&p, s->style, s->ctx, 100, &all);
			while (p > start && p[-1] == ' ')
				p--;
			if (none.kind == CSS_AMOUNT_LENGTH)
				put_length(f, none.value, all.value -
						none.value);
			else if (none.kind == CSS_AMOUNT_ANGLE)
				put_number(f, none.value * 180 / M_PI, "deg");
			else if (none.kind == CSS_AMOUNT_NUMBER)
				put_number(f, none.value, "");
			else
				fwrite(start, 1, p - start, f);
			continue;
		}
		p = start;
		for (stop = p; stop < end && (is_name(*stop | 0x20) ||
				(*stop >= '0' && *stop <= '9')); stop++)
			;
		if (stop == p) {
			stop++;
		} else if (stop < end && *stop == '(' && stop - p == 3 &&
				strncmp(p, "url", 3) == 0) {
			while (stop < end && *stop != ')') {
				if (*stop == '\'' || *stop == '"')
					for (start = stop++; stop < end &&
							*stop != *start; )
						stop++;
				stop++;
			}
		} else if (border && stop - p < 7) {
			start = strncmp(p, "thin", 4) == 0 ? "1px" :
					strncmp(p, "medium", 6) == 0 ? "3px" :
					strncmp(p, "thick", 5) == 0 ? "5px" :
					NULL;
			if (start != NULL) {
				fprintf(f, "%s", start);
				p = stop;
				continue;
			}
		} else if (stop - p == 12 && strncasecmp(p, "currentcolor",
				12) == 0) {
			css_computed_color(s->style, &color);
			c[0] = color >> 16 & 0xff;
			c[1] = color >> 8 & 0xff;
			c[2] = color & 0xff;
			c[3] = (color >> 24) / 255.0;
			put_color(f, c);
			p = stop;
			continue;
		}
		fwrite(p, 1, (stop > end ? end : stop) - p, f);
		p = stop;
	}
}

/** Write the names of the fonts with commas. */
static void write_fonts(FILE *f, const css_computed_style *style)
{
	lwc_string **names = NULL;
	uint8_t kind = css_computed_font_family(style, &names);

	nscss_dump_families(f, kind, names);
}

/** A word or a length of a place */
struct place_part {
	const char *s;
	int length;
};

/** Get the first part of a text, without those of the next list item. */
static const char *next_part(const char *s, struct place_part *out)
{
	int depth = 0;

	s += strspn(s, " ");
	out->s = s;
	while (*s != '\0' && (depth > 0 || (*s != ' ' && *s != ','))) {
		depth += (*s == '(') - (*s == ')');
		s++;
	}
	out->length = s - out->s;
	return s;
}

/** Whether a part of a place is a word. */
static bool is_place_word(const struct place_part *p)
{
	return is_name(*p->s) && *p->s != '-' && strncmp(p->s, "calc", 4) != 0;
}

/** Write a part of a place, with its distance if there is one. */
static void write_part(FILE *f, const struct place_part *p,
		const struct place_part *distance)
{
	bool far = *p->s == 'r' || *p->s == 'b';
	double v;
	char *end;

	if (is_place_word(p) == false) {
		fprintf(f, "%.*s", p->length, p->s);
	} else if (distance == NULL) {
		fprintf(f, "%s", *p->s == 'c' ? "50%" : far ? "100%" : "0%");
	} else if (far == false) {
		fprintf(f, "%.*s", distance->length, distance->s);
	} else {
		v = strtod(distance->s, &end);
		if (*end == '%')
			fprintf(f, "%.10g%%", 100 - v);
		else
			fprintf(f, "calc(100%% + %.10gpx)", -v);
	}
}

/** Write a place with lengths and percentages only: words such as right are
 * replaced. Lists have commas. */
static void write_place(FILE *f, const char *s, bool has_depth)
{
	static const struct place_part center = { "center", 6 };
	struct place_part part[4], *distance[2];
	const struct place_part *side[2];
	int n, i, axis;

	for (;;) {
		for (n = 0; n < 4; n++) {
			s = next_part(s, &part[n]);
			if (part[n].length == 0)
				break;
		}
		side[0] = side[1] = &center;
		distance[0] = distance[1] = NULL;
		if (n > 2 && has_depth == false) {
			for (i = 0; i < n; i++) {
				axis = *part[i].s == 't' || *part[i].s == 'b';
				if (is_place_word(&part[i]) == false ||
						*part[i].s == 'c')
					continue;
				side[axis] = &part[i];
				if (i + 1 < n && is_place_word(&part[i + 1]) ==
						false)
					distance[axis] = &part[i + 1];
			}
		} else {
			axis = n > 0 && is_place_word(&part[0]) &&
					strchr("tb", *part[0].s) != NULL;
			if (n > 1 && is_place_word(&part[1]) &&
					strchr("lr", *part[1].s) != NULL)
				axis = 1;
			if (n > 0)
				side[axis] = &part[0];
			if (n > 1)
				side[1 - axis] = &part[1];
		}
		write_part(f, side[0], distance[0]);
		fputc(' ', f);
		write_part(f, side[1], distance[1]);
		if (n > 2 && has_depth)
			fprintf(f, " %.*s", part[2].length, part[2].s);
		s += strcspn(s, ",");
		if (*s == '\0')
			return;
		fprintf(f, ", ");
		s++;
	}
}

/** Get the width that a keyword of font-stretch stands for, or NULL. */
static const char *width_of(const char *word, size_t length)
{
	static const char *const widths[][2] = {
		{ "ultra-condensed", "50%" }, { "extra-condensed", "62.5%" },
		{ "condensed", "75%" }, { "semi-condensed", "87.5%" },
		{ "normal", "100%" }, { "semi-expanded", "112.5%" },
		{ "expanded", "125%" }, { "extra-expanded", "150%" },
		{ "ultra-expanded", "200%" }
	};
	size_t i;

	for (i = 0; i < sizeof(widths) / sizeof(widths[0]); i++)
		if (strlen(widths[i][0]) == length && strncmp(word,
				widths[i][0], length) == 0)
			return widths[i][1];
	return NULL;
}

/** Make the text of a value. */
static char *make_value(struct css_snapshot *s, struct value *v)
{
	lwc_string *text;
	const char *raw = v->raw, *word;
	size_t length = v->length;
	char *out = NULL;
	FILE *f = open_memstream(&out, &length);

	length = v->length;
	if (f == NULL)
		return NULL;
	if (raw == NULL) {
		text = texts[length].get(s->style);
		raw = text != NULL ? lwc_string_data(text) :
				texts[length].initial;
		length = strlen(raw);
	}
	while (length > 0 && strchr(" {}", raw[length - 1]) != NULL)
		length--;
	while (length > 0 && *raw == ' ') {
		raw++;
		length--;
	}
	if (css_computed_is_auto(s->style, v->name))
		fprintf(f, "auto");
	else if (strcmp(v->name, "font-family") == 0)
		write_fonts(f, s->style);
	else if (strcmp(v->name, "font-stretch") == 0 && *raw >= 'a' &&
			(word = width_of(raw, length)) != NULL)
		fprintf(f, "%s", word);
	else if (strcmp(v->name, "font-weight") == 0 && *raw == 'n')
		fprintf(f, "400");
	else if (strcmp(v->name, "font-weight") == 0 && *raw == 'b')
		fprintf(f, "700");
	else
		write_value(f, s, v->name, raw, raw + length);
	fclose(f);
	if (out != NULL && strstr(v->name, "-radius") != NULL &&
			strchr(out, ' ') == NULL) {
		char *twice = malloc(2 * strlen(out) + 2);

		if (twice != NULL) {
			sprintf(twice, "%s %s", out, out);
			free(out);
			out = twice;
		}
	}
	if (out != NULL && (strcmp(v->name, "background-position") == 0 ||
			strcmp(v->name, "mask-position") == 0 ||
			strcmp(v->name, "object-position") == 0 ||
			strcmp(v->name, "perspective-origin") == 0 ||
			strcmp(v->name, "transform-origin") == 0)) {
		char *plain = out;

		out = NULL;
		f = open_memstream(&out, &length);
		if (f != NULL) {
			write_place(f, strcmp(plain, "0px 0px") == 0 ?
					"0% 0%" : plain, *v->name == 't');
			fclose(f);
		}
		free(plain);
	}
	return out;
}

/* exported function documented in css/interpolate.h */
const char *css_snapshot_get(struct css_snapshot *s, const char *name)
{
	lwc_string *key, *value;
	size_t i;

	if (name[0] == '-' && name[1] == '-') {
		if (lwc_intern_string(name, strlen(name), &key) !=
				lwc_error_ok)
			return NULL;
		value = css_computed_custom_property(s->style, key);
		lwc_string_unref(key);
		return value != NULL ? lwc_string_data(value) : NULL;
	}
	for (i = s->count; i-- > 0; ) {
		if (strcmp(s->list[i].name, name) != 0)
			continue;
		if (s->list[i].text == NULL)
			s->list[i].text = make_value(s, &s->list[i]);
		return s->list[i].text;
	}
	return NULL;
}

/* exported function documented in css/interpolate.h */
void css_snapshot_diff(struct css_snapshot *a, struct css_snapshot *b,
		void (*cb)(void *pw, const char *name, const char *from,
		const char *to), void *pw)
{
	const char *from, *to;
	struct value *x, *y;
	size_t i, k;

	for (i = 0; i < b->count; i++) {
		y = &b->list[i];
		x = i < a->count ? &a->list[i] : NULL;
		for (k = 0; (x == NULL || strcmp(x->name, y->name) != 0) &&
				k < a->count; k++)
			x = &a->list[k];
		if (x == NULL || strcmp(x->name, y->name) != 0)
			continue;
		if (x->raw != NULL && y->raw != NULL &&
				x->length == y->length &&
				memcmp(x->raw, y->raw, x->length) == 0)
			continue;
		if (x->raw == NULL && y->raw == NULL &&
				texts[x->length].get(a->style) ==
				texts[y->length].get(b->style))
			continue;
		from = css_snapshot_get(a, y->name);
		to = css_snapshot_get(b, y->name);
		if (from != NULL && to != NULL && strcmp(from, to) != 0)
			cb(pw, y->name, from, to);
	}
}

/** Write a colour in the form of put_color(). */
static void color_text(css_color color, char text[CSS_VALUE_ROOM])
{
	unsigned int alpha = color >> 24, red = color >> 16 & 0xff;
	unsigned int green = color >> 8 & 0xff, blue = color & 0xff;

	if (alpha == 0xff)
		snprintf(text, CSS_VALUE_ROOM, "rgb(%u, %u, %u)", red, green,
				blue);
	else
		snprintf(text, CSS_VALUE_ROOM, "rgba(%u, %u, %u, %.5f)", red,
				green, blue, alpha == 0 ? 0 :
				(alpha + 0.1) / 255);
}

/* exported function documented in css/interpolate.h */
int css_compare_value(const char *name, const css_computed_style *a,
		const css_computed_style *b, char from[CSS_VALUE_ROOM],
		char to[CSS_VALUE_ROOM])
{
	css_color x = 0, y = 0;
	css_fixed p = 0, q = 0;

	if (strcmp(name, "opacity") == 0)
		return css_computed_opacity(a, &p) == css_computed_opacity(b,
				&q) && p == q ? 0 : -1;
	if (strcmp(name, "transform") == 0)
		return css_computed_transform(a) == css_computed_transform(b) ?
				0 : -1;
	if (strcmp(name, "color") == 0) {
		css_computed_color(a, &x);
		css_computed_color(b, &y);
	} else if (strcmp(name, "background-color") != 0 ||
			css_computed_background_color(a, &x) !=
			CSS_BACKGROUND_COLOR_COLOR ||
			css_computed_background_color(b, &y) !=
			CSS_BACKGROUND_COLOR_COLOR) {
		return -1;
	}
	if (x == y)
		return 0;
	color_text(x, from);
	color_text(y, to);
	return 1;
}

/** Whether a word is in a list of words with spaces around them. */
static bool in_list(const char *list, const char *word)
{
	size_t length = strlen(word);
	const char *at = list;

	while ((at = strstr(at, word)) != NULL) {
		if (at[-1] == ' ' && at[length] == ' ')
			return true;
		at += length;
	}
	return false;
}

/* exported function documented in css/interpolate.h */
bool css_is_inherited(const char *name)
{
	return strncmp(name, "font-", 5) == 0 ||
			in_list(" border-collapse border-spacing caption-side color "
			"cursor direction empty-cells letter-spacing "
			"line-height list-style-image list-style-position "
			"list-style-type orphans quotes text-align "
			"text-indent text-shadow text-transform visibility "
			"white-space-collapse widows word-spacing "
			"writing-mode text-orientation text-align-last text-justify tab-size "
			"line-break hyphens hyphenate-character "
			"text-wrap-mode text-wrap-style "
			"-libcss-text-indent-lines text-decoration-skip-ink "
			"text-underline-offset text-underline-position "
			"text-emphasis-style text-emphasis-color "
			"text-emphasis-position "
			"overflow-wrap word-break pointer-events caret-color "
			"image-orientation "
			"-webkit-text-fill-color ", name);
}

/** What a piece of a value is */
enum piece_kind {
	NUMBER,
	LENGTH,
	ANGLE,
	FLEX,
	COLOR,
	WORD,
	FUNCTION,
	END
};

/** A piece of a value. The arguments of a function come after it, then a
 * piece of the kind END. */
struct piece {
	enum piece_kind kind;
	double v[4]; /**< number, or colour, or for a length pixels, percentage
			and 1 if it is only a percentage, 2 for a sum */
	const char *s; /**< a word, or the name of a function */
	size_t length; /**< length of the word */
};

/** The pieces of a value */
struct pieces {
	struct piece *list;
	size_t count;
};

/** Read the arguments of rgb() or rgba(). */
static bool read_rgb(const char **text, double c[4])
{
	const char *p = *text;
	char *end;
	int i;

	if (strncmp(p, "rgb(", 4) != 0 && strncmp(p, "rgba(", 5) != 0)
		return false;
	p = strchr(p, '(') + 1;
	c[3] = 1;
	for (i = 0; i < 4 && *p != ')'; i++) {
		c[i] = strtod(p, &end);
		if (end == p)
			return false;
		p = end + strspn(end, " ,/");
	}
	if (*p != ')' || i < 3)
		return false;
	*text = p + 1;
	return true;
}

/** Whether all units of a value can be read without a style. */
static bool has_plain_units(const char *s)
{
	static const char plain[] = " px deg fr ";
	char word[8];
	size_t n;

	while (*s != '\0') {
		if (is_name(*s | 0x20) || *s == '_' || *s == '#') {
			s += strcspn(s, " ,()/\"'");
			continue;
		}
		if (*s < '0' || *s > '9') {
			s++;
			continue;
		}
		s += strspn(s, "0123456789.");
		if (*s == 'e' && (s[1] == '-' || s[1] == '+'))
			s += 2 + strspn(s + 2, "0123456789");
		for (n = 0; is_name(s[n] | 0x20) && s[n] != '-'; n++)
			;
		if (n > 3)
			return false;
		if (n > 0) {
			snprintf(word, sizeof(word), " %.*s ", (int)n, s);
			if (strstr(plain, word) == NULL)
				return false;
		}
		s += n;
	}
	return true;
}

/** Cut a value into pieces. Returns false if there is no memory or if there
 * are too many. */
static bool cut_value(const char *p, struct pieces *out)
{
	struct css_amount none, all;
	struct piece *n;
	const char *start;
	size_t depth = 0;

	out->count = 0;
	out->list = NULL;
	if (has_plain_units(p) == false)
		return false;
	while (*p != '\0') {
		if (*p == ' ') {
			p++;
			continue;
		}
		if (out->count == MAX_PIECES)
			return false;
		if ((out->count & 15) == 0) {
			n = realloc(out->list, (out->count + 16) * sizeof(*n));
			if (n == NULL)
				return false;
			out->list = n;
		}
		n = &out->list[out->count++];
		memset(n, 0, sizeof(*n));
		start = p;
		if (read_rgb(&p, n->v)) {
			n->kind = COLOR;
			continue;
		}
		if (css_amount_read(&p, NULL, NULL, 0, &none)) {
			p = start;
			css_amount_read(&p, NULL, NULL, 100, &all);
			n->v[0] = none.value;
			n->kind = none.kind == CSS_AMOUNT_LENGTH ? LENGTH :
					none.kind == CSS_AMOUNT_ANGLE ? ANGLE :
					none.kind == CSS_AMOUNT_FLEX ? FLEX :
					NUMBER;
			if (n->kind == LENGTH)
				n->v[1] = all.value - none.value;
			if (n->kind == LENGTH && memchr(start, '%',
					p - start) != NULL)
				n->v[2] = *start == 'c' ? 2 : 1;
			continue;
		}
		p = start;
		n->s = p;
		n->kind = WORD;
		if (*p == ')') {
			n->kind = END;
			if (depth-- == 0)
				return false;
			p++;
		} else if (*p == '"' || *p == '\'') {
			for (p++; *p != '\0' && *p != *start; p++)
				if (*p == '\\' && p[1] != '\0')
					p++;
			p += *p != '\0';
		} else {
			p += strcspn(p, " ,()/\"'");
			if (*p == '(') {
				n->kind = FUNCTION;
				depth++;
				p++;
			} else if (p == start) {
				p++;
			}
		}
		n->length = p - start;
		if (n->kind == FUNCTION && strncmp(start, "url(", 4) == 0) {
			n->kind = WORD;
			depth--;
			p += strcspn(p, "\"')");
			if (*p == '"' || *p == '\'') {
				const char quote = *p;
				for (p++; *p != '\0' && *p != quote; p++)
					;
				p += strcspn(p, ")");
			}
			p += *p == ')';
			n->length = p - start;
		}
	}
	return depth == 0;
}

/** Put two numbers together. */
static double mix_number(double a, double b, double p, enum css_mix mix)
{
	return mix == CSS_MIX_BETWEEN ? a + (b - a) * p : a + b;
}

/** Put two colours together. */
static void mix_color(const double a[4], const double b[4], double p,
		enum css_mix mix, double out[4])
{
	int i;

	if (mix != CSS_MIX_BETWEEN) {
		for (i = 0; i < 4; i++)
			out[i] = fmin(i == 3 ? 1 : 255, a[i] + b[i]);
		return;
	}
	out[3] = fmax(0, fmin(1, a[3] + (b[3] - a[3]) * p));
	for (i = 0; i < 3; i++)
		out[i] = out[3] == 0 ? 0 : (a[i] * a[3] +
				(b[i] * b[3] - a[i] * a[3]) * p) / out[3];
}

/** What the result of a property may be */
struct range {
	double low; /**< smallest number */
	double high; /**< largest number */
	bool whole; /**< only whole numbers */
};

/** Get what the result of a property may be. */
static struct range get_range(const char *name)
{
	struct range r = { -INFINITY, INFINITY, false };

	if (strcmp(name, "opacity") == 0 || strcmp(name, "fill-opacity") == 0 ||
			strcmp(name, "stroke-opacity") == 0) {
		r.low = 0;
		r.high = 1;
	} else if (strcmp(name, "font-weight") == 0) {
		r.low = 1;
		r.high = 1000;
		r.whole = true;
	} else if (in_list(" orphans widows column-count ", name)) {
		r.low = 1;
		r.whole = true;
	} else if (in_list(" z-index order grid-row-start grid-row-end "
			"grid-column-start grid-column-end ", name)) {
		r.whole = true;
	} else if (strncmp(name, "padding-", 8) == 0 ||
			strncmp(name, "border-", 7) == 0 ||
			strncmp(name, "min-", 4) == 0 ||
			strncmp(name, "max-", 4) == 0 ||
			strncmp(name, "grid-", 5) == 0 ||
			in_list(" width height font-size line-height "
			"outline-width column-width column-gap row-gap "
			"column-rule-width flex-grow flex-shrink flex-basis "
			"background-size mask-size font-stretch "
			"font-size-adjust ", name)) {
		r.low = 0;
	}
	return r;
}

/** Bring a number into its range. */
static double limit(double v, const struct range *r)
{
	if (r->whole)
		v = floor(v + 0.5);
	return fmax(r->low, fmin(r->high, v));
}

/** Put two lists of pieces of the same form together. */
static bool mix_pieces(FILE *f, const struct piece *a, const struct piece *b,
		size_t count, double p, enum css_mix mix,
		const struct range *range)
{
	double c[4];
	size_t i;

	for (i = 0; i < count; i++, a++, b++) {
		bool zero_a = a->kind == NUMBER && a->v[0] == 0;
		bool zero_b = b->kind == NUMBER && b->v[0] == 0;
		enum piece_kind kind = a->kind;

		if (a->kind != b->kind) {
			if (b->kind == LENGTH && zero_a)
				kind = LENGTH;
			else if (a->kind != LENGTH || zero_b == false)
				return false;
		}
		if (i > 0 && (kind != WORD || strchr(",/", *a->s) == NULL) &&
				kind != END && a[-1].kind != FUNCTION &&
				(a[-1].kind != WORD || *a[-1].s != ','))
			fputc(' ', f);
		else if (i > 0 && kind == WORD && *a->s == '/')
			fputc(' ', f);
		switch (kind) {
		case NUMBER:
			put_number(f, limit(mix_number(a->v[0], b->v[0], p,
					mix), range), "");
			break;
		case LENGTH:
			c[0] = mix_number(a->v[0], b->v[0], p, mix);
			c[1] = mix_number(a->v[1], b->v[1], p, mix);
			if (range->low == 0 && c[0] <= 0 && c[1] <= 0)
				c[0] = c[1] = 0;
			if (a->v[2] == 1 && b->v[2] == 1)
				put_number(f, c[1], "%");
			else if ((a->v[2] != 0 || b->v[2] != 0) &&
					fabs(c[1]) < 1e-6)
				fprintf(f, "calc(0%% + %.7gpx)", c[0]);
			else
				put_length(f, c[0], c[1]);
			break;
		case ANGLE:
			put_number(f, mix_number(a->v[0], b->v[0], p, mix) *
					180 / M_PI, "deg");
			break;
		case FLEX:
			put_number(f, fmax(0, mix_number(a->v[0], b->v[0], p,
					mix)), "fr");
			break;
		case COLOR:
			mix_color(a->v, b->v, p, mix, c);
			put_color(f, c);
			break;
		case WORD:
		case FUNCTION:
		case END:
			if (a->length != b->length || strncmp(a->s, b->s,
					a->length) != 0)
				return false;
			fwrite(a->s, 1, a->length, f);
			if (kind == WORD && *a->s == ',')
				fputc(' ', f);
			break;
		}
	}
	return true;
}

/** Put two simple values together. */
static bool mix_simple(FILE *f, const struct pieces *a, const struct pieces *b,
		double p, enum css_mix mix, const struct range *range)
{
	size_t i;
	bool number = false;

	if (a->count != b->count)
		return false;
	for (i = 0; i < a->count; i++)
		number |= a->list[i].kind < WORD;
	return number && mix_pieces(f, a->list, b->list, a->count, p, mix,
			range);
}

/** Get the number of items between commas. */
static size_t count_items(const struct pieces *v)
{
	size_t i, n = 1;
	int depth = 0;

	for (i = 0; i < v->count; i++) {
		depth += v->list[i].kind == FUNCTION;
		depth -= v->list[i].kind == END;
		n += depth == 0 && v->list[i].kind == WORD &&
				*v->list[i].s == ',';
	}
	return n;
}

/** Get an item of a list. */
static struct pieces get_item(const struct pieces *v, size_t index)
{
	struct pieces out = { v->list, 0 };
	size_t i;
	int depth = 0;

	for (i = 0; i < v->count; i++) {
		depth += v->list[i].kind == FUNCTION;
		depth -= v->list[i].kind == END;
		if (depth == 0 && v->list[i].kind == WORD &&
				*v->list[i].s == ',') {
			if (index-- == 0)
				break;
			out.list = &v->list[i + 1];
		}
	}
	out.count = &v->list[i] - out.list;
	return out;
}

/** Put two lists together that are repeated to the same length. */
static bool mix_repeated(FILE *f, const struct pieces *a,
		const struct pieces *b, double p, enum css_mix mix,
		const struct range *range)
{
	size_t na = count_items(a), nb = count_items(b), n = na, i;
	struct pieces x, y;

	while (n % nb != 0 && n < 1000)
		n += na;
	for (i = 0; i < n; i++) {
		x = get_item(a, i % na);
		y = get_item(b, i % nb);
		if (i > 0)
			fprintf(f, ", ");
		if (mix_simple(f, &x, &y, p, mix, range) == false && (x.count
				!= 1 || y.count != 1 || mix_pieces(f, x.list,
				y.list, 1, p, mix, range) == false))
			return false;
	}
	return true;
}

/** A shadow */
struct shadow {
	double length[4]; /**< place, blur and spread */
	double color[4];
	bool inset;
};

/** Read an item of a list of shadows. */
static bool read_shadow(const struct pieces *item, struct shadow *s)
{
	size_t i, n = 0;

	memset(s, 0, sizeof(*s));
	s->color[3] = 1;
	for (i = 0; i < item->count; i++) {
		if (item->list[i].kind == COLOR)
			memcpy(s->color, item->list[i].v, sizeof(s->color));
		else if (item->list[i].kind == WORD && item->list[i].length ==
				5 && strncmp(item->list[i].s, "inset", 5) == 0)
			s->inset = true;
		else if (item->list[i].kind <= LENGTH && n < 4)
			s->length[n++] = item->list[i].v[0];
		else
			return false;
	}
	return n >= 2;
}

/** Whether a value is the word none. */
static bool is_none(const struct pieces *v)
{
	return v->count == 1 && v->list[0].kind == WORD &&
			v->list[0].length == 4 &&
			strncmp(v->list[0].s, "none", 4) == 0;
}

/** Put two lists of shadows together. */
static bool mix_shadows(FILE *f, const char *text_a, const char *text_b,
		const struct pieces *a, const struct pieces *b, double p,
		enum css_mix mix, bool box)
{
	size_t na = is_none(a) ? 0 : count_items(a), i, k;
	size_t nb = is_none(b) ? 0 : count_items(b);
	struct shadow x, y;
	struct pieces item;
	double c[4];

	if (na == 0 && nb == 0)
		return false;
	if (mix == CSS_MIX_ADD) {
		fprintf(f, "%s%s%s", na == 0 ? "" : text_a, na == 0 || nb ==
				0 ? "" : ", ", nb == 0 ? "" : text_b);
		return true;
	}
	for (i = 0; i < na || i < nb; i++) {
		if (i < na) {
			item = get_item(a, i);
			if (read_shadow(&item, &x) == false)
				return false;
		}
		if (i < nb) {
			item = get_item(b, i);
			if (read_shadow(&item, &y) == false)
				return false;
		}
		if (i >= na || i >= nb) {
			struct shadow *empty = i >= na ? &x : &y;

			memset(empty, 0, sizeof(*empty));
			empty->inset = i >= na ? y.inset : x.inset;
		}
		if (x.inset != y.inset)
			return false;
		mix_color(x.color, y.color, p, mix, c);
		fprintf(f, "%s", i > 0 ? ", " : "");
		put_color(f, c);
		for (k = 0; k < (box ? 4 : 3); k++) {
			c[0] = mix_number(x.length[k], y.length[k], p, mix);
			fputc(' ', f);
			put_length(f, k == 2 ? fmax(0, c[0]) : c[0], 0);
		}
		if (x.inset)
			fprintf(f, " inset");
	}
	return true;
}

/** Put two values of aspect-ratio together. */
static bool mix_ratio(FILE *f, const struct pieces *a, const struct pieces *b,
		double p, enum css_mix mix)
{
	const struct pieces *v[2] = { a, b };
	double ratio[2];
	size_t i, k, n;

	if (mix != CSS_MIX_BETWEEN || a->count != b->count)
		return false;
	for (i = 0; i < 2; i++) {
		double number[2] = { 1, 1 };

		for (n = k = 0; k < v[i]->count; k++) {
			if (v[i]->list[k].kind == NUMBER && n < 2)
				number[n++] = v[i]->list[k].v[0];
			else if (v[i]->list[k].kind != WORD)
				return false;
		}
		if (n == 0 || number[0] <= 0 || number[1] <= 0)
			return false;
		ratio[i] = log(number[0] / number[1]);
	}
	if (a->list[0].kind != b->list[0].kind)
		return false;
	if (a->list[0].kind == WORD)
		fprintf(f, "auto ");
	put_number(f, exp(ratio[0] + (ratio[1] - ratio[0]) * p), " / 1");
	return true;
}

/** What a function of transform does */
enum transform_kind {
	MATRIX,
	MATRIX_3D,
	TRANSLATE,
	SCALE,
	ROTATE,
	SKEW,
	SKEW_X,
	SKEW_Y,
	PERSPECTIVE
};

/** A function of transform. The arguments that are missing are filled in. */
struct function {
	enum transform_kind kind;
	bool deep; /**< not flat */
	double v[16]; /**< arguments, angles in radians */
	double percent[2]; /**< percentages of a move */
};

#define MAX_FUNCTIONS 32

/** The functions of a transform */
struct transform {
	struct function list[MAX_FUNCTIONS];
	size_t count;
};

static const struct {
	const char *name;
	enum transform_kind kind;
	bool deep;
	int axis; /**< axis that the argument is for, or -1 */
} functions[] = {
	{ "matrix", MATRIX, false, -1 }, { "matrix3d", MATRIX_3D, true, -1 },
	{ "translate", TRANSLATE, false, -1 },
	{ "translate3d", TRANSLATE, true, -1 },
	{ "translateX", TRANSLATE, false, 0 },
	{ "translateY", TRANSLATE, false, 1 },
	{ "translateZ", TRANSLATE, true, 2 }, { "scale", SCALE, false, -1 },
	{ "scale3d", SCALE, true, -1 }, { "scaleX", SCALE, false, 0 },
	{ "scaleY", SCALE, false, 1 }, { "scaleZ", SCALE, true, 2 },
	{ "rotate", ROTATE, false, 2 }, { "rotateZ", ROTATE, false, 2 },
	{ "rotateX", ROTATE, true, 0 }, { "rotateY", ROTATE, true, 1 },
	{ "rotate3d", ROTATE, true, -1 }, { "skew", SKEW, false, -1 },
	{ "skewX", SKEW_X, false, 0 }, { "skewY", SKEW_Y, false, 1 },
	{ "perspective", PERSPECTIVE, true, -1 }
};

/** Fill in one function of a transform from its arguments. */
static void fill_function(struct function *out, int which,
		const struct piece *args, size_t count)
{
	int axis = functions[which].axis;
	size_t i;

	memset(out, 0, sizeof(*out));
	out->kind = functions[which].kind;
	out->deep = functions[which].deep;
	switch (out->kind) {
	case MATRIX:
		out->v[0] = out->v[5] = out->v[10] = out->v[15] = 1;
		for (i = 0; i < 6 && i < count; i++)
			out->v[i < 4 ? i / 2 * 4 + i % 2 : 8 + i] =
					args[i].v[0];
		break;
	case SCALE:
		out->v[0] = out->v[1] = out->v[2] = 1;
		if (axis >= 0 && count > 0) {
			out->v[axis] = args[0].v[0];
			break;
		}
		for (i = 0; i < 3 && i < count; i++)
			out->v[i] = args[i].v[0];
		if (count == 1)
			out->v[1] = out->v[0];
		break;
	case ROTATE:
		if (axis >= 0) {
			out->v[axis] = 1;
			out->v[3] = count > 0 ? args[0].v[0] : 0;
			break;
		}
		for (i = 0; i < 4 && i < count; i++)
			out->v[i] = args[i].v[0];
		break;
	case TRANSLATE:
		for (i = 0; i < 3 && i < count; i++) {
			int to = axis >= 0 ? axis : (int)i;

			out->v[to] = args[i].v[0];
			if (to < 2)
				out->percent[to] = args[i].v[1];
		}
		break;
	case PERSPECTIVE:
		out->v[0] = count > 0 && args[0].kind <= LENGTH ?
				1 / fmax(1, args[0].v[0]) : 0;
		break;
	default:
		for (i = 0; i < 16 && i < count; i++)
			out->v[i] = args[i].v[0];
		break;
	}
}

/** Read a transform. */
static bool read_transform(const struct pieces *v, struct transform *out)
{
	struct piece args[16];
	size_t i = 0, n;
	int which;

	out->count = 0;
	if (is_none(v))
		return true;
	while (i < v->count) {
		const struct piece *f = &v->list[i++];

		if (f->kind != FUNCTION || out->count == MAX_FUNCTIONS)
			return false;
		for (which = 0; which < (int)(sizeof(functions) /
				sizeof(functions[0])); which++)
			if (strlen(functions[which].name) == f->length - 1 &&
					strncmp(functions[which].name, f->s,
					f->length - 1) == 0)
				break;
		if (which == sizeof(functions) / sizeof(functions[0]))
			return false;
		for (n = 0; i < v->count && v->list[i].kind != END; i++) {
			if (v->list[i].kind == FUNCTION)
				return false;
			if (v->list[i].kind == WORD && *v->list[i].s == ',')
				continue;
			if (n < 16)
				args[n++] = v->list[i];
		}
		i++;
		fill_function(&out->list[out->count++], which, args, n);
	}
	return true;
}

/** Make the matrix that changes nothing. Columns come one after another. */
static void identity(double m[16])
{
	int i;

	for (i = 0; i < 16; i++)
		m[i] = i % 5 == 0;
}

/** Multiply a matrix by another one on its right side. */
static void multiply(double m[16], const double by[16])
{
	double out[16];
	int row, column, i;

	for (column = 0; column < 4; column++) {
		for (row = 0; row < 4; row++) {
			out[column * 4 + row] = 0;
			for (i = 0; i < 4; i++)
				out[column * 4 + row] += m[i * 4 + row] *
						by[column * 4 + i];
		}
	}
	memcpy(m, out, sizeof(out));
}

/** Make a turn from a quaternion: x, y, z, w. */
static void turn_matrix(const double q[4], double m[16])
{
	double x = q[0], y = q[1], z = q[2], w = q[3];

	identity(m);
	m[0] = 1 - 2 * (y * y + z * z);
	m[1] = 2 * (x * y + z * w);
	m[2] = 2 * (x * z - y * w);
	m[4] = 2 * (x * y - z * w);
	m[5] = 1 - 2 * (x * x + z * z);
	m[6] = 2 * (y * z + x * w);
	m[8] = 2 * (x * z + y * w);
	m[9] = 2 * (y * z - x * w);
	m[10] = 1 - 2 * (x * x + y * y);
}

/** Get the quaternion of a turn around an axis. */
static void axis_quaternion(const double v[4], double q[4])
{
	double length = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	double s = length == 0 ? 0 : sin(v[3] / 2) / length;
	int i;

	for (i = 0; i < 3; i++)
		q[i] = v[i] * s;
	q[3] = length == 0 ? 1 : cos(v[3] / 2);
}

/** Get a quaternion between two of them. */
static void mix_quaternion(const double a[4], const double b[4], double p,
		double out[4])
{
	double dot = 0, angle, w, scale;
	int i;

	for (i = 0; i < 4; i++)
		dot += a[i] * b[i];
	dot = fmax(-1, fmin(1, dot));
	if (fabs(dot) >= 1 - 1e-12) {
		memcpy(out, a, 4 * sizeof(*out));
		return;
	}
	angle = acos(dot);
	w = sin(p * angle) / sqrt(1 - dot * dot);
	scale = cos(p * angle) - dot * w;
	for (i = 0; i < 4; i++)
		out[i] = a[i] * scale + b[i] * w;
}

/** Get the matrix of a function. */
static void function_matrix(const struct function *t, const double size[2],
		double m[16])
{
	double q[4];

	identity(m);
	switch (t->kind) {
	case MATRIX:
	case MATRIX_3D:
		memcpy(m, t->v, 16 * sizeof(*m));
		break;
	case TRANSLATE:
		m[12] = t->v[0] + t->percent[0] * size[0] / 100;
		m[13] = t->v[1] + t->percent[1] * size[1] / 100;
		m[14] = t->v[2];
		break;
	case SCALE:
		m[0] = t->v[0];
		m[5] = t->v[1];
		m[10] = t->v[2];
		break;
	case ROTATE:
		axis_quaternion(t->v, q);
		turn_matrix(q, m);
		break;
	case SKEW:
		m[4] = tan(t->v[0]);
		m[1] = tan(t->v[1]);
		break;
	case SKEW_X:
		m[4] = tan(t->v[0]);
		break;
	case SKEW_Y:
		m[1] = tan(t->v[0]);
		break;
	case PERSPECTIVE:
		m[11] = -t->v[0];
		break;
	}
}

/** The parts of a matrix */
struct parts {
	double move[3];
	double scale[3];
	double skew[3]; /**< xy, xz, yz */
	double perspective[4];
	double turn[4]; /**< quaternion, or the angle of a flat matrix */
	double rest[4]; /**< what is left of a flat matrix */
};

/** Whether a matrix is flat. */
static bool is_flat(const double m[16])
{
	static const int zero[] = { 2, 3, 6, 7, 8, 9, 11, 14 };
	size_t i;

	for (i = 0; i < sizeof(zero) / sizeof(zero[0]); i++)
		if (fabs(m[zero[i]]) > 1e-9)
			return false;
	return fabs(m[10] - 1) < 1e-9 && fabs(m[15] - 1) < 1e-9;
}

/** Take a flat matrix apart, as css-transforms-1 says. */
static bool take_apart_flat(const double m[16], struct parts *out)
{
	double r[4] = { m[0], m[1], m[4], m[5] };
	double det = r[0] * r[3] - r[1] * r[2];

	if (fabs(det) < 1e-12)
		return false;
	out->move[0] = m[12];
	out->move[1] = m[13];
	out->scale[0] = hypot(r[0], r[1]);
	if (out->scale[0] < 1e-12)
		return false;
	if (det < 0 && r[0] < r[3])
		out->scale[0] = -out->scale[0];
	out->scale[1] = det / out->scale[0];
	r[0] /= out->scale[0];
	r[1] /= out->scale[0];
	out->turn[0] = atan2(r[1], r[0]);
	out->rest[0] = 1;
	out->rest[1] = 0;
	out->rest[2] = (r[0] * r[2] + r[1] * r[3]) / out->scale[1];
	out->rest[3] = 1;
	return true;
}

/** Put the parts of a flat matrix together. */
static void put_together_flat(const struct parts *v, double m[16])
{
	double c = cos(v->turn[0]), s = sin(v->turn[0]);
	int i;

	identity(m);
	for (i = 0; i < 2; i++) {
		double x = v->rest[i * 2], y = v->rest[i * 2 + 1];

		m[i * 4] = (c * x - s * y) * v->scale[i];
		m[i * 4 + 1] = (s * x + c * y) * v->scale[i];
	}
	m[12] = v->move[0];
	m[13] = v->move[1];
}

/** Find the matrix that undoes another one. */
static bool invert(const double in[16], double out[16])
{
	double a[4][8], pivot, by;
	int row, column, i, best;

	for (row = 0; row < 4; row++)
		for (column = 0; column < 8; column++)
			a[row][column] = column < 4 ? in[column * 4 + row] :
					column - 4 == row;
	for (column = 0; column < 4; column++) {
		best = column;
		for (row = column + 1; row < 4; row++)
			if (fabs(a[row][column]) > fabs(a[best][column]))
				best = row;
		pivot = a[best][column];
		if (fabs(pivot) < 1e-12)
			return false;
		for (i = 0; i < 8; i++) {
			by = a[best][i];
			a[best][i] = a[column][i];
			a[column][i] = by / pivot;
		}
		for (row = 0; row < 4; row++) {
			by = a[row][column];
			for (i = 0; i < 8 && row != column; i++)
				a[row][i] -= by * a[column][i];
		}
	}
	for (row = 0; row < 4; row++)
		for (column = 0; column < 4; column++)
			out[column * 4 + row] = a[row][column + 4];
	return true;
}

/** Get the sum of the products of two vectors. */
static double dot(const double a[3], const double b[3])
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/** Get the quaternion of a turn. */
static void matrix_quaternion(double r[3][3], double q[4])
{
	double t = r[0][0] + r[1][1] + r[2][2], s;

	if (t > 0) {
		s = 0.5 / sqrt(t + 1);
		q[3] = 0.25 / s;
		q[0] = (r[1][2] - r[2][1]) * s;
		q[1] = (r[2][0] - r[0][2]) * s;
		q[2] = (r[0][1] - r[1][0]) * s;
	} else if (r[0][0] > r[1][1] && r[0][0] > r[2][2]) {
		s = 2 * sqrt(1 + r[0][0] - r[1][1] - r[2][2]);
		q[3] = (r[1][2] - r[2][1]) / s;
		q[0] = 0.25 * s;
		q[1] = (r[1][0] + r[0][1]) / s;
		q[2] = (r[2][0] + r[0][2]) / s;
	} else if (r[1][1] > r[2][2]) {
		s = 2 * sqrt(1 + r[1][1] - r[0][0] - r[2][2]);
		q[3] = (r[2][0] - r[0][2]) / s;
		q[0] = (r[1][0] + r[0][1]) / s;
		q[1] = 0.25 * s;
		q[2] = (r[2][1] + r[1][2]) / s;
	} else {
		s = 2 * sqrt(1 + r[2][2] - r[0][0] - r[1][1]);
		q[3] = (r[0][1] - r[1][0]) / s;
		q[0] = (r[2][0] + r[0][2]) / s;
		q[1] = (r[2][1] + r[1][2]) / s;
		q[2] = 0.25 * s;
	}
}

/** Take a matrix apart, as css-transforms-2 says. */
static bool take_apart(const double in[16], struct parts *out)
{
	double m[16], p[16], undo[16], r[3][3], cross[3];
	int i, k;

	if (in[15] == 0)
		return false;
	for (i = 0; i < 16; i++)
		m[i] = in[i] / in[15];
	memcpy(p, m, sizeof(p));
	p[3] = p[7] = p[11] = 0;
	p[15] = 1;
	if (invert(p, undo) == false)
		return false;
	for (i = 0; i < 4; i++) {
		out->perspective[i] = 0;
		for (k = 0; k < 4; k++)
			out->perspective[i] += undo[i * 4 + k] * m[k * 4 + 3];
	}
	for (i = 0; i < 3; i++) {
		out->move[i] = m[12 + i];
		for (k = 0; k < 3; k++)
			r[i][k] = m[i * 4 + k];
	}
	out->scale[0] = sqrt(dot(r[0], r[0]));
	for (k = 0; k < 3; k++)
		r[0][k] /= out->scale[0];
	out->skew[0] = dot(r[0], r[1]);
	for (k = 0; k < 3; k++)
		r[1][k] -= r[0][k] * out->skew[0];
	out->scale[1] = sqrt(dot(r[1], r[1]));
	for (k = 0; k < 3; k++)
		r[1][k] /= out->scale[1];
	out->skew[0] /= out->scale[1];
	out->skew[1] = dot(r[0], r[2]);
	for (k = 0; k < 3; k++)
		r[2][k] -= r[0][k] * out->skew[1];
	out->skew[2] = dot(r[1], r[2]);
	for (k = 0; k < 3; k++)
		r[2][k] -= r[1][k] * out->skew[2];
	out->scale[2] = sqrt(dot(r[2], r[2]));
	for (k = 0; k < 3; k++)
		r[2][k] /= out->scale[2];
	out->skew[1] /= out->scale[2];
	out->skew[2] /= out->scale[2];
	for (i = 0; i < 3; i++)
		cross[i] = r[1][(i + 1) % 3] * r[2][(i + 2) % 3] -
				r[1][(i + 2) % 3] * r[2][(i + 1) % 3];
	if (dot(r[0], cross) < 0) {
		for (i = 0; i < 3; i++) {
			out->scale[i] = -out->scale[i];
			for (k = 0; k < 3; k++)
				r[i][k] = -r[i][k];
		}
	}
	matrix_quaternion(r, out->turn);
	return isfinite(out->scale[2]) && isfinite(out->turn[3]);
}

/** Put the parts of a matrix together. */
static void put_together(const struct parts *v, double m[16])
{
	double by[16];
	int i;

	identity(m);
	for (i = 0; i < 4; i++)
		m[i * 4 + 3] = v->perspective[i];
	identity(by);
	for (i = 0; i < 3; i++)
		by[12 + i] = v->move[i];
	multiply(m, by);
	turn_matrix(v->turn, by);
	multiply(m, by);
	identity(by);
	by[9] = v->skew[2];
	multiply(m, by);
	identity(by);
	by[8] = v->skew[1];
	multiply(m, by);
	identity(by);
	by[4] = v->skew[0];
	multiply(m, by);
	identity(by);
	for (i = 0; i < 3; i++)
		by[i * 5] = v->scale[i];
	multiply(m, by);
}

/** Put two matrices together. */
static bool mix_matrix(const double a[16], const double b[16], double p,
		enum css_mix mix, double out[16])
{
	struct parts x, y, r;
	bool flat = is_flat(a) && is_flat(b);
	double *u = (double *)&x, *v = (double *)&y, *w = (double *)&r;
	double whole = 2 * M_PI;
	size_t i;

	memset(&x, 0, sizeof(x));
	memset(&y, 0, sizeof(y));
	if (flat ? take_apart_flat(a, &x) == false ||
			take_apart_flat(b, &y) == false :
			take_apart(a, &x) == false ||
			take_apart(b, &y) == false)
		return false;
	if (flat && mix == CSS_MIX_BETWEEN) {
		if ((x.scale[0] < 0 && y.scale[1] < 0) ||
				(x.scale[1] < 0 && y.scale[0] < 0)) {
			x.scale[0] = -x.scale[0];
			x.scale[1] = -x.scale[1];
			x.turn[0] += x.turn[0] < 0 ? M_PI : -M_PI;
		}
		if (x.turn[0] - y.turn[0] > M_PI)
			x.turn[0] -= whole;
		else if (y.turn[0] - x.turn[0] > M_PI)
			y.turn[0] -= whole;
	}
	for (i = 0; i < sizeof(x) / sizeof(double); i++)
		w[i] = mix_number(u[i], v[i], p, mix);
	if (mix != CSS_MIX_BETWEEN) {
		for (i = 0; i < 3; i++)
			r.scale[i] -= 1;
		r.perspective[3] -= flat ? 0 : 1;
		r.rest[0] -= 1;
		r.rest[3] -= 1;
	}
	if (flat) {
		put_together_flat(&r, out);
		return true;
	}
	if (mix == CSS_MIX_BETWEEN) {
		mix_quaternion(x.turn, y.turn, p, r.turn);
	} else {
		const double *q = x.turn, *t = y.turn;

		r.turn[0] = q[3] * t[0] + q[0] * t[3] + q[1] * t[2] -
				q[2] * t[1];
		r.turn[1] = q[3] * t[1] - q[0] * t[2] + q[1] * t[3] +
				q[2] * t[0];
		r.turn[2] = q[3] * t[2] + q[0] * t[1] - q[1] * t[0] +
				q[2] * t[3];
		r.turn[3] = q[3] * t[3] - q[0] * t[0] - q[1] * t[1] -
				q[2] * t[2];
	}
	put_together(&r, out);
	return true;
}

/** Write a matrix. */
static void put_matrix(FILE *f, const double m[16])
{
	bool flat = is_flat(m);
	int i;

	fprintf(f, flat ? "matrix(" : "matrix3d(");
	for (i = 0; i < 16; i++)
		if (flat == false || i < 2 || i == 4 || i == 5 || i == 12 ||
				i == 13) {
			if (i > 0)
				fprintf(f, ", ");
			fprintf(f, "%.9g", fabs(m[i]) < 1e-10 ? 0 : m[i]);
		}
	fputc(')', f);
}

/** Write a function of a transform. */
static void put_function(FILE *f, const struct function *t)
{
	int i;

	switch (t->kind) {
	case MATRIX:
	case MATRIX_3D:
		put_matrix(f, t->v);
		return;
	case TRANSLATE:
		fprintf(f, t->deep ? "translate3d(" : "translate(");
		for (i = 0; i < (t->deep ? 3 : 2); i++) {
			fprintf(f, i > 0 ? ", " : "");
			put_length(f, t->v[i], i < 2 ? t->percent[i] : 0);
		}
		break;
	case SCALE:
		fprintf(f, t->deep ? "scale3d(" : "scale(");
		for (i = 0; i < (t->deep ? 3 : 2); i++) {
			fprintf(f, i > 0 ? ", " : "");
			put_number(f, t->v[i], "");
		}
		break;
	case ROTATE:
		if (t->deep) {
			fprintf(f, "rotate3d(");
			for (i = 0; i < 3; i++)
				put_number(f, t->v[i], ", ");
		} else {
			fprintf(f, "rotate(");
		}
		put_number(f, t->v[3] * 180 / M_PI, "deg");
		break;
	case SKEW:
		fprintf(f, "skew(");
		put_number(f, t->v[0] * 180 / M_PI, "deg, ");
		put_number(f, t->v[1] * 180 / M_PI, "deg");
		break;
	case SKEW_X:
	case SKEW_Y:
		fprintf(f, t->kind == SKEW_X ? "skewX(" : "skewY(");
		put_number(f, t->v[0] * 180 / M_PI, "deg");
		break;
	case PERSPECTIVE:
		fprintf(f, "perspective(");
		if (t->v[0] <= 0)
			fprintf(f, "none");
		else
			put_number(f, 1 / t->v[0], "px");
		break;
	}
	fputc(')', f);
}

/** Make the function that does nothing, for another function. */
static void neutral(const struct function *like, struct function *out)
{
	memset(out, 0, sizeof(*out));
	out->kind = like->kind;
	out->deep = like->deep;
	if (like->kind == SCALE)
		out->v[0] = out->v[1] = out->v[2] = 1;
	if (like->kind == ROTATE)
		memcpy(out->v, like->v, 3 * sizeof(*out->v));
	if (like->kind == MATRIX || like->kind == MATRIX_3D)
		identity(out->v);
}

/** Put two turns together. */
static void mix_turn(const struct function *a, const struct function *b,
		double p, enum css_mix mix, struct function *out)
{
	double q[4], r[4], t[4], la, lb, s;
	int i;

	*out = *b;
	out->deep = a->deep || b->deep;
	la = sqrt(dot(a->v, a->v));
	lb = sqrt(dot(b->v, b->v));
	if (la == 0 || lb == 0 || a->v[3] == 0 || b->v[3] == 0 ||
			dot(a->v, b->v) / (la * lb) > 1 - 1e-9) {
		if (lb == 0 || (b->v[3] == 0 && la != 0))
			memcpy(out->v, a->v, 3 * sizeof(*q));
		out->v[3] = mix_number(la == 0 ? 0 : a->v[3], lb == 0 ? 0 :
				b->v[3], p, mix);
		return;
	}
	axis_quaternion(a->v, q);
	axis_quaternion(b->v, r);
	if (mix == CSS_MIX_BETWEEN) {
		mix_quaternion(q, r, p, t);
	} else {
		t[0] = q[3] * r[0] + q[0] * r[3] + q[1] * r[2] - q[2] * r[1];
		t[1] = q[3] * r[1] - q[0] * r[2] + q[1] * r[3] + q[2] * r[0];
		t[2] = q[3] * r[2] + q[0] * r[1] - q[1] * r[0] + q[2] * r[3];
		t[3] = q[3] * r[3] - q[0] * r[0] - q[1] * r[1] - q[2] * r[2];
	}
	t[3] = fmax(-1, fmin(1, t[3]));
	out->v[3] = 2 * acos(t[3]);
	s = sqrt(1 - t[3] * t[3]);
	for (i = 0; i < 3; i++)
		out->v[i] = s < 1e-9 ? i == 2 : t[i] / s;
}

/** Put two functions of the same kind together. */
static bool mix_function(const struct function *a, const struct function *b,
		double p, enum css_mix mix, struct function *out)
{
	int i;

	if (a->kind == ROTATE) {
		mix_turn(a, b, p, mix, out);
		return true;
	}
	*out = *b;
	out->deep = a->deep || b->deep;
	if (a->kind == MATRIX || a->kind == MATRIX_3D)
		return mix_matrix(a->v, b->v, p, mix, out->v);
	for (i = 0; i < 4; i++)
		out->v[i] = mix_number(a->v[i], b->v[i], p, mix);
	for (i = 0; i < 2; i++)
		out->percent[i] = mix_number(a->percent[i], b->percent[i], p,
				mix);
	if (a->kind == SCALE && mix != CSS_MIX_BETWEEN)
		for (i = 0; i < 3; i++)
			out->v[i] -= 1;
	if (a->kind == PERSPECTIVE)
		out->v[0] = fmax(0, fmin(1, out->v[0]));
	return true;
}

/** Whether two functions can be put together without matrices. */
static bool same_kind(const struct function *a, const struct function *b)
{
	return a->kind == b->kind || (a->kind <= MATRIX_3D &&
			b->kind <= MATRIX_3D);
}

/** Put two transforms together. */
static bool mix_transform(FILE *f, const char *text_a, const char *text_b,
		const struct pieces *a, const struct pieces *b, double p,
		enum css_mix mix, const double size[2])
{
	struct transform x, y;
	struct function none, out;
	double m[3][16], by[16];
	size_t i, k;

	if (read_transform(a, &x) == false || read_transform(b, &y) == false)
		return false;
	if (x.count == 0 && y.count == 0)
		return false;
	if (mix == CSS_MIX_ADD) {
		fprintf(f, "%s%s%s", x.count == 0 ? "" : text_a, x.count == 0
				|| y.count == 0 ? "" : " ", y.count == 0 ? "" :
				text_b);
		return true;
	}
	for (i = 0; i < x.count || i < y.count; i++) {
		if (i < x.count && i < y.count && same_kind(&x.list[i],
				&y.list[i]) == false)
			break;
		neutral(i < x.count ? &x.list[i] : &y.list[i], &none);
		if (mix_function(i < x.count ? &x.list[i] : &none, i < y.count
				? &y.list[i] : &none, p, mix, &out) == false)
			return false;
		if (i > 0)
			fputc(' ', f);
		put_function(f, &out);
	}
	if (i >= x.count && i >= y.count)
		return true;
	if (mix == CSS_MIX_ACCUMULATE)
		return false;
	identity(m[0]);
	identity(m[1]);
	for (k = i; k < x.count || k < y.count; k++) {
		if (k < x.count) {
			function_matrix(&x.list[k], size, by);
			multiply(m[0], by);
		}
		if (k < y.count) {
			function_matrix(&y.list[k], size, by);
			multiply(m[1], by);
		}
	}
	if (mix_matrix(m[0], m[1], p, mix, m[2]) == false)
		return false;
	if (i > 0)
		fputc(' ', f);
	put_matrix(f, m[2]);
	return true;
}

/** Read the value of translate, rotate or scale as a function. */
static bool read_single(const char *name, const struct pieces *v,
		struct function *out)
{
	static const char *const axes[] = { "x", "y", "z" };
	size_t from = 0;
	int which, i;

	for (which = 0; strcmp(functions[which].name, name) != 0; which++)
		;
	if (is_none(v)) {
		fill_function(out, which, NULL, 0);
		out->v[3] = 0;
		return true;
	}
	if (*name == 'r') {
		if (v->list[0].kind == WORD) {
			for (i = 0; i < 3 && strncmp(axes[i], v->list[0].s,
					v->list[0].length) != 0;)
				i++;
			if (i == 3 || v->count != 2)
				return false;
			which = strcmp(axes[i], "x") == 0 ? which + 2 :
					strcmp(axes[i], "y") == 0 ? which + 3 :
					which;
			from = 1;
		} else if (v->count == 4) {
			which += 4;
		}
	}
	for (i = 0; i < (int)v->count - (int)from; i++)
		if (v->list[from + i].kind >= WORD)
			return false;
	fill_function(out, which, v->list + from, v->count - from);
	if (*name != 'r')
		out->deep = v->count == 3;
	return true;
}

/** Put two values of translate, rotate or scale together. */
static bool mix_single(FILE *f, const char *name, const struct pieces *a,
		const struct pieces *b, double p, enum css_mix mix)
{
	struct function x, y, out;
	double length;
	int i;

	if ((is_none(a) && is_none(b)) || read_single(name, a, &x) == false ||
			read_single(name, b, &y) == false)
		return false;
	if (is_none(a))
		neutral(&y, &x);
	if (is_none(b))
		neutral(&x, &y);
	if (*name == 's' && mix == CSS_MIX_ADD) {
		out = y;
		out.deep = x.deep || y.deep;
		for (i = 0; i < 3; i++)
			out.v[i] = x.v[i] * y.v[i];
	} else if (mix_function(&x, &y, p, mix, &out) == false) {
		return false;
	}
	if (*name == 't') {
		put_length(f, out.v[0], out.percent[0]);
		if (out.deep || out.v[1] != 0 || out.percent[1] != 0) {
			fputc(' ', f);
			put_length(f, out.v[1], out.percent[1]);
		}
		if (out.deep) {
			fputc(' ', f);
			put_length(f, out.v[2], 0);
		}
	} else if (*name == 's') {
		put_number(f, out.v[0], "");
		if (out.deep || out.v[1] != out.v[0]) {
			fputc(' ', f);
			put_number(f, out.v[1], "");
		}
		if (out.deep) {
			fputc(' ', f);
			put_number(f, out.v[2], "");
		}
	} else {
		length = sqrt(dot(out.v, out.v));
		for (i = 0; i < 3 && length > 0; i++)
			out.v[i] /= length;
		if (out.deep && fabs(out.v[0]) < 1e-6 && fabs(out.v[1]) < 1e-6)
			out.v[3] = out.v[2] < 0 ? -out.v[3] : out.v[3];
		else if (out.deep)
			for (i = 0; i < 3; i++)
				put_number(f, out.v[i], " ");
		put_number(f, out.v[3] * 180 / M_PI, "deg");
	}
	return true;
}

/** Functions of a filter and the argument that changes nothing */
static const struct {
	const char *name;
	double plain;
	const char *unit;
	double most;
} filters[] = {
	{ "blur(", 0, "px", INFINITY },
	{ "brightness(", 1, "", INFINITY },
	{ "contrast(", 1, "", INFINITY },
	{ "drop-shadow(", 0, NULL, 0 },
	{ "grayscale(", 0, "", 1 },
	{ "hue-rotate(", 0, "deg", INFINITY },
	{ "invert(", 0, "", 1 },
	{ "opacity(", 1, "", 1 },
	{ "saturate(", 1, "", INFINITY },
	{ "sepia(", 0, "", 1 }
};

/** Get the place of a function in the list of filters, -1 for others. */
static int find_filter(const struct piece *p)
{
	size_t i;

	for (i = 0; i < sizeof(filters) / sizeof(filters[0]); i++)
		if (p->kind == FUNCTION && p->length ==
				strlen(filters[i].name) && strncmp(p->s,
				filters[i].name, p->length) == 0)
			return i;
	return -1;
}

/** Get the number of pieces of a filter function and its end. */
static size_t filter_length(const struct pieces *v, size_t at)
{
	size_t i = at;
	int depth = 0;

	do {
		depth += v->list[i].kind == FUNCTION;
		depth -= v->list[i].kind == END;
		i++;
	} while (i < v->count && depth > 0);
	return i - at;
}

/** Get the argument of a filter function, with an angle in degrees. */
static bool read_filter(const struct piece *p, size_t count, double *v)
{
	if (count != 3 || p[1].kind >= COLOR)
		return count == 2;
	*v = p[1].v[0];
	if (p[1].kind == ANGLE)
		*v *= 180 / M_PI;
	else if (p[1].v[2] != 0)
		*v = p[1].v[1] / 100;
	return true;
}

/** Put two lists of filters together. */
static bool mix_filter(FILE *f, const char *text_a, const char *text_b,
		const struct pieces *a, const struct pieces *b, double p,
		enum css_mix mix)
{
	size_t i = 0, k = 0, na, nb, end_a = is_none(a) ? 0 : a->count;
	size_t end_b = is_none(b) ? 0 : b->count;
	int which, j;

	if (end_a == 0 && end_b == 0)
		return false;
	if (mix == CSS_MIX_ADD) {
		fprintf(f, "%s%s%s", end_a == 0 ? "" : text_a, end_a == 0 ||
				end_b == 0 ? "" : " ", end_b == 0 ? "" :
				text_b);
		return true;
	}
	while (i < end_a || k < end_b) {
		which = find_filter(i < end_a ? &a->list[i] : &b->list[k]);
		if (which < 0 || (k < end_b && find_filter(&b->list[k]) !=
				which))
			return false;
		na = i < end_a ? filter_length(a, i) : 0;
		nb = k < end_b ? filter_length(b, k) : 0;
		fprintf(f, "%s%s", i + k > 0 ? " " : "", filters[which].name);
		if (filters[which].unit == NULL) {
			struct shadow x = { { 0 }, { 0 }, false }, y = x;
			struct pieces item = { a->list + i + 1, na - 2 };
			double c[4];

			if (na > 0 && read_shadow(&item, &x) == false)
				return false;
			item.list = b->list + k + 1;
			item.count = nb - 2;
			if (nb > 0 && read_shadow(&item, &y) == false)
				return false;
			mix_color(x.color, y.color, p, mix, c);
			put_color(f, c);
			for (j = 0; j < 3; j++) {
				c[0] = mix_number(x.length[j], y.length[j], p,
						mix);
				fputc(' ', f);
				put_length(f, j == 2 ? fmax(0, c[0]) : c[0],
						0);
			}
		} else {
			double x = filters[which].plain, y = x, plain = x;
			bool angle = filters[which].unit[0] == 'd';

			if ((na > 0 && read_filter(&a->list[i], na, &x) ==
					false) || (nb > 0 && read_filter(
					&b->list[k], nb, &y) == false))
				return false;
			x = mix == CSS_MIX_BETWEEN ? mix_number(x, y, p, mix) :
					x + y - plain;
			put_number(f, angle ? x : fmax(0, fmin(
					filters[which].most, x)),
					filters[which].unit);
		}
		fputc(')', f);
		i += na;
		k += nb;
	}
	return true;
}

/** Put two values of visibility together. */
static bool mix_visibility(FILE *f, const char *a, const char *b, double p)
{
	bool visible_a = strcmp(a, "visible") == 0;
	bool visible_b = strcmp(b, "visible") == 0;

	if (visible_a == visible_b)
		return false;
	fprintf(f, "%s", p <= 0 ? a : p >= 1 ? b : "visible");
	return true;
}

/** Get the angle of a value of font-style. Returns false if it has none. */
static bool read_slant(const struct pieces *v, double *angle)
{
	const struct piece *p = v->list;

	*angle = 0;
	if (v->count == 1 && p->kind == WORD && p->length == 6 &&
			strncmp(p->s, "normal", 6) == 0)
		return true;
	if (p->kind != WORD || p->length != 7 || strncmp(p->s, "oblique", 7) !=
			0 || v->count > 2)
		return false;
	*angle = v->count == 1 ? 14 : p[1].v[0] * 180 / M_PI;
	return true;
}

/** Put two values of font-style together. */
static bool mix_slant(FILE *f, const struct pieces *a, const struct pieces *b,
		double p, enum css_mix mix)
{
	double from, to, angle;

	if (read_slant(a, &from) == false || read_slant(b, &to) == false)
		return false;
	angle = fmax(-90, fmin(90, mix_number(from, to, p, mix)));
	if (fabs(angle) < 1e-6) {
		fprintf(f, "normal");
	} else {
		fprintf(f, "oblique ");
		put_number(f, angle, "deg");
	}
	return true;
}

/** Find the last value of an axis, or NULL. */
static const struct piece *find_axis(const struct pieces *v,
		const struct piece *name)
{
	size_t i;

	for (i = v->count; i-- > 1; )
		if (v->list[i].kind == NUMBER && v->list[i - 1].length ==
				name->length && strncmp(v->list[i - 1].s,
				name->s, name->length) == 0)
			return &v->list[i];
	return NULL;
}

/** Put two values of font-variation-settings together. */
static bool mix_axes(FILE *f, const struct pieces *a, const struct pieces *b,
		double p, enum css_mix mix)
{
	const struct piece *to;
	const char *before = "";
	size_t i;

	for (i = 1; i < b->count; i++)
		if (b->list[i].kind == NUMBER && find_axis(a, &b->list[i - 1])
				== NULL)
			return false;
	for (i = 1; i < a->count; i++) {
		if (a->list[i].kind != NUMBER || find_axis(a, &a->list[i - 1])
				!= &a->list[i])
			continue;
		to = find_axis(b, &a->list[i - 1]);
		if (to == NULL)
			return false;
		fprintf(f, "%s%.*s ", before, (int) a->list[i - 1].length,
				a->list[i - 1].s);
		put_number(f, round(mix_number(a->list[i].v[0], to->v[0], p,
				mix) * 1e4) / 1e4, "");
		before = ", ";
	}
	return *before != '\0';
}

/** Put two values that were cut into pieces together. */
static bool mix_values(FILE *f, const char *name, const char *text_a,
		const char *text_b, const struct pieces *a,
		const struct pieces *b, double p, enum css_mix mix,
		const double size[2])
{
	struct range range = get_range(name);

	if (strcmp(name, "transform") == 0)
		return mix_transform(f, text_a, text_b, a, b, p, mix, size);
	if (strcmp(name, "translate") == 0 || strcmp(name, "rotate") == 0 ||
			strcmp(name, "scale") == 0)
		return mix_single(f, name, a, b, p, mix);
	if (strcmp(name, "box-shadow") == 0 || strcmp(name, "text-shadow") == 0)
		return mix_shadows(f, text_a, text_b, a, b, p, mix, *name ==
				'b');
	if (strcmp(name, "aspect-ratio") == 0)
		return mix_ratio(f, a, b, p, mix);
	if (strcmp(name, "filter") == 0 ||
			strcmp(name, "backdrop-filter") == 0)
		return mix_filter(f, text_a, text_b, a, b, p, mix);
	if (strcmp(name, "font-style") == 0)
		return mix_slant(f, a, b, p, mix);
	if (strcmp(name, "font-variation-settings") == 0)
		return mix_axes(f, a, b, p, mix);
	if (in_list(" background-position background-size mask-position "
			"mask-size ", name))
		return mix_repeated(f, a, b, p, mix, &range);
	if (range.whole && mix != CSS_MIX_BETWEEN)
		range.low = range.low == 1 ? 1 : range.low;
	return mix_simple(f, a, b, p, mix, &range);
}

/** Get a copy of a path() whose data is cut into pieces, not kept whole. */
static char *open_path(const char *s)
{
	char *copy = malloc(strlen(s) + 9), *to = copy;

	for (; copy != NULL && *s != '\0'; s++) {
		if (*s != '"') {
			*to++ = *s;
			continue;
		}
		memcpy(to, " ~ ", 3);
		to += 3;
	}
	if (copy != NULL)
		*to = '\0';
	return copy;
}

/** Mix two paths of clip-path. */
static char *mix_paths(const char *a, const char *b, double p, enum css_mix mix)
{
	char *open_a = open_path(a), *open_b = open_path(b), *out = NULL, *s;

	if (open_a != NULL && open_b != NULL)
		out = css_interpolate("path", open_a, open_b, p, mix, NULL);
	for (s = out; s != NULL && *s != '\0'; s++)
		if (*s == '~')
			*s = '"';
	free(open_a);
	free(open_b);
	return out;
}

/** Make the radii of a shape that are less than nothing 0. */
static void clamp_radii(char *s)
{
	char *end, *round = strstr(s, "round");
	bool inset = strncmp(s, "inset(", 6) == 0;

	if ((inset && round == NULL) || (inset == false && strncmp(s, "circle(",
			7) != 0 && strncmp(s, "ellipse(", 8) != 0))
		return;
	s = inset ? round : strchr(s, '(') + 1;
	end = inset ? strchr(s, ')') : strstr(s, "at");
	for (; s != end && *s != '\0'; s++)
		if (*s == '-' && s[1] >= '0' && s[1] <= '9' && s[-1] != 'e')
			for (; (*s >= '0' && *s <= '9') || *s == '-' ||
					*s == '.'; s++)
				*s = '0';
}

/* exported function documented in css/interpolate.h */
char *css_interpolate(const char *name, const char *a, const char *b, double p,
		enum css_mix mix, const double size[2])
{
	struct pieces x = { NULL, 0 }, y = { NULL, 0 };
	char *out = NULL;
	size_t length = 0;
	bool ok = false;
	FILE *f;

	if (isfinite(p) == false || strncmp(name, "--", 2) == 0 ||
			in_list(" background-image mask-image list-style-image content "
			"font-family grid-template-areas quotes cursor "
			"counter-reset counter-increment "
			"font-feature-settings ", name))
		return NULL;
	if (strcmp(name, "clip-path") == 0 && strncmp(a, "path(", 5) == 0 &&
			strncmp(b, "path(", 5) == 0)
		return mix_paths(a, b, p, mix);
	f = open_memstream(&out, &length);
	if (f == NULL)
		return NULL;
	if (strcmp(name, "visibility") == 0) {
		ok = mix == CSS_MIX_BETWEEN && mix_visibility(f, a, b, p);
	} else {
		ok = cut_value(a, &x) && cut_value(b, &y) && x.count > 0 &&
				y.count > 0 && mix_values(f, name, a, b, &x,
				&y, p, mix, size);
	}
	free(x.list);
	free(y.list);
	fclose(f);
	if (ok == false) {
		free(out);
		out = NULL;
	} else if (strcmp(name, "clip-path") == 0) {
		clamp_radii(out);
	}
	return out;
}
