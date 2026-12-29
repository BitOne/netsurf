/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Drawing functions for the scripts of the browser.
 */

#ifndef NETSURF_JAVASCRIPT_CANVAS_SCRIPT_H
#define NETSURF_JAVASCRIPT_CANVAS_SCRIPT_H

#include <jsapi.h>

#include "host.h"

/** The functions for canvas elements and pictures. */
extern const JSFunctionSpec canvas_functions[];

/** Get the node of a wrapper, or report an error. */
host_node *engine_node(JSContext *cx, JS::HandleValue v);

#endif
