#include "system.h"

struct elf {
    u8 ident[16];
    u16 type, machine;
    u32 version, entry, phoff, shoff, flags;
    u16 ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
};
struct program { u32 type, offset, vaddr, paddr, filesz, memsz, flags, align; };
struct module { u32 start, end; char name[60]; };

extern char cmdline[], app_path[];
extern void enter_program(u32 entry, u32 *stack);
int thread_defer_unmap(u32 address, u32 size);

static struct module modules[400];
static int module_count;
static u32 break_start, break_now;
static u32 signal_actions[65][5];
static u32 unknown_seen[16];

/* Remembers where a file was mapped, for crash reports. */
static void module_add(u32 start, u32 size, const char *name) {
    if (module_count == 400) return;
    struct module *m = &modules[module_count++];
    m->start = start;
    m->end = start + PAGE_UP(size);
    format(m->name, sizeof m->name, "%s", name);
}

void report_modules(u32 address) {
    for (int i = module_count - 1; i >= 0; i--)
        if (address >= modules[i].start && address < modules[i].end) {
            debug("  at %x = %s + %x\n", address, modules[i].name, address - modules[i].start);
            return;
        }
    debug("  at %x\n", address);
}

static char *push_text(char **top, const char *text) {
    *top -= strlen(text) + 1;
    return strcpy(*top, text);
}

static char *zone;

/* Starts the program named in the CONFIG file. Lines with "=" set the
   environment, other lines are the arguments. */
static void run_program(void) {
    char *config = (char *)memory_map(0, 65536, 0), interpreter[256] = {0};
    u32 arguments[64], environment[128], argc = 0, envc = 0;
    int error = 0;
    struct node *n = fs_find(CONFIG, 1, &error);
    if (!n || fs_read(n, 0, config, 65535) <= 0) panic("no " CONFIG);
    u32 stack_size = 8 << 20;
    char *top = (char *)memory_map(0, stack_size, 0) + stack_size - 16;
    char *program = 0;
    for (char *line = config; *line;) {
        char *end = line;
        int assignment = 0;
        for (; *end && *end != '\n'; end++) if (*end == '=' && *line != '-' && *line != '/') assignment = 1;
        char *next = *end ? end + 1 : end;
        *end = 0;
        if (*line && assignment && envc < 127) environment[envc++] = (u32)push_text(&top, line);
        else if (*line && argc < 62) {
            if (!program) program = line;
            arguments[argc++] = (u32)push_text(&top, line);
        }
        line = next;
    }
    environment[envc++] = (u32)push_text(&top, zone);
    if (!program) panic("no program in " CONFIG);
    if (cmdline[0]) arguments[argc++] = (u32)push_text(&top, cmdline);
    fs_link("/proc/self/exe", program);
    extern struct elf __ehdr_start;
    extern void _start(void);
    struct elf main_elf = __ehdr_start;
    u32 base = (u32)&__ehdr_start, entry = (u32)_start, loader = 0;
    main_elf.entry = entry - base;
    u32 random = (u32)(top -= 16), *stack;
    int e2 = 0;
    fs_read(fs_find("/dev/urandom", 1, &e2), 0, (void *)random, 16);
    u32 auxiliary[] = {3, base + main_elf.phoff, 4, 32, 5, main_elf.phnum, 6, PAGE, 7, loader,
                       8, 0, 9, base + main_elf.entry, 11, 0, 12, 0, 13, 0, 14, 0, 17, 100,
                       23, 0, 25, random, 31, arguments[0], 0, 0};
    stack = (u32 *)((u32)top & ~15u) - (sizeof auxiliary / 4 + envc + argc + 3 + 3);
    stack = (u32 *)((u32)stack & ~15u);
    u32 i = 0;
    stack[i++] = argc;
    for (u32 j = 0; j < argc; j++) stack[i++] = arguments[j];
    stack[i++] = 0;
    for (u32 j = 0; j < envc; j++) stack[i++] = environment[j];
    stack[i++] = 0;
    memcpy(stack + i, auxiliary, sizeof auxiliary);
    debug(NAME ": starting %s, entry %x\n", program, entry);
    enter_program(entry, stack);
}

void main(void) {
    memory_init();
    threads_init();
    serial_init();
    zone = zone_init();
    time_init();
    random_init();
    char archive[1024];
    format(archive, sizeof archive, "%s", app_path);
    u32 length = strlen(archive);
    while (length && archive[length - 1] != '/') length--;
    strcpy(archive + length, ARCHIVE);
    fs_init(archive);
    char folder[1024];
    format(folder, sizeof folder, "%s", archive);
    folder[length] = 0;
    store_init(folder);
    fs_disk_init(folder);
    net_init();
    lock(&big_lock);
    for (int i = 0; i < 3; i++) fd_install(file_new(F_DUMMY, O_RDWR), i, 0);
    unlock(&big_lock);
    break_start = break_now = memory_map(0, 16 << 20, 0);
    run_program();
}

