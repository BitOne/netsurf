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
 * Order of text that goes from right to left (implementation).
 *
 * The names of the rules are those of UAX #9.
 */

#include <stdlib.h>
#include <string.h>

#include "utils/utils.h"
#include "utils/bidi.h"

/** Deepest level that the text can ask for */
#define DEPTH_MAX 125

/** Most brackets that can be open in a text */
#define BRACKETS_MAX 63

/** Number of entries of a table */
#define COUNT(a) (sizeof(a) / sizeof(*(a)))

/** Where the characters of a direction start, up to the next entry */
static const struct { uint32_t from; uint8_t what; } classes[] = {
	{ 0x0, BIDI_BN }, { 0x9, BIDI_S }, { 0xa, BIDI_B }, { 0xb, BIDI_S },
	{ 0xc, BIDI_WS }, { 0xd, BIDI_B }, { 0xe, BIDI_BN }, { 0x1c, BIDI_B },
	{ 0x1f, BIDI_S }, { 0x20, BIDI_WS }, { 0x21, BIDI_ON },
	{ 0x23, BIDI_ET }, { 0x26, BIDI_ON }, { 0x2b, BIDI_ES },
	{ 0x2c, BIDI_CS }, { 0x2d, BIDI_ES }, { 0x2e, BIDI_CS },
	{ 0x30, BIDI_EN }, { 0x3a, BIDI_CS }, { 0x3b, BIDI_ON },
	{ 0x41, BIDI_L }, { 0x5b, BIDI_ON }, { 0x61, BIDI_L },
	{ 0x7b, BIDI_ON }, { 0x7f, BIDI_BN }, { 0x85, BIDI_B },
	{ 0x86, BIDI_BN }, { 0xa0, BIDI_CS }, { 0xa1, BIDI_ON },
	{ 0xa2, BIDI_ET }, { 0xa6, BIDI_ON }, { 0xaa, BIDI_L },
	{ 0xab, BIDI_ON }, { 0xad, BIDI_BN }, { 0xae, BIDI_ON },
	{ 0xb0, BIDI_ET }, { 0xb2, BIDI_EN }, { 0xb4, BIDI_ON },
	{ 0xb5, BIDI_L }, { 0xb6, BIDI_ON }, { 0xb9, BIDI_EN },
	{ 0xba, BIDI_L }, { 0xbb, BIDI_ON }, { 0xc0, BIDI_L },
	{ 0xd7, BIDI_ON }, { 0xd8, BIDI_L }, { 0xf7, BIDI_ON },
	{ 0xf8, BIDI_L }, { 0x2b9, BIDI_ON }, { 0x2bb, BIDI_L },
	{ 0x2c2, BIDI_ON }, { 0x2d0, BIDI_L }, { 0x2d2, BIDI_ON },
	{ 0x2e0, BIDI_L }, { 0x2e5, BIDI_ON }, { 0x2ee, BIDI_L },
	{ 0x2ef, BIDI_ON }, { 0x300, BIDI_NSM }, { 0x370, BIDI_L },
	{ 0x374, BIDI_ON }, { 0x376, BIDI_L }, { 0x37e, BIDI_ON },
	{ 0x37f, BIDI_L }, { 0x384, BIDI_ON }, { 0x386, BIDI_L },
	{ 0x387, BIDI_ON }, { 0x388, BIDI_L }, { 0x3f6, BIDI_ON },
	{ 0x3f7, BIDI_L }, { 0x483, BIDI_NSM }, { 0x48a, BIDI_L },
	{ 0x58a, BIDI_ON }, { 0x58b, BIDI_L }, { 0x58d, BIDI_ON },
	{ 0x58f, BIDI_ET }, { 0x590, BIDI_R }, { 0x591, BIDI_NSM },
	{ 0x5be, BIDI_R }, { 0x5bf, BIDI_NSM }, { 0x5c0, BIDI_R },
	{ 0x5c1, BIDI_NSM }, { 0x5c3, BIDI_R }, { 0x5c4, BIDI_NSM },
	{ 0x5c6, BIDI_R }, { 0x5c7, BIDI_NSM }, { 0x5c8, BIDI_R },
	{ 0x600, BIDI_AN }, { 0x606, BIDI_ON }, { 0x608, BIDI_AL },
	{ 0x609, BIDI_ET }, { 0x60b, BIDI_AL }, { 0x60c, BIDI_CS },
	{ 0x60d, BIDI_AL }, { 0x60e, BIDI_ON }, { 0x610, BIDI_NSM },
	{ 0x61b, BIDI_AL }, { 0x64b, BIDI_NSM }, { 0x660, BIDI_AN },
	{ 0x66a, BIDI_ET }, { 0x66b, BIDI_AN }, { 0x66d, BIDI_AL },
	{ 0x670, BIDI_NSM }, { 0x671, BIDI_AL }, { 0x6d6, BIDI_NSM },
	{ 0x6dd, BIDI_AN }, { 0x6de, BIDI_ON }, { 0x6df, BIDI_NSM },
	{ 0x6e5, BIDI_AL }, { 0x6e7, BIDI_NSM }, { 0x6e9, BIDI_ON },
	{ 0x6ea, BIDI_NSM }, { 0x6ee, BIDI_AL }, { 0x6f0, BIDI_EN },
	{ 0x6fa, BIDI_AL }, { 0x711, BIDI_NSM }, { 0x712, BIDI_AL },
	{ 0x730, BIDI_NSM }, { 0x74b, BIDI_AL }, { 0x7a6, BIDI_NSM },
	{ 0x7b1, BIDI_AL }, { 0x7c0, BIDI_R }, { 0x7eb, BIDI_NSM },
	{ 0x7f4, BIDI_R }, { 0x7f6, BIDI_ON }, { 0x7fa, BIDI_R },
	{ 0x7fd, BIDI_NSM }, { 0x7fe, BIDI_R }, { 0x816, BIDI_NSM },
	{ 0x81a, BIDI_R }, { 0x81b, BIDI_NSM }, { 0x824, BIDI_R },
	{ 0x825, BIDI_NSM }, { 0x828, BIDI_R }, { 0x829, BIDI_NSM },
	{ 0x82e, BIDI_R }, { 0x859, BIDI_NSM }, { 0x85c, BIDI_R },
	{ 0x860, BIDI_AL }, { 0x890, BIDI_AN }, { 0x892, BIDI_AL },
	{ 0x898, BIDI_NSM }, { 0x8a0, BIDI_AL }, { 0x8ca, BIDI_NSM },
	{ 0x8e2, BIDI_AN }, { 0x8e3, BIDI_NSM }, { 0x903, BIDI_L },
	{ 0x93a, BIDI_NSM }, { 0x93b, BIDI_L }, { 0x93c, BIDI_NSM },
	{ 0x93d, BIDI_L }, { 0x941, BIDI_NSM }, { 0x949, BIDI_L },
	{ 0x94d, BIDI_NSM }, { 0x94e, BIDI_L }, { 0x951, BIDI_NSM },
	{ 0x958, BIDI_L }, { 0x962, BIDI_NSM }, { 0x964, BIDI_L },
	{ 0x981, BIDI_NSM }, { 0x982, BIDI_L }, { 0x9bc, BIDI_NSM },
	{ 0x9bd, BIDI_L }, { 0x9c1, BIDI_NSM }, { 0x9c5, BIDI_L },
	{ 0x9cd, BIDI_NSM }, { 0x9ce, BIDI_L }, { 0x9e2, BIDI_NSM },
	{ 0x9e4, BIDI_L }, { 0x9f2, BIDI_ET }, { 0x9f4, BIDI_L },
	{ 0x9fb, BIDI_ET }, { 0x9fc, BIDI_L }, { 0x9fe, BIDI_NSM },
	{ 0x9ff, BIDI_L }, { 0xa01, BIDI_NSM }, { 0xa03, BIDI_L },
	{ 0xa3c, BIDI_NSM }, { 0xa3d, BIDI_L }, { 0xa41, BIDI_NSM },
	{ 0xa43, BIDI_L }, { 0xa47, BIDI_NSM }, { 0xa49, BIDI_L },
	{ 0xa4b, BIDI_NSM }, { 0xa4e, BIDI_L }, { 0xa51, BIDI_NSM },
	{ 0xa52, BIDI_L }, { 0xa70, BIDI_NSM }, { 0xa72, BIDI_L },
	{ 0xa75, BIDI_NSM }, { 0xa76, BIDI_L }, { 0xa81, BIDI_NSM },
	{ 0xa83, BIDI_L }, { 0xabc, BIDI_NSM }, { 0xabd, BIDI_L },
	{ 0xac1, BIDI_NSM }, { 0xac6, BIDI_L }, { 0xac7, BIDI_NSM },
	{ 0xac9, BIDI_L }, { 0xacd, BIDI_NSM }, { 0xace, BIDI_L },
	{ 0xae2, BIDI_NSM }, { 0xae4, BIDI_L }, { 0xaf1, BIDI_ET },
	{ 0xaf2, BIDI_L }, { 0xafa, BIDI_NSM }, { 0xb00, BIDI_L },
	{ 0xb01, BIDI_NSM }, { 0xb02, BIDI_L }, { 0xb3c, BIDI_NSM },
	{ 0xb3d, BIDI_L }, { 0xb3f, BIDI_NSM }, { 0xb40, BIDI_L },
	{ 0xb41, BIDI_NSM }, { 0xb45, BIDI_L }, { 0xb4d, BIDI_NSM },
	{ 0xb4e, BIDI_L }, { 0xb55, BIDI_NSM }, { 0xb57, BIDI_L },
	{ 0xb62, BIDI_NSM }, { 0xb64, BIDI_L }, { 0xb82, BIDI_NSM },
	{ 0xb83, BIDI_L }, { 0xbc0, BIDI_NSM }, { 0xbc1, BIDI_L },
	{ 0xbcd, BIDI_NSM }, { 0xbce, BIDI_L }, { 0xbf3, BIDI_ON },
	{ 0xbf9, BIDI_ET }, { 0xbfa, BIDI_ON }, { 0xbfb, BIDI_L },
	{ 0xc00, BIDI_NSM }, { 0xc01, BIDI_L }, { 0xc04, BIDI_NSM },
	{ 0xc05, BIDI_L }, { 0xc3c, BIDI_NSM }, { 0xc3d, BIDI_L },
	{ 0xc3e, BIDI_NSM }, { 0xc41, BIDI_L }, { 0xc46, BIDI_NSM },
	{ 0xc49, BIDI_L }, { 0xc4a, BIDI_NSM }, { 0xc4e, BIDI_L },
	{ 0xc55, BIDI_NSM }, { 0xc57, BIDI_L }, { 0xc62, BIDI_NSM },
	{ 0xc64, BIDI_L }, { 0xc78, BIDI_ON }, { 0xc7f, BIDI_L },
	{ 0xc81, BIDI_NSM }, { 0xc82, BIDI_L }, { 0xcbc, BIDI_NSM },
	{ 0xcbd, BIDI_L }, { 0xccc, BIDI_NSM }, { 0xcce, BIDI_L },
	{ 0xce2, BIDI_NSM }, { 0xce4, BIDI_L }, { 0xd00, BIDI_NSM },
	{ 0xd02, BIDI_L }, { 0xd3b, BIDI_NSM }, { 0xd3d, BIDI_L },
	{ 0xd41, BIDI_NSM }, { 0xd45, BIDI_L }, { 0xd4d, BIDI_NSM },
	{ 0xd4e, BIDI_L }, { 0xd62, BIDI_NSM }, { 0xd64, BIDI_L },
	{ 0xd81, BIDI_NSM }, { 0xd82, BIDI_L }, { 0xdca, BIDI_NSM },
	{ 0xdcb, BIDI_L }, { 0xdd2, BIDI_NSM }, { 0xdd5, BIDI_L },
	{ 0xdd6, BIDI_NSM }, { 0xdd7, BIDI_L }, { 0xe31, BIDI_NSM },
	{ 0xe32, BIDI_L }, { 0xe34, BIDI_NSM }, { 0xe3b, BIDI_L },
	{ 0xe3f, BIDI_ET }, { 0xe40, BIDI_L }, { 0xe47, BIDI_NSM },
	{ 0xe4f, BIDI_L }, { 0xeb1, BIDI_NSM }, { 0xeb2, BIDI_L },
	{ 0xeb4, BIDI_NSM }, { 0xebd, BIDI_L }, { 0xec8, BIDI_NSM },
	{ 0xecf, BIDI_L }, { 0xf18, BIDI_NSM }, { 0xf1a, BIDI_L },
	{ 0xf35, BIDI_NSM }, { 0xf36, BIDI_L }, { 0xf37, BIDI_NSM },
	{ 0xf38, BIDI_L }, { 0xf39, BIDI_NSM }, { 0xf3a, BIDI_ON },
	{ 0xf3e, BIDI_L }, { 0xf71, BIDI_NSM }, { 0xf7f, BIDI_L },
	{ 0xf80, BIDI_NSM }, { 0xf85, BIDI_L }, { 0xf86, BIDI_NSM },
	{ 0xf88, BIDI_L }, { 0xf8d, BIDI_NSM }, { 0xf98, BIDI_L },
	{ 0xf99, BIDI_NSM }, { 0xfbd, BIDI_L }, { 0xfc6, BIDI_NSM },
	{ 0xfc7, BIDI_L }, { 0x102d, BIDI_NSM }, { 0x1031, BIDI_L },
	{ 0x1032, BIDI_NSM }, { 0x1038, BIDI_L }, { 0x1039, BIDI_NSM },
	{ 0x103b, BIDI_L }, { 0x103d, BIDI_NSM }, { 0x103f, BIDI_L },
	{ 0x1058, BIDI_NSM }, { 0x105a, BIDI_L }, { 0x105e, BIDI_NSM },
	{ 0x1061, BIDI_L }, { 0x1071, BIDI_NSM }, { 0x1075, BIDI_L },
	{ 0x1082, BIDI_NSM }, { 0x1083, BIDI_L }, { 0x1085, BIDI_NSM },
	{ 0x1087, BIDI_L }, { 0x108d, BIDI_NSM }, { 0x108e, BIDI_L },
	{ 0x109d, BIDI_NSM }, { 0x109e, BIDI_L }, { 0x135d, BIDI_NSM },
	{ 0x1360, BIDI_L }, { 0x1390, BIDI_ON }, { 0x139a, BIDI_L },
	{ 0x1400, BIDI_ON }, { 0x1401, BIDI_L }, { 0x1680, BIDI_WS },
	{ 0x1681, BIDI_L }, { 0x169b, BIDI_ON }, { 0x169d, BIDI_L },
	{ 0x1712, BIDI_NSM }, { 0x1715, BIDI_L }, { 0x1732, BIDI_NSM },
	{ 0x1734, BIDI_L }, { 0x1752, BIDI_NSM }, { 0x1754, BIDI_L },
	{ 0x1772, BIDI_NSM }, { 0x1774, BIDI_L }, { 0x17b4, BIDI_NSM },
	{ 0x17b6, BIDI_L }, { 0x17b7, BIDI_NSM }, { 0x17be, BIDI_L },
	{ 0x17c6, BIDI_NSM }, { 0x17c7, BIDI_L }, { 0x17c9, BIDI_NSM },
	{ 0x17d4, BIDI_L }, { 0x17db, BIDI_ET }, { 0x17dc, BIDI_L },
	{ 0x17dd, BIDI_NSM }, { 0x17de, BIDI_L }, { 0x17f0, BIDI_ON },
	{ 0x17fa, BIDI_L }, { 0x1800, BIDI_ON }, { 0x180b, BIDI_NSM },
	{ 0x180e, BIDI_BN }, { 0x180f, BIDI_NSM }, { 0x1810, BIDI_L },
	{ 0x1885, BIDI_NSM }, { 0x1887, BIDI_L }, { 0x18a9, BIDI_NSM },
	{ 0x18aa, BIDI_L }, { 0x1920, BIDI_NSM }, { 0x1923, BIDI_L },
	{ 0x1927, BIDI_NSM }, { 0x1929, BIDI_L }, { 0x1932, BIDI_NSM },
	{ 0x1933, BIDI_L }, { 0x1939, BIDI_NSM }, { 0x193c, BIDI_L },
	{ 0x1940, BIDI_ON }, { 0x1941, BIDI_L }, { 0x1944, BIDI_ON },
	{ 0x1946, BIDI_L }, { 0x19de, BIDI_ON }, { 0x1a00, BIDI_L },
	{ 0x1a17, BIDI_NSM }, { 0x1a19, BIDI_L }, { 0x1a1b, BIDI_NSM },
	{ 0x1a1c, BIDI_L }, { 0x1a56, BIDI_NSM }, { 0x1a57, BIDI_L },
	{ 0x1a58, BIDI_NSM }, { 0x1a5f, BIDI_L }, { 0x1a60, BIDI_NSM },
	{ 0x1a61, BIDI_L }, { 0x1a62, BIDI_NSM }, { 0x1a63, BIDI_L },
	{ 0x1a65, BIDI_NSM }, { 0x1a6d, BIDI_L }, { 0x1a73, BIDI_NSM },
	{ 0x1a7d, BIDI_L }, { 0x1a7f, BIDI_NSM }, { 0x1a80, BIDI_L },
	{ 0x1ab0, BIDI_NSM }, { 0x1acf, BIDI_L }, { 0x1b00, BIDI_NSM },
	{ 0x1b04, BIDI_L }, { 0x1b34, BIDI_NSM }, { 0x1b35, BIDI_L },
	{ 0x1b36, BIDI_NSM }, { 0x1b3b, BIDI_L }, { 0x1b3c, BIDI_NSM },
	{ 0x1b3d, BIDI_L }, { 0x1b42, BIDI_NSM }, { 0x1b43, BIDI_L },
	{ 0x1b6b, BIDI_NSM }, { 0x1b74, BIDI_L }, { 0x1b80, BIDI_NSM },
	{ 0x1b82, BIDI_L }, { 0x1ba2, BIDI_NSM }, { 0x1ba6, BIDI_L },
	{ 0x1ba8, BIDI_NSM }, { 0x1baa, BIDI_L }, { 0x1bab, BIDI_NSM },
	{ 0x1bae, BIDI_L }, { 0x1be6, BIDI_NSM }, { 0x1be7, BIDI_L },
	{ 0x1be8, BIDI_NSM }, { 0x1bea, BIDI_L }, { 0x1bed, BIDI_NSM },
	{ 0x1bee, BIDI_L }, { 0x1bef, BIDI_NSM }, { 0x1bf2, BIDI_L },
	{ 0x1c2c, BIDI_NSM }, { 0x1c34, BIDI_L }, { 0x1c36, BIDI_NSM },
	{ 0x1c38, BIDI_L }, { 0x1cd0, BIDI_NSM }, { 0x1cd3, BIDI_L },
	{ 0x1cd4, BIDI_NSM }, { 0x1ce1, BIDI_L }, { 0x1ce2, BIDI_NSM },
	{ 0x1ce9, BIDI_L }, { 0x1ced, BIDI_NSM }, { 0x1cee, BIDI_L },
	{ 0x1cf4, BIDI_NSM }, { 0x1cf5, BIDI_L }, { 0x1cf8, BIDI_NSM },
	{ 0x1cfa, BIDI_L }, { 0x1dc0, BIDI_NSM }, { 0x1e00, BIDI_L },
	{ 0x1fbd, BIDI_ON }, { 0x1fbe, BIDI_L }, { 0x1fbf, BIDI_ON },
	{ 0x1fc2, BIDI_L }, { 0x1fcd, BIDI_ON }, { 0x1fd0, BIDI_L },
	{ 0x1fdd, BIDI_ON }, { 0x1fe0, BIDI_L }, { 0x1fed, BIDI_ON },
	{ 0x1ff0, BIDI_L }, { 0x1ffd, BIDI_ON }, { 0x1fff, BIDI_L },
	{ 0x2000, BIDI_WS }, { 0x200b, BIDI_BN }, { 0x200e, BIDI_L },
	{ 0x200f, BIDI_R }, { 0x2010, BIDI_ON }, { 0x2028, BIDI_WS },
	{ 0x2029, BIDI_B }, { 0x202a, BIDI_LRE }, { 0x202b, BIDI_RLE },
	{ 0x202c, BIDI_PDF }, { 0x202d, BIDI_LRO }, { 0x202e, BIDI_RLO },
	{ 0x202f, BIDI_CS }, { 0x2030, BIDI_ET }, { 0x2035, BIDI_ON },
	{ 0x2044, BIDI_CS }, { 0x2045, BIDI_ON }, { 0x205f, BIDI_WS },
	{ 0x2060, BIDI_BN }, { 0x2066, BIDI_LRI }, { 0x2067, BIDI_RLI },
	{ 0x2068, BIDI_FSI }, { 0x2069, BIDI_PDI }, { 0x206a, BIDI_BN },
	{ 0x2070, BIDI_EN }, { 0x2071, BIDI_L }, { 0x2074, BIDI_EN },
	{ 0x207a, BIDI_ES }, { 0x207c, BIDI_ON }, { 0x207f, BIDI_L },
	{ 0x2080, BIDI_EN }, { 0x208a, BIDI_ES }, { 0x208c, BIDI_ON },
	{ 0x208f, BIDI_L }, { 0x20a0, BIDI_ET }, { 0x20d0, BIDI_NSM },
	{ 0x20f1, BIDI_L }, { 0x2100, BIDI_ON }, { 0x2102, BIDI_L },
	{ 0x2103, BIDI_ON }, { 0x2107, BIDI_L }, { 0x2108, BIDI_ON },
	{ 0x210a, BIDI_L }, { 0x2114, BIDI_ON }, { 0x2115, BIDI_L },
	{ 0x2116, BIDI_ON }, { 0x2119, BIDI_L }, { 0x211e, BIDI_ON },
	{ 0x2124, BIDI_L }, { 0x2125, BIDI_ON }, { 0x2126, BIDI_L },
	{ 0x2127, BIDI_ON }, { 0x2128, BIDI_L }, { 0x2129, BIDI_ON },
	{ 0x212a, BIDI_L }, { 0x212e, BIDI_ET }, { 0x212f, BIDI_L },
	{ 0x213a, BIDI_ON }, { 0x213c, BIDI_L }, { 0x2140, BIDI_ON },
	{ 0x2145, BIDI_L }, { 0x214a, BIDI_ON }, { 0x214e, BIDI_L },
	{ 0x2150, BIDI_ON }, { 0x2160, BIDI_L }, { 0x2189, BIDI_ON },
	{ 0x218c, BIDI_L }, { 0x2190, BIDI_ON }, { 0x2212, BIDI_ES },
	{ 0x2213, BIDI_ET }, { 0x2214, BIDI_ON }, { 0x2336, BIDI_L },
	{ 0x237b, BIDI_ON }, { 0x2395, BIDI_L }, { 0x2396, BIDI_ON },
	{ 0x2427, BIDI_L }, { 0x2440, BIDI_ON }, { 0x244b, BIDI_L },
	{ 0x2460, BIDI_ON }, { 0x2488, BIDI_EN }, { 0x249c, BIDI_L },
	{ 0x24ea, BIDI_ON }, { 0x26ac, BIDI_L }, { 0x26ad, BIDI_ON },
	{ 0x2800, BIDI_L }, { 0x2900, BIDI_ON }, { 0x2b74, BIDI_L },
	{ 0x2b76, BIDI_ON }, { 0x2b96, BIDI_L }, { 0x2b97, BIDI_ON },
	{ 0x2c00, BIDI_L }, { 0x2ce5, BIDI_ON }, { 0x2ceb, BIDI_L },
	{ 0x2cef, BIDI_NSM }, { 0x2cf2, BIDI_L }, { 0x2cf9, BIDI_ON },
	{ 0x2d00, BIDI_L }, { 0x2d7f, BIDI_NSM }, { 0x2d80, BIDI_L },
	{ 0x2de0, BIDI_NSM }, { 0x2e00, BIDI_ON }, { 0x2e5e, BIDI_L },
	{ 0x2e80, BIDI_ON }, { 0x2e9a, BIDI_L }, { 0x2e9b, BIDI_ON },
	{ 0x2ef4, BIDI_L }, { 0x2f00, BIDI_ON }, { 0x2fd6, BIDI_L },
	{ 0x2ff0, BIDI_ON }, { 0x2ffc, BIDI_L }, { 0x3000, BIDI_WS },
	{ 0x3001, BIDI_ON }, { 0x3005, BIDI_L }, { 0x3008, BIDI_ON },
	{ 0x3021, BIDI_L }, { 0x302a, BIDI_NSM }, { 0x302e, BIDI_L },
	{ 0x3030, BIDI_ON }, { 0x3031, BIDI_L }, { 0x3036, BIDI_ON },
	{ 0x3038, BIDI_L }, { 0x303d, BIDI_ON }, { 0x3040, BIDI_L },
	{ 0x3099, BIDI_NSM }, { 0x309b, BIDI_ON }, { 0x309d, BIDI_L },
	{ 0x30a0, BIDI_ON }, { 0x30a1, BIDI_L }, { 0x30fb, BIDI_ON },
	{ 0x30fc, BIDI_L }, { 0x31c0, BIDI_ON }, { 0x31e4, BIDI_L },
	{ 0x321d, BIDI_ON }, { 0x321f, BIDI_L }, { 0x3250, BIDI_ON },
	{ 0x3260, BIDI_L }, { 0x327c, BIDI_ON }, { 0x327f, BIDI_L },
	{ 0x32b1, BIDI_ON }, { 0x32c0, BIDI_L }, { 0x32cc, BIDI_ON },
	{ 0x32d0, BIDI_L }, { 0x3377, BIDI_ON }, { 0x337b, BIDI_L },
	{ 0x33de, BIDI_ON }, { 0x33e0, BIDI_L }, { 0x33ff, BIDI_ON },
	{ 0x3400, BIDI_L }, { 0x4dc0, BIDI_ON }, { 0x4e00, BIDI_L },
	{ 0xa490, BIDI_ON }, { 0xa4c7, BIDI_L }, { 0xa60d, BIDI_ON },
	{ 0xa610, BIDI_L }, { 0xa66f, BIDI_NSM }, { 0xa673, BIDI_ON },
	{ 0xa674, BIDI_NSM }, { 0xa67e, BIDI_ON }, { 0xa680, BIDI_L },
	{ 0xa69e, BIDI_NSM }, { 0xa6a0, BIDI_L }, { 0xa6f0, BIDI_NSM },
	{ 0xa6f2, BIDI_L }, { 0xa700, BIDI_ON }, { 0xa722, BIDI_L },
	{ 0xa788, BIDI_ON }, { 0xa789, BIDI_L }, { 0xa802, BIDI_NSM },
	{ 0xa803, BIDI_L }, { 0xa806, BIDI_NSM }, { 0xa807, BIDI_L },
	{ 0xa80b, BIDI_NSM }, { 0xa80c, BIDI_L }, { 0xa825, BIDI_NSM },
	{ 0xa827, BIDI_L }, { 0xa828, BIDI_ON }, { 0xa82c, BIDI_NSM },
	{ 0xa82d, BIDI_L }, { 0xa838, BIDI_ET }, { 0xa83a, BIDI_L },
	{ 0xa874, BIDI_ON }, { 0xa878, BIDI_L }, { 0xa8c4, BIDI_NSM },
	{ 0xa8c6, BIDI_L }, { 0xa8e0, BIDI_NSM }, { 0xa8f2, BIDI_L },
	{ 0xa8ff, BIDI_NSM }, { 0xa900, BIDI_L }, { 0xa926, BIDI_NSM },
	{ 0xa92e, BIDI_L }, { 0xa947, BIDI_NSM }, { 0xa952, BIDI_L },
	{ 0xa980, BIDI_NSM }, { 0xa983, BIDI_L }, { 0xa9b3, BIDI_NSM },
	{ 0xa9b4, BIDI_L }, { 0xa9b6, BIDI_NSM }, { 0xa9ba, BIDI_L },
	{ 0xa9bc, BIDI_NSM }, { 0xa9be, BIDI_L }, { 0xa9e5, BIDI_NSM },
	{ 0xa9e6, BIDI_L }, { 0xaa29, BIDI_NSM }, { 0xaa2f, BIDI_L },
	{ 0xaa31, BIDI_NSM }, { 0xaa33, BIDI_L }, { 0xaa35, BIDI_NSM },
	{ 0xaa37, BIDI_L }, { 0xaa43, BIDI_NSM }, { 0xaa44, BIDI_L },
	{ 0xaa4c, BIDI_NSM }, { 0xaa4d, BIDI_L }, { 0xaa7c, BIDI_NSM },
	{ 0xaa7d, BIDI_L }, { 0xaab0, BIDI_NSM }, { 0xaab1, BIDI_L },
	{ 0xaab2, BIDI_NSM }, { 0xaab5, BIDI_L }, { 0xaab7, BIDI_NSM },
	{ 0xaab9, BIDI_L }, { 0xaabe, BIDI_NSM }, { 0xaac0, BIDI_L },
	{ 0xaac1, BIDI_NSM }, { 0xaac2, BIDI_L }, { 0xaaec, BIDI_NSM },
	{ 0xaaee, BIDI_L }, { 0xaaf6, BIDI_NSM }, { 0xaaf7, BIDI_L },
	{ 0xab6a, BIDI_ON }, { 0xab6c, BIDI_L }, { 0xabe5, BIDI_NSM },
	{ 0xabe6, BIDI_L }, { 0xabe8, BIDI_NSM }, { 0xabe9, BIDI_L },
	{ 0xabed, BIDI_NSM }, { 0xabee, BIDI_L }, { 0xfb1d, BIDI_R },
	{ 0xfb1e, BIDI_NSM }, { 0xfb1f, BIDI_R }, { 0xfb29, BIDI_ES },
	{ 0xfb2a, BIDI_R }, { 0xfb50, BIDI_AL }, { 0xfd3e, BIDI_ON },
	{ 0xfd50, BIDI_AL }, { 0xfdcf, BIDI_ON }, { 0xfdd0, BIDI_BN },
	{ 0xfdf0, BIDI_AL }, { 0xfdfd, BIDI_ON }, { 0xfe00, BIDI_NSM },
	{ 0xfe10, BIDI_ON }, { 0xfe1a, BIDI_L }, { 0xfe20, BIDI_NSM },
	{ 0xfe30, BIDI_ON }, { 0xfe50, BIDI_CS }, { 0xfe51, BIDI_ON },
	{ 0xfe52, BIDI_CS }, { 0xfe53, BIDI_L }, { 0xfe54, BIDI_ON },
	{ 0xfe55, BIDI_CS }, { 0xfe56, BIDI_ON }, { 0xfe5f, BIDI_ET },
	{ 0xfe60, BIDI_ON }, { 0xfe62, BIDI_ES }, { 0xfe64, BIDI_ON },
	{ 0xfe67, BIDI_L }, { 0xfe68, BIDI_ON }, { 0xfe69, BIDI_ET },
	{ 0xfe6b, BIDI_ON }, { 0xfe6c, BIDI_L }, { 0xfe70, BIDI_AL },
	{ 0xfeff, BIDI_BN }, { 0xff00, BIDI_L }, { 0xff01, BIDI_ON },
	{ 0xff03, BIDI_ET }, { 0xff06, BIDI_ON }, { 0xff0b, BIDI_ES },
	{ 0xff0c, BIDI_CS }, { 0xff0d, BIDI_ES }, { 0xff0e, BIDI_CS },
	{ 0xff10, BIDI_EN }, { 0xff1a, BIDI_CS }, { 0xff1b, BIDI_ON },
	{ 0xff21, BIDI_L }, { 0xff3b, BIDI_ON }, { 0xff41, BIDI_L },
	{ 0xff5b, BIDI_ON }, { 0xff66, BIDI_L }, { 0xffe0, BIDI_ET },
	{ 0xffe2, BIDI_ON }, { 0xffe5, BIDI_ET }, { 0xffe7, BIDI_L },
	{ 0xffe8, BIDI_ON }, { 0xffef, BIDI_L }, { 0xfff0, BIDI_BN },
	{ 0xfff9, BIDI_ON }, { 0xfffe, BIDI_BN }, { 0x10000, BIDI_L },
	{ 0x10101, BIDI_ON }, { 0x10102, BIDI_L }, { 0x10140, BIDI_ON },
	{ 0x1018d, BIDI_L }, { 0x10190, BIDI_ON }, { 0x1019d, BIDI_L },
	{ 0x101a0, BIDI_ON }, { 0x101a1, BIDI_L }, { 0x101fd, BIDI_NSM },
	{ 0x101fe, BIDI_L }, { 0x102e0, BIDI_NSM }, { 0x102e1, BIDI_EN },
	{ 0x102fc, BIDI_L }, { 0x10376, BIDI_NSM }, { 0x1037b, BIDI_L },
	{ 0x10800, BIDI_R }, { 0x1091f, BIDI_ON }, { 0x10920, BIDI_R },
	{ 0x10a01, BIDI_NSM }, { 0x10a04, BIDI_R }, { 0x10a05, BIDI_NSM },
	{ 0x10a07, BIDI_R }, { 0x10a0c, BIDI_NSM }, { 0x10a10, BIDI_R },
	{ 0x10a38, BIDI_NSM }, { 0x10a3b, BIDI_R }, { 0x10a3f, BIDI_NSM },
	{ 0x10a40, BIDI_R }, { 0x10ae5, BIDI_NSM }, { 0x10ae7, BIDI_R },
	{ 0x10b39, BIDI_ON }, { 0x10b40, BIDI_R }, { 0x10d00, BIDI_AL },
	{ 0x10d24, BIDI_NSM }, { 0x10d28, BIDI_AL }, { 0x10d30, BIDI_AN },
	{ 0x10d3a, BIDI_AL }, { 0x10d40, BIDI_R }, { 0x10e60, BIDI_AN },
	{ 0x10e7f, BIDI_R }, { 0x10eab, BIDI_NSM }, { 0x10ead, BIDI_R },
	{ 0x10ec0, BIDI_AL }, { 0x10efd, BIDI_NSM }, { 0x10f00, BIDI_R },
	{ 0x10f30, BIDI_AL }, { 0x10f46, BIDI_NSM }, { 0x10f51, BIDI_AL },
	{ 0x10f70, BIDI_R }, { 0x10f82, BIDI_NSM }, { 0x10f86, BIDI_R },
	{ 0x11000, BIDI_L }, { 0x11001, BIDI_NSM }, { 0x11002, BIDI_L },
	{ 0x11038, BIDI_NSM }, { 0x11047, BIDI_L }, { 0x11052, BIDI_ON },
	{ 0x11066, BIDI_L }, { 0x11070, BIDI_NSM }, { 0x11071, BIDI_L },
	{ 0x11073, BIDI_NSM }, { 0x11075, BIDI_L }, { 0x1107f, BIDI_NSM },
	{ 0x11082, BIDI_L }, { 0x110b3, BIDI_NSM }, { 0x110b7, BIDI_L },
	{ 0x110b9, BIDI_NSM }, { 0x110bb, BIDI_L }, { 0x110c2, BIDI_NSM },
	{ 0x110c3, BIDI_L }, { 0x11100, BIDI_NSM }, { 0x11103, BIDI_L },
	{ 0x11127, BIDI_NSM }, { 0x1112c, BIDI_L }, { 0x1112d, BIDI_NSM },
	{ 0x11135, BIDI_L }, { 0x11173, BIDI_NSM }, { 0x11174, BIDI_L },
	{ 0x11180, BIDI_NSM }, { 0x11182, BIDI_L }, { 0x111b6, BIDI_NSM },
	{ 0x111bf, BIDI_L }, { 0x111c9, BIDI_NSM }, { 0x111cd, BIDI_L },
	{ 0x111cf, BIDI_NSM }, { 0x111d0, BIDI_L }, { 0x1122f, BIDI_NSM },
	{ 0x11232, BIDI_L }, { 0x11234, BIDI_NSM }, { 0x11235, BIDI_L },
	{ 0x11236, BIDI_NSM }, { 0x11238, BIDI_L }, { 0x1123e, BIDI_NSM },
	{ 0x1123f, BIDI_L }, { 0x11241, BIDI_NSM }, { 0x11242, BIDI_L },
	{ 0x112df, BIDI_NSM }, { 0x112e0, BIDI_L }, { 0x112e3, BIDI_NSM },
	{ 0x112eb, BIDI_L }, { 0x11300, BIDI_NSM }, { 0x11302, BIDI_L },
	{ 0x1133b, BIDI_NSM }, { 0x1133d, BIDI_L }, { 0x11340, BIDI_NSM },
	{ 0x11341, BIDI_L }, { 0x11366, BIDI_NSM }, { 0x1136d, BIDI_L },
	{ 0x11370, BIDI_NSM }, { 0x11375, BIDI_L }, { 0x11438, BIDI_NSM },
	{ 0x11440, BIDI_L }, { 0x11442, BIDI_NSM }, { 0x11445, BIDI_L },
	{ 0x11446, BIDI_NSM }, { 0x11447, BIDI_L }, { 0x1145e, BIDI_NSM },
	{ 0x1145f, BIDI_L }, { 0x114b3, BIDI_NSM }, { 0x114b9, BIDI_L },
	{ 0x114ba, BIDI_NSM }, { 0x114bb, BIDI_L }, { 0x114bf, BIDI_NSM },
	{ 0x114c1, BIDI_L }, { 0x114c2, BIDI_NSM }, { 0x114c4, BIDI_L },
	{ 0x115b2, BIDI_NSM }, { 0x115b6, BIDI_L }, { 0x115bc, BIDI_NSM },
	{ 0x115be, BIDI_L }, { 0x115bf, BIDI_NSM }, { 0x115c1, BIDI_L },
	{ 0x115dc, BIDI_NSM }, { 0x115de, BIDI_L }, { 0x11633, BIDI_NSM },
	{ 0x1163b, BIDI_L }, { 0x1163d, BIDI_NSM }, { 0x1163e, BIDI_L },
	{ 0x1163f, BIDI_NSM }, { 0x11641, BIDI_L }, { 0x11660, BIDI_ON },
	{ 0x1166d, BIDI_L }, { 0x116ab, BIDI_NSM }, { 0x116ac, BIDI_L },
	{ 0x116ad, BIDI_NSM }, { 0x116ae, BIDI_L }, { 0x116b0, BIDI_NSM },
	{ 0x116b6, BIDI_L }, { 0x116b7, BIDI_NSM }, { 0x116b8, BIDI_L },
	{ 0x1171d, BIDI_NSM }, { 0x11720, BIDI_L }, { 0x11722, BIDI_NSM },
	{ 0x11726, BIDI_L }, { 0x11727, BIDI_NSM }, { 0x1172c, BIDI_L },
	{ 0x1182f, BIDI_NSM }, { 0x11838, BIDI_L }, { 0x11839, BIDI_NSM },
	{ 0x1183b, BIDI_L }, { 0x1193b, BIDI_NSM }, { 0x1193d, BIDI_L },
	{ 0x1193e, BIDI_NSM }, { 0x1193f, BIDI_L }, { 0x11943, BIDI_NSM },
	{ 0x11944, BIDI_L }, { 0x119d4, BIDI_NSM }, { 0x119d8, BIDI_L },
	{ 0x119da, BIDI_NSM }, { 0x119dc, BIDI_L }, { 0x119e0, BIDI_NSM },
	{ 0x119e1, BIDI_L }, { 0x11a01, BIDI_NSM }, { 0x11a07, BIDI_L },
	{ 0x11a09, BIDI_NSM }, { 0x11a0b, BIDI_L }, { 0x11a33, BIDI_NSM },
	{ 0x11a39, BIDI_L }, { 0x11a3b, BIDI_NSM }, { 0x11a3f, BIDI_L },
	{ 0x11a47, BIDI_NSM }, { 0x11a48, BIDI_L }, { 0x11a51, BIDI_NSM },
	{ 0x11a57, BIDI_L }, { 0x11a59, BIDI_NSM }, { 0x11a5c, BIDI_L },
	{ 0x11a8a, BIDI_NSM }, { 0x11a97, BIDI_L }, { 0x11a98, BIDI_NSM },
	{ 0x11a9a, BIDI_L }, { 0x11c30, BIDI_NSM }, { 0x11c37, BIDI_L },
	{ 0x11c38, BIDI_NSM }, { 0x11c3e, BIDI_L }, { 0x11c92, BIDI_NSM },
	{ 0x11ca8, BIDI_L }, { 0x11caa, BIDI_NSM }, { 0x11cb1, BIDI_L },
	{ 0x11cb2, BIDI_NSM }, { 0x11cb4, BIDI_L }, { 0x11cb5, BIDI_NSM },
	{ 0x11cb7, BIDI_L }, { 0x11d31, BIDI_NSM }, { 0x11d37, BIDI_L },
	{ 0x11d3a, BIDI_NSM }, { 0x11d3b, BIDI_L }, { 0x11d3c, BIDI_NSM },
	{ 0x11d3e, BIDI_L }, { 0x11d3f, BIDI_NSM }, { 0x11d46, BIDI_L },
	{ 0x11d47, BIDI_NSM }, { 0x11d48, BIDI_L }, { 0x11d90, BIDI_NSM },
	{ 0x11d92, BIDI_L }, { 0x11d95, BIDI_NSM }, { 0x11d96, BIDI_L },
	{ 0x11d97, BIDI_NSM }, { 0x11d98, BIDI_L }, { 0x11ef3, BIDI_NSM },
	{ 0x11ef5, BIDI_L }, { 0x11f00, BIDI_NSM }, { 0x11f02, BIDI_L },
	{ 0x11f36, BIDI_NSM }, { 0x11f3b, BIDI_L }, { 0x11f40, BIDI_NSM },
	{ 0x11f41, BIDI_L }, { 0x11f42, BIDI_NSM }, { 0x11f43, BIDI_L },
	{ 0x11fd5, BIDI_ON }, { 0x11fdd, BIDI_ET }, { 0x11fe1, BIDI_ON },
	{ 0x11ff2, BIDI_L }, { 0x13440, BIDI_NSM }, { 0x13441, BIDI_L },
	{ 0x13447, BIDI_NSM }, { 0x13456, BIDI_L }, { 0x16af0, BIDI_NSM },
	{ 0x16af5, BIDI_L }, { 0x16b30, BIDI_NSM }, { 0x16b37, BIDI_L },
	{ 0x16f4f, BIDI_NSM }, { 0x16f50, BIDI_L }, { 0x16f8f, BIDI_NSM },
	{ 0x16f93, BIDI_L }, { 0x16fe2, BIDI_ON }, { 0x16fe3, BIDI_L },
	{ 0x16fe4, BIDI_NSM }, { 0x16fe5, BIDI_L }, { 0x1bc9d, BIDI_NSM },
	{ 0x1bc9f, BIDI_L }, { 0x1bca0, BIDI_BN }, { 0x1bca4, BIDI_L },
	{ 0x1cf00, BIDI_NSM }, { 0x1cf2e, BIDI_L }, { 0x1cf30, BIDI_NSM },
	{ 0x1cf47, BIDI_L }, { 0x1d167, BIDI_NSM }, { 0x1d16a, BIDI_L },
	{ 0x1d173, BIDI_BN }, { 0x1d17b, BIDI_NSM }, { 0x1d183, BIDI_L },
	{ 0x1d185, BIDI_NSM }, { 0x1d18c, BIDI_L }, { 0x1d1aa, BIDI_NSM },
	{ 0x1d1ae, BIDI_L }, { 0x1d1e9, BIDI_ON }, { 0x1d1eb, BIDI_L },
	{ 0x1d200, BIDI_ON }, { 0x1d242, BIDI_NSM }, { 0x1d245, BIDI_ON },
	{ 0x1d246, BIDI_L }, { 0x1d300, BIDI_ON }, { 0x1d357, BIDI_L },
	{ 0x1d6db, BIDI_ON }, { 0x1d6dc, BIDI_L }, { 0x1d715, BIDI_ON },
	{ 0x1d716, BIDI_L }, { 0x1d74f, BIDI_ON }, { 0x1d750, BIDI_L },
	{ 0x1d789, BIDI_ON }, { 0x1d78a, BIDI_L }, { 0x1d7c3, BIDI_ON },
	{ 0x1d7c4, BIDI_L }, { 0x1d7ce, BIDI_EN }, { 0x1d800, BIDI_L },
	{ 0x1da00, BIDI_NSM }, { 0x1da37, BIDI_L }, { 0x1da3b, BIDI_NSM },
	{ 0x1da6d, BIDI_L }, { 0x1da75, BIDI_NSM }, { 0x1da76, BIDI_L },
	{ 0x1da84, BIDI_NSM }, { 0x1da85, BIDI_L }, { 0x1da9b, BIDI_NSM },
	{ 0x1daa0, BIDI_L }, { 0x1daa1, BIDI_NSM }, { 0x1dab0, BIDI_L },
	{ 0x1e000, BIDI_NSM }, { 0x1e007, BIDI_L }, { 0x1e008, BIDI_NSM },
	{ 0x1e019, BIDI_L }, { 0x1e01b, BIDI_NSM }, { 0x1e022, BIDI_L },
	{ 0x1e023, BIDI_NSM }, { 0x1e025, BIDI_L }, { 0x1e026, BIDI_NSM },
	{ 0x1e02b, BIDI_L }, { 0x1e08f, BIDI_NSM }, { 0x1e090, BIDI_L },
	{ 0x1e130, BIDI_NSM }, { 0x1e137, BIDI_L }, { 0x1e2ae, BIDI_NSM },
	{ 0x1e2af, BIDI_L }, { 0x1e2ec, BIDI_NSM }, { 0x1e2f0, BIDI_L },
	{ 0x1e2ff, BIDI_ET }, { 0x1e300, BIDI_L }, { 0x1e4ec, BIDI_NSM },
	{ 0x1e4f0, BIDI_L }, { 0x1e800, BIDI_R }, { 0x1e8d0, BIDI_NSM },
	{ 0x1e8d7, BIDI_R }, { 0x1e944, BIDI_NSM }, { 0x1e94b, BIDI_R },
	{ 0x1ec70, BIDI_AL }, { 0x1ecc0, BIDI_R }, { 0x1ed00, BIDI_AL },
	{ 0x1ed50, BIDI_R }, { 0x1ee00, BIDI_AL }, { 0x1eef0, BIDI_ON },
	{ 0x1eef2, BIDI_AL }, { 0x1ef00, BIDI_R }, { 0x1f000, BIDI_ON },
	{ 0x1f02c, BIDI_L }, { 0x1f030, BIDI_ON }, { 0x1f094, BIDI_L },
	{ 0x1f0a0, BIDI_ON }, { 0x1f0af, BIDI_L }, { 0x1f0b1, BIDI_ON },
	{ 0x1f0c0, BIDI_L }, { 0x1f0c1, BIDI_ON }, { 0x1f0d0, BIDI_L },
	{ 0x1f0d1, BIDI_ON }, { 0x1f0f6, BIDI_L }, { 0x1f100, BIDI_EN },
	{ 0x1f10b, BIDI_ON }, { 0x1f110, BIDI_L }, { 0x1f12f, BIDI_ON },
	{ 0x1f130, BIDI_L }, { 0x1f16a, BIDI_ON }, { 0x1f170, BIDI_L },
	{ 0x1f1ad, BIDI_ON }, { 0x1f1ae, BIDI_L }, { 0x1f260, BIDI_ON },
	{ 0x1f266, BIDI_L }, { 0x1f300, BIDI_ON }, { 0x1f6d8, BIDI_L },
	{ 0x1f6dc, BIDI_ON }, { 0x1f6ed, BIDI_L }, { 0x1f6f0, BIDI_ON },
	{ 0x1f6fd, BIDI_L }, { 0x1f700, BIDI_ON }, { 0x1f777, BIDI_L },
	{ 0x1f77b, BIDI_ON }, { 0x1f7da, BIDI_L }, { 0x1f7e0, BIDI_ON },
	{ 0x1f7ec, BIDI_L }, { 0x1f7f0, BIDI_ON }, { 0x1f7f1, BIDI_L },
	{ 0x1f800, BIDI_ON }, { 0x1f80c, BIDI_L }, { 0x1f810, BIDI_ON },
	{ 0x1f848, BIDI_L }, { 0x1f850, BIDI_ON }, { 0x1f85a, BIDI_L },
	{ 0x1f860, BIDI_ON }, { 0x1f888, BIDI_L }, { 0x1f890, BIDI_ON },
	{ 0x1f8ae, BIDI_L }, { 0x1f8b0, BIDI_ON }, { 0x1f8b2, BIDI_L },
	{ 0x1f900, BIDI_ON }, { 0x1fa54, BIDI_L }, { 0x1fa60, BIDI_ON },
	{ 0x1fa6e, BIDI_L }, { 0x1fa70, BIDI_ON }, { 0x1fa7d, BIDI_L },
	{ 0x1fa80, BIDI_ON }, { 0x1fa89, BIDI_L }, { 0x1fa90, BIDI_ON },
	{ 0x1fabe, BIDI_L }, { 0x1fabf, BIDI_ON }, { 0x1fac6, BIDI_L },
	{ 0x1face, BIDI_ON }, { 0x1fadc, BIDI_L }, { 0x1fae0, BIDI_ON },
	{ 0x1fae9, BIDI_L }, { 0x1faf0, BIDI_ON }, { 0x1faf9, BIDI_L },
	{ 0x1fb00, BIDI_ON }, { 0x1fb93, BIDI_L }, { 0x1fb94, BIDI_ON },
	{ 0x1fbcb, BIDI_L }, { 0x1fbf0, BIDI_EN }, { 0x1fbfa, BIDI_L },
	{ 0x1fffe, BIDI_BN }, { 0x20000, BIDI_L }, { 0x2fffe, BIDI_BN },
	{ 0x30000, BIDI_L }, { 0x3fffe, BIDI_BN }, { 0x40000, BIDI_L },
	{ 0x4fffe, BIDI_BN }, { 0x50000, BIDI_L }, { 0x5fffe, BIDI_BN },
	{ 0x60000, BIDI_L }, { 0x6fffe, BIDI_BN }, { 0x70000, BIDI_L },
	{ 0x7fffe, BIDI_BN }, { 0x80000, BIDI_L }, { 0x8fffe, BIDI_BN },
	{ 0x90000, BIDI_L }, { 0x9fffe, BIDI_BN }, { 0xa0000, BIDI_L },
	{ 0xafffe, BIDI_BN }, { 0xb0000, BIDI_L }, { 0xbfffe, BIDI_BN },
	{ 0xc0000, BIDI_L }, { 0xcfffe, BIDI_BN }, { 0xd0000, BIDI_L },
	{ 0xdfffe, BIDI_BN }, { 0xe0100, BIDI_NSM }, { 0xe01f0, BIDI_BN },
	{ 0xe1000, BIDI_L }, { 0xefffe, BIDI_BN }, { 0xf0000, BIDI_L },
	{ 0xffffe, BIDI_BN }, { 0x100000, BIDI_L }, { 0x10fffe, BIDI_BN }
};

