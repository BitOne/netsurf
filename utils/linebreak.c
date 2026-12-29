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
 * Places where a line of text can end (implementation).
 *
 * This follows the Unicode Line Breaking Algorithm, UAX #14. Texts of ASCII
 * characters have simpler rules, as in other browsers: lines end at spaces,
 * and after a hyphen before a letter.
 */

#include <utf8proc.h>

#include "utils/utf8.h"
#include "utils/linebreak.h"
#include "utils/linebreak_table.inc"

/** Line break classes, in the order of the table */
enum line_class {
	LB_AL, LB_CM, LB_ZWJ, LB_ZW, LB_WJ, LB_GL, LB_BA, LB_BB, LB_B2, LB_HY,
	LB_CL, LB_CP, LB_EX, LB_IN, LB_NS, LB_OP, LB_QU, LB_QI, LB_QF, LB_IS,
	LB_NU, LB_PO, LB_PR, LB_SY, LB_CB, LB_CJ, LB_EB, LB_EM, LB_H2, LB_H3,
	LB_JL, LB_JV, LB_JT, LB_ID, LB_RI
};

/** Bit of a table entry for wide characters */
#define WIDE 0x40

/** Bits of a table entry with the class */
#define CLASS 0x3f

/** Bit of a class in a set of classes */
#define BIT(c) (1ull << LB_##c)

/** Look for a character in the table. */
static uint32_t find_class(uint32_t c)
{
	size_t low = 0, high = sizeof(line_classes) / sizeof(*line_classes);
	size_t middle;

	while (high - low > 1) {
		middle = (low + high) / 2;
		if (line_classes[middle] >> 7 <= c)
			low = middle;
		else
			high = middle;
	}
	return line_classes[low] & (WIDE | CLASS);
}

/** Get the class of a character that a looser rule changes. */
static enum line_class change_class(uint32_t c, enum line_class class,
		bool wide, const struct linebreak_rules *rules)
{
	bool loose = rules->strict == LINEBREAK_LOOSE;

	if (class == LB_CJ)
		return LB_ID;
	if (loose && (class == LB_IN || c == 0x3005 || c == 0x303b ||
			c == 0x309d || c == 0x309e || c == 0x30fd ||
			c == 0x30fe))
		return LB_ID;
	if (rules->east_asian == false)
		return class;
	if (c == 0x2010 || c == 0x2013 || c == 0x301c || c == 0x30a0)
		return LB_ID;
	if (loose == false)
		return class;
	if (c == 0x30fb || c == 0xff1a || c == 0xff1b || c == 0xff65 ||
			c == 0x203c || (c >= 0x2047 && c <= 0x2049) ||
			c == 0xff01 || c == 0xff1f)
		return LB_ID;
	if ((class == LB_PO || class == LB_PR) && (wide || c >= 0x80))
		return LB_ID;
	return class;
}

/**
 * Get the class of a character.
 *
 * \param c      the character
 * \param rules  rules of the text
 * \param wide   updated to whether it is a wide character
 */
static enum line_class get_class(uint32_t c,
		const struct linebreak_rules *rules, bool *wide)
{
	uint32_t entry = find_class(c);
	enum line_class class = entry & CLASS;

	*wide = (entry & WIDE) != 0;
	if (rules->strict == LINEBREAK_LOOSE ||
			rules->strict == LINEBREAK_NORMAL)
		class = change_class(c, class, *wide, rules);
	if (class == LB_CJ)
		class = rules->words == LINEBREAK_ALL ? LB_ID : LB_NS;
	if (rules->words == LINEBREAK_ALL && (class == LB_AL ||
			class == LB_NU))
		class = LB_ID;
	return class;
}

/** Tell if a set of classes has a class. */
static inline bool in(enum line_class class, uint64_t set)
{
	return (set >> class & 1) != 0;
}

/**
 * Tell if a line can end between two characters with no space between them.
 *
 * \param a       class of the first
 * \param b       class of the second
 * \param wide_a  whether the first is a wide character
 * \param wide_b  whether the second is a wide character
 */