static int do_mremap(u32 old, u32 old_size, u32 new_size, u32 flags, u32 target) {
    old_size = PAGE_UP(old_size);
    new_size = PAGE_UP(new_size);
    if (!memory_used(old, MAX(old_size, 1u))) return -EFAULT;
    if (flags & 2) {
        if (!memory_map(target, new_size, 1)) return -ENOMEM;
    } else {
        if (new_size == old_size) return old;
        if (new_size < old_size) { memory_unmap(old + new_size, old_size - new_size); return old; }
        u32 extra = memory_map(old + old_size, new_size - old_size, 0);
        if (extra == old + old_size) return old;
        if (extra) memory_unmap(extra, new_size - old_size);
        if (!(flags & 1)) return -ENOMEM;
        target = memory_map(0, new_size, 0);
        if (!target) return -ENOMEM;
    }
    memcpy((void *)target, (void *)old, MIN(old_size, new_size));
    memory_unmap(old, old_size);
    return target;
}

static int do_clock(u32 clock, void *out, int wide) {
    u64 time = clock == 0 || clock == 5 || clock == 11 ? wall_clock() : now();
    u32 *t = out;
    if (wide) { *(u64 *)t = time / NS; t[2] = (u32)(time % NS); t[3] = 0; }
    else { t[0] = time / NS; t[1] = time % NS; }
    return 0;
}

static int do_sleep(u32 clock, int flags, const u32 *time, int wide) {
    u64 length = wide ? *(u64 *)time * NS + time[2] : time[0] * NS + time[1];
    u64 end = now() + length;
    if (flags & 1) {
        u64 start = clock ? now() : wall_clock();
        end = length > start ? now() + length - start : now();
    }
    current()->wake = 0;
    thread_block(end);
    return 0;
}

static int do_signal(int target, int number) {
    if (!number) return 0;
    if (number == 6 || number == 11 || number == 9 || number == 15 || number == 5) {
        debug(NAME ": signal %d for %d from %s\n", number, target, current()->name);
        u32 *bp = __builtin_frame_address(1);
        for (int i = 0; i < 16 && memory_used((u32)bp, 8); i++, bp = (u32 *)bp[0]) report_modules(bp[1]);
        process_exit(128 + number);
    }
    return 0;
}

static int do_prctl(u32 option, u32 a) {
    struct thread *t = current();
    if (option == 15) { format(t->name, 16, "%s", (char *)a); return 0; }
    if (option == 16) { memcpy((void *)a, t->name, 16); return 0; }
    if (option == 3) return 1;
    if (option == 4 || option == 1 || option == 38 || option == 0x59616d61) return 0;
    return -EINVAL;
}

static void unknown(u32 number) {
    if (number < 512 && unknown_seen[number / 32] & 1u << number % 32) return;
    if (number < 512) unknown_seen[number / 32] |= 1u << number % 32;
    debug(NAME ": call %u is not supported\n", number);
}

static int do_uname(char *out) {
    static const char *parts[] = {"Linux", "kolibri", "6.1.0-netsurf", "#1 KolibriOS", "i686", "(none)"};
    memset(out, 0, 390);
    for (int i = 0; i < 6; i++) strcpy(out + 65 * i, parts[i]);
    return 0;
}

