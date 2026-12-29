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

#include <string.h>
#include <strings.h>
#include <libcss/libcss.h>

#include "utils/nsurl.h"

#include "css/internal.h"

/* exported interface documented in content/handlers/css/internal.h */
css_error nscss_resolve_url(void *pw, const char *base,
		lwc_string *rel, lwc_string **abs)
{
	lwc_error lerror;
	nserror error;
	nsurl *nsbase;
	nsurl *nsabs;

	/* Create nsurl from base */
	/* TODO: avoid this */
	error = nsurl_create(base, &nsbase);
	if (error != NSERROR_OK) {
		return error == NSERROR_NOMEM ? CSS_NOMEM : CSS_INVALID;
	}

	/* Resolve URI */
	error = nsurl_join(nsbase, lwc_string_data(rel), &nsabs);
	if (error != NSERROR_OK) {
		nsurl_unref(nsbase);
		return error == NSERROR_NOMEM ? CSS_NOMEM : CSS_INVALID;
	}

	nsurl_unref(nsbase);

	/* Intern it */
	lerror = lwc_intern_string(nsurl_access(nsabs),
			nsurl_length(nsabs), abs);
	if (lerror != lwc_error_ok) {
		*abs = NULL;
		nsurl_unref(nsabs);
		return lerror == lwc_error_oom ? CSS_NOMEM : CSS_INVALID;
	}

	nsurl_unref(nsabs);

	return CSS_OK;
}

/* exported function documented in css/internal.h */
css_error nscss_system_font(void *pw, lwc_string *name, css_system_font *font)
{
	static const char *const names[] = { "caption", "icon", "menu",
		"message-box", "small-caption", "status-bar" };
	size_t i = 0;

	while (i < sizeof(names) / sizeof(names[0]) && strcasecmp(names[i],
			lwc_string_data(name)) != 0)
		i++;
	if (i == sizeof(names) / sizeof(names[0]))
		return CSS_INVALID;
	memset(font, 0, sizeof(*font));
	font->style = CSS_FONT_STYLE_NORMAL;
	font->variant = CSS_FONT_VARIANT_NORMAL;
	font->weight = INTTOFIX(400);
	font->size.size = INTTOFIX(13);
	font->size.unit = CSS_UNIT_PX;
	if (lwc_intern_string("sans-serif", 10, &font->family) != lwc_error_ok)
		return CSS_NOMEM;
	return CSS_OK;
}
