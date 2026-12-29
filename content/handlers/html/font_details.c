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

/**
 * \file
 * What styles say about their fonts besides the usual: features, axes, small
 * capitals and so on. Styles that say the same share one description.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "utils/utils.h"
#include "netsurf/plot_style.h"

#include "html/font_details.h"

/** Number of lists of descriptions, a power of two */
#define LISTS 64

/** Largest number of descriptions, so that animations do not fill memory */
#define ENTRY_MAX 4000

/** Largest number of settings that are read from a style */
#define SETTING_MAX 64

/** What a description was made from. */
struct key {
	lwc_string *texts[CSS_FONT_TEXT_COUNT]; /**< the properties */
	const void *document; /**< page, if it matters */
	unsigned int version; /**< state of the names of the page */
	css_fixed angle; /**< angle if oblique, 14 degrees for others */
	uint32_t italic; /**< the style is italic, if it matters */
};

/** A description. */
struct entry {
	struct entry *next;
	struct key key; /**< what it was made from */
	struct plot_font_details details; /**< the description */
};

/** A name that \@font-feature-values gives to values. */
struct feature_name {
	struct feature_name *next;
	const void *document; /**< page of the rule */
	char *family; /**< the family */
	char *name; /**< the name */
	char kind[20]; /**< kind of the features */
	uint32_t layer; /**< place of the cascade layer */
	int count; /**< number of values */
	int values[8]; /**< the values */
};

/** Settings that are read from a style */
struct settings {
	struct plot_font_setting list[SETTING_MAX];
	unsigned int count;
};

static struct entry *lists[LISTS];
static unsigned int entry_count;
static const struct entry *last;

static struct feature_name *names;
static unsigned int names_version;

/** Make the number of a feature or an axis. */
#define TAG(a, b, c, d) ((uint32_t) (a) << 24 | (b) << 16 | (c) << 8 | (d))

/** Add a setting. */
static void add(struct settings *s, uint32_t tag, float value)
{
	if (s->count == SETTING_MAX)
		return;
	s->list[s->count].tag = tag;
	s->list[s->count].value = value;
	s->list[s->count++].family = NULL;
}

/** Step over spaces. */
static const char *skip_space(const char *p)
{
	while (*p == ' ')
		p++;
	return p;
}

static double read_sum(const char **text);

/** Read a number, a sum in brackets or the sign of a sum. */
static double read_term(const char **text)
{
	const char *p = skip_space(*text);
	char *end;
	double value;
	bool sign = strncmp(p, "sign(", 5) == 0;

	if (*p == '(' || sign || strncmp(p, "calc(", 5) == 0) {
		p = strchr(p, '(') + 1;
		value = read_sum(&p);
		p = skip_space(p);
		*text = *p == ')' ? p + 1 : p;
		return sign ? (value > 0) - (value < 0) : value;
	}
	value = strtod(p, &end);
	*text = *end == '%' ? end + 1 : end;
	return value;
}

/** Read a product inside calc(). */
static double read_product(const char **text)
{
	double value = read_term(text), next;
	const char *p;
	bool divide;

	for (;;) {
		p = skip_space(*text);
		if (*p != '*' && *p != '/')
			return value;
		divide = *p++ == '/';
		next = read_term(&p);
		value = divide ? value / next : value * next;
		*text = p;
	}
}

/** Read a sum inside calc(). */
static double read_sum(const char **text)
{
	double value = read_product(text), next;
	const char *p;
	bool minus;

	for (;;) {
		p = skip_space(*text);
		if (*p != '+' && *p != '-')
			return value;
		minus = *p++ == '-';
		next = read_product(&p);
		value = minus ? value - next : value + next;
		*text = p;
	}
}

/* exported function documented in html/font_details.h */
float font_details_number(const char **text)
{
	double value = read_term(text);

	return isfinite(value) ? value : 0;
}

