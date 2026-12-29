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
 * Words that were shaped. A page has the same words many times, and asks for
 * the width of each before it is painted.
 */

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <utf8proc.h>

#include "utils/utf8.h"
#include "utils/utils.h"
#include "utils/linebreak.h"
#include "netsurf/utf8.h"
#include "netsurf/browser.h"
#include "netsurf/plot_style.h"

#include "framebuffer/gui.h"
#include "framebuffer/font.h"
#include "framebuffer/font_private.h"
#include "framebuffer/font_shape.h"

#include FT_TRUETYPE_TABLES_H

/** Number of lists of words, a power of two */
#define WORD_LISTS 8192

/** Bytes that the words may take before the old ones are forgotten */
#define WORD_MEMORY (3 * 1024 * 1024)

/** Longest word in bytes */
#define WORD_MAX 240

/** Longest text in bytes for fonts that have rules for spaces */
#define TEXT_MAX 4000

/** Most characters of East Asian text in a word */
#define WIDE_MAX 16

/** A glyph of a word. */
struct word_glyph {
	uint32_t glyph; /**< its number in the font */
	int16_t x; /**< place in the word in pixels */
	int16_t y; /**< distance above the line in pixels */
	uint16_t from; /**< first byte of its characters */
	uint16_t to; /**< end of its characters */
	uint8_t font; /**< which of the fonts has it */
};

/** A word that was shaped. */
struct fb_word {
	struct fb_word *next; /**< next word of the list */
	const struct font_choice *choice; /**< its fonts */
	uint32_t hash; /**< number made from the text and the font */
	uint32_t size; /**< size of the font */
	uint16_t length; /**< length of the text */
	uint16_t count; /**< number of glyphs */
	int16_t width; /**< width in pixels */
	bool spaced; /**< there is space between the letters */
	uint8_t way; /**< direction of the text, from the flags of the style */
	struct word_glyph *glyphs; /**< the glyphs from left to right */
	int16_t *advances; /**< width of each character, by its first byte */
	char *text; /**< the text */
};

/** The words that were used lately, and those before them */
static struct fb_word *words[2][WORD_LISTS];

/** Memory of the words that were used lately */
static size_t words_memory;

/** Characters of the word that is shaped */
static struct {
	uint32_t c; /**< the character */
	uint32_t script; /**< its script */
	uint32_t glyph; /**< its glyph in the font */
	uint16_t at; /**< its first byte */
	int16_t width; /**< its width in pixels */
	uint8_t font; /**< the font that has it */
	bool extends; /**< it belongs to the character before */
} chars[TEXT_MAX];

/** Glyphs of the word that is shaped */
static struct word_glyph *made;
static unsigned int made_size, made_count;

/** The style that a font is shaped for */
static const plot_font_style_t *shape_style;

/** Free the words of one half of the cache. */
static void free_words(int half)
{
	struct fb_word *word;
	int i;

	for (i = 0; i < WORD_LISTS; i++) {
		while ((word = words[half][i]) != NULL) {
			words[half][i] = word->next;
			free(word);
		}
	}
}

/* exported interface documented in framebuffer/font_private.h */
void fb_words_forget(void)
{
	free_words(0);
	free_words(1);
	words_memory = 0;
}

/** Get a copy of a table of a font. */
static uint8_t *font_table(void *pw, uint32_t tag, size_t *size)
{
	FT_Face face = fb_font_face(pw);
	FT_ULong length = 0;
	uint8_t *data;

	if (face == NULL || FT_Load_Sfnt_Table(face, tag, 0, NULL, &length) !=
			0 || length == 0)
		return NULL;
	data = malloc(length);
	if (data != NULL && FT_Load_Sfnt_Table(face, tag, 0, data, &length) !=
			0) {
		free(data);
		return NULL;
	}
	*size = length;
	return data;
}

/** Get the glyph of a character with a variation selector or 0. */
static uint32_t font_glyph(void *pw, uint32_t c, uint32_t selector)
{
	FT_Face face;

	if (selector == 0)
		return fb_font_lookup(pw, c);
	face = fb_font_face(pw);
	return face == NULL ? 0 : FT_Face_GetCharVariantIndex(face, c,
			selector);
}

