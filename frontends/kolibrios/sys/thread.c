#include "system.h"

#define BUCKETS 256
#define TICK_NS 10000000ull
#define KERNEL_STACK 65536u

extern void clone_entry(void), kernel_thread_entry(void), int80_entry(void);
extern void exception_entry(void);
extern void fault_entry(void);
extern void call_on_stack(void (*function)(void), void *stack);
extern void unlock_and_die(volatile int *a, volatile int *b);

struct thread threads[MAX_THREADS];
struct lock big_lock;
static struct lock table_lock, futex_lock, exit_lock;
static struct thread *buckets[BUCKETS];
static u8 exit_stack[8192] __attribute__((aligned(16)));
static struct thread *exit_thread;
static struct { u32 address, size; } deferred[MAX_THREADS];
static u32 stacks[MAX_THREADS];
int thread_defer_unmap(u32 address, u32 size);

/* Points fs at the thread record and sets the kernel state of the thread. */
static void thread_attach(struct thread *t) {
    asm volatile("movl %0, %%fs:" RECORD : : "r"(t));
    kos(68, 24, (u32)exception_entry, 0x7e7f, 0, 0);
    if (t->gs_base) set_gs(t->gs_base);
    u8 info[1024];
    kos(9, (u32)info, -1, 0, 0, 0);
    memcpy(&t->kos_tid, info + 30, 4);
}

static struct thread *thread_allocate(void) {
    lock(&table_lock);
    for (int i = 0; i < MAX_THREADS; i++) {
        struct thread *t = &threads[i];
        if (t->used) continue;
        u32 futex = t->futex;
        memset(t, 0, sizeof *t);
        t->self = t;
        t->used = 1;
        t->tid = 1000 + i;
        t->futex = futex ? futex : kos(77, 0, (u32)&t->wake, 0, 0, 0);
        unlock(&table_lock);
        return t;
    }
    unlock(&table_lock);
    return 0;
}

void threads_init(void) {
    struct thread *t = thread_allocate();
    strcpy(t->name, "main");
    thread_attach(t);
}

/* Stores the address of the thread's C library data in the page that the
   kernel gives to each thread. */
void set_gs(u32 base) { asm volatile("movl %0, %%fs:0" : : "r"(base)); }

/* Called by the C library when the first thread starts. */
int __kos_set_tls(void *base) {
    current()->gs_base = (u32)base;
    set_gs((u32)base);
    return 0;
}

/* Sleeps until thread_wake or the deadline. The caller clears wake first.
   Waits are cut into short pieces because the kernel can miss a wake-up. */
void thread_block(u64 deadline) {
    struct thread *t = current();
    while (!t->wake) {
        u32 ticks = 20;
        if (deadline != NEVER) {
            u64 time = now();
            if (time >= deadline) return;
            u64 left = deadline - time;
            if (left < TICK_NS / 4) { yield(); continue; }
            if (left < 20 * TICK_NS) ticks = (u32)((left + TICK_NS - 1) / TICK_NS);
        }
        kos(77, 2, t->futex, 0, ticks, 0);
    }
}

/* Sleeps for at least ticks - 1 whole ticks of the system timer, or until
   thread_wake. It never waits actively, so it suits work that repeats. */
void thread_rest(u32 ticks) {
    struct thread *t = current();
    t->wake = 0;
    kos(77, 2, t->futex, 0, ticks, 0);
}

void thread_wake(struct thread *t) {
    t->wake = 1;
    kos(77, 3, t->futex, 1, 0, 0);
}

static struct thread **bucket(u32 address) {
    return &buckets[(address >> 2 ^ address >> 12) % BUCKETS];
}

static void queue_remove(struct thread *t) {
    for (struct thread **p = bucket(t->wait_addr); *p; p = &(*p)->next)
        if (*p == t) { *p = t->next; break; }
    t->queued = 0;
}

static void queue_append(struct thread *t, u32 address) {
    struct thread **p = bucket(address);
    while (*p) p = &(*p)->next;
    t->wait_addr = address;
    t->next = 0;
    t->queued = 1;
    *p = t;
}

