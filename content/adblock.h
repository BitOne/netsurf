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
 * Blocking of advertisements and trackers with lists in the format of Adblock
 * Plus, such as EasyList.
 */

#ifndef NETSURF_CONTENT_ADBLOCK_H_
#define NETSURF_CONTENT_ADBLOCK_H_

#include <stdbool.h>
#include <stddef.h>

/** What a request is for */
enum adblock_type {
	ADBLOCK_SCRIPT = 1,
	ADBLOCK_IMAGE = 2,
	ADBLOCK_STYLE = 4,
	ADBLOCK_FRAME = 8,
	ADBLOCK_REQUEST = 16,
	ADBLOCK_FONT = 32,
	ADBLOCK_MEDIA = 64,
	ADBLOCK_OTHER = 128
};

/**
 * Read a list of rules. The rules are added to those that are there.
 *
 * \param path  file with the rules
 * \return whether the file could be read
 */
bool adblock_load(const char *path);

/**
 * Find out whether two addresses belong to the same site.
 *
 * \param a  an address
 * \param b  another address
 * \return whether the registered part of their host names is the same
 */
bool adblock_same_site(const char *a, const char *b);

/**
 * Find out whether a request must not be sent.
 *
 * \param url   address of the request
 * \param page  address of the page that makes it
 * \param type  what the request is for
 * \return true to block it
 */
bool adblock_blocks(const char *url, const char *page, enum adblock_type type);

/**
 * Get the style sheet that hides advertisements on all pages.
 *
 * \param length  gets the length of the text
 * \return text that stays valid, NULL if there are no rules
 */
const char *adblock_common_css(size_t *length);

/**
 * Get the style rules for one page.
 *
 * \param page    address of the page
 * \param common  gets whether the common style sheet applies to the page
 * \return text to free, NULL if there are none
 */
char *adblock_page_css(const char *page, bool *common);

#endif
