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
 * Reader for the values that libcss gives as text.
 */

#include <inttypes.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "utils/utils.h"
#include "css/dump.h"
#include "css/utils.h"
#include "css/value.h"
#include "utils/errors.h"
#include "netsurf/plot_style.h"
#include "netsurf/layout.h"
#include "desktop/gui_internal.h"
#include "html/font.h"
#include "html/font_details.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/** What the numbers of a value depend on */
struct source {
	const css_computed_style *style;
	const css_unit_ctx *ctx;
	double base;
};

/** Units of lengths */
static const struct {
	const char *name;
	css_unit unit;
	double pixels;		/**< Pixels in it, 0 if that changes */
} units[] = {
	{ "px", CSS_UNIT_PX, 1 }, { "em", CSS_UNIT_EM, 0 },
	{ "rem", CSS_UNIT_REM, 0 }, { "vw", CSS_UNIT_VW, 0 },
	{ "vh", CSS_UNIT_VH, 0 }, { "vi", CSS_UNIT_VI, 0 },
	{ "vb", CSS_UNIT_VB, 0 }, { "vmin", CSS_UNIT_VMIN, 0 },
	{ "vmax", CSS_UNIT_VMAX, 0 }, { "ex", CSS_UNIT_EX, 0 },
	{ "ch", CSS_UNIT_CH, 0 }, { "lh", CSS_UNIT_LH, 0 },
	{ "rlh", CSS_UNIT_RLH, 0 }, { "cap", CSS_UNIT_CAP, 0 },
	{ "ic", CSS_UNIT_IC, 0 }, { "ric", CSS_UNIT_REM, 0 },
	{ "rex", CSS_UNIT_REX, 0 }, { "rch", CSS_UNIT_RCH, 0 },
	{ "rcap", CSS_UNIT_RCAP, 0 },
	{ "in", CSS_UNIT_IN, 96 }, { "cm", CSS_UNIT_CM, 96 / 2.54 },
	{ "mm", CSS_UNIT_MM, 96 / 25.4 }, { "q", CSS_UNIT_Q, 96 / 101.6 },
	{ "pt", CSS_UNIT_PT, 96 / 72.0 }, { "pc", CSS_UNIT_PC, 16 }
};

/** Go over spaces. */
static void skip(const char **text)
{
	while (**text == ' ')
		(*text)++;
}

/** Whether a character can be in a word. */
static bool is_name(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
			(c >= '0' && c <= '9') || c == '-' || c == '_' ||
			(c & 0x80) != 0;
}

/* exported function documented in css/value.h */
bool css_value_take(const char **text, char c)
{
	if (**text != c || c == '\0')
		return false;
	(*text)++;
	skip(text);
	return true;
}

/* exported function documented in css/value.h */
bool css_value_word(const char **text, const char *word)
{
	size_t length = strlen(word);

	if (strncmp(*text, word, length) != 0 || is_name((*text)[length]) ||
			(*text)[length] == '(')
		return false;
	*text += length;
	skip(text);
	return true;
}

/* exported function documented in css/value.h */
bool css_value_function(const char **text, const char *name)
{
	size_t length = strlen(name);

	if (strncmp(*text, name, length) != 0 || (*text)[length] != '(')
		return false;
	*text += length + 1;
	skip(text);
	return true;
}

/**
 * Read a decimal number, faster than strtod() for the usual short ones.
 *
 * \param s    text
 * \param end  updated to the first character after the number
 */
static double read_decimal(const char *s, char **end)
{
	static const double share[] = { 1, 10, 100, 1000, 10000, 100000 };
	const char *p = s;
	bool minus = *p == '-';
	int32_t value = 0, digits = 0, places = 0;

	if (*p == '-' || *p == '+')
		p++;
	for (; *p >= '0' && *p <= '9' && digits < 9; p++, digits++)
		value = value * 10 + *p - '0';
	if (*p == '.')
		for (p++; *p >= '0' && *p <= '9' && digits < 9 && places < 5;
				p++, digits++, places++)
			value = value * 10 + *p - '0';
	if (digits == 0 || (*p >= '0' && *p <= '9') || *p == '.' ||
			*p == 'e' || *p == 'E' || *p == 'x' || *p == 'X' ||
			p[-1] == '.')
		return strtod(s, end);
	*end = (char *) p;
	return (minus ? -value : value) / share[places];
}

/** Read a number with its unit. */
static bool read_number(const char **text, const struct source *from,
		struct css_amount *out)
{
	const char *p = *text;
	char *end;
	double value;
	size_t length = 0, i;

	if ((*p < '0' || *p > '9') && *p != '-' && *p != '.' && *p != '+')
		return false;
	value = read_decimal(p, &end);
	if (end == p)
		return false;
	p = end;
	out->percent = false;
	if (value <= 1e6 && (*p == ' ' || *p == '\0' || (p[0] == 'p' &&
			p[1] == 'x' && is_name(p[2]) == false))) {
		out->kind = *p == 'p' ? CSS_AMOUNT_LENGTH : CSS_AMOUNT_NUMBER;
		out->value = value;
		p += *p == 'p' ? 2 : 0;
		skip(&p);
		*text = p;
		return true;
	}
	if (*p == '%') {
		p++;
		out->kind = CSS_AMOUNT_LENGTH;
		out->percent = true;
		value = value * from->base / 100;
	} else {
		while (is_name(p[length]))
			length++;
		out->kind = length == 0 ? CSS_AMOUNT_NUMBER : CSS_AMOUNT_NONE;
		for (i = 0; i < sizeof(units) / sizeof(units[0]); i++) {
			if (strlen(units[i].name) != length ||
					strncmp(units[i].name, p, length) != 0)
				continue;
			out->kind = CSS_AMOUNT_LENGTH;
			if (units[i].pixels != 0 && value <= 1e6)
				value *= units[i].pixels;
			else
				value = FIXTOFLT(css_unit_len2device_px(
						from->style, from->ctx,
						FLTTOFIX(value > 2e6 ? 2e6 :
						value), units[i].unit));
		}
		if (length == 2 && strncmp(p, "fr", 2) == 0) {
			out->kind = CSS_AMOUNT_FLEX;
		} else if (length == 3 && strncmp(p, "deg", 3) == 0) {
			out->kind = CSS_AMOUNT_ANGLE;
			value *= M_PI / 180;
		} else if (length == 3 && strncmp(p, "rad", 3) == 0) {
			out->kind = CSS_AMOUNT_ANGLE;
		} else if (length == 4 && strncmp(p, "grad", 4) == 0) {
			out->kind = CSS_AMOUNT_ANGLE;
			value *= M_PI / 200;
		} else if (length == 4 && strncmp(p, "turn", 4) == 0) {
			out->kind = CSS_AMOUNT_ANGLE;
			value *= 2 * M_PI;
		}
		p += length;
	}
	out->value = value;
	skip(&p);
	*text = p;
	return out->kind != CSS_AMOUNT_NONE;
}

/** Read a sum in a function like calc(). */
static bool read_sum(const char **text, const struct source *from,
		struct css_amount *out);

