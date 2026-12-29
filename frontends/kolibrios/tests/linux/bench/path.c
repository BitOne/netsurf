/* Compare the routines for paths with the C code, for result and speed. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define THIN 4
#define LINES 24
#define WIDTH 400
#define ROUNDS 2000000

struct edge { float x0, y0, x1, y1; int turn; };
struct cross { float x[THIN]; uint32_t rows; int turn; };

void nsfb_row_cross(const struct edge *edge, const uint32_t *active,
		int count, float y, float left, struct cross *out);
void nsfb_row_add(float *cover, int count);
void nsfb_row_alpha(uint32_t *row, const float *cover, int count,
		uint32_t colour, int alpha);

/** The C code of nsfb_row_cross. */
static __attribute__((noinline)) void c_cross(const struct edge *edge,
		const uint32_t *active, int count, float y, float left,
		struct cross *out)
{
	for (int i = 0; i < count; i++) {
		const struct edge *l = &edge[active[i]];

		out->rows = 0;
		out->turn = l->turn;
		for (int t = 0; t < THIN; t++) {
			float line = y + (t + .5f) / THIN;

			if (line >= l->y0 && line < l->y1)
				out->rows |= 1 << t;
			out->x[t] = l->x0 + (l->x1 - l->x0) * (line - l->y0) /
					(l->y1 - l->y0) - left;
		}
		out++;
	}
}

/** The C code of nsfb_row_add. */
static __attribute__((noinline)) void c_add(float *cover, int count)
{
	for (int i = 0; i < count; i++)
		cover[i] += 1;
}

/** The C code of nsfb_row_alpha. */
static __attribute__((noinline)) void c_alpha(uint32_t *row,
		const float *cover, int count, uint32_t colour, int alpha)
{
	for (int x = 0; x < count; x++) {
		float part = cover[x] / THIN;

		row[x] = colour | (uint32_t) ((part < 1.f ? part : 1.f) *
				alpha + .5f) << 24;
	}
}

/** Give a random number below a limit. */
static float upto(float limit)
{
	return rand() * limit / RAND_MAX;
}

/** Read a clock in seconds. */
static double now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

int main(void)
{
	static struct edge edge[LINES];
	static struct cross a[LINES], b[LINES];
	static uint32_t active[LINES], ra[WIDTH + 4], rb[WIDTH + 4];
	static float ca[WIDTH + 4], cb[WIDTH + 4];
	double t[7];

	for (int round = 0; round < ROUNDS / 4; round++) {
		int n = rand() % (LINES + 1), w = rand() % 60, at = rand() % 4;
		int alpha = rand() % 256;
		uint32_t colour = rand() & 0xffffff;
		float left = rand() % 100, y = rand() % 8;

		for (int i = 0; i < n; i++) {
			float top = upto(10);

			active[i] = rand() % n;
			edge[i] = (struct edge) { upto(500), top, upto(500),
					top + .001f + upto(6),
					rand() % 2 ? 1 : -1 };
		}
		c_cross(edge, active, n, y, left, a);
		nsfb_row_cross(edge, active, n, y, left, b);
		for (int i = 0; i < n; i++) {
			if (a[i].rows != b[i].rows || a[i].turn != b[i].turn)
				return puts("different rows"), 1;
			for (int k = 0; k < THIN; k++)
				if (a[i].x[k] != b[i].x[k])
					return puts("different places"), 1;
		}
		for (int i = 0; i < w + 4; i++)
			ca[i] = cb[i] = upto(5);
		c_add(ca + at, w);
		nsfb_row_add(cb + at, w);
		if (memcmp(ca, cb, (w + 4) * sizeof(*ca)) != 0)
			return puts("different sums"), 1;
		memset(ra, 1, sizeof(ra));
		memset(rb, 1, sizeof(rb));
		c_alpha(ra + at, ca + at, w, colour, alpha);
		nsfb_row_alpha(rb + at, ca + at, w, colour, alpha);
		if (memcmp(ra, rb, sizeof(ra)) != 0)
			return puts("different pixels"), 1;
	}
	puts("same results in random rows");
	for (int i = 0; i < 8; i++) {
		active[i] = i;
		edge[i] = (struct edge) { upto(500), 0, upto(500), 50, 1 };
	}
	t[0] = now();
	for (int i = 0; i < ROUNDS; i++)
		c_cross(edge, active, 8, i % 40, 3, a);
	t[1] = now();
	for (int i = 0; i < ROUNDS; i++)
		nsfb_row_cross(edge, active, 8, i % 40, 3, b);
	t[2] = now();
	for (int i = 0; i < ROUNDS; i++)
		c_add(ca, 100);
	t[3] = now();
	for (int i = 0; i < ROUNDS; i++)
		nsfb_row_add(cb, 100);
	t[4] = now();
	for (int i = 0; i < ROUNDS; i++)
		c_alpha(ra, ca, 100, 0x123456, 200);
	t[5] = now();
	for (int i = 0; i < ROUNDS; i++)
		nsfb_row_alpha(rb, ca, 100, 0x123456, 200);
	t[6] = now();
	printf("8 lines: C %.0f ns, FASM %.0f ns\n", (t[1] - t[0]) * 500,
			(t[2] - t[1]) * 500);
	printf("add to 100 pixels: C %.0f ns, FASM %.0f ns\n",
			(t[3] - t[2]) * 500, (t[4] - t[3]) * 500);
	printf("colour 100 pixels: C %.0f ns, FASM %.0f ns\n",
			(t[5] - t[4]) * 500, (t[6] - t[5]) * 500);
	return 0;
}
