/*
 * Copyright 2026 The NetSurf Browser Project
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

/**
 * \file
 * Implementation of the sound output with the device /dev/dsp.
 *
 * On KolibriOS the system part of the program has this device and gives the
 * samples to the sound driver.
 */

#include <fcntl.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/soundcard.h>
#include <time.h>
#include <unistd.h>

#include "utils/utils.h"
#include "html/media_sound.h"

/** Part of a second that an output without a device holds */
#define SILENT_PART 4

/* exported function documented in html/media_sound.h */
int64_t media_now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (int64_t) t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

/* exported function documented in html/media_sound.h */
void media_sound_open(struct media_sound *s, int rate)
{
	int format = AFMT_S16_LE, channels = 2, wanted = rate;

	s->rate = rate;
	s->start = s->written = 0;
	s->file = open("/dev/dsp", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
	if (s->file < 0)
		return;
	if (ioctl(s->file, SNDCTL_DSP_SETFMT, &format) < 0 ||
			ioctl(s->file, SNDCTL_DSP_CHANNELS, &channels) < 0 ||
			ioctl(s->file, SNDCTL_DSP_SPEED, &rate) < 0 ||
			format != AFMT_S16_LE || channels != 2 ||
			abs(rate - wanted) > wanted / 50) {
		close(s->file);
		s->file = -1;
	}
}

/* exported function documented in html/media_sound.h */
void media_sound_reset(struct media_sound *s)
{
	if (s->file >= 0)
		ioctl(s->file, SNDCTL_DSP_RESET, 0);
	s->written = 0;
}

/* exported function documented in html/media_sound.h */
void media_sound_close(struct media_sound *s)
{
	if (s->file >= 0) {
		media_sound_reset(s);
		close(s->file);
	}
	s->file = -1;
	s->rate = 0;
}

/* exported function documented in html/media_sound.h */
int media_sound_waiting(struct media_sound *s)
{
	int64_t left;
	int bytes = 0;

	if (s->file >= 0)
		return ioctl(s->file, SNDCTL_DSP_GETODELAY, &bytes) < 0 ? 0 :
				bytes / 4;
	left = s->written - (media_now() - s->start) * s->rate / 1000000;
	if (left <= 0)
		s->written = 0;
	return s->written == 0 ? 0 : left;
}

/* exported function documented in html/media_sound.h */
int media_sound_write(struct media_sound *s, const int16_t *p, int count)
{
	ssize_t n;
	int waiting;

	if (s->file >= 0) {
		n = write(s->file, p, (size_t) count * 4);
		return n < 0 ? 0 : n / 4;
	}
	waiting = media_sound_waiting(s);
	if (waiting == 0)
		s->start = media_now();
	count = min(count, s->rate / SILENT_PART - waiting);
	if (count <= 0)
		return 0;
	s->written += count;
	return count;
}