/** Read a number, a bracket or a function like calc(). */
static bool read_value(const char **text, const struct source *from,
		struct css_amount *out)
{
	struct css_amount next, last = { 0 };
	bool is_min, is_max, is_clamp;
	int count = 1;

	if ((**text >= '0' && **text <= '9') || **text == '-' || **text == '.')
		return read_number(text, from, out);
	if (css_value_take(text, '('))
		return read_sum(text, from, out) && css_value_take(text, ')');
	if (css_value_function(text, "sign")) {
		if (read_sum(text, from, out) == false)
			return false;
		out->kind = CSS_AMOUNT_NUMBER;
		out->value = (out->value > 0) - (out->value < 0);
		return css_value_take(text, ')');
	}
	if (css_value_function(text, "abs")) {
		if (read_sum(text, from, out) == false)
			return false;
		out->value = fabs(out->value);
		return css_value_take(text, ')');
	}
	is_min = css_value_function(text, "min");
	is_max = is_min == false && css_value_function(text, "max");
	is_clamp = is_min == false && is_max == false &&
			css_value_function(text, "clamp");
	if (is_min == false && is_max == false && is_clamp == false) {
		if (css_value_function(text, "calc") == false)
			return read_number(text, from, out);
		return read_sum(text, from, out) && css_value_take(text, ')');
	}
	if (read_sum(text, from, out) == false)
		return false;
	while (css_value_take(text, ',')) {
		if (read_sum(text, from, &next) == false)
			return false;
		count++;
		out->percent = out->percent || next.percent;
		if (is_clamp && count == 2)
			last = next;
		else if (is_clamp)
			out->value = fmax(out->value,
					fmin(last.value, next.value));
		else
			out->value = is_min ? fmin(out->value, next.value) :
					fmax(out->value, next.value);
	}
	return css_value_take(text, ')');
}

/** Read a product in a function like calc(). */
static bool read_product(const char **text, const struct source *from,
		struct css_amount *out)
{
	struct css_amount next;
	bool times;

	if (read_value(text, from, out) == false)
		return false;
	while (**text == '*' || **text == '/') {
		times = **text == '*';
		css_value_take(text, **text);
		if (read_value(text, from, &next) == false)
			return false;
		if (times)
			out->value *= next.value;
		else
			out->value = next.value == 0 ? 0 :
					out->value / next.value;
		if (out->kind == CSS_AMOUNT_NUMBER)
			out->kind = next.kind;
		out->percent = out->percent || next.percent;
	}
	return true;
}

/* documented above */
static bool read_sum(const char **text, const struct source *from,
		struct css_amount *out)
{
	struct css_amount next;
	double sign;

	if (read_product(text, from, out) == false)
		return false;
	while (**text == '+' || **text == '-') {
		sign = **text == '+' ? 1 : -1;
		css_value_take(text, **text);
		if (read_product(text, from, &next) == false)
			return false;
		out->value += sign * next.value;
		out->percent = out->percent || next.percent;
	}
	return true;
}

/* exported function documented in css/value.h */
bool css_amount_read(const char **text, const css_computed_style *style,
		const css_unit_ctx *ctx, double base, struct css_amount *out)
{
	struct source from = { style, ctx, base };
	const char *p = *text;

	out->kind = CSS_AMOUNT_NONE;
	if (read_value(&p, &from, out) == false)
		return false;
	*text = p;
	return true;
}

/** Write a number without noise in its last digits. */
static void dump_number(FILE *f, double value, const char *unit)
{
	fprintf(f, "%.6g%s", fabs(value) < 1e-5f ? 0 : value, unit);
}

/**
 * Write a number of a value as computed, with lengths in pixels.
 *
 * The size of a track is never negative.
 */
static bool dump_amount(FILE *f, const char **text, bool sized,
		const css_computed_style *style, const css_unit_ctx *ctx)
{
	struct css_amount none, all;
	const char *start = *text, *end = start;

	if (css_amount_read(&end, style, ctx, 0, &none) == false)
		return false;
	css_amount_read(text, style, ctx, 100, &all);
	if (none.kind == CSS_AMOUNT_ANGLE) {
		dump_number(f, none.value * 180 / M_PI, "deg");
	} else if (none.kind != CSS_AMOUNT_LENGTH) {
		while (end > start && end[-1] == ' ')
			end--;
		fwrite(start, 1, end - start, f);
	} else if (none.percent == false) {
		dump_number(f, sized ? fmax(none.value, 0) : none.value, "px");
	} else if (fabs(none.value) < 1e-5f) {
		dump_number(f, all.value, "%");
	} else {
		fprintf(f, "calc(");
		dump_number(f, all.value - none.value, "%");
		fprintf(f, none.value < 0 ? " - " : " + ");
		dump_number(f, fabs(none.value), "px)");
	}
	return true;
}

/** Write a list of a drawing property. */
static void dump_layers(FILE *f, const char *name, lwc_string *value,
		const char *initial)
{
	fprintf(f, " %s: ", name);
	if (value == NULL)
		fputs(initial, f);
	else
		nscss_dump_list(f, lwc_string_data(value),
				lwc_string_length(value));
}

/** Write a text with its lengths in pixels. */
static void dump_plain(FILE *f, const char *p, bool sized,
		const css_computed_style *style, const css_unit_ctx *ctx)
{
	const char *end;

	for (; *p != '\0'; ) {
		end = p;
		if (*p == '"') {
			end = strchr(p + 1, '"');
			end = end == NULL ? p + strlen(p) : end + 1;
		} else if (*p == '[') {
			end = p + strcspn(p, "]");
		} else if (dump_amount(f, &p, sized, style, ctx)) {
			if (p[-1] == ' ')
				fputc(' ', f);
			continue;
		} else if (is_name(*p)) {
			while (is_name(*end))
				end++;
			if (*end == '(')
				end++;
		} else {
			end = p + 1;
		}
		fwrite(p, 1, end - p, f);
		p = end;
	}
}

/* exported function documented in css/value.h */
char *css_value_plain(lwc_string *value, const css_computed_style *style,
		const css_unit_ctx *ctx)
{
	char *text = NULL;
	size_t length;
	FILE *f = open_memstream(&text, &length);

	if (f == NULL)
		return NULL;
	dump_plain(f, lwc_string_data(value), false, style, ctx);
	fclose(f);
	return text;
}

/** Write a value that is kept as text. */
static void dump_text(FILE *f, const char *name, lwc_string *value,
		const char *initial, const css_computed_style *style,
		const css_unit_ctx *ctx)
{
	bool sized = strncmp(name, "grid", 4) == 0;

	fprintf(f, " %s: ", name);
	if (value == NULL) {
		fprintf(f, "%s", initial);
		return;
	}
	if (strcmp(name, "appearance") == 0 &&
			strcmp(lwc_string_data(value), "plain") == 0) {
		fprintf(f, "auto");
		return;
	}
	dump_plain(f, lwc_string_data(value), sized, style, ctx);
}