/** Read the four letters of a tag in quotes. */
static bool read_tag(const char **text, char tag[4], int least)
{
	const char *p = strchr(*text, '"');
	int i;

	if (p == NULL)
		return false;
	memset(tag, ' ', 4);
	for (i = 0, p++; *p != '\0' && *p != '"' && i < 4; i++) {
		if (*p == '\\')
			p++;
		tag[i] = *p++;
	}
	if (*p != '"' || i < least)
		return false;
	*text = p + 1;
	return true;
}

/** Read font-feature-settings or font-variation-settings. */
static void read_settings(lwc_string *value, struct settings *s)
{
	const char *p;
	char t[4];

	if (value == NULL)
		return;
	p = lwc_string_data(value);
	while (read_tag(&p, t, 4)) {
		while (*p == ' ')
			p++;
		add(s, TAG((uint8_t) t[0], (uint8_t) t[1], (uint8_t) t[2],
				(uint8_t) t[3]), *p == ',' || *p == '\0' ? 1 :
				font_details_number(&p));
	}
}

/** Whether a word is in a value. */
static bool has_word(lwc_string *value, const char *word)
{
	size_t length = strlen(word);
	const char *p;

	if (value == NULL)
		return false;
	for (p = lwc_string_data(value); (p = strstr(p, word)) != NULL;
			p += length)
		if ((p == lwc_string_data(value) || p[-1] == ' ') &&
				(p[length] == ' ' || p[length] == '\0'))
			return true;
	return false;
}

/** Add the features of the words of a value. */
static void add_words(struct settings *s, lwc_string *value)
{
	static const struct {
		const char *word;
		uint32_t tag;
		int8_t value;
	} words[] = {
		{ "common-ligatures", TAG('l', 'i', 'g', 'a'), 1 },
		{ "common-ligatures", TAG('c', 'l', 'i', 'g'), 1 },
		{ "no-common-ligatures", TAG('l', 'i', 'g', 'a'), 0 },
		{ "no-common-ligatures", TAG('c', 'l', 'i', 'g'), 0 },
		{ "discretionary-ligatures", TAG('d', 'l', 'i', 'g'), 1 },
		{ "no-discretionary-ligatures", TAG('d', 'l', 'i', 'g'), 0 },
		{ "historical-ligatures", TAG('h', 'l', 'i', 'g'), 1 },
		{ "no-historical-ligatures", TAG('h', 'l', 'i', 'g'), 0 },
		{ "contextual", TAG('c', 'a', 'l', 't'), 1 },
		{ "no-contextual", TAG('c', 'a', 'l', 't'), 0 },
		{ "none", TAG('l', 'i', 'g', 'a'), 0 },
		{ "none", TAG('c', 'l', 'i', 'g'), 0 },
		{ "none", TAG('d', 'l', 'i', 'g'), 0 },
		{ "none", TAG('h', 'l', 'i', 'g'), 0 },
		{ "none", TAG('c', 'a', 'l', 't'), 0 },
		{ "lining-nums", TAG('l', 'n', 'u', 'm'), 1 },
		{ "oldstyle-nums", TAG('o', 'n', 'u', 'm'), 1 },
		{ "proportional-nums", TAG('p', 'n', 'u', 'm'), 1 },
		{ "tabular-nums", TAG('t', 'n', 'u', 'm'), 1 },
		{ "diagonal-fractions", TAG('f', 'r', 'a', 'c'), 1 },
		{ "stacked-fractions", TAG('a', 'f', 'r', 'c'), 1 },
		{ "ordinal", TAG('o', 'r', 'd', 'n'), 1 },
		{ "slashed-zero", TAG('z', 'e', 'r', 'o'), 1 },
		{ "jis78", TAG('j', 'p', '7', '8'), 1 },
		{ "jis83", TAG('j', 'p', '8', '3'), 1 },
		{ "jis90", TAG('j', 'p', '9', '0'), 1 },
		{ "jis04", TAG('j', 'p', '0', '4'), 1 },
		{ "simplified", TAG('s', 'm', 'p', 'l'), 1 },
		{ "traditional", TAG('t', 'r', 'a', 'd'), 1 },
		{ "full-width", TAG('f', 'w', 'i', 'd'), 1 },
		{ "proportional-width", TAG('p', 'w', 'i', 'd'), 1 },
		{ "ruby", TAG('r', 'u', 'b', 'y'), 1 },
		{ "historical-forms", TAG('h', 'i', 's', 't'), 1 }
	};
	size_t i;

	for (i = 0; value != NULL && i < NOF_ELEMENTS(words); i++)
		if (has_word(value, words[i].word))
			add(s, words[i].tag, words[i].value);
}

