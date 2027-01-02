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

#include <string>

#include <mozilla/RefPtr.h>
#include <js/CompileOptions.h>
#include <js/TypeDecls.h>
#include <js/experimental/JSStencil.h>

/** What is known about the file of a script */
struct script_cache_entry {
	std::string file;	/**< empty when the script is not stored */
	uint32_t rounds = 0;	/**< visits that added functions */
	uint32_t size = 0;	/**< bytes of the compiled form */
};

/** Prepare the cache. It stays off without a folder in disc_cache_path. */
void script_cache_init(JSContext *cx);

/** Write what was learned, as long as there is time, and free the cache. */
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

/**
 * Get the compiled form of a script that is used more than once.
 *
 * \param cx       context
 * \param options  how to compile it
 * \param text     the script
 * \param length   size of the script in bytes
 * \param name     address of the script
 * \param entry    updated to what is known about its file
 * \return the compiled form, or nullptr with an exception
 */
RefPtr<JS::Stencil> script_cache_stencil(JSContext *cx,
		const JS::ReadOnlyCompileOptions &options, const char *text,
		size_t length, const char *name, script_cache_entry *entry);

/** Plan to write a script down with the functions that it will use. */
void script_cache_learn(JSContext *cx, JS::HandleScript script,
		JS::Stencil *stencil, const script_cache_entry &entry);

#endif