/** The brackets that belong together: opening, closing */
static const uint32_t brackets[][2] = {
	{ 0x28, 0x29 }, { 0x5b, 0x5d }, { 0x7b, 0x7d }, { 0xf3a, 0xf3b },
	{ 0xf3c, 0xf3d }, { 0x169b, 0x169c }, { 0x2045, 0x2046 },
	{ 0x207d, 0x207e }, { 0x208d, 0x208e }, { 0x2308, 0x2309 },
	{ 0x230a, 0x230b }, { 0x2329, 0x232a }, { 0x2768, 0x2769 },
	{ 0x276a, 0x276b }, { 0x276c, 0x276d }, { 0x276e, 0x276f },
	{ 0x2770, 0x2771 }, { 0x2772, 0x2773 }, { 0x2774, 0x2775 },
	{ 0x27c5, 0x27c6 }, { 0x27e6, 0x27e7 }, { 0x27e8, 0x27e9 },
	{ 0x27ea, 0x27eb }, { 0x27ec, 0x27ed }, { 0x27ee, 0x27ef },
	{ 0x2983, 0x2984 }, { 0x2985, 0x2986 }, { 0x2987, 0x2988 },
	{ 0x2989, 0x298a }, { 0x298b, 0x298c }, { 0x298d, 0x2990 },
	{ 0x298f, 0x298e }, { 0x2991, 0x2992 }, { 0x2993, 0x2994 },
	{ 0x2995, 0x2996 }, { 0x2997, 0x2998 }, { 0x29d8, 0x29d9 },
	{ 0x29da, 0x29db }, { 0x29fc, 0x29fd }, { 0x2e22, 0x2e23 },
	{ 0x2e24, 0x2e25 }, { 0x2e26, 0x2e27 }, { 0x2e28, 0x2e29 },
	{ 0x2e55, 0x2e56 }, { 0x2e57, 0x2e58 }, { 0x2e59, 0x2e5a },
	{ 0x2e5b, 0x2e5c }, { 0x3008, 0x3009 }, { 0x300a, 0x300b },
	{ 0x300c, 0x300d }, { 0x300e, 0x300f }, { 0x3010, 0x3011 },
	{ 0x3014, 0x3015 }, { 0x3016, 0x3017 }, { 0x3018, 0x3019 },
	{ 0x301a, 0x301b }, { 0xfe59, 0xfe5a }, { 0xfe5b, 0xfe5c },
	{ 0xfe5d, 0xfe5e }, { 0xff08, 0xff09 }, { 0xff3b, 0xff3d },
	{ 0xff5b, 0xff5d }, { 0xff5f, 0xff60 }, { 0xff62, 0xff63 }
};