/* exported function documented in css/value.h */
double css_filter_amount(const char *name, const char **text,
		const css_computed_style *style, const css_unit_ctx *ctx)
{
	struct css_amount amount;
	double value;

	if (css_amount_read(text, style, ctx, 1, &amount) == false)
		return 0;
	value = amount.value;
	if (strncmp(name, "hue-rotate", 10) == 0)
		return value;
	if (strncmp(name, "grayscale", 9) == 0 ||
			strncmp(name, "invert", 6) == 0 ||
			strncmp(name, "opacity", 7) == 0 ||
			strncmp(name, "sepia", 5) == 0)
		value = fmin(value, 1);
	return fmax(value, 0);
}

/* exported function documented in css/value.h */
bool css_will_change(const css_computed_style *style, const char *names)
{
	lwc_string *value = css_computed_will_change(style);
	const char *s, *at;
	size_t n;

	if (value == NULL)
		return false;
	for (s = lwc_string_data(value); *s != '\0'; s += n + strspn(s + n,
			", ")) {
		if (strncmp(s, "-webkit-", 8) == 0)
			s += 8;
		n = strcspn(s, ",");
		for (at = names; (at = strstr(at, " ")) != NULL && at[1] !=
				'\0'; at++)
			if (strncasecmp(at + 1, s, n) == 0 && at[n + 1] == ' ')
				return true;
	}
	return false;
}

/** Write a list of filters as computed. */
static void dump_filter(FILE *f, const char *name, lwc_string *value,
		const css_computed_style *style, const css_unit_ctx *ctx)
{
	const char *s = value == NULL ? "none" : lwc_string_data(value);
	const char *start;
	struct css_amount amount;
	int i;

	fprintf(f, " %s: ", name);
	while (*s != '\0') {
		start = s;
		if (strncmp(s, "url(\"", 5) == 0)
			s = strstr(s, "\")");
		s = s == NULL ? NULL : strchr(s, '(') != NULL ||
				*s == '"' ? s + strcspn(s, "()") + 1 : NULL;
		if (s == NULL) {
			fprintf(f, "%s", start);
			return;
		}
		fwrite(start, 1, s - start, f);
		if (s[-1] == '(' && strncmp(start, "drop", 4) == 0) {
			i = strcspn(s, " ");
			fwrite(s, 1, i, f);
			s += i + (s[i] == ' ');
			for (i = 0; i < 3 && css_amount_read(&s, style, ctx, 0,
					&amount); i++) {
				fputc(' ', f);
				dump_number(f, i == 2 ? fmax(amount.value, 0) :
						amount.value, "px");
			}
		} else if (s[-1] == '(') {
			double v = css_filter_amount(start, &s, style, ctx);
			bool turn = strncmp(start, "hue", 3) == 0;

			dump_number(f, turn ? v * 180 / M_PI : v, turn ?
					"deg" : strncmp(start, "blur", 4) ==
					0 ? "px" : "");
		}
		if (s[-1] != ')' && *s == ')')
			fputc(*s++, f);
		if (*s == ' ')
			fputc(*s++, f);
	}
}

/** Write a length. */
static void dump_length(FILE *f, const char *name, bool set, css_fixed length,
		css_unit unit, const char *other, const css_computed_style *style,
		const css_unit_ctx *ctx)
{
	char text[512];

	fprintf(f, " %s: ", name);
	if (set == false) {
		fprintf(f, "%s", other);
	} else if (unit == CSS_UNIT_CALC) {
		css_unit_calc_text(style, ctx, length, text, sizeof(text));
		fprintf(f, "%s", text);
	}
	else if (unit == CSS_UNIT_PCT)
		dump_number(f, FIXTOFLT(length), "%");
	else
		dump_number(f, FIXTOFLT(css_unit_len2device_px(style, ctx,
				length, unit)), "px");
}

/** Keywords of align-items, align-self, justify-items and justify-self */
static const char * const self_names[] = {
	[CSS_ALIGN_SELF_STRETCH] = "stretch",
	[CSS_ALIGN_SELF_FLEX_START] = "flex-start",
	[CSS_ALIGN_SELF_FLEX_END] = "flex-end",
	[CSS_ALIGN_SELF_CENTER] = "center",
	[CSS_ALIGN_SELF_BASELINE] = "baseline",
	[CSS_ALIGN_SELF_AUTO] = "auto",
	[CSS_ALIGN_SELF_NORMAL] = "normal",
	[CSS_ALIGN_SELF_START] = "start",
	[CSS_ALIGN_SELF_END] = "end",
	[CSS_ALIGN_SELF_SELF_START] = "self-start",
	[CSS_ALIGN_SELF_SELF_END] = "self-end",
	[CSS_ALIGN_SELF_LEFT] = "left",
	[CSS_ALIGN_SELF_RIGHT] = "right",
	[CSS_ALIGN_SELF_LAST_BASELINE] = "last baseline"
};

/** Keywords of align-content */
static const char * const align_names[] = {
	[CSS_ALIGN_CONTENT_STRETCH] = "stretch",
	[CSS_ALIGN_CONTENT_FLEX_START] = "flex-start",
	[CSS_ALIGN_CONTENT_FLEX_END] = "flex-end",
	[CSS_ALIGN_CONTENT_CENTER] = "center",
	[CSS_ALIGN_CONTENT_SPACE_BETWEEN] = "space-between",
	[CSS_ALIGN_CONTENT_SPACE_AROUND] = "space-around",
	[CSS_ALIGN_CONTENT_SPACE_EVENLY] = "space-evenly",
	[CSS_ALIGN_CONTENT_NORMAL] = "normal",
	[CSS_ALIGN_CONTENT_BASELINE] = "baseline",
	[CSS_ALIGN_CONTENT_START] = "start",
	[CSS_ALIGN_CONTENT_END] = "end",
	[CSS_ALIGN_CONTENT_LAST_BASELINE] = "last baseline"
};

/** Keywords of justify-content */
static const char * const justify_names[] = {
	[CSS_JUSTIFY_CONTENT_FLEX_START] = "flex-start",
	[CSS_JUSTIFY_CONTENT_FLEX_END] = "flex-end",
	[CSS_JUSTIFY_CONTENT_CENTER] = "center",
	[CSS_JUSTIFY_CONTENT_SPACE_BETWEEN] = "space-between",
	[CSS_JUSTIFY_CONTENT_SPACE_AROUND] = "space-around",
	[CSS_JUSTIFY_CONTENT_SPACE_EVENLY] = "space-evenly",
	[CSS_JUSTIFY_CONTENT_NORMAL] = "normal",
	[CSS_JUSTIFY_CONTENT_STRETCH] = "stretch",
	[CSS_JUSTIFY_CONTENT_START] = "start",
	[CSS_JUSTIFY_CONTENT_END] = "end",
	[CSS_JUSTIFY_CONTENT_LEFT] = "left",
	[CSS_JUSTIFY_CONTENT_RIGHT] = "right"
};

/** Keywords of flex-direction */
static const char * const direction_names[] = {
	[CSS_FLEX_DIRECTION_ROW] = "row",
	[CSS_FLEX_DIRECTION_ROW_REVERSE] = "row-reverse",
	[CSS_FLEX_DIRECTION_COLUMN] = "column",
	[CSS_FLEX_DIRECTION_COLUMN_REVERSE] = "column-reverse"
};