/** Get the width of a glyph in pixels. */
static int font_width(void *pw, uint32_t glyph)
{
	FT_Glyph picture = fb_font_glyph(shape_style, pw, glyph);

	return picture == NULL ? 0 : picture->advance.x >> 16;
}

/** Get the box of a glyph in pixels. */
static bool font_box(void *pw, uint32_t glyph, int box[4])
{
	FT_Glyph picture = fb_font_glyph(shape_style, pw, glyph);
	const FT_BitmapGlyphRec *bitmap = (FT_BitmapGlyph) picture;

	if (picture == NULL || picture->format != FT_GLYPH_FORMAT_BITMAP)
		return false;
	box[0] = bitmap->left;
	box[1] = bitmap->top;
	box[2] = bitmap->bitmap.width;
	box[3] = bitmap->bitmap.rows;
	return true;
}

/** What the shaper asks about a font */
static const struct shape_calls calls = { font_table, font_glyph, font_width,
	font_box };

/** Get the font for shaping, NULL if each character is one glyph. */
static struct shape_font *get_shape(fb_faceid_t *face)
{
	if (face->shape != NULL)
		return face->shape;
	face->shape = shape_font_new(&calls, face, fb_font_details(face));
	if (face->shape != NULL && face->axes != NULL)
		shape_font_set_axes(face->shape, face->axes,
				fb_font_axis_count(face));
	return face->shape;
}

/* exported interface documented in framebuffer/font_private.h */
struct shape_font *fb_words_shape(fb_faceid_t *face)
{
	return get_shape(face);
}

/** Whether a character is a space that ends a word. */
static bool is_space(uint32_t c)
{
	return c <= ' ' || c == 0xa0 || c == 0x200b || fb_font_is_blank(c);
}

/** Whether a character belongs to the one before it. */
static bool is_extension(uint32_t c)
{
	return c >= 0x300 && (linebreak_is_mark(c) || fb_font_is_hidden(c));
}

/** Find out if the fonts of a style have rules for spaces. */
static bool shapes_spaces(struct fb_walker *walker)
{
	struct font_choice *choice = (struct font_choice *)
			walker->font.choice;
	fb_faceid_t *face;
	int i;

	if (choice->spaces >= 0)
		return choice->spaces;
	choice->spaces = choice->fakes && choice->details->position !=
			PLOT_FONT_POSITION_NORMAL;
	for (i = 0; i < choice->count && choice->spaces == 0; i++) {
		face = choice->fonts[i].face;
		if (face->font != NULL && get_shape(face) != NULL &&
				shape_font_uses_space(face->shape,
				fb_font_lookup(face, ' '), choice->details))
			choice->spaces = 1;
	}
	return choice->spaces;
}

/**
 * Find the end of the word that starts at a place.
 *
 * \param walker  the text
 * \param at      start of the word
 * \param max     longest word in bytes
 * \param spaces  whether spaces are part of words
 */
static size_t find_end(const struct fb_walker *walker, size_t at, size_t max,
		bool spaces)
{
	const char *s = walker->string;
	size_t end = walker->length, i = at, next;
	int wide = 0;
	uint32_t c;

	if (spaces == false) {
		next = max < end - at ? at + max : end;
		while (i < next && (uint8_t) (s[i] - 0x21) < 0x5f)
			i++;
		if (i == end || (uint8_t) s[i] <= ' ')
			return i;
	}
	while (i < end) {
		if ((uint8_t) s[i] < 0x80) {
			if ((spaces == false && (uint8_t) s[i] <= ' ') ||
					wide > 0 || i - at >= max)
				break;
			i++;
			continue;
		}
		c = utf8_to_ucs4(s + i, end - i);
		next = utf8_next(s, end, i);
		if (i > at && is_extension(c)) {
			if (next - at > max + 80)
				break;
		} else if ((spaces == false && is_space(c)) || i - at >= max) {
			break;
		} else if (c >= 0x1100 && linebreak_is_wide(c)) {
			if ((wide == 0 && i > at && spaces == false) ||
					wide == WIDE_MAX)
				break;
			wide++;
		} else if (wide > 0) {
			break;
		}
		i = next;
	}
	return i;
}