/* Wakes up to count waiters and moves up to move others to another address. */
static int futex_requeue(u32 address, int count, u32 bits, int move, u32 target) {
    int done = 0;
    struct thread **p = bucket(address);
    struct thread *moved = 0, **tail = &moved;
    while (*p) {
        struct thread *t = *p;
        if (t->wait_addr != address || !(t->wait_bits & bits)) { p = &t->next; continue; }
        if (count > 0) {
            count--;
            done++;
            *p = t->next;
            t->queued = 0;
            thread_wake(t);
        } else if (move > 0) {
            move--;
            done++;
            *p = t->next;
            t->next = 0;
            *tail = t;
            tail = &t->next;
        } else {
            break;
        }
    }
    while (moved) {
        struct thread *next = moved->next;
        queue_append(moved, target);
        moved = next;
    }
    return done;
}

int futex_wake(u32 address, int count, u32 bits) {
    lock(&futex_lock);
    int n = futex_requeue(address, count, bits, 0, 0);
    unlock(&futex_lock);
    return n;
}

static int futex_wait(u32 *address, u32 value, u64 deadline, u32 bits) {
    struct thread *t = current();
    lock(&futex_lock);
    if (*(volatile u32 *)address != value) { unlock(&futex_lock); return -EAGAIN; }
    t->wake = 0;
    t->wait_bits = bits;
    queue_append(t, (u32)address);
    unlock(&futex_lock);
    thread_block(deadline);
    lock(&futex_lock);
    int timed_out = t->queued;
    if (timed_out) queue_remove(t);
    unlock(&futex_lock);
    return timed_out ? -ETIMEDOUT : 0;
}

/* Does the read-modify-write part of FUTEX_WAKE_OP. */
static int futex_operate(u32 *address, u32 code) {
    s32 argument = (s32)(code << 8) >> 20, compare = (s32)(code << 20) >> 20;
    if (code >> 31) argument = 1 << (argument & 31);
    s32 old = *address, value = argument;
    switch (code >> 28 & 7) {
    case 1: value = old + argument; break;
    case 2: value = old | argument; break;
    case 3: value = old & ~argument; break;
    case 4: value = old ^ argument; break;
    }
    old = __sync_lock_test_and_set(address, value);
    switch (code >> 24 & 15) {
    case 0: return old == compare;
    case 1: return old != compare;
    case 2: return old < compare;
    case 3: return old <= compare;
    case 4: return old > compare;
    default: return old >= compare;
    }
}

int sys_futex(u32 *address, int op, u32 value, u32 arg4, u32 *address2, u32 value3,
              int wide) {
    int command = op & 127;
    u64 deadline = NEVER;
    if (!address) return -EFAULT;
    if ((command == 0 || command == 9) && arg4) {
        u64 time = wide ? *(u64 *)arg4 * NS + ((u32 *)arg4)[2]
                        : *(u32 *)arg4 * NS + ((u32 *)arg4)[1];
        if (command == 0) deadline = now() + time;
        else if (op & 256) { u64 wall = wall_clock(); deadline = now() + (time > wall ? time - wall : 0); }
        else deadline = time;
    }
    int n;
    switch (command) {
    case 0: return futex_wait(address, value, deadline, ~0u);
    case 9: return futex_wait(address, value, deadline, value3);
    case 1: return futex_wake((u32)address, value, ~0u);
    case 10: return futex_wake((u32)address, value, value3);
    case 4:
        if (*(volatile u32 *)address != value3) return -EAGAIN;
    case 3:
        lock(&futex_lock);
        n = futex_requeue((u32)address, value, ~0u, arg4, (u32)address2);
        unlock(&futex_lock);
        return n;
    case 5:
        lock(&futex_lock);
        int second = futex_operate(address2, value3);
        n = futex_requeue((u32)address, value, ~0u, 0, 0);
        if (second) n += futex_requeue((u32)address2, arg4, ~0u, 0, 0);
        unlock(&futex_lock);
        return n;
    }
    return -ENOSYS;
}

/* First code of a cloned thread. Runs on the stack given to clone. */
void clone_start(struct regs *r) {
    struct thread *t = (struct thread *)r->eax;
    thread_attach(t);
    r->eax = 0;
}

/*
 * Starts a KolibriOS thread. The kernel can put it above all windows, although
 * it has none, and the keys then go nowhere. The window that was active before
 * gets its place back.
 */
static u32 start_thread(u32 entry, u32 stack) {
    u32 active = kos(18, 7, 0, 0, 0, 0);
    u32 tid = kos(51, 1, entry, stack, 0, 0);
    u32 now = kos(18, 7, 0, 0, 0, 0);
    if (tid != ~0u && now != active && now == kos(18, 21, tid, 0, 0, 0))
        kos(18, 3, active, 0, 0, 0);
    return tid;
}