/** A paragraph. */
struct paragraph {
	const uint32_t *text; /**< the characters */
	uint8_t *levels; /**< their levels */
	uint8_t *asked; /**< levels that the text asks for */
	uint8_t *was; /**< their classes at the start */
	uint8_t *now; /**< their classes, changed by the rules */
	size_t *match; /**< end of an isolate for its start, or the count */
	size_t *seq; /**< characters of the part that is worked on */
	size_t count; /**< number of characters */
	int base; /**< level of the paragraph */
};

/** An open bracket or a pair of them. */
struct pair {
	size_t open; /**< place of the first one */
	size_t close; /**< place of the second one */
};

/* exported function documented in utils/bidi.h */
enum bidi_class bidi_class(uint32_t c)
{
	size_t low = 0, high = COUNT(classes), middle;

	while (high - low > 1) {
		middle = (low + high) / 2;
		if (classes[middle].from <= c)
			low = middle;
		else
			high = middle;
	}
	return classes[low].what;
}

/** Whether a class is the start of an isolate. */
static bool is_isolate(uint8_t c)
{
	return c == BIDI_LRI || c == BIDI_RLI || c == BIDI_FSI;
}

/** Whether a character has no part in the rules (X9). */
static bool is_removed(uint8_t c)
{
	return c == BIDI_BN || (c >= BIDI_LRE && c <= BIDI_PDF);
}