/** Keywords of flex-wrap */
static const char * const wrap_names[] = {
	[CSS_FLEX_WRAP_NOWRAP] = "nowrap",
	[CSS_FLEX_WRAP_WRAP] = "wrap",
	[CSS_FLEX_WRAP_WRAP_REVERSE] = "wrap-reverse"
};

/** Keywords of box-sizing */
static const char * const sizing_names[] = {
	[CSS_BOX_SIZING_CONTENT_BOX] = "content-box",
	[CSS_BOX_SIZING_BORDER_BOX] = "border-box"
};

/** Keywords of writing-mode */
static const char * const writing_names[] = {
	[CSS_WRITING_MODE_HORIZONTAL_TB] = "horizontal-tb",
	[CSS_WRITING_MODE_VERTICAL_RL] = "vertical-rl",
	[CSS_WRITING_MODE_VERTICAL_LR] = "vertical-lr",
	[CSS_WRITING_MODE_SIDEWAYS_RL] = "sideways-rl",
	[CSS_WRITING_MODE_SIDEWAYS_LR] = "sideways-lr"
};

/** Write a keyword. */
static void dump_word(FILE *f, const char *name, const char * const *names,
		size_t count, uint8_t value)
{
	if (value < count && names[value] != NULL)
		fprintf(f, " %s: %s", name, names[value]);
}

#define DUMP_WORD(name, names, value) \
	dump_word(f, name, names, sizeof(names) / sizeof(names[0]), value)

/** Write the keywords of an alignment property. */
static void dump_align(FILE *f, const css_computed_style *style,
		const char *name, const char * const *names, uint8_t value,
		enum css_properties_e property)
{
	uint8_t overflow = css_computed_align_overflow(style, property);

	if (names[value] != NULL)
		fprintf(f, " %s: %s%s", name, overflow == CSS_ALIGN_SAFE ?
				"safe " : overflow == CSS_ALIGN_UNSAFE ?
				"unsafe " : "", names[value]);
}

