#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <libnsfb.h>
#include <libnsfb_plot.h>

#define W 800
#define H 440

static uint32_t image[W * H], alpha[W * H];
static uint8_t letter[16 * 9];
static nsfb_t *fb;

/** Get the processor's cycle counter. */
static uint64_t cycles(void)
{
	uint32_t a, d;
	__asm__ volatile("lfence; rdtsc" : "=a"(a), "=d"(d));
	return (uint64_t)d << 32 | a;
}

/** Fill the whole picture. */
static void do_fill(void)
{
	nsfb_bbox_t r = { 0, 0, W, H };
	nsfb_plot_rectangle_fill(fb, &r, 0xff123456);
}

/** Draw an opaque image. */
static void do_opaque(void)
{
	nsfb_bbox_t r = { 0, 0, W, H };
	nsfb_plot_bitmap(fb, &r, image, W, H, W, false);
}

/** Draw an image with alpha. */
static void do_alpha(void)
{
	nsfb_bbox_t r = { 0, 0, W, H };
	nsfb_plot_bitmap(fb, &r, alpha, W, H, W, true);
}

/** Draw an opaque image at half its size. */
static void do_scaled(void)
{
	nsfb_bbox_t r = { 0, 0, W, H };
	nsfb_plot_bitmap(fb, &r, image, W / 2, H / 2, W, false);
}

/** Draw a small background again and again. */
static void do_tiles(void)
{
	nsfb_bbox_t r = { 0, 0, 16, 16 };
	nsfb_plot_bitmap_tiles(fb, &r, W / 16, H / 16, image, 16, 16, W, false);
}

/** Draw a page full of text. */
static void do_text(void)
{
	for (int y = 0; y + 16 <= H; y += 16)
		for (int x = 0; x + 9 <= W; x += 9) {
			nsfb_bbox_t r = { x, y, x + 9, y + 16 };
			nsfb_plot_glyph8(fb, &r, letter, 9, 0xff000000);
		}
}

/** Scroll by 40 pixels. */
static void do_scroll(void)
{
	nsfb_bbox_t from = { 0, 40, W, H }, to = { 0, 0, W, H - 40 };
	nsfb_plot_copy(fb, &from, fb, &to);
}

/** Measure one routine: cycles per pixel, the fastest of many runs. */
static void measure(const char *name, void (*f)(void))
{
	uint64_t best = -1;

	for (int i = 0; i < 300; i++) {
		uint64_t t = cycles();
		f();
		t = cycles() - t;
		if (t < best)
			best = t;
	}
	printf("%-10s %6.2f cycles per pixel, %6.2f ms per screen at 900 MHz\n", name,
			(double)best / (W * H), best / 900e3);
}

int main(void)
{
	fb = nsfb_new(nsfb_type_from_name("ram"));
	nsfb_set_geometry(fb, W, H, NSFB_FMT_XRGB8888);
	nsfb_init(fb);
	srand(1);
	for (int i = 0; i < W * H; i++) {
		image[i] = rand() | 0xff000000;
		alpha[i] = i % 7 < 2 ? 0 : i % 7 < 4 ? image[i] : (uint32_t)rand();
	}
	for (int i = 0; i < 16 * 9; i++)
		letter[i] = i % 9 < 5 || i / 9 < 4 ? 0 : i % 3 ? 255 : rand();
	measure("fill", do_fill);
	measure("opaque", do_opaque);
	measure("alpha", do_alpha);
	measure("scaled", do_scaled);
	measure("tiles", do_tiles);
	measure("text", do_text);
	measure("scroll", do_scroll);
	uint32_t sum = 0;
	uint8_t *p;
	int len;
	do_fill(); do_opaque(); do_text(); do_alpha(); do_scaled(); do_tiles(); do_text(); do_scroll();
	nsfb_get_buffer(fb, &p, &len);
	for (int i = 0; i < W * H * 4; i++)
		sum = sum * 31 + (i % 4 == 3 ? 0 : p[i]);
	printf("picture %08x\n", sum);
	return 0;
}