/** Add a glyph to the word that is shaped. */
static void add_glyph(uint32_t glyph, uint8_t font, int x, int y, size_t from,
		size_t to)
{
	struct word_glyph *more;

	if (made_count == made_size) {
		more = realloc(made, (made_size * 2 + 64) * sizeof(*made));
		if (more == NULL)
			return;
		made = more;
		made_size = made_size * 2 + 64;
	}
	made[made_count++] = (struct word_glyph) { .glyph = glyph,
			.font = font, .x = x, .y = y, .from = from, .to = to };
}

/**
 * Put characters side by side that need no rules.
 *
 * \param from  first character
 * \param to    end of the characters
 * \param end   byte after the last character
 * \param x     place of the first glyph
 * \return the place after the last one
 */
static int place_plain(unsigned int from, unsigned int to, size_t end, int x)
{
	unsigned int i;

	for (i = from; i < to; i++) {
		if (chars[i].c < 0xad || fb_font_is_hidden(chars[i].c) ==
				false)
			add_glyph(chars[i].glyph, chars[i].font, x, 0,
					chars[i].at, i + 1 < to ?
					chars[i + 1].at : end);
		x += chars[i].width;
	}
	return x;
}

/** Give the width of some glyphs to the characters that they stand for. */
static void share_width(unsigned int from, unsigned int to, int width)
{
	unsigned int i, count = 0, n = 0;
	int done = 0, part;

	for (i = from; i < to; i++) {
		chars[i].width = 0;
		count += i == from || chars[i].extends == false;
	}
	for (i = from; i < to; i++) {
		if (i > from && chars[i].extends)
			continue;
		n++;
		part = width * (int) n / (int) count;
		chars[i].width = part - done;
		done = part;
	}
}

/** Use the other bracket in text from right to left. */
static void mirror(struct fb_walker *walker, unsigned int i)
{
	uint32_t c = shape_mirror(chars[i].c), glyph;

	if (c == chars[i].c)
		return;
	glyph = fb_font_lookup(fb_choice_face(walker->font.choice,
			chars[i].font), c);
	if (glyph != 0)
		chars[i].glyph = glyph;
}

/** Whether text of a script goes from right to left. */
static bool is_rtl(const plot_font_style_t *fstyle, uint32_t script)
{
	return (fstyle->flags & (FONTF_LTR | FONTF_RTL)) == 0 ?
			shape_script_is_rtl(script) :
			(fstyle->flags & FONTF_RTL) != 0;
}

/**
 * Shape characters of one font and one script.
 *
 * \param walker  the text
 * \param from    first character
 * \param to      end of the characters
 * \param end     byte after the last character
 * \param x       place of the first glyph
 * \return the place after the last one
 */
static int place_shaped(struct fb_walker *walker, unsigned int from,
		unsigned int to, size_t end, int x)
{
	static uint32_t text[TEXT_MAX];
	const struct font_choice *choice = walker->font.choice;
	fb_faceid_t *face = fb_choice_face(choice, chars[from].font);
	const struct shape_glyph *glyphs;
	struct shape_text t = {
		.text = text,
		.length = to - from,
		.script = chars[from].script,
		.size = (int64_t) walker->fstyle->size * browser_get_dpi() *
				64 / (72 * PLOT_STYLE_SCALE) * face->scale,
		.spaced = (walker->fstyle->letter_spacing != 0 ||
				walker->fstyle->stretch_all) &&
				fb_font_is_cursive(chars[from].c) == false,
		.family = fb_font_family(face),
		.details = choice->details,
		.rtl = is_rtl(walker->fstyle, chars[from].script),
		.tiny = (chars[from].font & FB_SMALL) != 0
	};
	unsigned int count, i, j, first, last, next = to - from;
	bool rtl = t.rtl;
	int start, width;

	for (i = from; i < to; i++)
		text[i - from] = chars[i].c;
	shape_style = walker->fstyle;
	glyphs = shape_run(face->shape, &t, &count);
	if (glyphs == NULL)
		return place_plain(from, to, end, x);
	for (i = 0; i < count; i = j) {
		first = glyphs[i].from;
		start = x;
		last = rtl ? next : to - from;
		for (j = i; rtl == false && j < count; j++) {
			if (glyphs[j].from != first) {
				last = glyphs[j].from;
				break;
			}
		}
		next = first;
		for (j = i; j < count && glyphs[j].from == first; j++) {
			width = glyphs[j].glyph == 0 && last == first + 1 ?
					chars[from + first].width :
					(glyphs[j].width + 32) >> 6;
			add_glyph(glyphs[j].glyph, chars[from].font, x +
					((glyphs[j].x + 32) >> 6),
					(glyphs[j].y + 32) >> 6,
					chars[from + first].at,
					from + last < to ?
					chars[from + last].at : end);
			x += width;
		}
		share_width(from + first, from + last, x - start);
	}
	return x;
}