static bool can_break(enum line_class a, enum line_class b, bool wide_a,
		bool wide_b)
{
	const uint64_t ideographs = BIT(ID) | BIT(EB) | BIT(EM) | BIT(H2) |
			BIT(JL) | BIT(JV) | BIT(JT);

	if (a == LB_ZW)
		return true;
	if (in(b, BIT(ZW) | BIT(WJ) | BIT(CM) | BIT(ZWJ)) || in(a, BIT(WJ) |
			BIT(GL) | BIT(ZWJ)))
		return false;
	if (b == LB_GL)
		return in(a, BIT(BA) | BIT(HY));
	if (in(b, BIT(CL) | BIT(CP) | BIT(EX) | BIT(IS) | BIT(SY)) ||
			a == LB_OP)
		return false;
	if (in(b, BIT(QU) | BIT(QF)) || in(a, BIT(QU) | BIT(QI)))
		return false;
	if (b == LB_QI)
		return wide_a || a == LB_CB;
	if (a == LB_QF)
		return wide_b || b == LB_CB;
	if (a == LB_CB || b == LB_CB)
		return true;
	if (in(a, BIT(CL) | BIT(CP)) && b == LB_NS)
		return false;
	if (a == LB_B2 && b == LB_B2)
		return false;
	if (in(b, BIT(BA) | BIT(HY) | BIT(NS) | BIT(IN)) || a == LB_BB)
		return false;
	if (a == LB_HY)
		return b != LB_NU;
	if (a == LB_SY)
		return b != LB_NU;
	if (in(a, BIT(AL) | BIT(NU))) {
		if (b == LB_OP)
			return wide_b;
		return in(b, BIT(AL) | BIT(NU) | BIT(PO) | BIT(PR)) == false;
	}
	if (in(a, BIT(PR) | BIT(PO))) {
		if (b == LB_OP)
			return wide_b;
		return in(b, BIT(AL) | BIT(NU)) == false &&
				(a == LB_PO || in(b, ideographs) == false);
	}
	if (in(a, BIT(CL) | BIT(CP)) && in(b, BIT(PO) | BIT(PR)))
		return false;
	if (a == LB_CP && in(b, BIT(AL) | BIT(NU)))
		return wide_a;
	if (in(a, ideographs) && b == LB_PO)
		return false;
	if (a == LB_IS)
		return in(b, BIT(AL) | BIT(NU)) == false;
	if (a == LB_JL)
		return in(b, BIT(JL) | BIT(JV) | BIT(H2)) == false;
	if (in(a, BIT(H2) | BIT(JV) | BIT(JT)))
		return in(b, BIT(JV) | BIT(JT)) == false;
	if (a == LB_EB && b == LB_EM)
		return false;
	return true;
}

/** Whether a character is an ASCII letter. */
static inline bool is_letter(uint32_t c)
{
	return (c | 32) >= 'a' && (c | 32) <= 'z';
}

/** Tell if a line can end between two characters, one is not ASCII. */
static bool other_break(struct linebreak *state,
		const struct linebreak_rules *rules, uint32_t c)
{
	const uint64_t letters = BIT(AL) | BIT(NU) | BIT(ID) | BIT(H2) |
			BIT(JL) | BIT(JV) | BIT(JT) | BIT(EB) | BIT(EM);
	enum line_class a, b;
	bool wide_a, wide_b;

	a = get_class(state->last, rules, &wide_a);
	b = get_class(c, rules, &wide_b);
	if ((c == LINEBREAK_OBJECT && state->real == 0xa0) ||
			(state->real == LINEBREAK_OBJECT &&
			(c == 0xa0 || b == LB_IS)))
		return true;
	if (state->space) {
		if (in(b, BIT(CL) | BIT(CP) | BIT(EX) | BIT(IS) | BIT(SY) |
				BIT(ZW) | BIT(WJ)) && c >= 0x80)
			return a == LB_ZW && b != LB_ZW;
		if (a == LB_OP && wide_a)
			return false;
		return !(in(a, BIT(CL) | BIT(CP)) && b == LB_NS) &&
				!(a == LB_B2 && b == LB_B2);
	}
	if (state->last == 0xad)
		return rules->no_hyphens == false && can_break(LB_BA, b,
				false, wide_b);
	if (a == LB_CM || a == LB_ZWJ)
		a = LB_AL;
	if (state->real == 0x200d && b != LB_ZW)
		return false;
	if (state->alone && b == LB_AL)
		return false;
	if (rules->words == LINEBREAK_KEEP && in(a, letters) &&
			in(b, letters))
		return false;
	if (a == LB_RI && b == LB_RI)
		return state->odd_flag == false;
	if (rules->break_spaces && linebreak_is_space(state->last))
		return in(b, BIT(CM) | BIT(ZWJ) | BIT(WJ)) == false;
	return can_break(a, b, wide_a, wide_b);
}

