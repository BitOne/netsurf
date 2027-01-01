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

#include <stddef.h>

#include <nsutils/time.h>

#include "utils/errors.h"
#include "utils/utils.h"
#include "netsurf/misc.h"
#include "desktop/gui_internal.h"
#include "content/quiet.h"

/** A call that is later than this shows a busy page, in milliseconds */
#define LATE 30
/** Time between two calls that look if the page is busy, in milliseconds */
#define LOOK_TIME 300
/** Calls in time that a job needs before it works */
#define CALLS 4
/** A job works after this time even when pages are busy, in milliseconds */
#define LONGEST 180000

/** Time over which the work of scripts is counted, in milliseconds */
#define COUNT_TIME 1000
/** Scripts are busy with this part of the time, in percent */
#define BUSY_PART 40
/** How long the user waits for the answer to a click or a key */
#define ANSWER_TIME 3000

/** Work of scripts since a time, and the part of the time before that */
static struct {
	uint64_t since;
	int work;
	int part;
} scripts;

/** When the user did something */
static uint64_t user_time;

/** Begin a new count when the last one is old enough. */
static void count(uint64_t now)
{
	uint64_t time = now - scripts.since;

	if (time < COUNT_TIME)
		return;
	scripts.part = scripts.work * 100 / (int) min(time, 100000);
	scripts.work = 0;
	scripts.since = now;
}

/* exported function documented in content/quiet.h */
void quiet_scripts(int ms)
{
	uint64_t now;

	scripts.work += ms;
	nsu_getmonotonic_ms(&now);
	count(now);
}

/* exported function documented in content/quiet.h */
void quiet_user(void)
{
	nsu_getmonotonic_ms(&user_time);
}

/* exported function documented in content/quiet.h */
bool quiet_busy(void)
{
	uint64_t now;

	nsu_getmonotonic_ms(&now);
	count(now);
	return scripts.part >= BUSY_PART && (user_time == 0 ||
			now - user_time > ANSWER_TIME);
}

/* exported function documented in content/quiet.h */
void quiet_plan(struct quiet *q, int delay, void (*call)(void *pw))
{
	nsu_getmonotonic_ms(&q->planned);
	q->planned += delay;
	guit->misc->schedule(delay, call, NULL);
}

/* exported function documented in content/quiet.h */
bool quiet_now(struct quiet *q, void (*call)(void *pw))
{
	uint64_t now;

	nsu_getmonotonic_ms(&now);
	if (q->first == 0)
		q->first = now;
	q->good = now > q->planned + LATE ? 0 : q->good + 1;
	if (q->good >= CALLS || now - q->first >= LONGEST) {
		q->first = 0;
		return true;
	}
	quiet_plan(q, LOOK_TIME, call);
	return false;
}