/** Put glyphs that were placed from left to right in the other order. */
static void turn_around(unsigned int first, int start, int end)
{
	unsigned int i;
	int next = end;

	for (i = made_count; i > first; i--) {
		int x = made[i - 1].x;

		made[i - 1].x = start + end - next;
		next = x;
	}
}

/**
 * Put runs of glyphs that follow each other in the other order.
 *
 * \param first  first glyph of the last run
 * \param x      place of that run
 * \param end    place after it
 */
static void move_first(unsigned int first, int x, int end)
{
	unsigned int i;

	for (i = 0; i < made_count; i++)
		made[i].x += i < first ? end - x : -x;
}

/** Shape the characters of a word. Returns its width. */
static int place_chars(struct fb_walker *walker, unsigned int count,
		size_t end)
{
	const struct font_choice *choice = walker->font.choice;
	bool rtl = (walker->fstyle->flags & FONTF_RTL) != 0;
	unsigned int from, to, first, i;
	struct shape_font *shape;
	size_t stop;
	bool simple;
	int x = 0, start;

	for (from = 0; from < count; from = to) {
		simple = shape_script_is_simple(chars[from].script);
		for (to = from + 1; to < count && chars[to].font ==
				chars[from].font && chars[to].script ==
				chars[from].script; to++)
			simple = simple && chars[to].extends == false;
		stop = to < count ? chars[to].at : end;
		shape = get_shape(fb_choice_face(choice, chars[from].font));
		first = made_count;
		start = x;
		if (shape != NULL && (simple == false ||
				shape_font_is_plain(shape) == false)) {
			x = place_shaped(walker, from, to, stop, x);
		} else {
			for (i = from; rtl && i < to; i++)
				mirror(walker, i);
			x = place_plain(from, to, stop, x);
			if (rtl)
				turn_around(first, start, x);
		}
		if (rtl && first > 0)
			move_first(first, start, x);
	}
	return x;
}

/** Give each character a script: that of its neighbour if it has none. */
static void set_scripts(unsigned int count)
{
	uint32_t script = SHAPE_SCRIPT_COMMON;
	unsigned int i;

	for (i = 0; i < count; i++) {
		chars[i].script = shape_script(chars[i].c);
		if (chars[i].script == SHAPE_SCRIPT_COMMON)
			chars[i].script = script;
		script = chars[i].script;
	}
	for (i = count; i > 0; i--) {
		if (chars[i - 1].script == SHAPE_SCRIPT_COMMON)
			chars[i - 1].script = script;
		script = chars[i - 1].script;
	}
}

/** Use small letters that are made here for the characters that need them. */
static void fake_small(struct fb_walker *walker, unsigned int count)
{
	const struct font_choice *choice = walker->font.choice;
	int caps = choice->details->caps, font;
	FT_Glyph picture;
	unsigned int i;
	bool tiny = false;
	uint32_t c;

	for (i = 0; i < count; i++) {
		font = chars[i].font;
		if (choice->fonts[font].faked == false)
			continue;
		c = chars[i].c;
		if (choice->fonts[font].raise != 0) {
			tiny = true;
		} else if (chars[i].extends == false) {
			tiny = utf8proc_tolower(c) != (int32_t) c &&
					caps != PLOT_FONT_CAPS_SMALL &&
					caps != PLOT_FONT_CAPS_PETITE;
			if (caps != PLOT_FONT_CAPS_UNICASE &&
					utf8proc_toupper(c) != (int32_t) c) {
				tiny = true;
				chars[i].c = utf8proc_toupper(c);
			}
		}
		if (tiny == false)
			continue;
		chars[i].font |= FB_SMALL;
		if (chars[i].c != c)
			chars[i].glyph = fb_font_lookup(
					choice->fonts[font].tiny, chars[i].c);
		picture = fb_font_glyph(walker->fstyle,
				choice->fonts[font].tiny, chars[i].glyph);
		if (picture != NULL && chars[i].width != 0)
			chars[i].width = picture->advance.x >> 16;
	}
}