/** Whether a class takes its direction from the text around it. */
static bool is_neutral(uint8_t c)
{
	return (c >= BIDI_B && c <= BIDI_ON) || c >= BIDI_LRI;
}

/** Get the direction of a class for the neutral characters beside it. */
static uint8_t strong_of(uint8_t c)
{
	return c == BIDI_EN || c == BIDI_AN || c == BIDI_AL ? BIDI_R : c;
}

/** Find the end of each isolate (BD9). */
static void find_isolates(struct paragraph *p)
{
	size_t i, depth = 0;

	for (i = 0; i < p->count; i++) {
		p->match[i] = p->count;
		if (is_isolate(p->was[i]))
			p->seq[depth++] = i;
		else if (p->was[i] == BIDI_PDI && depth > 0)
			p->match[p->seq[--depth]] = i;
	}
}

/** Find the level that the first letter of a text gives (P2, P3). */
static int first_level(const struct paragraph *p, size_t from, size_t to)
{
	size_t i;

	for (i = from; i < to; i++) {
		if (is_isolate(p->was[i])) {
			i = p->match[i];
			continue;
		}
		if (p->was[i] == BIDI_L)
			return 0;
		if (p->was[i] == BIDI_R || p->was[i] == BIDI_AL)
			return 1;
	}
	return 0;
}

