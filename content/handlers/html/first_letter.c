/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * The first letter of a block, for the pseudo element ::first-letter.
 *
 * The letter is taken out of its text box and gets boxes of its own before it.
 */

#include <string.h>
#include <dom/dom.h>

#include "utils/talloc.h"
#include "utils/utf8.h"
#include "css/utils.h"
#include "html/private.h"
#include "html/box.h"
#include "html/box_construct.h"
#include "html/box_manipulate.h"
#include "html/layout.h"
#include "html/generated.h"
#include "html/fonts.h"
#include "html/redraw_layers.h"

/** Kinds of characters */
enum kind {
	KIND_LETTER,	/**< all others */
	KIND_OPEN,	/**< opening punctuation and dashes */
	KIND_PUNCTUATION, /**< all other punctuation */
	KIND_SEPARATOR,	/**< space between words */
	KIND_SPACE,	/**< other spaces */
	KIND_MARK	/**< belongs to the character before */
};

/**
 * Punctuation and marks of Unicode, sorted. Every item is a range: 21 bits for
 * the first character, 2 bits for the kind, 9 bits for the number of characters
 * after the first one.
 */
static const uint32_t kinds[] = {
	0x01400021, 0x01400025, 0x00200028, 0x00c00029, 0x0040002c, 0x0020002d,
	0x00c0002e, 0x00c0003a, 0x00c0003f, 0x0020005b, 0x00c0005c, 0x0040005f,
	0x0020007b, 0x0040007d, 0x004000a1, 0x004000a7, 0x004000ab, 0x00c000b6,
	0x004000bb, 0x004000bf, 0x37e00300, 0x0040037e, 0x00400387, 0x03600483,
	0x02c0055a, 0x00400589, 0x0020058a, 0x16600591, 0x002005be, 0x006005bf,
	0x004005c0, 0x00e005c1, 0x004005c3, 0x00e005c4, 0x004005c6, 0x006005c7,
	0x00c005f3, 0x00c00609, 0x00c0060c, 0x05600610, 0x0040061b, 0x0140061d,
	0x0a60064b, 0x01c0066a, 0x00600670, 0x004006d4, 0x036006d6, 0x02e006df,
	0x00e006e7, 0x01e006ea, 0x06c00700, 0x00600711, 0x0d600730, 0x056007a6,
	0x046007eb, 0x014007f7, 0x006007fd, 0x01e00816, 0x0460081b, 0x01600825,
	0x02600829, 0x07400830, 0x01600859, 0x0040085e, 0x04600897, 0x0be008ca,
	0x106008e3, 0x0160093a, 0x08e0093e, 0x03600951, 0x00e00962, 0x00c00964,
	0x00400970, 0x01600981, 0x006009bc, 0x07e009be, 0x006009d7, 0x00e009e2,
	0x004009fd, 0x02e009fe, 0x0ae00a3c, 0x00e00a70, 0x00600a75, 0x00400a76,
	0x01600a81, 0x00600abc, 0x07e00abe, 0x00e00ae2, 0x00400af0, 0x04e00afa,
	0x00600b3c, 0x0ce00b3e, 0x00e00b62, 0x00600b82, 0x07e00bbe, 0x00600bd7,
	0x02600c00, 0x00600c3c, 0x0c600c3e, 0x00e00c62, 0x00400c77, 0x01600c81,
	0x00400c84, 0x00600cbc, 0x0c600cbe, 0x00e00ce2, 0x08600cf3, 0x00e00d3b,
	0x07e00d3e, 0x00600d57, 0x00e00d62, 0x01600d81, 0x0ae00dca, 0x00e00df2,
	0x00400df4, 0x00600e31, 0x03600e34, 0x03e00e47, 0x00400e4f, 0x00c00e5a,
	0x00600eb1, 0x04600eb4, 0x03600ec8, 0x07400f04, 0x00400f14, 0x00e00f18,
	0x00600f35, 0x00600f37, 0x00600f39, 0x00200f3a, 0x00400f3b, 0x00200f3c,
	0x00400f3d, 0x00e00f3e, 0x09e00f71, 0x00400f85, 0x00e00f86, 0x17e00f8d,
	0x00600fc6, 0x02400fd0, 0x00c00fd9, 0x09e0102b, 0x02c0104a, 0x01e01056,
	0x0160105e, 0x01601062, 0x03601067, 0x01e01071, 0x05e01082, 0x0060108f,
	0x01e0109a, 0x004010fb, 0x0160135d, 0x04401360, 0x00201400, 0x0040166e,
	0x0020169b, 0x0040169c, 0x014016eb, 0x01e01712, 0x01601732, 0x00c01735,
	0x00e01752, 0x00e01772, 0x0fe017b4, 0x014017d4, 0x014017d8, 0x006017dd,
	0x02c01800, 0x00201806, 0x01c01807, 0x0160180b, 0x0060180f, 0x00e01885,
	0x006018a9, 0x0de01920, 0x00c01944, 0x02601a17, 0x00c01a1e, 0x15601a55,
	0x03401aa0, 0x02c01aa8, 0x2a601ab0, 0x08601b34, 0x00c01b4e, 0x03401b5a,
	0x04601b6b, 0x01401b7d, 0x01601b80, 0x06601ba1, 0x06e01be6, 0x01c01bfc,
	0x09e01c24, 0x02401c3b, 0x00c01c7e, 0x03c01cc0, 0x01601cd0, 0x00401cd3,
	0x0a601cd4, 0x00601ced, 0x00601cf4, 0x01601cf7, 0x1fe01dc0, 0x02a02010,
	0x01c02016, 0x0020201a, 0x0140201b, 0x0020201e, 0x0440201f, 0x09c02030,
	0x00202045, 0x05c02046, 0x05c02053, 0x0020207d, 0x0040207e, 0x0020208d,
	0x0040208e, 0x106020d0, 0x00202308, 0x00402309, 0x0020230a, 0x0040230b,
	0x00202329, 0x0040232a, 0x00202768, 0x00402769, 0x0020276a, 0x0040276b,
	0x0020276c, 0x0040276d, 0x0020276e, 0x0040276f, 0x00202770, 0x00402771,
	0x00202772, 0x00402773, 0x00202774, 0x00402775, 0x002027c5, 0x004027c6,
	0x002027e6, 0x004027e7, 0x002027e8, 0x004027e9, 0x002027ea, 0x004027eb,
	0x002027ec, 0x004027ed, 0x002027ee, 0x004027ef, 0x00202983, 0x00402984,
	0x00202985, 0x00402986, 0x00202987, 0x00402988, 0x00202989, 0x0040298a,
	0x0020298b, 0x0040298c, 0x0020298d, 0x0040298e, 0x0020298f, 0x00402990,
	0x00202991, 0x00402992, 0x00202993, 0x00402994, 0x00202995, 0x00402996,
	0x00202997, 0x00402998, 0x002029d8, 0x004029d9, 0x002029da, 0x004029db,
	0x002029fc, 0x004029fd, 0x01602cef, 0x01c02cf9, 0x00c02cfe, 0x00402d70,
	0x00602d7f, 0x0fe02de0, 0x0b402e00, 0x00202e17, 0x00c02e18, 0x00202e1a,
	0x03402e1b, 0x00202e22, 0x00402e23, 0x00202e24, 0x00402e25, 0x00202e26,
	0x00402e27, 0x00202e28, 0x02c02e29, 0x04c02e30, 0x00a02e3a, 0x01c02e3c,
	0x00202e40, 0x00402e41, 0x00202e42, 0x06402e43, 0x01402e52, 0x00202e55,
	0x00402e56, 0x00202e57, 0x00402e58, 0x00202e59, 0x00402e5a, 0x00202e5b,
	0x00402e5c, 0x00202e5d, 0x01403001, 0x00203008, 0x00403009, 0x0020300a,
	0x0040300b, 0x0020300c, 0x0040300d, 0x0020300e, 0x0040300f, 0x00203010,
	0x00403011, 0x00203014, 0x00403015, 0x00203016, 0x00403017, 0x00203018,
	0x00403019, 0x0020301a, 0x0040301b, 0x00a0301c, 0x00c0301e, 0x02e0302a,
	0x00203030, 0x0040303d, 0x00e03099, 0x002030a0, 0x004030fb, 0x00c0a4fe,
	0x0140a60d, 0x01e0a66f, 0x0040a673, 0x04e0a674, 0x0040a67e, 0x00e0a69e,
	0x00e0a6f0, 0x02c0a6f2, 0x0060a802, 0x0060a806, 0x0060a80b, 0x0260a823,
	0x0060a82c, 0x01c0a874, 0x00e0a880, 0x08e0a8b4, 0x00c0a8ce, 0x08e0a8e0,
	0x0140a8f8, 0x0040a8fc, 0x0060a8ff, 0x03e0a926, 0x00c0a92e, 0x0660a947,
	0x0040a95f, 0x01e0a980, 0x06e0a9b3, 0x0640a9c1, 0x00c0a9de, 0x0060a9e5,
	0x06e0aa29, 0x0060aa43, 0x00e0aa4c, 0x01c0aa5c, 0x0160aa7b, 0x0060aab0,
	0x0160aab2, 0x00e0aab7, 0x00e0aabe, 0x0060aac1, 0x00c0aade, 0x0260aaeb,
	0x00c0aaf0, 0x00e0aaf5, 0x03e0abe3, 0x0040abeb, 0x00e0abec, 0x0060fb1e,
	0x0040fd3e, 0x0020fd3f, 0x07e0fe00, 0x0340fe10, 0x0020fe17, 0x00c0fe18,
	0x07e0fe20, 0x0040fe30, 0x00a0fe31, 0x00c0fe33, 0x0020fe35, 0x0040fe36,
	0x0020fe37, 0x0040fe38, 0x0020fe39, 0x0040fe3a, 0x0020fe3b, 0x0040fe3c,
	0x0020fe3d, 0x0040fe3e, 0x0020fe3f, 0x0040fe40, 0x0020fe41, 0x0040fe42,
	0x0020fe43, 0x0140fe44, 0x0020fe47, 0x0540fe48, 0x01c0fe54, 0x00a0fe58,
	0x0040fe5a, 0x0020fe5b, 0x0040fe5c, 0x0020fe5d, 0x01c0fe5e, 0x0020fe63,
	0x0040fe68, 0x00c0fe6a, 0x0140ff01, 0x0140ff05, 0x0020ff08, 0x00c0ff09,
	0x0040ff0c, 0x0020ff0d, 0x00c0ff0e, 0x00c0ff1a, 0x00c0ff1f, 0x0020ff3b,
	0x00c0ff3c, 0x0040ff3f, 0x0020ff5b, 0x0040ff5d, 0x0020ff5f, 0x00c0ff60,
	0x0020ff62, 0x0140ff63, 0x01410100, 0x006101fd, 0x006102e0, 0x02610376,
	0x0041039f, 0x004103d0, 0x0041056f, 0x00410857, 0x0041091f, 0x0041093f,
	0x07610a01, 0x03e10a38, 0x04410a50, 0x00410a7f, 0x00e10ae5, 0x03410af0,
	0x03410b39, 0x01c10b99, 0x01e10d24, 0x02610d69, 0x00210d6e, 0x00e10eab,
	0x00210ead, 0x01e10efc, 0x05610f46, 0x02410f55, 0x01e10f82, 0x01c10f86,
	0x01611000, 0x07611038, 0x03411047, 0x00611070, 0x00e11073, 0x01e1107f,
	0x056110b0, 0x00c110bb, 0x01c110be, 0x006110c2, 0x01611100, 0x06e11127,
	0x01c11140, 0x00e11145, 0x00611173, 0x00c11174, 0x01611180, 0x06e111b3,
	0x01c111c5, 0x01e111c9, 0x004111cd, 0x00e111ce, 0x004111db, 0x014111dd,
	0x05e1122c, 0x02c11238, 0x0061123e, 0x00611241, 0x004112a9, 0x05e112df,
	0x01e11300, 0x00e1133b, 0x07e1133e, 0x00611357, 0x09611362, 0x0c6113b8,
	0x006113d2, 0x00c113d4, 0x00c113d7, 0x00e113e1, 0x08e11435, 0x0241144b,
	0x00c1145a, 0x0041145d, 0x0061145e, 0x09e114b0, 0x004114c6, 0x08e115af,
	0x0b4115c1, 0x00e115dc, 0x08611630, 0x01411641, 0x06411660, 0x066116ab,
	0x004116b9, 0x0761171d, 0x0141173c, 0x0761182c, 0x0041183b, 0x07611930,
	0x00611940, 0x00e11942, 0x01411944, 0x07e119d1, 0x004119e2, 0x006119e4,
	0x04e11a01, 0x03611a33, 0x01e11a3b, 0x03c11a3f, 0x00611a47, 0x05611a51,
	0x07e11a8a, 0x01411a9a, 0x02411a9e, 0x04c11b00, 0x00411be1, 0x08611c2f,
	0x02411c41, 0x00c11c70, 0x12611c92, 0x0a611d31, 0x00611d47, 0x06e11d8a,
	0x01e11ef3, 0x00c11ef7, 0x00e11f00, 0x00611f03, 0x07611f34, 0x06411f43,
	0x00611f5a, 0x00411fff, 0x02412470, 0x00c12ff1, 0x00613440, 0x07613447,
	0x08e1611e, 0x00c16a6e, 0x02616af0, 0x00416af5, 0x03616b30, 0x02416b37,
	0x00416b44, 0x01416d6d, 0x01c16e97, 0x00616f4f, 0x20e16f51, 0x00416fe2,
	0x06e16fe4, 0x00e1bc9d, 0x0041bc9f, 0x2361cf00, 0x0261d165, 0x02e1d16d,
	0x03e1d17b, 0x0361d185, 0x01e1d1aa, 0x0161d242, 0x1b61da00, 0x18e1da3b,
	0x0061da75, 0x0061da84, 0x0241da87, 0x0a61da9b, 0x1561e000, 0x0061e08f,
	0x0361e130, 0x0061e2ae, 0x01e1e2ec, 0x01e1e4ec, 0x00e1e5ee, 0x0041e5ff,
	0x0361e8d0, 0x0361e944, 0x00c1e95e
};