/** Add one value of a name to the settings. */
static void add_named(struct settings *s, const struct feature_name *f)
{
	unsigned int from = s->count;
	int n = f->values[0], i;

	if (strcmp(f->kind, "stylistic") == 0) {
		add(s, TAG('s', 'a', 'l', 't'), n);
	} else if (strcmp(f->kind, "swash") == 0) {
		add(s, TAG('s', 'w', 's', 'h'), n);
		add(s, TAG('c', 's', 'w', 'h'), n);
	} else if (strcmp(f->kind, "ornaments") == 0) {
		add(s, TAG('o', 'r', 'n', 'm'), n);
	} else if (strcmp(f->kind, "annotation") == 0) {
		add(s, TAG('n', 'a', 'l', 't'), n);
	} else if (strcmp(f->kind, "character-variant") == 0) {
		if (n >= 1 && n <= 99 && f->count <= 2)
			add(s, TAG('c', 'v', '0' + n / 10, '0' + n % 10),
					f->count == 2 ? f->values[1] : 1);
	} else if (strcmp(f->kind, "styleset") == 0) {
		for (i = 0; i < f->count; i++) {
			n = f->values[i];
			if (n >= 1 && n <= 20)
				add(s, TAG('s', 's', '0' + n / 10, '0' +
						n % 10), 1);
		}
	}
	if (s->count > from && lwc_intern_string(f->family, strlen(f->family),
			&s->list[from].family) != lwc_error_ok)
		s->list[from].family = NULL;
	for (n = from + 1; n < (int) s->count; n++)
		s->list[n].family = lwc_string_ref(s->list[from].family);
}

/** Add the features that the functions of font-variant-alternates name. */
static void add_alternates(struct settings *s, lwc_string *value,
		const void *document)
{
	const struct feature_name *f;
	const char *p, *open;
	size_t length;

	if (value == NULL)
		return;
	p = lwc_string_data(value);
	while ((open = strchr(p, '(')) != NULL) {
		const char *kind = open;

		while (kind > p && kind[-1] != ' ')
			kind--;
		for (p = open + 1; *p != ')' && *p != '\0'; p += length) {
			p += strspn(p, ", ");
			length = strcspn(p, ",)");
			for (f = names; f != NULL; f = f->next)
				if (f->document == document &&
						strlen(f->kind) == (size_t)
						(open - kind) && strncmp(kind,
						f->kind, open - kind) == 0 &&
						strlen(f->name) == length &&
						strncmp(p, f->name, length) ==
						0)
					add_named(s, f);
		}
	}
}

/** Copy settings to memory that stays. */
static const struct plot_font_setting *keep(const struct settings *s,
		unsigned int *count)
{
	struct plot_font_setting *copy;

	*count = 0;
	if (s->count == 0)
		return NULL;
	copy = malloc(s->count * sizeof(*copy));
	if (copy == NULL)
		return NULL;
	memcpy(copy, s->list, s->count * sizeof(*copy));
	*count = s->count;
	return copy;
}

