/* Test and time the memory functions of sys/string.c on Linux.
 * Usage: scripts/in sh ../../tests/string.sh */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <x86intrin.h>

void *new_memcpy(void *, const void *, size_t);
void *new_memmove(void *, const void *, size_t);
void *new_memset(void *, int, size_t);
int new_memcmp(const void *, const void *, size_t);
void *old_memcpy(void *, const void *, size_t);
void *old_memset(void *, int, size_t);
int old_memcmp(const void *, const void *, size_t);

static uint8_t a[5000], b[5000], c[5000];

/** Stop when a result is wrong. */
static void check(const char *name, size_t n, size_t d, size_t s)
{
	for (size_t i = 0; i < sizeof b; i++)
		if (b[i] != c[i]) {
			printf("%s wrong: n %zu to %zu from %zu at %zu\n", name, n, d, s, i);
			exit(1);
		}
}

/** Give the cycles of one call, the best of many runs. */
#define TIME(call) ({ uint64_t best = -1; for (int r = 0; r < 300; r++) { \
	uint64_t t = __rdtsc(); for (int k = 0; k < 64; k++) { call; } \
	t = __rdtsc() - t; if (t < best) best = t; } best / 64.0; })

int main(void)
{
	for (int r = 0; r < 400000; r++) {
		size_t n = rand() % (r % 8 ? 80 : 2000), d = rand() % 2500, s = r % 2 ? rand() % 2500 : d + rand() % 64;
		int v = rand();
		for (int i = 0; i < 8; i++)
			a[rand() % sizeof a] = rand();
		for (size_t i = 0; i < sizeof a; i++)
			b[i] = c[i] = r % 500 ? b[i] : a[i];
		for (size_t i = 0; i < n; i++)
			c[d + i] = a[s + i];
		new_memcpy(b + d, a + s, n);
		check("memcpy", n, d, s);
		uint8_t t[2000];
		for (size_t i = 0; i < n; i++)
			t[i] = c[s + i];
		for (size_t i = 0; i < n; i++)
			c[d + i] = t[i];
		new_memmove(b + d, b + s, n);
		check("memmove", n, d, s);
		int x = new_memcmp(b + d, a + s, n), y = 0;
		for (size_t i = 0; i < n && y == 0; i++)
			y = b[d + i] - a[s + i];
		if ((x > 0) != (y > 0) || (x < 0) != (y < 0)) {
			printf("memcmp wrong %d %d\n", x, y);
			return 1;
		}
		for (size_t i = 0; i < n; i++)
			c[s + i] = v;
		new_memset(b + s, v, n);
		check("memset", n, s, 0);
	}
	puts("all right\n length  memcpy old new   memset old new   memcmp old new  (cycles)");
	for (int n = 4; n <= 4096; n *= 4)
		printf("%7d %10.0f %4.0f %10.0f %4.0f %10.0f %4.0f\n", n,
			TIME(old_memcpy(b + 3, a + 1, n)), TIME(new_memcpy(b + 3, a + 1, n)),
			TIME(old_memset(b + 3, 0, n)), TIME(new_memset(b + 3, 0, n)),
			TIME(old_memcmp(b, b, n)), TIME(new_memcmp(b, b, n)));
}