/** Get the kind of a character. */
static enum kind get_kind(uint32_t c)
{
	static const enum kind names[] = { KIND_LETTER, KIND_OPEN,
			KIND_PUNCTUATION, KIND_MARK };
	size_t low = 0, high = sizeof(kinds) / sizeof(*kinds), middle;
	uint32_t first;

	if (c == 0x20 || c == 0xa0 || c == 0x3000)
		return KIND_SEPARATOR;
	if ((c >= 0x2000 && c <= 0x200a) || c == 0x202f || c == 0x205f)
		return KIND_SPACE;
	while (low < high) {
		middle = (low + high) / 2;
		first = kinds[middle] & 0x1fffff;
		if (c < first)
			high = middle;
		else if (c > first + (kinds[middle] >> 23))
			low = middle + 1;
		else
			return names[(kinds[middle] >> 21) & 3];
	}
	return KIND_LETTER;
}

/** Tell if a character joins the consonants around it in an Indic script. */
static bool is_joiner(uint32_t c)
{
	return c >= 0x900 && c < 0xd80 && (c & 0x7f) == 0x4d;
}

/** Get the length of the first letter with the punctuation around it. */
static size_t letter_length(const char *s, size_t length)
{
	size_t at = 0, end = 0;
	bool letter = false;
	uint32_t c, before = 0;
	enum kind kind;

	while (at < length) {
		c = utf8_to_ucs4(s + at, length - at);
		at = utf8_next(s, length, at);
		kind = get_kind(c);
		if (letter == false) {
			if (kind == KIND_LETTER)
				letter = true;
			if ((kind == KIND_SEPARATOR || kind == KIND_SPACE) &&
					end == 0)
				return 0;
			if (kind != KIND_SEPARATOR && kind != KIND_SPACE)
				end = at;
		} else if (kind == KIND_MARK || kind == KIND_PUNCTUATION ||
				(kind == KIND_LETTER && is_joiner(before))) {
			end = at;
		} else if (kind != KIND_SPACE) {
			break;
		}
		before = c;
	}
	return end;
}