/**
 * Put a mark that a font does not have together with the letter before it, if
 * the font has them as one character. A character that is not seen takes the
 * place of the mark.
 */
static void join_mark(struct fb_walker *walker, unsigned int mark)
{
	const struct font_choice *choice = walker->font.choice;
	unsigned int base = mark - 1;
	const struct advance *a;
	uint32_t both, glyph;

	while (base > 0 && chars[base].c == 0xfeff)
		base--;
	both = shape_compose(chars[base].c, chars[mark].c);
	glyph = both == 0 ? 0 : fb_font_lookup(choice->fonts[
			chars[base].font].face, both);
	if (glyph == 0)
		return;
	a = fb_font_advance(walker->fstyle, &walker->font, both);
	if (a->font != chars[base].font)
		return;
	chars[base].c = both;
	chars[base].glyph = glyph;
	chars[base].width = a->width;
	chars[mark].c = 0xfeff;
	chars[mark].glyph = 0;
	chars[mark].width = 0;
	chars[mark].font = chars[base].font;
}

/** Read a word and find a font for each character. Returns their number. */
static unsigned int read_chars(struct fb_walker *walker, const char *text,
		size_t length)
{
	const struct font_choice *choice = walker->font.choice;
	const struct advance *a;
	unsigned int count = 0;
	size_t at, next;
	uint32_t c;
	FT_UInt glyph;

	for (at = 0; at < length && count < TEXT_MAX; at = next, count++) {
		c = utf8_to_ucs4(text + at, length - at);
		next = utf8_next(text, length, at);
		a = fb_font_advance(walker->fstyle, &walker->font, next + 3 <=
				length && memcmp(text + next, "\xef\xb8\x8f",
				3) == 0 ? c | FB_PICTURE : c);
		chars[count].c = c;
		chars[count].at = at;
		chars[count].glyph = a->glyph;
		chars[count].font = a->font;
		chars[count].width = a->width;
		chars[count].extends = count > 0 && is_extension(c);
		if (chars[count].extends == false || a->font ==
				chars[count - 1].font)
			continue;
		glyph = fb_font_lookup(choice->fonts[chars[count - 1].font]
				.face, c);
		if (glyph != 0 || fb_font_is_hidden(c)) {
			chars[count].font = chars[count - 1].font;
			chars[count].glyph = glyph;
		} else {
			join_mark(walker, count);
		}
	}
	return count;
}

/** Make a word that is not known. */
static struct fb_word *make_word(struct fb_walker *walker, const char *text,
		size_t length)
{
	struct fb_word *word;
	unsigned int count, i;
	size_t size;
	int width;

	count = read_chars(walker, text, length);
	set_scripts(count);
	if (walker->font.choice->fakes)
		fake_small(walker, count);
	made_count = 0;
	width = place_chars(walker, count, length);
	size = sizeof(*word) + made_count * sizeof(*made) + length *
			sizeof(*word->advances) + length;
	word = malloc(size);
	if (word == NULL)
		return NULL;
	word->glyphs = (struct word_glyph *) (word + 1);
	word->advances = (int16_t *) (word->glyphs + made_count);
	word->text = (char *) (word->advances + length);
	word->length = length;
	word->count = made_count;
	word->width = width;
	if (made_count > 0)
		memcpy(word->glyphs, made, made_count * sizeof(*made));
	memset(word->advances, 0, length * sizeof(*word->advances));
	memcpy(word->text, text, length);
	for (i = 0; i < count; i++)
		word->advances[chars[i].at] = chars[i].width;
	if (words_memory > WORD_MEMORY) {
		free_words(1);
		memcpy(words[1], words[0], sizeof(words[0]));
		memset(words[0], 0, sizeof(words[0]));
		words_memory = 0;
	}
	words_memory += size;
	return word;
}