/** Find the place of a value in a list of words, 0 if it is not there. */
static uint8_t find_word(lwc_string *value, const char *const *words,
		size_t count)
{
	size_t i;

	for (i = 0; value != NULL && i < count; i++)
		if (strcmp(lwc_string_data(value), words[i]) == 0)
			return i + 1;
	return 0;
}

/** Get the width that font-stretch asks for in percent. */
static float read_stretch(lwc_string *value)
{
	static const struct {
		const char *word;
		float width;
	} widths[] = {
		{ "ultra-condensed", 50 }, { "extra-condensed", 62.5 },
		{ "condensed", 75 }, { "semi-condensed", 87.5 },
		{ "semi-expanded", 112.5 }, { "expanded", 125 },
		{ "extra-expanded", 150 }, { "ultra-expanded", 200 }
	};
	const char *p;
	size_t i;

	if (value == NULL)
		return 100;
	p = lwc_string_data(value);
	for (i = 0; i < NOF_ELEMENTS(widths); i++)
		if (strcmp(p, widths[i].word) == 0)
			return widths[i].width;
	return fmaxf(font_details_number(&p), 0);
}

/** Read font-size-adjust. */
static void read_adjust(lwc_string *value, struct plot_font_details *d)
{
	static const char *const words[] = { "ex-height ", "cap-height ",
		"ch-width ", "ic-width ", "ic-height " };
	const char *p;
	size_t i;

	if (value == NULL)
		return;
	d->measure = PLOT_FONT_MEASURE_EX_HEIGHT;
	p = lwc_string_data(value);
	for (i = 0; i < NOF_ELEMENTS(words); i++) {
		if (strncmp(p, words[i], strlen(words[i])) == 0) {
			d->measure = PLOT_FONT_MEASURE_EX_HEIGHT + i;
			p += strlen(words[i]);
			break;
		}
	}
	d->adjust_font = strcmp(p, "from-font") == 0;
	if (d->adjust_font == false)
		d->adjust = fmaxf(font_details_number(&p), 0);
}

/** Read font-language-override. */
static const char *read_system(lwc_string *value)
{
	const char *p;
	char *system;

	if (value == NULL || (system = calloc(1, 5)) == NULL)
		return NULL;
	p = lwc_string_data(value);
	if (read_tag(&p, system, 1))
		return system;
	free(system);
	return NULL;
}

/** Make a description from what a style says. */
static void describe(const struct key *key, struct plot_font_details *d)
{
	static const char *const caps[] = { "small-caps", "all-small-caps",
		"petite-caps", "all-petite-caps", "unicase", "titling-caps" };
	static const char *const positions[] = { "sub", "super" };
	static const char *const emoji[] = { "text", "emoji", "unicode" };
	lwc_string *const *t = key->texts;
	struct settings s = { .count = 0 };

	if (has_word(t[CSS_FONT_TEXT_KERNING], "none")) {
		add(&s, TAG('k', 'e', 'r', 'n'), 0);
		add(&s, TAG('v', 'k', 'r', 'n'), 0);
	}
	d->kerning = has_word(t[CSS_FONT_TEXT_KERNING], "normal");
	add_words(&s, t[CSS_FONT_TEXT_LIGATURES]);
	add_words(&s, t[CSS_FONT_TEXT_NUMERIC]);
	add_words(&s, t[CSS_FONT_TEXT_EAST_ASIAN]);
	add_words(&s, t[CSS_FONT_TEXT_ALTERNATES]);
	add_alternates(&s, t[CSS_FONT_TEXT_ALTERNATES], key->document);
	d->late_features = s.count;
	read_settings(t[CSS_FONT_TEXT_FEATURES], &s);
	d->features = keep(&s, &d->feature_count);
	d->late_features = min(d->late_features, d->feature_count);
	s.count = 0;
	read_settings(t[CSS_FONT_TEXT_AXES], &s);
	d->axes = keep(&s, &d->axis_count);

	d->language = t[CSS_FONT_TEXT_LANGUAGE] == NULL ? NULL :
			lwc_string_data(t[CSS_FONT_TEXT_LANGUAGE]);
	d->system = read_system(t[CSS_FONT_TEXT_SYSTEM]);
	d->stretch = read_stretch(t[CSS_FONT_TEXT_STRETCH]);
	d->angle = FIXTOFLT(key->angle);
	read_adjust(t[CSS_FONT_TEXT_ADJUST], d);
	d->caps = find_word(t[CSS_FONT_TEXT_CAPS], caps, NOF_ELEMENTS(caps));
	d->position = find_word(t[CSS_FONT_TEXT_POSITION], positions,
			NOF_ELEMENTS(positions));
	d->emoji = find_word(t[CSS_FONT_TEXT_EMOJI], emoji,
			NOF_ELEMENTS(emoji));
	d->no_optical = t[CSS_FONT_TEXT_OPTICAL] != NULL;
	d->no_bold = t[CSS_FONT_TEXT_BOLD] != NULL;
	d->no_slant = has_word(t[CSS_FONT_TEXT_SLANT], "none") ||
			(t[CSS_FONT_TEXT_SLANT] != NULL && key->italic != 0);
	d->no_caps = t[CSS_FONT_TEXT_SMALL] != NULL;
	d->no_position = t[CSS_FONT_TEXT_RAISED] != NULL;
}

