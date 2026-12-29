/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Pictures with loading="lazy".
 *
 * Such a picture is not requested before the user scrolls near to it.
 */

#ifndef NETSURF_HTML_LAZY_IMAGE_H
#define NETSURF_HTML_LAZY_IMAGE_H

#include <stdbool.h>

struct html_content;
struct dom_node;

/** Tell if the picture of an img element has to wait until it is near. */
bool html_image_is_lazy(struct html_content *c, struct dom_node *n);

/** Tell if the picture of an img element is not needed yet. */
bool html_lazy_image_waits(struct html_content *c, struct dom_node *n);

/** Look soon if there are pictures that are needed now. */
void html_lazy_images_look(struct html_content *c);

/** Forget the pictures of a page that goes away. */
void html_lazy_images_free(struct html_content *c);

#endif
