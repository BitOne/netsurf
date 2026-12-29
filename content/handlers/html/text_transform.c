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
 * Changes of letters by text-transform, and the language of a text
 * (implementation).
 */

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <utf8proc.h>
#include <libcss/libcss.h>

#include "utils/utf8.h"

#include "html/text_case.inc"
#include "html/text_transform.h"

/** A text that grows. */
struct buffer {
	char *data;
	size_t length;
	size_t size;
};

/** Ways to change the case of a letter */
enum letter_case { CASE_KEEP, CASE_UPPER, CASE_LOWER, CASE_TITLE };

/** Add a character to a text. */
static void add(struct buffer *b, uint32_t c)
{
	char *data;

	if (b->size - b->length < 8) {
		data = realloc(b->data, b->size * 2 + 64);
		if (data == NULL)
			return;
		b->data = data;
		b->size = b->size * 2 + 64;
	}
	if (c < 0x80)
		b->data[b->length++] = c;
	else
		b->length += utf8_from_ucs4(c, b->data + b->length);
}

/** Whether a character is a letter, a digit or a mark on one. */
static bool is_word(uint32_t c)
{
	utf8proc_category_t category;

	if (c < 0x80)
		return (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32)
				<= 'z');
	category = utf8proc_category(c);
	return (category >= UTF8PROC_CATEGORY_LU && category <=
			UTF8PROC_CATEGORY_NO) || (c >= 0x24b6 && c <= 0x24e9);
}

/** Whether a character can be in the middle of a word. */
static bool is_inside_word(uint32_t c)
{
	return c == '\'' || c == 0x2019 || c == 0xad || c == 0xb7 ||
			c == 0x200c || c == 0x200d || c == '_';
}

/** Add the capital of a letter. */
static void add_capital(struct buffer *b, uint32_t c, bool title)
{
	const size_t count = sizeof(special_case) / sizeof(*special_case);
	size_t i, j;

	for (i = 0; c >= 0xdf && i < count && special_case[i][0] <= c; i++) {
		if (special_case[i][0] != c)
			continue;
		for (j = title ? 4 : 1; j < (title ? 7u : 4u) &&
				special_case[i][j] != 0; j++)
			add(b, special_case[i][j]);
		return;
	}
	add(b, title ? utf8proc_totitle(c) : utf8proc_toupper(c));
}

/**
 * Add the capital of a Greek letter, which has no accents.
 *
 * \param b       the text
 * \param c       the letter
 * \param accent  whether the letter before had an accent, updated
 * \param alone   the letter is a word
 * \return false if it is not a Greek letter
 */
static bool add_greek(struct buffer *b, uint32_t c, bool *accent, bool alone)
{
	utf8proc_int32_t parts[8];
	utf8proc_ssize_t count, i;
	bool before = *accent, two_dots = false, mark = false;
	int last = 0;

	if (c >= 0x300 && c <= 0x345) {
		if (c == 0x301 || c == 0x300 || c == 0x342)
			*accent = true;
		return c == 0x301 || c == 0x300 || c == 0x342 || c == 0x313 ||
				c == 0x314 || c == 0x345;
	}
	*accent = false;
	if ((c < 0x370 || c > 0x3ff) && (c < 0x1f00 || c > 0x1fff))
		return false;
	if (alone && c == 0x3ae) {
		add(b, 0x389);
		return true;
	}
	count = utf8proc_decompose_char(c, parts, 8, UTF8PROC_DECOMPOSE |
			UTF8PROC_STABLE, &last);
	if (count <= 0 || count > 8)
		return false;
	for (i = 1; i < count; i++) {
		if (parts[i] == 0x308)
			two_dots = true;
		if (parts[i] == 0x301 || parts[i] == 0x300 ||
				parts[i] == 0x342)
			mark = true;
	}
	c = utf8proc_toupper(parts[0]);
	if (c == 0x399 && (two_dots || (before && mark == false)))
		c = 0x3aa;
	else if (c == 0x3a5 && (two_dots || (before && mark == false)))
		c = 0x3ab;
	add(b, c);
	*accent = mark && two_dots == false;
	return true;
}

/** Get the wide form of a character. */
static uint32_t full_width(uint32_t c)
{
	static const uint32_t signs[][2] = { { ' ', 0x3000 }, { 0xa2, 0xffe0 },
		{ 0xa3, 0xffe1 }, { 0xac, 0xffe2 }, { 0xaf, 0xffe3 },
		{ 0xa6, 0xffe4 }, { 0xa5, 0xffe5 }, { 0x20a9, 0xffe6 },
		{ 0x2985, 0xff5f }, { 0x2986, 0xff60 } };
	utf8proc_int32_t wide;
	int last = 0;
	size_t i;

	if (c >= 0x21 && c <= 0x7e)
		return c + 0xfee0;
	if (c >= 0xff61 && c <= 0xffee && utf8proc_decompose_char(c, &wide, 1,
			UTF8PROC_DECOMPOSE | UTF8PROC_COMPAT, &last) == 1)
		return wide;
	for (i = 0; i < sizeof(signs) / sizeof(*signs); i++)
		if (signs[i][0] == c)
			return signs[i][1];
	return c;
}