/** Get the description for a key, a new one if needed. */
static const struct plot_font_details *find(const struct key *key)
{
	uintptr_t hash = key->angle + key->version;
	struct entry *entry, **list;
	int i;

	if (last != NULL && memcmp(&last->key, key, sizeof(*key)) == 0)
		return &last->details;
	for (i = 0; i < CSS_FONT_TEXT_COUNT; i++)
		hash = hash * 31 + ((uintptr_t) key->texts[i] >> 3);
	list = &lists[(hash ^ hash >> 8) & (LISTS - 1)];
	for (entry = *list; entry != NULL; entry = entry->next)
		if (memcmp(&entry->key, key, sizeof(*key)) == 0)
			break;
	if (entry == NULL) {
		if (entry_count == ENTRY_MAX)
			return NULL;
		entry = calloc(1, sizeof(*entry));
		if (entry == NULL)
			return NULL;
		entry->key = *key;
		for (i = 0; i < CSS_FONT_TEXT_COUNT; i++)
			if (key->texts[i] != NULL)
				lwc_string_ref(key->texts[i]);
		describe(key, &entry->details);
		entry->next = *list;
		*list = entry;
		entry_count++;
	}
	last = entry;
	return &entry->details;
}

/* exported function documented in html/font_details.h */
const struct plot_font_details *font_details(const css_computed_style *style,
		const void *document)
{
	struct key key = { .angle = CSS_FONT_STYLE_OBLIQUE_ANGLE };
	bool oblique = css_computed_font_style(style) ==
			CSS_FONT_STYLE_OBLIQUE;
	const char *language;

	if (oblique)
		key.angle = css_computed_font_angle(style);
	if (css_computed_font_texts(style, key.texts) == false &&
			key.angle == CSS_FONT_STYLE_OBLIQUE_ANGLE)
		return NULL;
	if (key.texts[CSS_FONT_TEXT_LANGUAGE] != NULL) {
		language = lwc_string_data(key.texts[CSS_FONT_TEXT_LANGUAGE]);
		if (strncasecmp(language, "en", 2) == 0 && (language[2] ==
				'\0' || language[2] == '-'))
			key.texts[CSS_FONT_TEXT_LANGUAGE] = NULL;
	}
	if (key.texts[CSS_FONT_TEXT_ALTERNATES] != NULL) {
		key.document = document;
		key.version = names_version;
	}
	key.italic = key.texts[CSS_FONT_TEXT_SLANT] != NULL &&
			css_computed_font_style(style) ==
			CSS_FONT_STYLE_ITALIC;
	if (key.angle == CSS_FONT_STYLE_OBLIQUE_ANGLE && key.italic == 0) {
		int i;

		for (i = 0; i < CSS_FONT_TEXT_COUNT; i++)
			if (key.texts[i] != NULL)
				break;
		if (i == CSS_FONT_TEXT_COUNT)
			return NULL;
	}
	return find(&key);
}