int sys_clone(struct regs *r) {
    u32 flags = r->ebx;
    if ((flags & 0x10100) != 0x10100) return -ENOSYS;
    struct thread *t = thread_allocate();
    if (!t) return -EAGAIN;
    int tid = t->tid;
    memcpy(t->name, current()->name, 16);
    t->sigmask = current()->sigmask;
    t->gs_base = flags & 0x80000 ? ((u32 *)r->esi)[1] : current()->gs_base;
    if (flags & 0x200000) t->clear_tid = (u32 *)r->edi;
    if (flags & 0x100000) *(u32 *)r->edx = tid;
    if (flags & 0x1000000) *(u32 *)r->edi = tid;
    struct regs *frame = (struct regs *)(r->ecx - sizeof(struct regs));
    *frame = *r;
    frame->eax = (u32)t;
    if (start_thread((u32)clone_entry, (u32)frame) == ~0u) {
        t->used = 0;
        return -EAGAIN;
    }
    return tid;
}

void kernel_thread_start(struct thread *t) {
    thread_attach(t);
    t->entry(t->arg);
    thread_defer_unmap(stacks[t - threads], KERNEL_STACK);
    thread_exit();
}

/* Starts a thread that runs only code of this layer. */
void thread_spawn(void (*entry)(void *), void *arg, const char *name) {
    struct thread *t = thread_allocate();
    if (!t) panic("no thread slot for %s", name);
    strcpy(t->name, name);
    t->entry = entry;
    t->arg = arg;
    u32 base = memory_map(0, KERNEL_STACK, 0);
    if (!base) panic("no stack for %s", name);
    stacks[t - threads] = base;
    u32 *stack = (u32 *)(base + KERNEL_STACK) - 4;
    stack[0] = (u32)t;
    if (start_thread((u32)kernel_thread_entry, (u32)stack) == ~0u)
        panic("cannot start %s", name);
}

/* Ends the thread on a private stack, because its own may be unmapped. */
static void exit_on_own_stack(void) {
    struct thread *t = exit_thread;
    int index = t - threads;
    u32 *clear = t->clear_tid;
    if (deferred[index].size) memory_unmap(deferred[index].address, deferred[index].size);
    deferred[index].size = 0;
    if (clear) {
        *clear = 0;
        futex_wake((u32)clear, 1, ~0u);
    }
    unlock_and_die(&exit_lock.held, (volatile int *)&t->used);
}

void thread_exit(void) {
    lock(&exit_lock);
    exit_thread = current();
    call_on_stack(exit_on_own_stack, exit_stack + sizeof exit_stack - 16);
    __builtin_unreachable();
}

/* Postpones the unmapping of the stack the caller is running on. */
int thread_defer_unmap(u32 address, u32 size) {
    u32 here = (u32)__builtin_frame_address(0);
    if (here < address || here >= address + size) return 0;
    int index = current() - threads;
    deferred[index].address = address;
    deferred[index].size = size;
    return 1;
}

void process_exit(int code) {
    struct thread *self = current();
    debug(NAME ": exit code %d\n", code);
    serial_flush();
    for (int i = 0; i < MAX_THREADS; i++)
        if (threads[i].used && &threads[i] != self && threads[i].kos_tid)
            kos(18, 18, threads[i].kos_tid, 0, 0, 0);
    for (;;) kos(-1, 0, 0, 0, 0, 0);
}

/* Prints the state of a crashed thread and ends the program. */
void report_exception(u32 *frame) {
    struct regs *r = (struct regs *)frame;
    struct thread *t = current();
    u32 number = frame[9], eip = frame[8], *stack = &frame[10];
    debug("\n" NAME ": exception %u in %s (%d) at %x\n", number, t->name, t->tid, eip);
    debug("eax %x ebx %x ecx %x edx %x esi %x edi %x ebp %x esp %x\n", r->eax, r->ebx,
          r->ecx, r->edx, r->esi, r->edi, r->ebp, (u32)stack);
    for (int i = 0; i < 64; i++) debug(i % 8 == 7 ? "%x\n" : "%x ", stack[i]);
    extern void report_modules(u32 address);
    report_modules(eip);
    u32 *bp = (u32 *)r->ebp;
    for (int i = 0; i < 12 && memory_used((u32)bp, 8); i++, bp = (u32 *)bp[0]) report_modules(bp[1]);
    process_exit(139);
}