/** Get the large form of a small kana letter. */
static uint32_t full_kana(uint32_t c)
{
	static const uint16_t kana[][2] = { { 0x3095, 0x304b },
		{ 0x3096, 0x3051 }, { 0x30f5, 0x30ab }, { 0x30f6, 0x30b1 },
		{ 0x31f0, 0x30af }, { 0x31f1, 0x30b7 }, { 0x31f2, 0x30b9 },
		{ 0x31f3, 0x30c8 }, { 0x31f4, 0x30cc }, { 0x31f5, 0x30cf },
		{ 0x31f6, 0x30d2 }, { 0x31f7, 0x30d5 }, { 0x31f8, 0x30d8 },
		{ 0x31f9, 0x30db }, { 0x31fa, 0x30e0 }, { 0x31fb, 0x30e9 },
		{ 0x31fc, 0x30ea }, { 0x31fd, 0x30eb }, { 0x31fe, 0x30ec },
		{ 0x31ff, 0x30ed }, { 0xff67, 0xff71 }, { 0xff68, 0xff72 },
		{ 0xff69, 0xff73 }, { 0xff6a, 0xff74 }, { 0xff6b, 0xff75 },
		{ 0xff6c, 0xff94 }, { 0xff6d, 0xff95 }, { 0xff6e, 0xff96 },
		{ 0xff6f, 0xff82 } };
	static const uint32_t rare[][2] = { { 0x1b132, 0x3053 },
		{ 0x1b150, 0x3090 }, { 0x1b151, 0x3091 }, { 0x1b152, 0x3092 },
		{ 0x1b155, 0x30b3 }, { 0x1b164, 0x30f0 }, { 0x1b165, 0x30f1 },
		{ 0x1b166, 0x30f2 }, { 0x1b167, 0x30f3 } };
	uint32_t base = c >= 0x30a0 ? c - 0x60 : c;
	size_t i;

	if (c < 0x3041)
		return c;
	if (c < 0x3100 && ((base >= 0x3041 && base <= 0x3049 && (base & 1)) ||
			base == 0x3063 || base == 0x3083 || base == 0x3085 ||
			base == 0x3087 || base == 0x308e))
		return c + 1;
	for (i = 0; i < sizeof(kana) / sizeof(*kana); i++)
		if (kana[i][0] == c)
			return kana[i][1];
	for (i = 0; c > 0xffff && i < sizeof(rare) / sizeof(*rare); i++)
		if (rare[i][0] == c)
			return rare[i][1];
	return c;
}

/** Decode the character at the start of a text, or return 0 at its end. */
static uint32_t peek(const char *s, size_t length)
{
	return length == 0 ? 0 : utf8_to_ucs4(s, length);
}

/** Whether a text goes on with a letter, after any marks. */
static bool letter_follows(const char *s, size_t length)
{
	size_t at = 0;
	uint32_t c;

	while (at < length) {
		c = utf8_to_ucs4(s + at, length - at);
		at = utf8_next(s, length, at);
		if (is_word(c) && utf8proc_category(c) != UTF8PROC_CATEGORY_MN)
			return true;
		if (is_inside_word(c) == false && is_word(c) == false)
			return false;
	}
	return false;
}

/** Change the case of all letters of a text. */
static void change_case(struct buffer *b, const char *s,
		enum letter_case how, enum text_language lang, uint32_t before)
{
	size_t length = strlen(s), at, next;
	bool in_word = is_word(before) || is_inside_word(before);
	bool accent = false, word;
	enum letter_case now;
	uint32_t c, after;

	for (at = 0; at < length; at = next, before = c) {
		c = utf8_to_ucs4(s + at, length - at);
		next = utf8_next(s, length, at);
		after = peek(s + next, length - next);
		word = is_word(c);
		now = how != CASE_TITLE ? how : word && in_word == false ?
				CASE_UPPER : CASE_KEEP;
		if (word)
			in_word = true;
		else if (is_inside_word(c) == false || c == '_')
			in_word = false;
		if (now == CASE_KEEP) {
			add(b, c);
		} else if (now == CASE_LOWER) {
			if (lang == TEXT_TURKISH && c == 'I') {
				add(b, after == 0x307 ? 'i' : 0x131);
				if (after == 0x307)
					next = utf8_next(s, length, next);
			} else if (c == 0x130) {
				add(b, 'i');
				if (lang != TEXT_TURKISH)
					add(b, 0x307);
			} else if (c == 0x3a3 && is_word(before) &&
					letter_follows(s + next, length - next)
					== false) {
				add(b, 0x3c2);
			} else if (lang == TEXT_LITHUANIAN && (c == 'I' ||
					c == 'J' || c == 0x12e) && (after ==
					0x300 || after == 0x301 || after ==
					0x303)) {
				add(b, utf8proc_tolower(c));
				add(b, 0x307);
			} else if (lang == TEXT_LITHUANIAN && (c == 0xcc ||
					c == 0xcd || c == 0x128)) {
				add(b, 'i');
				add(b, 0x307);
				add(b, c == 0xcc ? 0x300 : c == 0xcd ? 0x301 :
						0x303);
			} else {
				add(b, utf8proc_tolower(c));
			}
		} else if (lang == TEXT_TURKISH && c == 'i') {
			add(b, 0x130);
		} else if (lang == TEXT_LITHUANIAN && (c == 'i' || c == 'j' ||
				c == 0x12f) && after == 0x307) {
			add(b, utf8proc_toupper(c));
			next = utf8_next(s, length, next);
		} else if (lang == TEXT_DUTCH && how == CASE_TITLE &&
				(c | 32) == 'i' && (after | 32) == 'j') {
			add(b, 'I');
			add(b, 'J');
			next++;
		} else if (lang == TEXT_GREEK && how == CASE_UPPER) {
			if (add_greek(b, c, &accent, is_word(before) == false &&
					is_word(after) == false) == false)
				add_capital(b, c, false);
		} else {
			add_capital(b, c, how == CASE_TITLE);
		}
	}
}