/* exported function documented in html/font_details.h */
const struct plot_font_details *font_details_of_face(
		const css_font_face_details *face)
{
	struct key key = { .angle = CSS_FONT_STYLE_OBLIQUE_ANGLE };

	if (face->features == NULL && face->axes == NULL &&
			face->language == NULL)
		return NULL;
	key.texts[CSS_FONT_TEXT_FEATURES] = face->features;
	key.texts[CSS_FONT_TEXT_AXES] = face->axes;
	key.texts[CSS_FONT_TEXT_SYSTEM] = face->language;
	return find(&key);
}

/** Free a name. */
static void free_name(struct feature_name *f)
{
	free(f->family);
	free(f->name);
	free(f);
}

/** Add one name with its values, or replace it. */
static void add_name(const void *document, const char *family,
		size_t family_length, const char *kind, const char *name,
		size_t length, const char *values, uint32_t layer)
{
	struct feature_name *f, **link = &names;
	struct feature_name new = { .document = document, .layer = layer };
	const char *p = values;
	char *end;
	long value;

	while (*p != ';' && *p != '\0' && new.count < 8) {
		value = strtol(p, &end, 10);
		if (end == p || value < 0)
			return;
		new.values[new.count++] = value;
		p = end + strspn(end, " \t\r\n\f");
	}
	if (new.count == 0)
		return;
	for (; (f = *link) != NULL; link = &f->next) {
		if (f->document != document || strcmp(f->kind, kind) != 0 ||
				strlen(f->name) != length || strncmp(f->name,
				name, length) != 0 || strlen(f->family) !=
				family_length || strncasecmp(f->family, family,
				family_length) != 0)
			continue;
		if (f->layer <= layer) {
			f->layer = layer;
			f->count = new.count;
			memcpy(f->values, new.values, sizeof(new.values));
		}
		return;
	}
	f = malloc(sizeof(*f));
	if (f == NULL)
		return;
	*f = new;
	f->family = strndup(family, family_length);
	f->name = strndup(name, length);
	snprintf(f->kind, sizeof(f->kind), "%s", kind);
	if (f->family == NULL || f->name == NULL) {
		free_name(f);
		return;
	}
	*link = f;
}

/** Add the names of a block for each family. */
static void add_block(void *pw, const char *families, const char *kind,
		const char *text, uint32_t layer)
{
	const char *p, *colon, *stop;
	size_t length;

	for (; *families != '\0'; families += length + (families[length] ==
			'\n')) {
		length = strcspn(families, "\n");
		for (p = text; (colon = strchr(p, ':')) != NULL; p = stop) {
			stop = colon + strcspn(colon, ";");
			add_name(pw, families, length, kind, p, colon - p,
					colon + 1 + strspn(colon + 1, " \t\n"),
					layer);
			stop += *stop == ';';
		}
	}
}

/* exported function documented in html/font_details.h */
void font_details_forget(const void *document)
{
	struct feature_name **link = &names, *f;

	while ((f = *link) != NULL) {
		if (f->document != document) {
			link = &f->next;
			continue;
		}
		*link = f->next;
		free_name(f);
		names_version++;
	}
}

/* exported function documented in html/font_details.h */
void font_details_find_names(const void *document, css_select_ctx *ctx,
		const css_media *media, const css_unit_ctx *unit_ctx)
{
	font_details_forget(document);
	css_select_feature_values(ctx, media, unit_ctx, add_block,
			(void *) document);
	names_version++;
}
