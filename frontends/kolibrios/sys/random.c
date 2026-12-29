#include "system.h"

#define SAMPLES 4096

static u32 key[8], counter;
static struct lock random_lock;

static u32 cycles(void) {
    u32 low;
    asm volatile("rdtsc" : "=a"(low) : : "edx");
    return low;
}

static u32 rotate(u32 v, int n) { return v << n | v >> (32 - n); }

static void quarter(u32 *s, int a, int b, int c, int d) {
    s[a] += s[b]; s[d] = rotate(s[d] ^ s[a], 16);
    s[c] += s[d]; s[b] = rotate(s[b] ^ s[c], 12);
    s[a] += s[b]; s[d] = rotate(s[d] ^ s[a], 8);
    s[c] += s[d]; s[b] = rotate(s[b] ^ s[c], 7);
}

/* Makes one ChaCha20 block from the key. */
static void block(u32 *out) {
    u32 in[16] = {0x61707865, 0x3320646e, 0x79622d32, 0x6b206574};
    memcpy(in + 4, key, sizeof key);
    in[12] = ++counter;
    in[13] = cycles();
    memcpy(out, in, sizeof in);
    for (int i = 0; i < 10; i++) {
        quarter(out, 0, 4, 8, 12); quarter(out, 1, 5, 9, 13);
        quarter(out, 2, 6, 10, 14); quarter(out, 3, 7, 11, 15);
        quarter(out, 0, 5, 10, 15); quarter(out, 1, 6, 11, 12);
        quarter(out, 2, 7, 8, 13); quarter(out, 3, 4, 9, 14);
    }
    for (int i = 0; i < 16; i++) out[i] += in[i];
}

/* Mixes a value into the key. */
static void stir(u32 value) {
    u32 out[16];
    key[0] ^= value;
    block(out);
    memcpy(key, out, sizeof key);
}

static int has_rdrand(void) {
    u32 a = 1, b, c = 0, d;
    asm volatile("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d));
    return c >> 30 & 1;
}

/* Collects the seed from the time that system calls take, the clock, the
   mouse position and the processor's generator when it has one. */
void random_init(void) {
    int hardware = has_rdrand();
    stir(kos(3, 0, 0, 0, 0, 0));
    stir(kos(29, 0, 0, 0, 0, 0));
    stir(kos(37, 0, 0, 0, 0, 0));
    stir(kos(26, 9, 0, 0, 0, 0));
    for (int i = 0; i < SAMPLES; i++) {
        u32 value = 0;
        u8 good = 0;
        kos(68, 1, 0, 0, 0, 0);
        stir(cycles());
        if (!hardware || i % 64) continue;
        asm volatile("rdrand %0; setc %1" : "=r"(value), "=q"(good) : : "cc");
        if (good) stir(value);
    }
    debug(NAME ": hardware random numbers: %s\n", hardware ? "yes" : "no");
}

/* Fills the buffer. The key changes after each call, so that earlier output
   cannot be computed from the memory of the program. */
void random_fill(u8 *to, u32 size) {
    u32 out[16];
    lock(&random_lock);
    stir(cycles());
    while (size) {
        u32 part = MIN(size, (u32)sizeof out);
        block(out);
        memcpy(to, out, part);
        to += part;
        size -= part;
    }
    block(out);
    memcpy(key, out, sizeof key);
    memset(out, 0, sizeof out);
    unlock(&random_lock);
}