/* exported function documented in html/text_transform.h */
char *text_transform(const char *s, uint8_t how, enum text_language lang,
		uint32_t before)
{
	static const enum letter_case cases[] = {
		[CSS_TEXT_TRANSFORM_CAPITALIZE] = CASE_TITLE,
		[CSS_TEXT_TRANSFORM_UPPERCASE] = CASE_UPPER,
		[CSS_TEXT_TRANSFORM_LOWERCASE] = CASE_LOWER,
		[CSS_TEXT_TRANSFORM_NONE] = CASE_KEEP
	};
	struct buffer b = { 0 }, wide = { 0 };
	size_t at;
	uint32_t c;

	change_case(&b, s, cases[how & CSS_TEXT_TRANSFORM_CASE], lang, before);
	add(&b, 0);
	if ((how & (CSS_TEXT_TRANSFORM_FULL_WIDTH |
			CSS_TEXT_TRANSFORM_FULL_SIZE_KANA)) == 0 ||
			b.data == NULL)
		return b.data;
	for (at = 0; at < b.length; at = utf8_next(b.data, b.length, at)) {
		c = utf8_to_ucs4(b.data + at, b.length - at);
		if (how & CSS_TEXT_TRANSFORM_FULL_WIDTH)
			c = full_width(c);
		if (how & CSS_TEXT_TRANSFORM_FULL_SIZE_KANA)
			c = full_kana(c);
		add(&wide, c);
	}
	free(b.data);
	return wide.data;
}

/** Get the language of a tag such as "zh-Hant". */
static enum text_language read_tag(const char *tag, size_t length)
{
	static const struct {
		char tag[4];
		enum text_language language;
	} names[] = {
		{ "ja", TEXT_JAPANESE }, { "zh", TEXT_CHINESE },
		{ "yue", TEXT_CHINESE }, { "ko", TEXT_KOREAN },
		{ "tr", TEXT_TURKISH }, { "az", TEXT_TURKISH },
		{ "crh", TEXT_TURKISH }, { "tt", TEXT_TURKISH },
		{ "ba", TEXT_TURKISH }, { "nl", TEXT_DUTCH },
		{ "el", TEXT_GREEK }, { "lt", TEXT_LITHUANIAN },
		{ "de", TEXT_GERMAN }
	};
	size_t i, n;

	for (i = 0; i < sizeof(names) / sizeof(*names); i++) {
		n = strlen(names[i].tag);
		if (length >= n && strncasecmp(tag, names[i].tag, n) == 0 &&
				(length == n || tag[n] == '-'))
			return names[i].language;
	}
	return TEXT_OTHER;
}

/* exported function documented in html/text_transform.h */
enum text_language text_find_language(dom_node *n)
{
	static dom_string *names[2];
	enum text_language language = TEXT_OTHER;
	dom_node_type type;
	dom_string *value;
	dom_node *parent;
	bool found = false;
	int i;

	if (names[0] == NULL && (dom_string_create((const uint8_t *) "lang", 4,
			&names[0]) != DOM_NO_ERR || dom_string_create(
			(const uint8_t *) "xml:lang", 8, &names[1]) !=
			DOM_NO_ERR))
		return language;
	for (n = dom_node_ref(n); n != NULL; n = parent) {
		if (dom_node_get_node_type(n, &type) != DOM_NO_ERR)
			type = DOM_TEXT_NODE;
		for (i = 0; i < 2 && type == DOM_ELEMENT_NODE &&
				found == false; i++) {
			value = NULL;
			if (dom_element_get_attribute(n, names[i], &value) !=
					DOM_NO_ERR || value == NULL)
				continue;
			language = read_tag(dom_string_data(value),
					dom_string_byte_length(value));
			dom_string_unref(value);
			found = true;
		}
		parent = NULL;
		if (found == false)
			dom_node_get_parent_node(n, &parent);
		dom_node_unref(n);
	}
	return language;
}
