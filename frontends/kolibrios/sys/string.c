/*
 * Memory functions for the native programs, with SSE2.
 *
 * They replace those of musl, which are slow for short blocks: most blocks a
 * browser copies or compares have less than 64 bytes.
 */

#include <emmintrin.h>
#include <stddef.h>
#include <stdint.h>

typedef uint32_t __attribute__((may_alias, aligned(1))) word;
typedef uint16_t __attribute__((may_alias, aligned(1))) half;
typedef uint8_t byte;

/** Read 16 bytes. */
static inline __m128i load(const void *p)
{
	return _mm_loadu_si128(p);
}

/** Write 16 bytes. */
static inline void store(void *p, __m128i v)
{
	_mm_storeu_si128(p, v);
}

/** Copy at most 16 bytes. The blocks may overlap. */
static inline void copy_small(byte *d, const byte *s, size_t n)
{
	if (n >= 8) {
		__m128i a = _mm_loadl_epi64((const void *)s);
		__m128i b = _mm_loadl_epi64((const void *)(s + n - 8));
		_mm_storel_epi64((void *)d, a);
		_mm_storel_epi64((void *)(d + n - 8), b);
	} else if (n >= 4) {
		word a = *(const word *)s, b = *(const word *)(s + n - 4);
		*(word *)d = a;
		*(word *)(d + n - 4) = b;
	} else if (n >= 2) {
		half a = *(const half *)s, b = *(const half *)(s + n - 2);
		*(half *)d = a;
		*(half *)(d + n - 2) = b;
	} else if (n != 0) {
		*d = *s;
	}
}

/** Copy more than 16 bytes from the start to the end. */
static inline void copy_up(byte *d, const byte *s, size_t n)
{
	__m128i last = load(s + n - 16);
	byte *end = d + n - 16;

	if (n > 128) {
		__m128i first = load(s);
		size_t skip = 16 - ((uintptr_t)d & 15);
		byte *start = d;
		__m128i a, b, c, e;

		d += skip;
		s += skip;
		a = load(s);
		store(start, first);
		for (;;) {
			b = load(s + 16);
			c = load(s + 32);
			e = load(s + 48);
			_mm_store_si128((void *)d, a);
			_mm_store_si128((void *)(d + 16), b);
			_mm_store_si128((void *)(d + 32), c);
			_mm_store_si128((void *)(d + 48), e);
			d += 64;
			s += 64;
			if (end - d < 64)
				break;
			a = load(s);
		}
	}
	while (d < end) {
		store(d, load(s));
		d += 16;
		s += 16;
	}
	store(end, last);
}

/** Copy more than 16 bytes from the end to the start. */
static inline void copy_down(byte *d, const byte *s, size_t n)
{
	__m128i first = load(s);

	while (n > 16) {
		n -= 16;
		store(d + n, load(s + n));
	}
	store(d, first);
}

void *memcpy(void *restrict to, const void *restrict from, size_t n)
{
	if (n <= 16)
		copy_small(to, from, n);
	else
		copy_up(to, from, n);
	return to;
}

void *memmove(void *to, const void *from, size_t n)
{
	if (n <= 16)
		copy_small(to, from, n);
	else if ((uintptr_t)to - (uintptr_t)from >= n)
		copy_up(to, from, n);
	else
		copy_down(to, from, n);
	return to;
}

void *memset(void *to, int value, size_t n)
{
	byte *d = to, *end = d + n;
	uint32_t w = (byte)value * 0x01010101u;

	if (n < 16) {
		if (n >= 8) {
			((word *)d)[0] = w;
			((word *)d)[1] = w;
			*(word *)(end - 8) = w;
			*(word *)(end - 4) = w;
		} else if (n >= 4) {
			*(word *)d = w;
			*(word *)(end - 4) = w;
		} else if (n != 0) {
			d[0] = w;
			d[n / 2] = w;
			end[-1] = w;
		}
		return to;
	}

	__m128i v = _mm_set1_epi32(w);
	store(d, v);
	store(end - 16, v);
	d = (byte *)(((uintptr_t)d + 16) & ~15);
	for (; end - d >= 64; d += 64) {
		_mm_store_si128((void *)d, v);
		_mm_store_si128((void *)(d + 16), v);
		_mm_store_si128((void *)(d + 32), v);
		_mm_store_si128((void *)(d + 48), v);
	}
	for (; end - d >= 16; d += 16)
		_mm_store_si128((void *)d, v);
	return to;
}

/** Compare two words that differ, in the order of their bytes. */
static inline int order(uint32_t a, uint32_t b)
{
	return __builtin_bswap32(a) < __builtin_bswap32(b) ? -1 : 1;
}

int memcmp(const void *left, const void *right, size_t n)
{
	const byte *a = left, *b = right;

	for (; n >= 16; a += 16, b += 16, n -= 16) {
		unsigned int same = _mm_movemask_epi8(_mm_cmpeq_epi8(load(a),
				load(b)));
		if (same != 0xffff) {
			int i = __builtin_ctz(~same);
			return a[i] - b[i];
		}
	}
	for (; n >= 4; a += 4, b += 4, n -= 4)
		if (*(const word *)a != *(const word *)b)
			return order(*(const word *)a, *(const word *)b);
	for (; n != 0; a++, b++, n--)
		if (*a != *b)
			return *a - *b;
	return 0;
}