/* Handles calls that need no lock. Returns through handled whether it did. */
static int plain_syscall(struct regs *r, int *handled) {
    u32 a = r->ebx, b = r->ecx, c = r->edx, d = r->esi, e = r->edi;
    struct thread *t = current();
    *handled = 1;
    switch (r->eax) {
    case 240: return sys_futex((u32 *)a, b, c, d, (u32 *)e, r->ebp, 0);
    case 422: return sys_futex((u32 *)a, b, c, d, (u32 *)e, r->ebp, 1);
    case 158: yield(); return 0;
    case 403: return do_clock(a, (void *)b, 1);
    case 265: return do_clock(a, (void *)b, 0);
    case 406: memset((void *)b, 0, 16); ((u32 *)b)[2] = 1; return 0;
    case 266: ((u32 *)b)[0] = 0; ((u32 *)b)[1] = 1; return 0;
    case 78: do_clock(0, (void *)a, 0); ((u32 *)a)[1] /= 1000; return 0;
    case 13: a = wall_clock() / NS; if (r->ebx) *(u32 *)r->ebx = a; return a;
    case 162: return do_sleep(1, 0, (u32 *)a, 0);
    case 267: return do_sleep(a, b, (u32 *)c, 0);
    case 407: return do_sleep(a, b, (u32 *)c, 1);
    case 192: {
        if (!(d & 32)) break;
        u32 address = memory_map(a, b, d & 16);
        return address ? (int)address : -ENOMEM;
    }
    case 91: return thread_defer_unmap(a, b) ? 0 : memory_unmap(a, b);
    case 125: case 144: case 150: case 151: case 152: case 153: return 0;
    case 163: return do_mremap(a, b, c, d, e);
    case 218: memset((void *)c, 1, (b + PAGE - 1) / PAGE); return 0;
    case 219: if (c == 4) memory_discard(a, PAGE_UP(b)); return 0;
    case 45:
        if (a >= break_start && a <= break_start + (16 << 20)) break_now = a;
        return break_now;
    case 20: return 1000;
    case 224: return t->tid;
    case 64: return 1;
    case 65: case 66: case 132: case 147: return 1000;
    case 199: case 200: case 201: case 202: case 24: case 47: case 49: case 50: return 0;
    case 209: case 211: *(u32 *)a = *(u32 *)b = *(u32 *)c = 0; return 0;
    case 205: case 203: case 204: case 208: case 210: case 213: case 214: return 0;
    case 120: return sys_clone(r);
    case 1: thread_exit();
    case 36:
        lock(&big_lock);
        store_save();
        unlock(&big_lock);
        return 0;
    case 252:
        lock(&big_lock);
        store_save();
        unlock(&big_lock);
        process_exit(a);
    case 258: t->clear_tid = (u32 *)a; return t->tid;
    case 311: case 97: case 156: case 157: case 241: case 289: case 290: case 375: return 0;
    case 96: return 20;
    case 155: *(u32 *)b = 0; return 0;
    case 159: case 160: return 0;
    case 242: if (b < 4) return -EINVAL; memset((void *)c, 0, b); *(u8 *)c = 1; return 4;
    case 318: if (a) *(u32 *)a = 0; if (b) *(u32 *)b = 0; return 0;
    case 172: return do_prctl(a, b);
    case 122: return do_uname((char *)a);
    case 174:
        if (a > 64) return -EINVAL;
        if (c) memcpy((void *)c, signal_actions[a], 20);
        if (b) memcpy(signal_actions[a], (void *)b, 20);
        return 0;
    case 175: {
        u64 old = t->sigmask, set = b ? *(u64 *)b : 0;
        if (b) t->sigmask = a == 0 ? old | set : a == 1 ? old & ~set : set;
        if (c) *(u64 *)c = old;
        return 0;
    }
    case 186: if (b) { ((u32 *)b)[0] = 0; ((u32 *)b)[1] = 2; ((u32 *)b)[2] = 0; } return 0;
    case 270: return do_signal(b, c);
    case 238: case 37: return do_signal(a, b);
    case 77: memset((void *)b, 0, 72); return 0;
    case 43: memset((void *)a, 0, a ? 16 : 0); return now() / 10000000;
    case 340:
        if (d) { u64 *l = (u64 *)d; l[0] = l[1] = b == 3 ? 8 << 20 : b == 7 ? MAX_FDS : b == 4 ? 0 : ~0ull; }
        return 0;
    case 191: ((u32 *)b)[0] = ((u32 *)b)[1] = a == 3 ? 8 << 20 : a == 7 ? MAX_FDS : ~0u; return 0;
    case 75: return 0;
    case 116: {
        u32 *s = (u32 *)a;
        memset(s, 0, 64);
        s[0] = now() / NS;
        s[4] = 2000u << 20;
        s[5] = 1200u << 20;
        s[13] = 1;
        return 0;
    }
    case 114: return -ECHILD;
    case 2: case 190: case 11: case 435: return -ENOSYS;
    case 184: case 185: case 354: case 386: case 310: return -ENOSYS;
    }
    *handled = 0;
    return 0;
}

int linux_syscall(struct regs *r) {
    int handled, result = plain_syscall(r, &handled);
    if (handled) return result;
    lock(&big_lock);
    result = fs_syscall(r, &handled);
    if (!handled) result = io_syscall(r, &handled);
    unlock(&big_lock);
    if (handled) {
        if (r->eax == 192 && (u32)result < 0xfffff000u) {
            struct file *f = file_get(r->edi);
            if (f && f->node) module_add(result, r->ecx, f->node->name);
        }
        return result;
    }
    unknown(r->eax);
    return -ENOSYS;
}