#define DUMP_ALIGN(name, names, property, code) \
	dump_align(f, style, name, names, css_computed_##property(style), \
			CSS_PROP_##code)

/** Keywords of flex-basis, from CSS_FLEX_BASIS_CONTENT on */
static const char *const basis_names[] = { "content", "min-content",
	"max-content", "fit-content" };

/** Names of the counter styles, in the order of css_list_style_type_e */
static const char *const style_names[] = {
	NULL, "disc", "circle", "square", "decimal", "decimal-leading-zero",
	"lower-roman", "upper-roman", "lower-greek", "lower-latin",
	"upper-latin", "armenian", "georgian", "lower-alpha", "upper-alpha",
	"none", "binary", "octal", "lower-hexadecimal", "upper-hexadecimal",
	"arabic-indic", "lower-armenian", "upper-armenian", "bengali",
	"cambodian", "khmer", "cjk-decimal", "devanagari", "gujarati",
	"gurmukhi", "hebrew", "kannada", "lao", "malayalam", "mongolian",
	"myanmar", "oriya", "persian", "tamil", "telugu", "thai", "tibetan",
	"cjk-earthly-branch", "cjk-heavenly-stem", "hiragana",
	"hiragana-iroha", "katakana", "katakana-iroha", "japanese-informal",
	"japanese-formal", "korean-hangul-formal", "korean-hanja-informal",
	"korean-hanja-formal", "disclosure-open", "disclosure-closed",
	"simp-chinese-informal", "simp-chinese-formal",
	"trad-chinese-informal", "trad-chinese-formal"
};

/**
 * Write a string in quotes. A colon becomes the character 1, so that the text
 * does not look like the name of a property.
 */
static void dump_string(FILE *f, lwc_string *string)
{
	const char *s = lwc_string_data(string);
	size_t i, length = lwc_string_length(string);

	fputc('"', f);
	for (i = 0; i < length; i++) {
		if (s[i] == '"' || s[i] == '\\')
			fputc('\\', f);
		if (s[i] == '\n')
			fputs("\\a ", f);
		else
			fputc(s[i] == ':' ? 1 : s[i], f);
	}
	fputc('"', f);
}

/** Write the name of a counter style. */
static void dump_style_name(FILE *f, uint8_t type, lwc_string *text)
{
	if (type == CSS_LIST_STYLE_TYPE_STRING && text != NULL)
		dump_string(f, text);
	else if (type == CSS_LIST_STYLE_TYPE_NAMED && text != NULL)
		fprintf(f, "%s", lwc_string_data(text));
	else if (type < sizeof(style_names) / sizeof(*style_names) &&
			style_names[type] != NULL)
		fprintf(f, "%s", style_names[type]);
}

/** Write a list of counters. */
static void dump_counters(FILE *f, const char *name,
		const css_computed_counter *c)
{
	fprintf(f, " %s:", name);
	if (c == NULL || c->name == NULL)
		fprintf(f, " none");
	for (; c != NULL && c->name != NULL; c++) {
		fprintf(f, c->reversed ? " reversed(%s)" : " %s",
				lwc_string_data(c->name));
		if (c->automatic == false)
			fprintf(f, " %i", (int) c->value);
	}
}

/** Write an image, which is an address or the text of a gradient. */
static void dump_image(FILE *f, lwc_string *image)
{
	const char *s = lwc_string_data(image);
	size_t name = strcspn(s, "(");

	if (s[name] == '(' && name > 9 && strncmp(s + name - 9, "-gradient", 9)
			== 0) {
		fprintf(f, "%s", s);
		return;
	}
	fprintf(f, "url(");
	dump_string(f, image);
	fputc(')', f);
}

/** Write an item of the content property. */
static void dump_content_item(FILE *f, const css_computed_content_item *c)
{
	static const char *const words[] = {
		[CSS_COMPUTED_CONTENT_OPEN_QUOTE] = "open-quote",
		[CSS_COMPUTED_CONTENT_CLOSE_QUOTE] = "close-quote",
		[CSS_COMPUTED_CONTENT_NO_OPEN_QUOTE] = "no-open-quote",
		[CSS_COMPUTED_CONTENT_NO_CLOSE_QUOTE] = "no-close-quote",
		[CSS_COMPUTED_CONTENT_ALT] = "/"
	};
	uint8_t style = CSS_LIST_STYLE_TYPE_DECIMAL;
	lwc_string *text = NULL;

	switch (c->type) {
	case CSS_COMPUTED_CONTENT_STRING:
		dump_string(f, c->data.string);
		return;
	case CSS_COMPUTED_CONTENT_URI:
		dump_image(f, c->data.uri);
		return;
	case CSS_COMPUTED_CONTENT_ATTR:
		fprintf(f, "attr(%s)", lwc_string_data(c->data.attr));
		return;
	case CSS_COMPUTED_CONTENT_COUNTER:
		fprintf(f, "counter(%s", lwc_string_data(
				c->data.counter.name));
		style = c->data.counter.style;
		text = c->data.counter.text;
		break;
	case CSS_COMPUTED_CONTENT_COUNTERS:
		fprintf(f, "counters(%s, ", lwc_string_data(
				c->data.counters.name));
		dump_string(f, c->data.counters.sep);
		style = c->data.counters.style;
		text = c->data.counters.text;
		break;
	default:
		fprintf(f, "%s", words[c->type]);
		return;
	}
	if (style != CSS_LIST_STYLE_TYPE_DECIMAL) {
		fprintf(f, ", ");
		dump_style_name(f, style, text);
	}
	fputc(')', f);
}

/** Write the properties of generated content and of lists. */
static void dump_generated(FILE *f, const css_computed_style *style)
{
	const css_computed_content_item *content = NULL;
	const css_computed_counter *counters = NULL;
	lwc_string **strings = NULL, *image = NULL;
	uint8_t type = css_computed_content(style, &content);

	fprintf(f, " content:");
	if (type != CSS_CONTENT_SET)
		fprintf(f, type == CSS_CONTENT_NONE ? " none" : " normal");
	for (; type == CSS_CONTENT_SET && content != NULL && content->type !=
			CSS_COMPUTED_CONTENT_NONE; content++) {
		fputc(' ', f);
		dump_content_item(f, content);
	}
	css_computed_counter_increment(style, &counters);
	dump_counters(f, "counter-increment", counters);
	counters = NULL;
	css_computed_counter_reset(style, &counters);
	dump_counters(f, "counter-reset", counters);
	counters = NULL;
	css_computed_counter_set(style, &counters);
	dump_counters(f, "counter-set", counters);

	fprintf(f, " list-style-type: ");
	dump_style_name(f, css_computed_list_style_type(style),
			css_computed_list_style_text(style));
	css_computed_list_style_image(style, &image);
	fprintf(f, " list-style-image: ");
	if (image == NULL)
		fprintf(f, "none");
	else
		dump_image(f, image);

	type = css_computed_quotes(style, &strings);
	fprintf(f, " quotes:");
	if (type != CSS_QUOTES_STRING || strings == NULL)
		fprintf(f, type == CSS_QUOTES_AUTO ? " auto" : type ==
				CSS_QUOTES_MATCH_PARENT ? " match-parent" :
				" none");
	for (; type == CSS_QUOTES_STRING && strings != NULL && *strings !=
			NULL; strings++) {
		fputc(' ', f);
		dump_string(f, *strings);
	}
}

/**
 * Write a colour that is kept as text, with the real colour of the text.
 *
 * The name is NULL for a second colour of the same property.
 */
static void dump_colour(FILE *f, const char *name, lwc_string *value,
		const css_computed_style *style)
{
	css_color colour = 0;

	if (value != NULL && lwc_string_data(value)[0] == '#')
		colour = strtoul(lwc_string_data(value) + 1, NULL, 16);
	else
		css_computed_color(style, &colour);
	if (name != NULL)
		fprintf(f, " %s:", name);
	fprintf(f, " #%08x", (unsigned int) colour);
}

/** Write text-shadow. */
static void dump_shadow(FILE *f, lwc_string *value,
		const css_computed_style *style, const css_unit_ctx *ctx)
{
	const char *s = value == NULL ? "none" : lwc_string_data(value);
	struct css_amount amount;
	css_color colour;
	char *end;

	fprintf(f, " text-shadow:");
	if (strcmp(s, "none") == 0)
		fprintf(f, " none");
	while (*s == '#' || *s == 'c') {
		if (*s == '#') {
			colour = strtoul(s + 1, &end, 16);
			s = end;
		} else {
			css_computed_color(style, &colour);
			s += strlen("currentcolor");
		}
		fprintf(f, " #%08x", (unsigned int) colour);
		while (*s == ' ')
			s++;
		while (css_amount_read(&s, style, ctx, 0, &amount))
			fprintf(f, " %gpx", amount.value);
		if (*s != ',')
			break;
		fprintf(f, ",");
		for (s++; *s == ' '; s++)
			;
	}
}

/** Keywords of text-align */
static const char *const text_align_names[] = {
	[CSS_TEXT_ALIGN_LEFT] = "left",
	[CSS_TEXT_ALIGN_RIGHT] = "right",
	[CSS_TEXT_ALIGN_CENTER] = "center",
	[CSS_TEXT_ALIGN_JUSTIFY] = "justify",
	[CSS_TEXT_ALIGN_DEFAULT] = "start",
	[CSS_TEXT_ALIGN_LIBCSS_LEFT] = "-webkit-left",
	[CSS_TEXT_ALIGN_LIBCSS_CENTER] = "-webkit-center",
	[CSS_TEXT_ALIGN_LIBCSS_RIGHT] = "-webkit-right",
	[CSS_TEXT_ALIGN_END] = "end"
};

/** Keywords of white-space-collapse */
static const char *const collapse_names[] = {
	[CSS_WHITE_SPACE_COLLAPSE_COLLAPSE] = "collapse",
	[CSS_WHITE_SPACE_COLLAPSE_PRESERVE] = "preserve",
	[CSS_WHITE_SPACE_COLLAPSE_PRESERVE_BREAKS] = "preserve-breaks",
	[CSS_WHITE_SPACE_COLLAPSE_BREAK_SPACES] = "break-spaces"
};

/** Keywords of text-wrap-mode */
static const char *const wrap_mode_names[] = {
	[CSS_TEXT_WRAP_MODE_WRAP] = "wrap",
	[CSS_TEXT_WRAP_MODE_NOWRAP] = "nowrap"
};

/** Keywords of text-transform that change the case */
static const char *const case_names[] = {
	[CSS_TEXT_TRANSFORM_CAPITALIZE] = "capitalize",
	[CSS_TEXT_TRANSFORM_UPPERCASE] = "uppercase",
	[CSS_TEXT_TRANSFORM_LOWERCASE] = "lowercase"
};

/** Keywords of the style of a line */
static const char *const line_names[] = {
	[CSS_BORDER_STYLE_NONE] = "none",
	[CSS_BORDER_STYLE_HIDDEN] = "hidden",
	[CSS_BORDER_STYLE_DOTTED] = "dotted",
	[CSS_BORDER_STYLE_DASHED] = "dashed",
	[CSS_BORDER_STYLE_SOLID] = "solid",
	[CSS_BORDER_STYLE_DOUBLE] = "double",
	[CSS_BORDER_STYLE_GROOVE] = "groove",
	[CSS_BORDER_STYLE_RIDGE] = "ridge",
	[CSS_BORDER_STYLE_INSET] = "inset",
	[CSS_BORDER_STYLE_OUTSET] = "outset"
};

/** Keywords of break-before, break-after and break-inside */
static const char *const break_names[] = {
	[CSS_BREAK_AFTER_AUTO] = "auto",
	[CSS_BREAK_AFTER_AVOID] = "avoid",
	[CSS_BREAK_AFTER_ALWAYS] = "always",
	[CSS_BREAK_AFTER_LEFT] = "left",
	[CSS_BREAK_AFTER_RIGHT] = "right",
	[CSS_BREAK_AFTER_PAGE] = "page",
	[CSS_BREAK_AFTER_COLUMN] = "column",
	[CSS_BREAK_AFTER_AVOID_PAGE] = "avoid-page",
	[CSS_BREAK_AFTER_AVOID_COLUMN] = "avoid-column"
};

/** Keywords of column-fill */
static const char *const fill_names[] = {
	[CSS_COLUMN_FILL_BALANCE] = "balance",
	[CSS_COLUMN_FILL_AUTO] = "auto"
};

/** Keywords of column-span */
static const char *const span_names[] = {
	[CSS_COLUMN_SPAN_NONE] = "none",
	[CSS_COLUMN_SPAN_ALL] = "all"
};

/** Properties that are written as they are kept */
static const struct {
	const char *name;
	lwc_string *(*get)(const css_computed_style *style);
	const char *initial;
} plain_texts[] = {
	{ "text-orientation", css_computed_text_orientation, "mixed" },
	{ "scroll-behavior", css_computed_scroll_behavior, "auto" },
	{ "scroll-margin-top", css_computed_scroll_margin_top, "0px" },
	{ "scroll-margin-right", css_computed_scroll_margin_right, "0px" },
	{ "scroll-margin-bottom", css_computed_scroll_margin_bottom, "0px" },
	{ "scroll-margin-left", css_computed_scroll_margin_left, "0px" },
	{ "scroll-padding-top", css_computed_scroll_padding_top, "auto" },
	{ "scroll-padding-right", css_computed_scroll_padding_right, "auto" },
	{ "scroll-padding-bottom", css_computed_scroll_padding_bottom, "auto" },
	{ "scroll-padding-left", css_computed_scroll_padding_left, "auto" },
	{ "backface-visibility", css_computed_backface_visibility, "visible" },
	{ "transform-style", css_computed_transform_style, "flat" },
	{ "transform-box", css_computed_transform_box, "view-box" },
	{ "scrollbar-gutter", css_computed_scrollbar_gutter, "auto" },
	{ "scrollbar-width", css_computed_scrollbar_width, "auto" },
	{ "image-orientation", css_computed_image_orientation, "from-image" },
	{ "user-select", css_computed_user_select, "auto" },
	{ "resize", css_computed_resize, "none" },
	{ "content-visibility", css_computed_content_visibility, "visible" },
	{ "text-box-trim", css_computed_text_box_trim, "none" },
	{ "text-box-edge", css_computed_text_box_edge, "auto" },
	{ "field-sizing", css_computed_field_sizing, "fixed" },
	{ "baseline-source", css_computed_baseline_source, "auto" },
	{ "outline-offset", css_computed_outline_offset, "0px" },
	{ "border-image-slice", css_computed_border_image_slice, "100%" },
	{ "border-image-width", css_computed_border_image_width, "1" },
	{ "border-image-outset", css_computed_border_image_outset, "0" },
	{ "border-image-repeat", css_computed_border_image_repeat, "stretch" }
};

/** Write the scale property as up to three numbers. */
static void dump_scale(FILE *f, const css_computed_style *style,
		const css_unit_ctx *ctx)
{
	lwc_string *value = css_computed_scale(style);
	const char *text = value == NULL ? "none" : lwc_string_data(value);
	struct css_amount v[3];
	int count = 0, i;

	while (count < 3 && css_amount_read(&text, style, ctx, 1, &v[count]))
		count++;
	if (count == 3 && fabs(v[2].value - 1) < 1e-6)
		count = 2;
	if (count == 2 && fabs(v[0].value - v[1].value) < 1e-6)
		count = 1;
	fputs(count == 0 ? " scale: none" : " scale:", f);
	for (i = 0; i < count; i++) {
		fputc(' ', f);
		dump_number(f, v[i].value, "");
	}
}

/** Write how far out of a box its content is seen. */
static void dump_clip_margin(FILE *f, const css_computed_style *style,
		const css_unit_ctx *ctx)
{
	lwc_string *value = css_computed_overflow_clip_margin(style);
	const char *text = value == NULL ? "0px" : lwc_string_data(value);
	bool content = css_value_word(&text, "content-box");
	bool border = content == false && css_value_word(&text, "border-box");
	struct css_amount v = { 0 };

	css_amount_read(&text, style, ctx, 0, &v);
	fputs(" overflow-clip-margin:", f);
	if (content || border)
		fputs(content ? " content-box" : " border-box", f);
	if (v.value != 0 || (content == false && border == false)) {
		fputc(' ', f);
		dump_number(f, v.value, "px");
	}
}

/** Write the distance from the viewer, which is never negative. */
static void dump_perspective(FILE *f, const css_computed_style *style,
		const css_unit_ctx *ctx)
{
	lwc_string *value = css_computed_perspective(style);
	const char *text = value == NULL ? "none" : lwc_string_data(value);

	fputs(" perspective: ", f);
	if (dump_amount(f, &text, true, style, ctx) == false)
		fputs("none", f);
}

/** Write the colour of the caret, and of the text in it. */
static void dump_caret(FILE *f, const css_computed_style *style)
{
	lwc_string *value = css_computed_caret_color(style), *part;
	const char *s = value != NULL ? lwc_string_data(value) : "auto";
	const char *gap = s, *end = s + strlen(s);
	int depth = 0;

	for (; gap < end && (*gap != ' ' || depth > 0); gap++)
		depth += *gap == '(' ? 1 : *gap == ')' ? -1 : 0;
	if (strncmp(s, "auto", 4) == 0 || lwc_intern_string(s, gap - s,
			&part) != lwc_error_ok)
		part = NULL;
	dump_colour(f, "caret-color", part, style);
	if (part != NULL)
		lwc_string_unref(part);
	if (gap < end && lwc_intern_string(gap + 1, end - gap - 1, &part) ==
			lwc_error_ok) {
		dump_colour(f, NULL, part, style);
		lwc_string_unref(part);
	}
}

/** Write the properties of columns and breaks. */
static void dump_columns(FILE *f, const css_computed_style *style,
		const css_unit_ctx *ctx)
{
	css_fixed length = 0;
	css_unit unit = CSS_UNIT_PX;
	css_color color = 0;
	int32_t count = 0;
	uint8_t rule = css_computed_column_rule_style(style);
	bool set;

	if (css_computed_column_count(style, &count) == CSS_COLUMN_COUNT_SET)
		fprintf(f, " column-count: %d", FIXTOINT(count));
	else
		fprintf(f, " column-count: auto");
	set = css_computed_column_width(style, &length, &unit) ==
			CSS_COLUMN_WIDTH_SET;
	dump_length(f, "column-width", set, length, unit, "auto", style, ctx);
	DUMP_WORD("column-fill", fill_names, css_computed_column_fill(style));
	DUMP_WORD("column-span", span_names, css_computed_column_span(style));
	DUMP_WORD("column-rule-style", line_names, rule);
	css_computed_column_rule_width(style, &length, &unit);
	dump_length(f, "column-rule-width", true, length, unit, "medium", style,
			ctx);
	css_computed_column_rule_color(style, &color);
	fprintf(f, " column-rule-color: #%08"PRIx32, (uint32_t) color);
	DUMP_WORD("break-before", break_names,
			css_computed_break_before(style));
	DUMP_WORD("break-after", break_names, css_computed_break_after(style));
	DUMP_WORD("break-inside", break_names,
			css_computed_break_inside(style));
	css_computed_orphans(style, &count);
	fprintf(f, " orphans: %d", FIXTOINT(count));
	css_computed_widows(style, &count);
	fprintf(f, " widows: %d", FIXTOINT(count));
}

/** Write the properties of text. */
static void dump_text_style(FILE *f, const css_computed_style *style,
		const css_unit_ctx *ctx)
{
	static const char *const lines[] = { " underline", " overline",
		" line-through", " blink" };
	css_fixed length = 0;
	css_unit unit = CSS_UNIT_PX;
	lwc_string *value;
	uint8_t bits;
	bool set;
	int i;

	DUMP_WORD("white-space-collapse", collapse_names,
			css_computed_white_space_collapse(style));
	DUMP_WORD("text-wrap-mode", wrap_mode_names,
			css_computed_text_wrap_mode(style));
	dump_text(f, "text-wrap-style", css_computed_text_wrap_style(style),
			"auto", style, ctx);
	DUMP_WORD("text-align", text_align_names,
			css_computed_text_align(style));
	dump_text(f, "text-align-last", css_computed_text_align_last(style),
			"auto", style, ctx);
	dump_text(f, "text-justify", css_computed_text_justify(style),
			"auto", style, ctx);
	bits = css_computed_text_transform(style);
	fprintf(f, " text-transform:");
	if (bits == CSS_TEXT_TRANSFORM_NONE)
		fprintf(f, " none");
	else if ((bits & CSS_TEXT_TRANSFORM_CASE) != CSS_TEXT_TRANSFORM_NONE)
		fprintf(f, " %s", case_names[bits & CSS_TEXT_TRANSFORM_CASE]);
	if (bits & CSS_TEXT_TRANSFORM_FULL_WIDTH)
		fprintf(f, " full-width");
	if (bits & CSS_TEXT_TRANSFORM_FULL_SIZE_KANA)
		fprintf(f, " full-size-kana");
	css_computed_text_indent(style, &length, &unit);
	dump_length(f, "text-indent", true, length, unit, "", style, ctx);
	value = css_computed_text_indent_lines(style);
	if (value != NULL)
		fprintf(f, " %s", lwc_string_data(value));
	set = css_computed_letter_spacing(style, &length, &unit) ==
			CSS_LETTER_SPACING_SET && (length != 0 ||
			unit == CSS_UNIT_CALC);
	dump_length(f, "letter-spacing", set, length, unit, "normal", style,
			ctx);
	set = css_computed_word_spacing(style, &length, &unit) ==
			CSS_WORD_SPACING_SET;
	dump_length(f, "word-spacing", set, length, unit, "0px", style, ctx);
	dump_text(f, "tab-size", css_computed_tab_size(style), "8", style,
			ctx);
	dump_text(f, "line-break", css_computed_line_break(style), "auto",
			style, ctx);
	dump_text(f, "hyphens", css_computed_hyphens(style), "manual", style,
			ctx);
	dump_text(f, "hyphenate-character",
			css_computed_hyphenate_character(style), "auto", style,
			ctx);
	bits = css_computed_text_decoration(style);
	fprintf(f, " text-decoration-line:%s", bits & 15 ? "" : " none");
	for (i = 0; i < 4; i++)
		if (bits >> i & 1)
			fprintf(f, "%s", lines[i]);
	dump_text(f, "text-decoration-style",
			css_computed_text_decoration_style(style), "solid",
			style, ctx);
	dump_colour(f, "text-decoration-color",
			css_computed_text_decoration_color(style), style);
	dump_text(f, "text-decoration-thickness",
			css_computed_text_decoration_thickness(style), "auto",
			style, ctx);
	dump_text(f, "text-decoration-skip-ink",
			css_computed_text_decoration_skip_ink(style), "auto",
			style, ctx);
	dump_text(f, "text-underline-offset",
			css_computed_text_underline_offset(style), "auto",
			style, ctx);
	dump_text(f, "text-decoration-inset",
			css_computed_text_decoration_inset(style), "0px",
			style, ctx);
	dump_shadow(f, css_computed_text_shadow(style), style, ctx);
	dump_text(f, "text-underline-position",
			css_computed_text_underline_position(style), "auto",
			style, ctx);
	dump_text(f, "text-emphasis-style",
			css_computed_text_emphasis_style(style), "none", style,
			ctx);
	dump_colour(f, "text-emphasis-color",
			css_computed_text_emphasis_color(style), style);
	dump_text(f, "text-emphasis-position",
			css_computed_text_emphasis_position(style), "over",
			style, ctx);
}

/** Write a value of a font property with the numbers that calc() gives. */
static void dump_numbers(FILE *f, const char *name, const char *text)
{
	const char *p, *end;
	float value;

	fprintf(f, " %s: ", name);
	while ((p = strstr(text, "calc(")) != NULL) {
		end = p;
		value = font_details_number(&end);
		fprintf(f, "%.*s%.6g%s", (int) (p - text), text, value,
				strchr(p, '%') != NULL ? "%" : "");
		text = end;
	}
	fputs(text, f);
}

/** Write the properties of the font that are kept as text and not initial. */
static void dump_fonts(FILE *f, const css_computed_style *style,
		const css_unit_ctx *ctx)
{
	static const char *const names[] = { "font-kerning",
		"font-feature-settings", "font-variation-settings",
		"font-optical-sizing", "font-variant-ligatures",
		"font-variant-caps", "font-variant-alternates",
		"font-variant-numeric", "font-variant-east-asian",
		"font-variant-position", "font-variant-emoji", "font-stretch",
		"font-size-adjust", "font-language-override",
		"font-synthesis-weight", "font-synthesis-style",
		"font-synthesis-small-caps", "font-synthesis-position" };
	lwc_string *texts[CSS_FONT_TEXT_COUNT];
	lwc_string *palette = css_computed_font_palette(style);
	plot_font_style_t fstyle;
	uint8_t measure;
	const char *at;
	size_t i;

	if (palette != NULL)
		fprintf(f, " font-palette: %s", lwc_string_data(palette));
	if (css_computed_font_texts(style, texts) == false)
		return;
	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		if (texts[i] == NULL)
			continue;
		at = strstr(lwc_string_data(texts[i]), "from-font");
		if (i != CSS_FONT_TEXT_ADJUST || at == NULL ||
				guit->layout->measure == NULL) {
			if (strpbrk(lwc_string_data(texts[i]), "(") != NULL &&
					i != CSS_FONT_TEXT_ALTERNATES)
				dump_numbers(f, names[i],
						lwc_string_data(texts[i]));
			else
				dump_text(f, names[i], texts[i], "", style,
						ctx);
			continue;
		}
		font_plot_style_from_css(ctx, style, &fstyle);
		measure = fstyle.details == NULL ?
				PLOT_FONT_MEASURE_EX_HEIGHT :
				fstyle.details->measure;
		fstyle.details = NULL;
		fprintf(f, " %s: %.*s%g", names[i],
				(int) (at - lwc_string_data(texts[i])),
				lwc_string_data(texts[i]),
				guit->layout->measure(&fstyle, measure));
	}
}