/**
 * Find the box with the first text of a block.
 *
 * \param block  The block
 * \param stop   Set if the first line has something else before a text
 * \return the box, or NULL
 */
static struct box *find_text(struct box *block, bool *stop)
{
	struct box *child, *b;

	for (child = block->children; child != NULL && *stop == false;
			child = child->next) {
		if (child->type == BOX_BLOCK) {
			if (css_computed_position(child->style) ==
					CSS_POSITION_ABSOLUTE ||
					css_computed_position(child->style) ==
					CSS_POSITION_FIXED)
				continue;
			b = child->object != NULL || (child->flags &
					IS_REPLACED) != 0 ? NULL :
					find_text(child, stop);
			*stop = true;
			return b;
		}
		if (child->type != BOX_INLINE_CONTAINER)
			*stop = true;
		for (b = child->children; b != NULL && *stop == false;
				b = b->next) {
			if (b->flags & FIRST_LETTER)
				return b;
			if (b->type == BOX_FLOAT_LEFT ||
					b->type == BOX_FLOAT_RIGHT ||
					b->type == BOX_INLINE_END)
				continue;
			if (b->type == BOX_INLINE_BLOCK && (
					css_computed_position(b->style) ==
					CSS_POSITION_ABSOLUTE ||
					css_computed_position(b->style) ==
					CSS_POSITION_FIXED))
				continue;
			if ((b->type != BOX_TEXT && b->type != BOX_INLINE) ||
					b->object != NULL ||
					(b->flags & IS_REPLACED) != 0) {
				*stop = true;
				break;
			}
			if (b->type == BOX_TEXT && b->length > 0 &&
					(b->flags & INSIDE_MARKER) == 0)
				return b;
		}
	}
	return NULL;
}