/** Find the levels that the text asks for (X1 to X8). */
static void explicit_levels(struct paragraph *p)
{
	struct {
		uint8_t level;
		uint8_t force;
		bool isolate;
	} stack[DEPTH_MAX + 2];
	int top = 0, lost_isolates = 0, lost_others = 0, isolates = 0, level;
	uint8_t c;
	size_t i;

	stack[0].level = p->base;
	stack[0].force = BIDI_ON;
	stack[0].isolate = false;
	for (i = 0; i < p->count; i++) {
		c = p->was[i];
		p->levels[i] = stack[top].level;
		switch (c) {
		case BIDI_LRE:
		case BIDI_LRO:
		case BIDI_RLE:
		case BIDI_RLO:
		case BIDI_LRI:
		case BIDI_RLI:
		case BIDI_FSI:
			if (is_isolate(c) && stack[top].force != BIDI_ON)
				p->now[i] = stack[top].force;
			level = c == BIDI_FSI ? first_level(p, i + 1,
					p->match[i]) : c == BIDI_RLE ||
					c == BIDI_RLO || c == BIDI_RLI;
			level = level == 1 ? (stack[top].level + 1) | 1 :
					(stack[top].level + 2) & ~1;
			if (level > DEPTH_MAX || lost_isolates > 0 ||
					lost_others > 0) {
				if (is_isolate(c))
					lost_isolates++;
				else if (lost_isolates == 0)
					lost_others++;
				break;
			}
			top++;
			stack[top].level = level;
			stack[top].force = c == BIDI_LRO ? BIDI_L :
					c == BIDI_RLO ? BIDI_R : BIDI_ON;
			stack[top].isolate = is_isolate(c);
			isolates += stack[top].isolate;
			break;
		case BIDI_PDI:
			if (lost_isolates > 0) {
				lost_isolates--;
			} else if (isolates > 0) {
				lost_others = 0;
				while (stack[top].isolate == false)
					top--;
				top--;
				isolates--;
			}
			p->levels[i] = stack[top].level;
			if (stack[top].force != BIDI_ON)
				p->now[i] = stack[top].force;
			break;
		case BIDI_PDF:
			if (lost_isolates > 0)
				break;
			if (lost_others > 0)
				lost_others--;
			else if (stack[top].isolate == false && top > 0)
				top--;
			break;
		case BIDI_B:
			p->levels[i] = p->base;
			break;
		case BIDI_BN:
			break;
		default:
			if (stack[top].force != BIDI_ON)
				p->now[i] = stack[top].force;
			break;
		}
	}
}