/** Get the direction that a style gives its text. */
static uint8_t way_of(const plot_font_style_t *fstyle)
{
	return fstyle->flags & (FONTF_LTR | FONTF_RTL);
}

/** Look for a word in one half of the cache. */
static struct fb_word **search(struct fb_word **link,
		const struct fb_walker *walker, uint32_t hash, const char *text,
		size_t length, bool spaced)
{
	struct fb_word *word;

	for (; (word = *link) != NULL; link = &word->next)
		if (word->hash == hash && word->length == length &&
				word->choice == walker->font.choice &&
				word->size == walker->font.size &&
				word->spaced == spaced &&
				word->way == way_of(walker->fstyle) &&
				memcmp(word->text, text, length) == 0)
			return link;
	return NULL;
}

/** Get a word, from the cache if it is there. */
static struct fb_word *get_word(struct fb_walker *walker, const char *text,
		size_t length)
{
	bool spaced = walker->fstyle->letter_spacing != 0 ||
				walker->fstyle->stretch_all;
	uint32_t hash = (walker->font.size * 31 + way_of(walker->fstyle)) ^
			((uint32_t)(uintptr_t) walker->font.choice >> 3);
	struct fb_word **link, *word;
	unsigned int list;
	uint32_t part;
	size_t i;

	for (i = 0; i + 4 <= length; i += 4) {
		memcpy(&part, text + i, 4);
		hash = (hash ^ part) * 0x9e3779b1;
		hash ^= hash >> 15;
	}
	for (; i < length; i++)
		hash = (hash ^ (uint8_t) text[i]) * 16777619;
	hash ^= hash >> 15;
	list = hash & (WORD_LISTS - 1);
	link = search(&words[0][list], walker, hash, text, length, spaced);
	if (link != NULL)
		return *link;
	link = search(&words[1][list], walker, hash, text, length, spaced);
	if (link != NULL) {
		word = *link;
		*link = word->next;
		words_memory += sizeof(*word) + word->count * sizeof(*made) +
				3 * length;
	} else {
		word = make_word(walker, text, length);
		if (word == NULL)
			return NULL;
		word->hash = hash;
		word->choice = walker->font.choice;
		word->size = walker->font.size;
		word->spaced = spaced;
		word->way = way_of(walker->fstyle);
	}
	word->next = words[0][list];
	words[0][list] = word;
	return word;
}

/* exported interface documented in framebuffer/font_private.h */
void fb_words_begin(struct fb_walker *walker, const plot_font_style_t *fstyle,
		const char *string, size_t length)
{
	walker->fstyle = fstyle;
	walker->string = string;
	walker->length = length;
	walker->word = NULL;
	walker->start = walker->end = 0;
	walker->width = 0;
	fb_font_find(fstyle, &walker->font);
	if (walker->font.choice == NULL)
		walker->end = length;
}

/** Whether a wide character needs no rules. */
static bool is_plain_wide(struct fb_walker *walker, const struct advance *a)
{
	struct shape_font *shape = get_shape(walker->font.choice->fonts[
			a->font].face);

	return walker->font.choice->fakes == false && (shape == NULL || shape_font_is_plain(shape)) &&
			shape_script_is_simple(shape_script(a->ucs4));
}