/** Tell if a line can end between two ASCII characters. */
static bool ascii_break(const struct linebreak *state,
		const struct linebreak_rules *rules, uint32_t c)
{
	if (state->space)
		return true;
	if (rules->words == LINEBREAK_ALL)
		return can_break(get_class(state->last, rules, &(bool) { 0 }),
				get_class(c, rules, &(bool) { 0 }), false,
				false);
	return state->last == '-' && state->alone == false && is_letter(c);
}

/* exported interface documented in utils/linebreak.h */
bool linebreak_next(struct linebreak *state,
		const struct linebreak_rules *rules, uint32_t c)
{
	bool start = state->real == 0, allowed;
	uint32_t entry;

	if (c == ' ' || c == '\t') {
		allowed = start == false && ((state->space &&
				rules->break_spaces) || (rules->strict ==
				LINEBREAK_ANYWHERE && rules->break_spaces));
		state->space = true;
		state->real = ' ';
		return allowed;
	}
	if (start)
		allowed = false;
	else if (rules->strict == LINEBREAK_ANYWHERE)
		allowed = (state->real < 0x300 && c < 0x300) ||
				utf8proc_grapheme_break_stateful(state->real, c,
				&state->cluster);
	else if (state->last < 0x80 && c < 0x80)
		allowed = ascii_break(state, rules, c);
	else
		allowed = other_break(state, rules, c);
	if (c >= 0x300) {
		entry = find_class(c) & CLASS;
		state->odd_flag = entry == LB_RI && (state->odd_flag == false ||
				state->space);
		if ((entry == LB_CM || entry == LB_ZWJ) && start == false &&
				state->space == false && state->last != 0x200b) {
			state->real = c;
			return allowed;
		}
	} else {
		state->odd_flag = false;
	}
	state->alone = (c == '-' || c == 0x2010) && (state->space || start);
	state->last = c;
	state->real = c;
	state->space = false;
	return allowed;
}

/* exported interface documented in utils/linebreak.h */
bool linebreak_is_space(uint32_t c)
{
	return c == ' ' || c == '\t' || c == 0x3000 || c == 0x1680 ||
			(c >= 0x2000 && c <= 0x200a && c != 0x2007) ||
			c == 0x205f;
}

/* exported interface documented in utils/linebreak.h */
bool linebreak_is_wide(uint32_t c)
{
	return c >= 0x1100 && (find_class(c) & WIDE) != 0;
}

/* exported interface documented in utils/linebreak.h */
bool linebreak_is_mark(uint32_t c)
{
	uint32_t class = c < 0x300 ? LB_AL : find_class(c) & CLASS;

	return class == LB_CM || class == LB_ZWJ;
}

/* exported interface documented in utils/linebreak.h */
bool linebreak_stretches(uint32_t c, bool all)
{
	return c == ' ' || c == 0xa0 || all || linebreak_is_wide(c);
}

/* exported interface documented in utils/linebreak.h */
size_t linebreak_cluster(const char *s, size_t l, size_t from)
{
	uint32_t before, c;
	int32_t state = 0;
	size_t at = utf8_next(s, l, from);

	before = utf8_to_ucs4(s + from, l - from);
	for (; at < l; at = utf8_next(s, l, at), before = c) {
		c = utf8_to_ucs4(s + at, l - at);
		if ((c < 0x300 && before < 0x300) ||
				utf8proc_grapheme_break_stateful(before, c,
				&state))
			break;
	}
	return at < l ? at : l;
}