/** Solve the weak characters of a part (W1 to W7). */
static void solve_weak(struct paragraph *p, size_t n, uint8_t start)
{
	uint8_t *c = p->now, before = start, letter = start;
	size_t i, j, k, *s = p->seq;

	for (i = 0; i < n; i++) {
		if (c[s[i]] == BIDI_NSM)
			c[s[i]] = is_isolate(before) || before == BIDI_PDI ?
					BIDI_ON : before;
		before = c[s[i]];
	}
	for (i = 0; i < n; i++) {
		if (c[s[i]] == BIDI_L || c[s[i]] == BIDI_R ||
				c[s[i]] == BIDI_AL)
			letter = c[s[i]];
		else if (c[s[i]] == BIDI_EN && letter == BIDI_AL)
			c[s[i]] = BIDI_AN;
	}
	for (i = 0; i < n; i++)
		if (c[s[i]] == BIDI_AL)
			c[s[i]] = BIDI_R;
	for (i = 1; i + 1 < n; i++) {
		before = c[s[i - 1]];
		if (before != c[s[i + 1]])
			continue;
		if ((c[s[i]] == BIDI_ES && before == BIDI_EN) ||
				(c[s[i]] == BIDI_CS && (before == BIDI_EN ||
				before == BIDI_AN)))
			c[s[i]] = before;
	}
	for (i = 0; i < n; i = j) {
		for (j = i; j < n && c[s[j]] == BIDI_ET; j++)
			;
		if (j > i && ((i > 0 && c[s[i - 1]] == BIDI_EN) || (j < n &&
				c[s[j]] == BIDI_EN)))
			for (k = i; k < j; k++)
				c[s[k]] = BIDI_EN;
		j = max(j, i + 1);
	}
	letter = start;
	for (i = 0; i < n; i++) {
		if (c[s[i]] == BIDI_ES || c[s[i]] == BIDI_ET ||
				c[s[i]] == BIDI_CS)
			c[s[i]] = BIDI_ON;
		else if (c[s[i]] == BIDI_L || c[s[i]] == BIDI_R)
			letter = c[s[i]];
		else if (c[s[i]] == BIDI_EN && letter == BIDI_L)
			c[s[i]] = BIDI_L;
	}
}

