/* Compare the routines for videos with the C code, for result and speed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "html/media_rows.h"

#define WIDTH 800
#define ROUNDS 200000

void c_stretch(uint8_t *out, const uint8_t *in, const struct step *steps,
		int count);
void c_rgb(uint32_t *out, const struct media_row *row, int count);

/** Read a clock in seconds. */
static double now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

int main(void)
{
	static const int factors[] = { 8192, 9539, 11485, 12901, 13075, 14686,
			1535, 1746, 2819, 3209, 3835, 4367, 5850, 6664, 14516,
			15201, 16525, 17305 };
	static struct step steps[WIDTH / PART] __attribute__((aligned(16)));
	static struct media_row row __attribute__((aligned(16)));
	static uint8_t in[4][WIDTH + 1], a[WIDTH], b[WIDTH];
	static uint32_t ra[WIDTH] __attribute__((aligned(16)));
	static uint32_t rb[WIDTH] __attribute__((aligned(16)));
	double t[5];

	for (int n = 0; n < ROUNDS; n++) {
		int count = PART * 2 * (1 + rand() % 6), weight = rand() % 129;

		for (int i = 0; i < 4; i++)
			for (int k = 0; k <= count; k++)
				in[i][k] = rand() % 8 ? rand() : rand() % 2 * 255;
		for (int i = 0; i < count; i++) {
			steps[i / PART].place[i % PART] = rand() % count;
			steps[i / PART].weight[i % PART] = rand() % 129;
		}
		c_stretch(a, in[0], steps, count);
		media_row_stretch(b, in[0], steps, count);
		if (memcmp(a, b, count) != 0)
			return puts("different samples"), 1;
		for (int i = 0; i < 5; i++) {
			int factor = i == 0 ? factors[rand() % 2] :
					factors[rand() % 18];

			for (int k = 0; k < PART; k++)
				row.factor[i][k] = factor;
		}
		for (int k = 0; k < PART; k++) {
			row.weight[k] = weight;
			row.black[k] = n % 2 * 16;
		}
		for (int i = 0; i < 4; i++)
			row.from[i] = in[i == 1 && n % 3 == 0 ? 0 : i];
		c_rgb(ra, &row, count);
		media_row_rgb(rb, &row, count);
		if (memcmp(ra, rb, count * 4) != 0)
			return puts("different pixels"), 1;
	}
	puts("same results in random rows");
	for (int i = 0; i < WIDTH; i++) {
		steps[i / PART].place[i % PART] = i * 3 / 4;
		steps[i / PART].weight[i % PART] = i % 128;
	}
	t[0] = now();
	for (int n = 0; n < ROUNDS; n++)
		c_stretch(a, in[0], steps, WIDTH);
	t[1] = now();
	for (int n = 0; n < ROUNDS; n++)
		media_row_stretch(b, in[0], steps, WIDTH);
	t[2] = now();
	for (int n = 0; n < ROUNDS; n++)
		c_rgb(ra, &row, WIDTH);
	t[3] = now();
	for (int n = 0; n < ROUNDS; n++)
		media_row_rgb(rb, &row, WIDTH);
	t[4] = now();
	printf("stretch a row of 800: C %.0f ns, FASM %.0f ns\n",
			(t[1] - t[0]) * 5000, (t[2] - t[1]) * 5000);
	printf("colours of a row of 800: C %.0f ns, FASM %.0f ns\n",
			(t[3] - t[2]) * 5000, (t[4] - t[3]) * 5000);
	return 0;
}
