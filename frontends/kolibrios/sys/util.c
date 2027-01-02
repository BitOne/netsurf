#include "system.h"

static struct lock debug_lock;
static u64 tsc_base;
static u32 tsc_khz;
static u64 wall_base;
static u64 wall_checked;
static struct lock wall_lock;

void *memcpy(void *to, const void *from, u32 size) {
    void *result = to;
    u32 words = size >> 2;
    size &= 3;
    asm volatile("rep movsl" : "+D"(to), "+S"(from), "+c"(words) : : "memory");
    asm volatile("rep movsb" : "+D"(to), "+S"(from), "+c"(size) : : "memory");
    return result;
}

void *memset(void *to, int value, u32 size) {
    void *result = to;
    asm volatile("rep stosb" : "+D"(to), "+c"(size) : "a"(value) : "memory");
    return result;
}

void *memmove(void *to, const void *from, u32 size) {
    if ((u32)to <= (u32)from || (u32)to >= (u32)from + size)
        return memcpy(to, from, size);
    u8 *t = (u8 *)to + size - 1;
    const u8 *f = (const u8 *)from + size - 1;
    asm volatile("std; rep movsb; cld" : "+D"(t), "+S"(f), "+c"(size) : : "memory");
    return to;
}

int memcmp(const void *a, const void *b, u32 size) {
    const u8 *x = a, *y = b;
    for (; size; size--, x++, y++)
        if (*x != *y) return *x - *y;
    return 0;
}

u32 strlen(const char *s) {
    u32 n = 0;
    while (s[n]) n++;
    return n;
}

int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) a++, b++;
    return (u8)*a - (u8)*b;
}

int strncmp(const char *a, const char *b, u32 n) {
    for (; n; n--, a++, b++) {
        if (*a != *b) return (u8)*a - (u8)*b;
        if (!*a) return 0;
    }
    return 0;
}

char *strcpy(char *to, const char *from) {
    memcpy(to, from, strlen(from) + 1);
    return to;
}

/* Formats %s %d %u %x %c into out. Always terminates the string. */
static int vformat(char *out, u32 size, const char *p, __builtin_va_list args) {
    u32 n = 0;
    char digits[12];
    for (; *p; p++) {
        if (*p != '%') {
            if (n + 1 < size) out[n++] = *p;
            continue;
        }
        p++;
        if (*p == 's') {
            const char *s = __builtin_va_arg(args, const char *);
            for (s = s ? s : "(null)"; *s; s++) if (n + 1 < size) out[n++] = *s;
        } else if (*p == 'c') {
            char c = __builtin_va_arg(args, int);
            if (n + 1 < size) out[n++] = c;
        } else {
            u32 v = __builtin_va_arg(args, u32), base = *p == 'x' ? 16 : 10;
            int i = 0;
            if (*p == 'd' && (s32)v < 0) {
                if (n + 1 < size) out[n++] = '-';
                v = -v;
            }
            do digits[i++] = "0123456789abcdef"[v % base]; while (v /= base);
            while (i) { i--; if (n + 1 < size) out[n++] = digits[i]; }
        }
    }
    out[n] = 0;
    return n;
}

int format(char *out, u32 size, const char *pattern, ...) {
    __builtin_va_list args;
    __builtin_va_start(args, pattern);
    int n = vformat(out, size, pattern, args);
    __builtin_va_end(args);
    return n;
}

#ifdef SERIAL
static char log_text[65536];
static volatile u32 log_written, log_sent;

/* Sends the log to the first serial port. The kernel gives the port to one
   thread only, so all text goes through this thread. */
static void serial_thread(void *arg) {
    kos(46, 0, 0x3f8, 0x3ff, 0, 0);
    for (;;) {
        while (log_sent != log_written) {
            u8 ready;
            do asm volatile("inb %w1, %b0" : "=a"(ready) : "d"(0x3fd)); while (!(ready & 32));
            asm volatile("outb %b0, %w1" : : "a"(log_text[log_sent % sizeof log_text]), "d"(0x3f8));
            log_sent++;
        }
        kos(5, 1, 0, 0, 0, 0);
    }
}

void serial_init(void) { thread_spawn(serial_thread, 0, "serial"); }

/* Waits until the log has been sent, for up to two seconds. */
void serial_flush(void) {
    for (int i = 0; i < 200 && log_sent != log_written; i++) kos(5, 1, 0, 0, 0, 0);
}
#else
void serial_init(void) {}
void serial_flush(void) {}
#endif

/* Writes text to the KolibriOS debug board. */
static void debug_text(const char *s) {
    lock(&debug_lock);
    for (; *s; s++) {
#ifdef SERIAL
        log_text[log_written++ % sizeof log_text] = *s;
#else
        kos(63, 1, (u8)*s, 0, 0, 0);
#endif
    }
    unlock(&debug_lock);
}