/* exported interface documented in framebuffer/font_private.h */
void fb_words_find(struct fb_walker *walker, size_t at)
{
	bool spaces = shapes_spaces(walker);
	const struct advance *a;
	const char *s = walker->string;
	uint32_t c;
	size_t next, end;

	walker->start = at;
	walker->word = NULL;
	if ((uint8_t) s[at] > ' ' && (uint8_t) s[at] < 0x80) {
		end = find_end(walker, at, spaces ? TEXT_MAX - 100 : WORD_MAX,
				spaces);
	} else {
		c = utf8_to_ucs4(s + at, walker->length - at);
		next = utf8_next(s, walker->length, at);
		if (spaces == false && is_space(c)) {
			walker->end = next;
			walker->width = fb_font_advance(walker->fstyle,
					&walker->font, c)->width;
			return;
		}
		end = find_end(walker, at, spaces ? TEXT_MAX - 100 : WORD_MAX,
				spaces);
		if (c >= 0x1100 && linebreak_is_wide(c) && (next ==
				walker->length || is_extension(utf8_to_ucs4(
				s + next, walker->length - next)) == false)) {
			a = fb_font_advance(walker->fstyle, &walker->font, c);
			if (is_plain_wide(walker, a)) {
				walker->end = next;
				walker->width = a->width;
				return;
			}
		}
	}
	walker->end = end;
	walker->word = get_word(walker, s + at, end - at);
	walker->width = 0;
}

/* exported interface documented in framebuffer/font_private.h */
int fb_words_width(const struct fb_word *word)
{
	return word->width;
}

/* exported interface documented in framebuffer/font_private.h */
const int16_t *fb_words_advances(const struct fb_word *word)
{
	return word->advances;
}

/** Get the space after some characters. */
static int64_t extra_of(const plot_font_style_t *fstyle, const char *text,
		size_t length, size_t from, size_t to)
{
	int64_t extra = 0;
	uint32_t c;

	while (from < to) {
		c = utf8_to_ucs4(text + from, length - from);
		from = utf8_next(text, length, from);
		extra += fb_font_extra(fstyle, c, text + from, length - from);
	}
	return extra;
}

/**
 * Get the style that a scaled text was measured with.
 *
 * \param fstyle  style of the text
 * \param room    place for the other style
 */
const plot_font_style_t *fb_font_measured(const plot_font_style_t *fstyle,
		plot_font_style_t *room)
{
	if (fstyle->zoom == 0 || fstyle->measured == 0)
		return fstyle;
	*room = *fstyle;
	room->size = fstyle->measured;
	room->letter_spacing = lroundf(fstyle->letter_spacing / fstyle->zoom);
	room->word_spacing = lroundf(fstyle->word_spacing / fstyle->zoom);
	room->stretch = lroundf(fstyle->stretch / fstyle->zoom);
	room->zoom = 0;
	return room;
}

/** Get the place of a glyph along the text, in quarters of a pixel. */
static int along(const plot_font_style_t *fstyle, int from, int at)
{
	return fstyle->zoom == 0 || fstyle->measured == 0 ? at * 4 :
			from * 4 + (int) lroundf((at - from) * 4 *
			fstyle->zoom);
}

/** Get the height of a glyph in text that was scaled. */
static int scaled(const plot_font_style_t *fstyle, int from, int at)
{
	return fstyle->zoom == 0 || fstyle->measured == 0 ? at :
			from + (int) lroundf((at - from) * fstyle->zoom);
}

/**
 * Paint one glyph.
 *
 * \param x  its place in quarters of a pixel
 */
static void draw_glyph(const plot_font_style_t *fstyle,
		const struct font_choice *choice, uint32_t number, int font,
		int x, int y, fb_glyph_draw *draw, void *pw)
{
	FT_Glyph glyph;
	FT_BitmapGlyph between = NULL;
	fb_faceid_t *face = fb_choice_face(choice, font);
	int quarter = x & 3;

	x >>= 2;
	if ((font & FB_SMALL) != 0) {
		font &= ~FB_SMALL;
		y -= choice->fonts[font].raise * (fstyle->size *
				browser_get_dpi() / 72) / 100 /
				PLOT_STYLE_SCALE;
	}
	if (draw == NULL) {
		fb_font_trace(fstyle, face, number, x, y,
				choice->fonts[font].thick, pw);
		return;
	}
	if (fstyle->zoom != 0)
		between = fb_font_glyph_between(fstyle, face, number, quarter);
	if (between != NULL) {
		draw(pw, between, x, y, choice->fonts[font].thick);
		return;
	}
	glyph = fb_font_glyph(fstyle, face, number);
	if (glyph != NULL && glyph->format == FT_GLYPH_FORMAT_BITMAP)
		draw(pw, (FT_BitmapGlyph) glyph, x, y,
				choice->fonts[font].thick);
}

