#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <ucontext.h>

#define DEPTH 24
#define MOST 60000

static uint32_t (*samples)[DEPTH];
static volatile int count;
static uintptr_t top;
static uintptr_t code[64][2];
static int code_count;
static volatile int off, part;

/** Tell if an address is inside loaded code. */
static int is_code(uintptr_t a)
{
	for (int i = 0; i < code_count; i++)
		if (a >= code[i][0] && a < code[i][1])
			return 1;
	return 0;
}

/** Note where the code of the program and its libraries is. */
static void find_code(void)
{
	FILE *m = fopen("/proc/self/maps", "r");
	char line[512], mode[8];
	unsigned long a, b;

	while (code_count < 64 && fgets(line, sizeof line, m))
		if (sscanf(line, "%lx-%lx %7s", &a, &b, mode) == 3 && mode[2] == 'x') {
			code[code_count][0] = a;
			code[code_count++][1] = b;
		}
	fclose(m);
}

/** Note where the program is, following the saved frame pointers. Without them
 * all words on the stack that point into code are taken, so some are wrong. */
static void sample(int sig, siginfo_t *info, void *context)
{
	ucontext_t *u = context;
	uintptr_t bp = u->uc_mcontext.gregs[REG_EBP];
	uintptr_t sp = u->uc_mcontext.gregs[REG_ESP];
	int i = 0;

	if (off || count >= MOST || sp > top || sp < top - 0x800000)
		return;
	samples[count][i++] = u->uc_mcontext.gregs[REG_EIP];
	while (i < DEPTH && bp > sp && bp < top - 8 && (bp & 3) == 0) {
		samples[count][i++] = ((uint32_t *)bp)[1];
		sp = bp;
		bp = *(uint32_t *)bp;
	}
	if (i < 3) {
		uintptr_t *p = (uintptr_t *)u->uc_mcontext.gregs[REG_ESP];
		for (int k = 0; k < 200 && i < DEPTH && (uintptr_t)(p + k) < top; k++)
			if (is_code(p[k]))
				samples[count][i++] = p[k];
	}
	count++;
}

/** Write the samples and the memory map. */
static void finish(void)
{
	FILE *f = fopen(getenv("PROF_OUT"), "wb"), *m = fopen("/proc/self/maps", "r");
	char line[512];
	struct itimerval none = {0};

	setitimer(ITIMER_PROF, &none, NULL);
	while (fgets(line, sizeof line, m))
		if (strstr(line, "nsfb") || strstr(line, ".so"))
			fputs(line, f);
	fprintf(f, "--\n");
	for (int i = 0; i < count; i++) {
		for (int j = 0; j < DEPTH && samples[i][j]; j++)
			fprintf(f, "%x ", samples[i][j]);
		fprintf(f, "\n");
	}
	fclose(f);
}

/** Look at the lines of scripts: "@1" starts the measured part, "@2" is
 * between its two halves and "@0" ends it. */
int fprintf(FILE *f, const char *format, ...)
{
	va_list list;
	const char *text;
	int n;

	va_start(list, format);
	if (part != 0 && strcmp(format, "js: %s\n") == 0) {
		text = strchr(va_arg(list, const char *), '@');
		if (text != NULL && text[1] >= '0' && text[1] <= '2')
			off = text[1] == '0' || (part != 3 &&
					part != text[1] - '0');
		va_end(list);
		va_start(list, format);
	}
	n = vfprintf(f, format, list);
	va_end(list);
	return n;
}

/** Start the timer when the program starts. */
__attribute__((constructor)) static void begin(void)
{
	struct sigaction a = { .sa_sigaction = sample, .sa_flags = SA_SIGINFO | SA_RESTART | SA_ONSTACK };
	struct itimerval every = { {0, 1000}, {0, 1000} };

	if (getenv("PROF_OUT") == NULL || strstr(program_invocation_name, "nsfb") == NULL)
		return;
	if (getenv("PROF_PART") != NULL)
		off = part = atoi(getenv("PROF_PART"));
	find_code();
	samples = calloc(MOST, sizeof *samples);
	top = (uintptr_t)__builtin_frame_address(0) + 0x4000;
	atexit(finish);
	sigaction(SIGPROF, &a, NULL);
	setitimer(ITIMER_PROF, &every, NULL);
}