/**
 * Add the text of the next box to a box.
 *
 * \return whether there was such a text
 */
static bool join_next(struct box *text)
{
	struct box *next = text->next;
	char *joined;

	if (next == NULL || next->type != BOX_TEXT || next->text == NULL ||
			next->object != NULL || text->space != 0 ||
			next->style != text->style ||
			next->href != text->href)
		return false;
	joined = talloc_asprintf(text, "%.*s%.*s", (int) text->length,
			text->text, (int) next->length, next->text);
	if (joined == NULL)
		return false;
	text->text = joined;
	text->length += next->length;
	text->space = next->space;
	text->space_style = next->space_style;
	text->next = next->next;
	if (next->next != NULL)
		next->next->prev = text;
	else
		text->parent->last = text;
	next->next = next->prev = next->parent = NULL;
	return true;
}

/** Put a box in front of another one. */
static void insert_before(struct box *box, struct box *new_box)
{
	new_box->parent = box->parent;
	new_box->next = box;
	new_box->prev = box->prev;
	if (box->prev != NULL)
		box->prev->next = new_box;
	else
		box->parent->children = new_box;
	box->prev = new_box;
}

/** Make a box for the first letter. */
static struct box *make_box(html_content *c, const struct box *text,
		css_computed_style *style, box_type type)
{
	struct box *box = box_create(NULL, style, false, text->href,
			text->target, text->title, NULL, c->bctx);

	if (box != NULL) {
		box->type = type;
		box->flags |= FIRST_LETTER;
	}
	return box;
}