/** Get the form of a bracket that is the same as another one. */
static uint32_t plain_bracket(uint32_t c)
{
	return c == 0x2329 ? 0x3008 : c == 0x232a ? 0x3009 : c;
}

/** Order pairs of brackets by the first one. */
static int compare_pairs(const void *a, const void *b)
{
	const struct pair *one = a, *two = b;

	return one->open < two->open ? -1 : one->open > two->open;
}

/** Find the pairs of brackets in a part (BD16). */
static size_t find_pairs(const struct paragraph *p, size_t n,
		struct pair **pairs)
{
	struct {
		uint32_t close;
		size_t at;
	} open[BRACKETS_MAX];
	size_t i, k, found = 0, size = 0;
	int depth = 0, d;
	struct pair *more;
	uint32_t c;

	*pairs = NULL;
	for (i = 0; i < n; i++) {
		if (p->now[p->seq[i]] != BIDI_ON)
			continue;
		c = plain_bracket(p->text[p->seq[i]]);
		for (k = 0; k < COUNT(brackets); k++)
			if (brackets[k][0] == c || brackets[k][1] == c)
				break;
		if (k == COUNT(brackets))
			continue;
		if (brackets[k][0] == c) {
			if (depth == BRACKETS_MAX)
				break;
			open[depth].close = plain_bracket(brackets[k][1]);
			open[depth++].at = i;
			continue;
		}
		for (d = depth - 1; d >= 0 && open[d].close != c; d--)
			;
		if (d < 0)
			continue;
		if (found == size) {
			size = size * 2 + 16;
			more = realloc(*pairs, size * sizeof(*more));
			if (more == NULL)
				break;
			*pairs = more;
		}
		(*pairs)[found].open = open[d].at;
		(*pairs)[found++].close = i;
		depth = d;
	}
	if (found > 1)
		qsort(*pairs, found, sizeof(**pairs), compare_pairs);
	return found;
}