/**
 * Paint text that goes from right to left.
 *
 * The space for a letter is at its left.
 */
static void draw_rtl(const plot_font_style_t *fstyle, int x, int y,
		const char *text, size_t length, fb_glyph_draw *draw, void *pw)
{
	plot_font_style_t room;
	const plot_font_style_t *laid = fb_font_measured(fstyle, &room);
	bool spaced = fb_font_is_spaced(laid);
	const struct word_glyph *g;
	const struct advance *a;
	struct fb_walker walker;
	int64_t extra = 0;
	int right = 0, shift, i;
	size_t at;
	uint32_t c;

	fb_font_width(laid, text, length, &right);
	right += x;
	fb_words_begin(&walker, laid, text, length);
	for (at = walker.end; at < length; at = walker.end) {
		fb_words_find(&walker, at);
		if (walker.word == NULL) {
			c = utf8_to_ucs4(text + at, length - at);
			right -= walker.width;
			if (fb_font_is_blank(c) == false && (c < 0xad ||
					fb_font_is_hidden(c) == false)) {
				a = fb_font_advance(laid, &walker.font, c);
				draw_glyph(fstyle, a->choice, a->glyph,
						a->font, along(fstyle, x,
						right - (int) ((extra + 512) >>
						10)), y, draw, pw);
			}
		} else {
			right -= walker.word->width;
			g = walker.word->glyphs;
			for (i = 0; i < walker.word->count; i++, g++) {
				shift = (extra + (spaced ? extra_of(laid,
						text, length, at, at +
						g->from) : 0) + 512) >> 10;
				draw_glyph(fstyle, walker.word->choice,
						g->glyph, g->font,
						along(fstyle, x, right +
						g->x - shift), scaled(fstyle,
						y, y - g->y), draw, pw);
			}
		}
		if (spaced)
			extra += extra_of(laid, text, length, at,
					walker.end);
	}
}

/* exported interface documented in framebuffer/freetype_font.h */
void fb_font_draw(const plot_font_style_t *fstyle, int x, int y,
		const char *text, size_t length, fb_glyph_draw *draw, void *pw)
{
	plot_font_style_t room;
	const plot_font_style_t *laid = fb_font_measured(fstyle, &room);
	bool spaced = fb_font_is_spaced(laid);
	struct fb_walker walker;
	const struct word_glyph *g;
	const struct advance *a;
	int64_t extra = 0;
	int sum = x, shift;
	size_t at, from;
	uint32_t c;
	int i;

	if ((fstyle->flags & FONTF_RTL) != 0) {
		draw_rtl(fstyle, x, y, text, length, draw, pw);
		return;
	}
	fb_words_begin(&walker, laid, text, length);
	for (at = walker.end; at < length; at = walker.end) {
		fb_words_find(&walker, at);
		shift = (extra + 512) >> 10;
		if (walker.word == NULL) {
			c = utf8_to_ucs4(text + at, length - at);
			if (fb_font_is_blank(c) == false && (c < 0xad ||
					fb_font_is_hidden(c) == false)) {
				a = fb_font_advance(laid, &walker.font, c);
				draw_glyph(fstyle, a->choice, a->glyph,
						a->font, along(fstyle, x, sum +
						shift), y, draw, pw);
			}
			sum += walker.width;
			if (spaced)
				extra += extra_of(laid, text, length, at,
						walker.end);
			continue;
		}
		g = walker.word->glyphs;
		from = walker.word->count > 0 ? g->from : 0;
		for (i = 0; i < walker.word->count; i++, g++) {
			if (spaced && g->from != from) {
				extra += extra_of(laid, text, length, at +
						from, at + g[-1].to);
				from = g->from;
				shift = (extra + 512) >> 10;
			}
			draw_glyph(fstyle, walker.word->choice, g->glyph,
					g->font, along(fstyle, x, sum + g->x +
					shift), scaled(fstyle, y, y - g->y),
					draw, pw);
		}
		if (spaced && walker.word->count > 0)
			extra += extra_of(laid, text, length, at + from,
					at + g[-1].to);
		sum += walker.word->width;
	}
}