/* exported function documented in html/generated.h */
void html_first_letter(html_content *c, struct box *box)
{
	css_computed_style *style = box->styles->styles[
			CSS_PSEUDO_ELEMENT_FIRST_LETTER];
	struct box *text, *letter, *start, *end, *flt;
	bool stop = false, is_float;
	size_t length;

	if (style == NULL || (box->type != BOX_BLOCK && box->type !=
			BOX_INLINE_BLOCK && box->type != BOX_TABLE_CELL) ||
			(box->flags & IS_REPLACED) != 0)
		return;
	text = find_text(box, &stop);
	if (text == NULL || text->flags & FIRST_LETTER)
		return;
	do
		length = letter_length(text->text, text->length);
	while (length == text->length && join_next(text));
	if (length == 0)
		return;

	is_float = css_computed_float(style) == CSS_FLOAT_LEFT ||
			css_computed_float(style) == CSS_FLOAT_RIGHT;
	letter = make_box(c, text, style, BOX_TEXT);
	start = make_box(c, text, style, is_float ? BOX_BLOCK : BOX_INLINE);
	end = make_box(c, text, is_float ? NULL : style, is_float ?
			BOX_INLINE_CONTAINER : BOX_INLINE_END);
	if (letter == NULL || start == NULL || end == NULL || box_set_text(
			letter, text->text, length) == false)
		return;
	html_fonts_want(c, style, letter->text, letter->length);
	if (is_float) {
		flt = make_box(c, text, NULL, css_computed_float(style) ==
				CSS_FLOAT_LEFT ? BOX_FLOAT_LEFT :
				BOX_FLOAT_RIGHT);
		if (flt == NULL)
			return;
		box_add_child(flt, start);
		box_add_child(start, end);
		box_add_child(end, letter);
		insert_before(text, flt);
		flt->rows = length;
	} else {
		insert_before(text, start);
		insert_before(text, letter);
		insert_before(text, end);
		start->inline_end = end;
		end->inline_end = start;
		start->rows = length;
	}
	box_fetch_background(c, start);
	text->text += length;
	text->length -= length;
	text->width = UNKNOWN_WIDTH;
	text->flags &= ~MEASURED;
	box_forget_sizes(text);
}

/* exported function documented in html/generated.h */
struct box *html_first_letter_join(struct box *box)
{
	struct box *text = box, *b;

	while (text != NULL && (text->flags & FIRST_LETTER) != 0)
		text = text->next;
	if (text == NULL)
		return box;
	text->text -= box->rows;
	text->length += box->rows;
	text->width = UNKNOWN_WIDTH;
	text->flags &= ~MEASURED;
	for (b = box; b != text; b = b->next)
		b->text = NULL;
	text->prev = box->prev;
	if (box->prev != NULL)
		box->prev->next = text;
	else
		box->parent->children = text;
	box_forget_sizes(text);
	return text;
}