void debug(const char *pattern, ...) {
    char text[600];
    __builtin_va_list args;
    __builtin_va_start(args, pattern);
    vformat(text, sizeof text, pattern, args);
    __builtin_va_end(args);
    debug_text(text);
}

void panic(const char *pattern, ...) {
    char text[600];
    __builtin_va_list args;
    __builtin_va_start(args, pattern);
    vformat(text, sizeof text, pattern, args);
    __builtin_va_end(args);
    debug_text(NAME ": ");
    debug_text(text);
    debug_text("\n");
    process_exit(1);
}

void yield(void) { kos(68, 1, 0, 0, 0, 0); }

void lock(struct lock *l) {
    while (__sync_lock_test_and_set(&l->held, 1)) yield();
}

void unlock(struct lock *l) { __sync_lock_release(&l->held); }

static u64 read_tsc(void) {
    u32 low, high;
    asm volatile("rdtsc" : "=a"(low), "=d"(high));
    return (u64)high << 32 | low;
}

static u32 from_bcd(u32 v) { return (v >> 4 & 15) * 10 + (v & 15); }

/* Converts a civil date to seconds since 1970. */
u32 date_seconds(u32 year, u32 month, u32 day) {
    static const u16 before[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273,
                                 304, 334};
    u32 days = (year - 1970) * 365 + (year - 1969) / 4 + before[month - 1] + day - 1;
    if (month > 2 && year % 4 == 0) days++;
    return days * 86400;
}

/* Reads the clock of the system in seconds since 1970, UTC. Returns 0 if it changed its hour meanwhile. */
static u32 read_clock(void) {
    u32 clock = kos(3, 0, 0, 0, 0, 0), date = kos(29, 0, 0, 0, 0, 0);
    if ((kos(3, 0, 0, 0, 0, 0) & 255) != (clock & 255)) return 0;
    return utc_seconds(date_seconds(2000 + from_bcd(date & 255), from_bcd(date >> 8 & 255),
                                    from_bcd(date >> 16 & 255)) +
                       from_bcd(clock & 255) * 3600 + from_bcd(clock >> 8 & 255) * 60 +
                       from_bcd(clock >> 16 & 255));
}

/* Calibrates the time stamp counter against the 100 Hz system timer. */
void time_init(void) {
    u32 tick = kos(26, 9, 0, 0, 0, 0), next;
    while ((next = kos(26, 9, 0, 0, 0, 0)) == tick) yield();
    u64 start = read_tsc();
    while (kos(26, 9, 0, 0, 0, 0) - next < 20) kos(5, 1, 0, 0, 0, 0);
    tsc_khz = (u32)((read_tsc() - start) / 200);
    tsc_base = start;
    u32 seconds;
    while ((seconds = read_clock()) == 0) yield();
    wall_base = seconds * NS - now();
}

/* Monotonic time in nanoseconds. Never returns less than one second. */
u64 now(void) {
    u64 ticks = read_tsc() - tsc_base;
    u64 ms = ticks / tsc_khz;
    u32 rest = (u32)(ticks - ms * tsc_khz);
    return NS + ms * 1000000 + (u64)rest * 1000000 / tsc_khz;
}

/* Time in nanoseconds since 1970. Follows the clock of the system when it is set. */
u64 wall_clock(void) {
    lock(&wall_lock);
    u64 time = now(), result;
    if (time - wall_checked >= 5 * NS) {
        u64 seconds = read_clock(), here = wall_base + time;
        wall_checked = time;
        if (seconds && (seconds * NS > here + 3 * NS || seconds * NS + 3 * NS < here))
            wall_base = seconds * NS - time;
    }
    result = wall_base + time;
    unlock(&wall_lock);
    return result;
}

/* 64-bit by 64-bit division, called by code the compiler generates. */
u64 __udivmoddi4(u64 a, u64 b, u64 *rest) {
    u32 high = (u32)(a >> 32), low = (u32)a;
    if (!(b >> 32)) {
        u32 d = (u32)b, q1 = high / d, r = high % d, q0;
        asm("divl %4" : "=a"(q0), "=d"(r) : "a"(low), "d"(r), "r"(d));
        if (rest) *rest = r;
        return (u64)q1 << 32 | q0;
    }
    u64 q = 0, r = 0;
    for (int i = 63; i >= 0; i--) {
        r = r << 1 | (a >> i & 1);
        q <<= 1;
        if (r >= b) { r -= b; q |= 1; }
    }
    if (rest) *rest = r;
    return q;
}

u64 __udivdi3(u64 a, u64 b) { u64 r; return __udivmoddi4(a, b, &r); }
u64 __umoddi3(u64 a, u64 b) { u64 r; __udivmoddi4(a, b, &r); return r; }
