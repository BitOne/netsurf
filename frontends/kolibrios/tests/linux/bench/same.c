#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

void nsfb_row_copy(uint32_t *screen, const uint32_t *image, int count);
void nsfb_row_blend(uint32_t *screen, const uint32_t *image, int count);
void nsfb_row_text(uint32_t *screen, const uint8_t *cover, int count, uint32_t pixel);

/** Swap red and blue. */
static uint32_t swap(uint32_t c)
{
	return ((c >> 16 | c << 16) & 0xff00ff) | (c & 0xff00);
}

/** Mix as the C code does. */
static uint32_t blend(uint32_t p, uint32_t s)
{
	int o = p >> 24, t = 256 - o;
	uint32_t rb = ((p & 0xff00ff) * o + (s & 0xff00ff) * t) >> 8;
	uint32_t g = ((p & 0xff00) * o + (s & 0xff00) * t) >> 8;
	return (rb & 0xff00ff) | (g & 0xff00);
}

/** Give a random pixel, often with no or full alpha. */
static uint32_t any(void)
{
	uint32_t p = rand() ^ rand() << 12;
	int k = rand() % 4;
	return k == 0 ? p & 0xffffff : k == 1 ? p | 0xff000000 : p;
}

/** Compare all three routines with C code for many random rows. */
int main(void)
{
	uint32_t old[80], a[80], b[80], image[80];
	uint8_t cover[80];

	for (int round = 0; round < 3000000; round++) {
		int n = rand() % 40, at = rand() % 4, from = rand() % 4, kind = round % 3;
		uint32_t colour = rand() & 0xffffff;

		for (int i = 0; i < 80; i++) {
			old[i] = a[i] = b[i] = rand() & 0xffffff;
			image[i] = any();
			cover[i] = any() >> 24;
		}
		for (int i = 0; i < n; i++) {
			uint32_t p = kind == 2 ? (uint32_t)cover[from + i] << 24 | colour : image[from + i];
			uint32_t alpha = kind == 0 ? 255 : p >> 24;
			if (alpha == 255)
				a[at + i] = swap(p);
			else if (alpha != 0)
				a[at + i] = swap(blend(p, swap(old[at + i])));
		}
		if (kind == 0)
			nsfb_row_copy(b + at, image + from, n);
		else if (kind == 1)
			nsfb_row_blend(b + at, image + from, n);
		else
			nsfb_row_text(b + at, cover + from, n, swap(colour));
		for (int i = 0; i < 80; i++)
			if ((a[i] ^ b[i]) & 0xffffff) {
				printf("different: kind %d count %d place %d: %x %x\n", kind, n, i - at, a[i], b[i]);
				return 1;
			}
	}
	puts("same pixels in 3000000 random rows");
	return 0;
}
