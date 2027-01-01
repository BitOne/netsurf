/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Cache on the disk for the compiled form of large scripts.
 *
 * Large sites send several megabytes of script with each page. To read them
 * takes seconds on a slow processor. The engine can write down what it made of
 * a script, with the functions that the page used. The next visit loads that.
 */

#ifndef NETSURF_SPIDERMONKEY_SCRIPT_CACHE_H
#define NETSURF_SPIDERMONKEY_SCRIPT_CACHE_H

#include <js/TypeDecls.h>

/** Prepare the cache. It stays off without a folder in disc_cache_path. */
void script_cache_init(JSContext *cx);

/** Free the cache. What was not written yet is lost. */
void script_cache_finish(void);

/**
 * Compile a script, or load its compiled form.
 *
 * \param cx      context, in the realm of the page
 * \param text    the script
 * \param length  size of the script in bytes
 * \param name    address of the script
 * \return the script, or nullptr with an exception
 */
JSScript *script_cache_compile(JSContext *cx, const char *text, size_t length,
		const char *name);

#endif
