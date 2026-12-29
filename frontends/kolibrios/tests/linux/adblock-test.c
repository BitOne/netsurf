/* Test of the rules for blocking: adblock-test SMALL-LIST [BIG-LISTS...] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "content/adblock.h"

static int bad;

/** Compare one answer with the right one. */
static void want(const char *url, const char *page, int type, int right)
{
	if (adblock_blocks(url, page, type) == right)
		return;
	printf("wrong: %s on %s, want %d\n", url, page, right);
	bad++;
}

/** Check whether the styles of a page have a text. */
static void style(const char *page, const char *text, int right, int common)
{
	bool with;
	char *css = adblock_page_css(page, &with);

	if ((css != NULL && strstr(css, text) != NULL) != right || with != common) {
		printf("wrong: style %s of %s, common %d\n", text, page, with);
		bad++;
	}
	free(css);
}

/** Milliseconds of a clock. */
static double now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

int main(int argc, char **argv)
{
	const char *p = "https://www.site.com/";
	double t;
	size_t n;
	int i, k = 0;

	adblock_load(argv[1]);
	want("https://ads.com/x.js", p, ADBLOCK_SCRIPT, 1);
	want("https://a.b.ads.com:81/x", p, ADBLOCK_IMAGE, 1);
	want("https://badads.com/x", p, ADBLOCK_IMAGE, 0);
	want("https://ads.com.eu/x", p, ADBLOCK_IMAGE, 0);
	want("https://ads.com/good/x", p, ADBLOCK_IMAGE, 0);
	want("https://ads.com/x", "https://ok.org/a", ADBLOCK_IMAGE, 0);
	want("https://third.com/x", p, ADBLOCK_IMAGE, 1);
	want("https://third.com/x", "https://www.third.com/", ADBLOCK_IMAGE, 0);
	want("https://s.com/a/BANNER/b.png", p, ADBLOCK_IMAGE, 1);
	want("https://s.com/a/banner/b.png", p, ADBLOCK_SCRIPT, 0);
	want("https://s.com/a/banners/b.png", p, ADBLOCK_IMAGE, 0);
	want("https://s.com/track1zz2.gif?x", p, ADBLOCK_IMAGE, 1);
	want("https://s.com/end.swf", p, ADBLOCK_IMAGE, 1);
	want("https://s.com/end.swf?x", p, ADBLOCK_IMAGE, 0);
	want("https://s.com/only.js", p, ADBLOCK_SCRIPT, 1);
	want("https://s.com/only.js", "https://sub.site.com/", ADBLOCK_SCRIPT, 0);
	want("https://s.com/only.js", "https://other.com/", ADBLOCK_SCRIPT, 0);
	want("https://s.com/pop", p, ADBLOCK_FRAME, 0);
	want("https://must.com/x", p, ADBLOCK_IMAGE, 1);
	want("https://s.com/q?ad=1&b", p, ADBLOCK_REQUEST, 1);
	want("https://s.com/q?bad=1&b", p, ADBLOCK_REQUEST, 0);
	want("data:image/png,ads.com", p, ADBLOCK_IMAGE, 0);
	style("https://plain.com/", ".gen", 0, 1);
	style("https://www.site.com/", ".own", 1, 1);
	style("https://exc.com/", ".gen", 0, 0);
	style("https://exc.com/", ".two", 1, 0);
	style("https://not.com/", ".most", 0, 0);
	style("https://nogen.com/", ".gen", 0, 0);
	printf("%s\n", bad ? "failed" : "all right");
	for (i = 2; i < argc; i++) {
		t = now();
		adblock_load(argv[i]);
		printf("%s read in %.1f ms\n", argv[i], now() - t);
	}
	if (argc > 2) {
		static const char *u[] = { "https://www.google-analytics.com/analytics.js",
			"https://securepubads.g.doubleclick.net/tag/js/gpt.js",
			"https://upload.wikimedia.org/wikipedia/commons/a/a9/Example.jpg",
			"https://i.guim.co.uk/img/media/abc/0_0_1/master/1.jpg?width=300&s=1",
			"https://www.site.com/assets/app-1a2b3c.js" };
		for (i = 0; i < 5; i++)
			printf("%d %s\n", adblock_blocks(u[i], p, ADBLOCK_SCRIPT), u[i]);
		t = now();
		for (i = 0; i < 100000; i++)
			k += adblock_blocks(u[i % 5], p, ADBLOCK_SCRIPT);
		printf("%.2f us each\n", (now() - t) / 100);
		t = now();
		adblock_common_css(&n);
		printf("common css %zu bytes, %.1f ms\n", n, now() - t);
	}
	return bad != 0;
}