/** Give a bracket and the marks on it a direction. */
static void set_bracket(struct paragraph *p, size_t n, size_t at, uint8_t what)
{
	p->now[p->seq[at]] = what;
	for (at++; at < n && p->was[p->seq[at]] == BIDI_NSM; at++)
		p->now[p->seq[at]] = what;
}

/** Give brackets the direction of the text in them (N0). */
static void solve_brackets(struct paragraph *p, size_t n, uint8_t start,
		uint8_t own)
{
	struct pair *pairs;
	size_t count = find_pairs(p, n, &pairs), i, k;
	uint8_t what, inside;

	for (i = 0; i < count; i++) {
		inside = BIDI_ON;
		for (k = pairs[i].open + 1; k < pairs[i].close; k++) {
			what = strong_of(p->now[p->seq[k]]);
			if (what != BIDI_L && what != BIDI_R)
				continue;
			inside = what;
			if (what == own)
				break;
		}
		if (inside == BIDI_ON)
			continue;
		if (inside != own) {
			what = start;
			for (k = pairs[i].open; k > 0; k--) {
				what = strong_of(p->now[p->seq[k - 1]]);
				if (what == BIDI_L || what == BIDI_R)
					break;
				what = start;
			}
			if (what != inside)
				inside = own;
		}
		set_bracket(p, n, pairs[i].open, inside);
		set_bracket(p, n, pairs[i].close, inside);
	}
	free(pairs);
}

/** Give the neutral characters of a part a direction (N1, N2). */
static void solve_neutral(struct paragraph *p, size_t n, uint8_t start,
		uint8_t end, uint8_t own)
{
	uint8_t *c = p->now, before, after;
	size_t i, j, k, *s = p->seq;

	for (i = 0; i < n; i = j + 1) {
		for (j = i; j < n && is_neutral(c[s[j]]); j++)
			;
		if (j == i)
			continue;
		before = i == 0 ? start : strong_of(c[s[i - 1]]);
		after = j == n ? end : strong_of(c[s[j]]);
		for (k = i; k < j; k++)
			c[s[k]] = before == after ? before : own;
	}
}

/** Find the levels of the parts that belong together (X10, I1, I2). */
static void solve_parts(struct paragraph *p, bool *done)
{
	size_t first, i, n, next, last;
	uint8_t level, start, end, c;
	int before, after;

	for (first = 0; first < p->count; first++) {
		if (done[first] || is_removed(p->was[first]))
			continue;
		level = p->levels[first];
		before = p->base;
		for (i = first; i > 0; i--) {
			if (is_removed(p->was[i - 1]) == false) {
				before = p->asked[i - 1];
				break;
			}
		}
		n = 0;
		last = first;
		for (i = first; i < p->count; i = next) {
			next = i + 1;
			if (is_removed(p->was[i]))
				continue;
			if (p->asked[i] != level)
				break;
			p->seq[n++] = last = i;
			done[i] = true;
			if (is_isolate(p->was[i])) {
				next = p->match[i];
				if (next == p->count)
					break;
			}
		}
		after = p->base;
		for (i = last + 1; i < p->count && (is_isolate(p->was[last]) ==
				false || p->match[last] < p->count); i++) {
			if (is_removed(p->was[i]) == false) {
				after = p->asked[i];
				break;
			}
		}
		start = max(before, level) & 1 ? BIDI_R : BIDI_L;
		end = max(after, level) & 1 ? BIDI_R : BIDI_L;
		solve_weak(p, n, start);
		solve_brackets(p, n, start, level & 1 ? BIDI_R : BIDI_L);
		solve_neutral(p, n, start, end, level & 1 ? BIDI_R : BIDI_L);
		for (i = 0; i < n; i++) {
			c = p->now[p->seq[i]];
			if (level & 1)
				p->levels[p->seq[i]] += c != BIDI_R;
			else
				p->levels[p->seq[i]] += c == BIDI_R ? 1 :
						c == BIDI_L ? 0 : 2;
		}
	}
}

/** Set the level of spaces at the end of the text and of tabs (L1). */
static void end_levels(struct paragraph *p)
{
	bool at_end = true;
	uint8_t c;
	size_t i;

	for (i = p->count; i > 0; i--) {
		c = p->was[i - 1];
		if (c == BIDI_B || c == BIDI_S)
			at_end = true;
		else if (c != BIDI_WS && is_isolate(c) == false &&
				c != BIDI_PDI && is_removed(c) == false)
			at_end = false;
		if (at_end)
			p->levels[i - 1] = p->base;
	}
	for (i = 0; i < p->count; i++)
		if (is_removed(p->was[i]))
			p->levels[i] = i > 0 ? p->levels[i - 1] : p->base;
}

/* exported function documented in utils/bidi.h */
int bidi_find_levels(const uint32_t *text, size_t count, int base,
		uint8_t *levels)
{
	struct paragraph p = { .text = text, .levels = levels, .count = count,
			.base = base };
	bool *done = calloc(count + 1, sizeof(*done));
	size_t i;

	p.was = malloc(3 * count + 1);
	p.now = p.was + count;
	p.asked = p.now + count;
	p.match = malloc((count + 1) * 2 * sizeof(*p.match));
	p.seq = p.match + count + 1;
	if (done == NULL || p.was == NULL || p.match == NULL) {
		free(done);
		free(p.was);
		free(p.match);
		return -1;
	}
	for (i = 0; i < count; i++)
		p.was[i] = p.now[i] = bidi_class(text[i]);
	find_isolates(&p);
	if (base == BIDI_AUTO)
		p.base = first_level(&p, 0, count);
	explicit_levels(&p);
	memcpy(p.asked, levels, count);
	solve_parts(&p, done);
	end_levels(&p);
	free(done);
	free(p.was);
	free(p.match);
	return p.base;
}

/* exported function documented in utils/bidi.h */
void bidi_order(const uint8_t *levels, size_t count, size_t *order)
{
	uint8_t level = 0;
	size_t i, j, a, b, swap;

	for (i = 0; i < count; i++) {
		order[i] = i;
		level = max(level, levels[i]);
	}
	for (; level > 0; level--) {
		for (i = 0; i < count; i = j + 1) {
			for (j = i; j < count && levels[order[j]] >= level;
					j++)
				;
			for (a = i, b = j; a + 1 < b; a++) {
				swap = order[--b];
				order[b] = order[a];
				order[a] = swap;
			}
		}
	}
}
