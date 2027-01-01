/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Work in the background that waits until pages have nothing to do.
 */

#ifndef NETSURF_CONTENT_QUIET_H
#define NETSURF_CONTENT_QUIET_H

#include <stdbool.h>
#include <stdint.h>

/** A job that waits, it starts with zeros */
struct quiet {
	uint64_t planned;	/**< when the next call is due */
	uint64_t first;		/**< when it began to wait, 0 if it does not */
	int good;		/**< calls in a row that came in time */
};

/**
 * Plan a call of a job.
 *
 * \param q      the job
 * \param delay  time until the call in milliseconds
 * \param call   function
 */
void quiet_plan(struct quiet *q, int delay, void (*call)(void *pw));

/**
 * Find out at the start of a call if the job may work now.
 *
 * A call that comes late shows that the main loop is busy with a page. The job
 * may work after some calls in a row that came in time, or when it waited very
 * long. If not, the next call is planned.
 *
 * \param q     the job
 * \param call  function that was called
 * \return true if the job may work now
 */
bool quiet_now(struct quiet *q, void (*call)(void *pw));

/** Note that the scripts of a page worked for some milliseconds. */
void quiet_scripts(int ms);

/** Note that the user did something and waits for the answer. */
void quiet_user(void);

/**
 * Whether scripts need most of the processor and the user waits for nothing.
 * To show each step of a page then only makes it slower.
 */
bool quiet_busy(void);

#endif