/* exported function documented in css/value.h */
void css_value_dump(FILE *f, const css_computed_style *style,
		const css_unit_ctx *ctx)
{
	css_fixed length = 0;
	css_unit unit = CSS_UNIT_PX;
	int32_t order = 0;
	size_t i;
	uint8_t basis;
	bool set;

	dump_text(f, "grid-template-columns",
			css_computed_grid_template_columns(style), "none",
			style, ctx);
	dump_text(f, "grid-template-rows",
			css_computed_grid_template_rows(style), "none", style,
			ctx);
	dump_text(f, "grid-template-areas",
			css_computed_grid_template_areas(style), "none", style,
			ctx);
	dump_text(f, "grid-auto-columns",
			css_computed_grid_auto_columns(style), "auto", style,
			ctx);
	dump_text(f, "grid-auto-rows", css_computed_grid_auto_rows(style),
			"auto", style, ctx);
	dump_text(f, "grid-auto-flow", css_computed_grid_auto_flow(style),
			"row", style, ctx);
	dump_text(f, "grid-column-start",
			css_computed_grid_column_start(style), "auto", style,
			ctx);
	dump_text(f, "grid-column-end", css_computed_grid_column_end(style),
			"auto", style, ctx);
	dump_text(f, "grid-row-start", css_computed_grid_row_start(style),
			"auto", style, ctx);
	dump_text(f, "grid-row-end", css_computed_grid_row_end(style), "auto",
			style, ctx);
	dump_text(f, "translate", css_computed_translate(style), "none", style,
			ctx);
	dump_text(f, "rotate", css_computed_rotate(style), "none", style, ctx);
	dump_scale(f, style, ctx);
	dump_perspective(f, style, ctx);
	dump_clip_margin(f, style, ctx);
	dump_text(f, "aspect-ratio", css_computed_aspect_ratio(style), "auto",
			style, ctx);
	dump_text(f, "contain", css_computed_contain(style), "none", style,
			ctx);
	dump_text(f, "contain-intrinsic-width",
			css_computed_contain_intrinsic_width(style), "none",
			style, ctx);
	dump_text(f, "contain-intrinsic-height",
			css_computed_contain_intrinsic_height(style), "none",
			style, ctx);
	dump_text(f, "object-fit",
			css_computed_object_fit(style), "fill", style,
			ctx);
	dump_text(f, "object-position",
			css_computed_object_position(style), "50% 50%", style,
			ctx);
	dump_text(f, "text-overflow",
			css_computed_text_overflow(style), "clip", style,
			ctx);
	dump_text(f, "overflow-wrap",
			css_computed_overflow_wrap(style), "normal", style,
			ctx);
	dump_text(f, "word-break",
			css_computed_word_break(style), "normal", style,
			ctx);
	dump_text(f, "pointer-events",
			css_computed_pointer_events(style), "auto", style,
			ctx);
	dump_text(f, "mix-blend-mode",
			css_computed_mix_blend_mode(style), "normal", style,
			ctx);
	dump_text(f, "isolation",
			css_computed_isolation(style), "auto", style,
			ctx);
	dump_text(f, "appearance",
			css_computed_appearance(style), "none", style,
			ctx);
	dump_text(f, "clip-path",
			css_computed_clip_path(style), "none", style,
			ctx);
	dump_filter(f, "filter", css_computed_filter(style), style, ctx);
	dump_filter(f, "backdrop-filter", css_computed_backdrop_filter(style),
			style, ctx);
	dump_text(f, "background-blend-mode",
			css_computed_background_blend_mode(style), "normal",
			style, ctx);
	dump_text(f, "will-change", css_computed_will_change(style), "auto",
			style, ctx);
	dump_text(f, "container-name",
			css_computed_container_name(style), "none", style,
			ctx);
	dump_text(f, "container-type",
			css_computed_container_type(style), "normal", style,
			ctx);
	if (css_computed_accent_color(style) == NULL)
		fputs(" accent-color: auto", f);
	else
		dump_colour(f, "accent-color", css_computed_accent_color(style),
				style);
	dump_layers(f, "border-image-source",
			css_computed_border_image_source(style), "none");
	dump_layers(f, "mask-image", css_computed_mask_image(style), "none");
	dump_layers(f, "mask-position", css_computed_mask_position(style), "0% 0%");
	dump_layers(f, "mask-size", css_computed_mask_size(style), "auto");
	dump_text(f, "mask-repeat",
			css_computed_mask_repeat(style), "repeat", style,
			ctx);
	dump_text(f, "mask-origin", css_computed_mask_origin(style),
			"border-box", style, ctx);
	dump_text(f, "mask-clip", css_computed_mask_clip(style),
			"border-box", style, ctx);
	dump_text(f, "mask-composite", css_computed_mask_composite(style),
			"add", style, ctx);
	dump_text(f, "mask-mode", css_computed_mask_mode(style),
			"match-source", style, ctx);
	dump_text(f, "line-clamp", css_computed_line_clamp(style),
			"none", style, ctx);
	dump_generated(f, style);
	DUMP_ALIGN("align-items", self_names, align_items, ALIGN_ITEMS);
	DUMP_ALIGN("align-self", self_names, align_self, ALIGN_SELF);
	DUMP_ALIGN("justify-items", self_names, justify_items, JUSTIFY_ITEMS);
	DUMP_ALIGN("justify-self", self_names, justify_self, JUSTIFY_SELF);
	DUMP_ALIGN("align-content", align_names, align_content, ALIGN_CONTENT);
	DUMP_ALIGN("justify-content", justify_names, justify_content,
			JUSTIFY_CONTENT);
	set = css_computed_row_gap(style, &length, &unit) == CSS_ROW_GAP_SET;
	dump_length(f, "row-gap", set, length, unit, "normal", style, ctx);
	set = css_computed_column_gap(style, &length, &unit) ==
			CSS_COLUMN_GAP_SET;
	dump_length(f, "column-gap", set, length, unit, "normal", style, ctx);
	DUMP_WORD("flex-direction", direction_names,
			css_computed_flex_direction(style));
	DUMP_WORD("flex-wrap", wrap_names, css_computed_flex_wrap(style));
	DUMP_WORD("box-sizing", sizing_names, css_computed_box_sizing(style));
	DUMP_WORD("writing-mode", writing_names,
			css_computed_writing_mode(style));
	css_computed_flex_grow(style, &length);
	fprintf(f, " flex-grow: ");
	dump_number(f, FIXTOFLT(length), "");
	css_computed_flex_shrink(style, &length);
	fprintf(f, " flex-shrink: ");
	dump_number(f, FIXTOFLT(length), "");
	basis = css_computed_flex_basis(style, &length, &unit);
	dump_length(f, "flex-basis", basis == CSS_FLEX_BASIS_SET, length, unit,
			basis >= CSS_FLEX_BASIS_CONTENT ?
			basis_names[basis - CSS_FLEX_BASIS_CONTENT] : "auto",
			style, ctx);
	css_computed_order(style, &order);
	fprintf(f, " order: %d", (int)order);
	dump_text_style(f, style, ctx);
	dump_columns(f, style, ctx);
	for (i = 0; i < sizeof(plain_texts) / sizeof(plain_texts[0]); i++)
		dump_text(f, plain_texts[i].name, plain_texts[i].get(style),
				plain_texts[i].initial, style, ctx);
	dump_caret(f, style);
	dump_fonts(f, style, ctx);
}
