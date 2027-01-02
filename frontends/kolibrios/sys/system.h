#ifndef SYSTEM_H
#define SYSTEM_H

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef int s32;
typedef long long s64;

#define NAME "netsurf"
#define ARCHIVE "netsurf.dat"
#define CONFIG "/etc/netsurf.conf"
#define RECORD "32"
#define LAZY_MAPS 0

#define PAGE 4096u
#define PAGE_UP(x) (((u32)(x) + PAGE - 1) & ~(PAGE - 1))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define NS 1000000000ull
#define NEVER (~0ull)
#define MAX_THREADS 240
#define MAX_FDS 4096

enum {
    EPERM = 1, ENOENT = 2, ESRCH = 3, EINTR = 4, EIO = 5, EBADF = 9,
    ECHILD = 10, EAGAIN = 11, ENOMEM = 12, EACCES = 13, EFAULT = 14,
    EEXIST = 17, EXDEV = 18, ENODEV = 19, ENOTDIR = 20, EISDIR = 21,
    EINVAL = 22, EMFILE = 24, ENOTTY = 25, ENOSPC = 28, ESPIPE = 29,
    EPIPE = 32, ERANGE = 34, ENAMETOOLONG = 36, ENOSYS = 38, ENOTEMPTY = 39,
    ELOOP = 40, ENODATA = 61, ENOTSOCK = 88, EDESTADDRREQ = 89, EMSGSIZE = 90,
    ENOPROTOOPT = 92, EOPNOTSUPP = 95, EAFNOSUPPORT = 97, EADDRNOTAVAIL = 99,
    ENETUNREACH = 101, ECONNRESET = 104, EISCONN = 106, ENOTCONN = 107,
    ETIMEDOUT = 110, ECONNREFUSED = 111, EHOSTUNREACH = 113, EALREADY = 114, EINPROGRESS = 115
};

enum { POLLIN = 1, POLLOUT = 4, POLLERR = 8, POLLHUP = 16, POLLNVAL = 32,
       POLLRDHUP = 0x2000 };

enum { O_WRONLY = 1, O_RDWR = 2, O_CREAT = 0100, O_EXCL = 0200,
       O_TRUNC = 01000, O_APPEND = 02000, O_NONBLOCK = 04000,
       O_DIRECTORY = 0200000, O_NOFOLLOW = 0400000, O_CLOEXEC = 02000000,
       O_PATH = 010000000 };

enum { S_IFMT = 0170000, S_IFSOCK = 0140000, S_IFLNK = 0120000,
       S_IFREG = 0100000, S_IFDIR = 0040000, S_IFCHR = 0020000,
       S_IFIFO = 0010000 };

struct regs { u32 edi, esi, ebp, esp, ebx, edx, ecx, eax, eip; };
struct lock { volatile int held; };

struct thread {
    struct thread *self;
    int tid, used, kos_tid;
    volatile int wake;
    volatile int polling;
    u32 futex;
    u32 *clear_tid;
    struct thread *next;
    u32 wait_addr, wait_bits;
    volatile int queued;
    u32 gs_base;
    u64 sigmask;
    char name[16];
    void (*entry)(void *);
    void *arg;
    int last_call;
};

struct node {
    char *name;
    u32 mode, size, offset, mtime, ino;
    u8 *data;
    u32 capacity;
    struct node *parent, *child, *sibling;
    char *link;
    int refs, maps, unlinked, device, disk;
};

enum { DEV_NULL = 1, DEV_ZERO, DEV_RANDOM, DEV_FULL, DEV_SOUND, DEV_MAPS, DEV_STATUS };

enum file_type { F_NODE, F_PIPE_R, F_PIPE_W, F_UNIX, F_INET, F_EVENT, F_TIMER,
                 F_EPOLL, F_DUMMY };

struct message {
    struct message *next;
    u32 length, offset;
    int file_count;
    struct file *files[28];
    u8 data[];
};

struct channel {
    struct message *head, *tail;
    u32 bytes, sequence;
    int readers, writers;
};

struct epoll_item {
    struct epoll_item *next;
    int fd;
    struct file *file;
    u32 events, seen;
    u64 data;
    int fired;
};

struct ring { u8 *data; u32 size, head, count; };

struct inet {
    int socket, type, state, error, closed, peer_closed, busy, sending;
    struct ring in, out;
    u8 local[16], peer[16];
    int send_full;
    u32 connections;
    u64 send_time, drop_time;
    struct file *file, *next;
    struct inet *next_closed;
    struct thread *owner;
};

struct file {
    enum file_type type;
    int refs, flags;
    u32 sequence;
    u64 position;
    struct node *node;
    struct channel *in, *out;
    int socket_type, listening;
    u64 counter, deadline, interval;
    struct epoll_item *items;
    struct inet *inet;
    struct sound *sound;
};

static inline u32 kos_edx(u32 a, u32 b, u32 c, u32 *d, u32 si, u32 di) {
    asm volatile("int $0x40" : "+a"(a), "+b"(b), "+d"(*d)
                 : "c"(c), "S"(si), "D"(di) : "memory", "cc");
    return a;
}
static inline u32 kos_ebx(u32 a, u32 *b, u32 c, u32 d, u32 si, u32 di) {
    asm volatile("int $0x40" : "+a"(a), "+b"(*b)
                 : "c"(c), "d"(d), "S"(si), "D"(di) : "memory", "cc");
    return a;
}
static inline u32 kos(u32 a, u32 b, u32 c, u32 d, u32 si, u32 di) {
    return kos_ebx(a, &b, c, d, si, di);
}
static inline struct thread *current(void) {
    struct thread *t;
    asm volatile("movl %%fs:" RECORD ", %0" : "=r"(t));
    return t;
}

void *memcpy(void *to, const void *from, u32 size);
void *memset(void *to, int value, u32 size);
void *memmove(void *to, const void *from, u32 size);
int memcmp(const void *a, const void *b, u32 size);
u32 strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, u32 n);
char *strcpy(char *to, const char *from);
int format(char *out, u32 size, const char *pattern, ...);
void debug(const char *pattern, ...);
void serial_init(void);
void serial_flush(void);
void panic(const char *pattern, ...) __attribute__((noreturn));

void lock(struct lock *l);
void unlock(struct lock *l);
void yield(void);
u64 now(void);
u64 wall_clock(void);
u32 date_seconds(u32 year, u32 month, u32 day);
char *zone_init(void);
u32 utc_seconds(u32 local);
void time_init(void);

void memory_init(void);
u32 memory_map(u32 hint, u32 size, int fixed);
int memory_unmap(u32 address, u32 size);
void memory_release(u32 address, u32 size);
int memory_used(u32 address, u32 size);
void memory_attach(u32 address, u32 size, u32 file, u32 file_end);
void memory_discard(u32 address, u32 size);
int memory_has_file(u32 address, u32 size);
int memory_fault(u32 address);
u32 memory_file_loaded(void);
int archive_read(u32 position, void *buffer, u32 size);
void memory_note(u32 address, u32 size, struct node *owner);
int memory_alias(u32 address, u32 size, struct node *owner);
u32 memory_total(void);
int memory_describe(int index, u32 *start, u32 *end, struct node **owner);
void memory_remap_record(u32 address, u32 old_size, u32 new_size);
void *kmalloc(u32 size);
void kfree(void *p);

extern struct thread threads[MAX_THREADS];
extern struct lock big_lock;
void threads_init(void);
void thread_block(u64 deadline);
void thread_rest(u32 ticks);
void thread_wake(struct thread *t);
void thread_spawn(void (*entry)(void *), void *arg, const char *name);
void thread_exit(void) __attribute__((noreturn));
void process_exit(int code) __attribute__((noreturn));
int sys_clone(struct regs *r);
int sys_set_thread_area(u32 *descriptor);
int sys_futex(u32 *address, int op, u32 value, u32 arg4, u32 *address2,
              u32 value3, int wide);
int futex_wake(u32 address, int count, u32 bits);
void set_gs(u32 base);

void random_init(void);
void random_fill(u8 *to, u32 size);

void fs_init(const char *archive);
void fs_disk_init(const char *folder);
struct node *fs_find(const char *path, int follow, int *error);
struct node *fs_at(int dirfd, const char *path, int follow, int *error);
int fs_read(struct node *n, u32 offset, void *buffer, u32 size);
int fs_write(struct node *n, u32 offset, const void *buffer, u32 size);
int fs_resize(struct node *n, u32 size);
int fs_make_writable(struct node *n, u32 capacity);
void fs_path(struct node *n, char *out, u32 size);
struct node *fs_new(struct node *parent, const char *name, u32 mode);
void node_ref(struct node *n);
void node_unref(struct node *n);
struct node *fs_make(const char *path, u32 mode, int device);
u32 fs_changes(void);
int file_call(u32 function, const char *path, u32 position, const void *buffer, u32 size);
void store_init(const char *folder);
void store_save(void);
void fs_link(const char *path, const char *target);
int fs_syscall(struct regs *r, int *handled);
struct file *file_new(enum file_type type, int flags);

extern struct file *fd_table[MAX_FDS];
struct file *file_get(int fd);
void file_ref(struct file *f);
void file_unref(struct file *f);
int fd_install(struct file *f, int from, int cloexec);
int file_ready(struct file *f, u64 *deadline);
void notify(struct file *f);
void poll_sleep(u64 deadline);
int file_readv(struct file *f, const u32 *iov, int count);
int file_writev(struct file *f, const u32 *iov, int count);
struct channel *channel_new(void);
int channel_write(struct channel *c, const u32 *iov, int count,
                  struct file **files, int file_count, int packet);
int channel_read(struct channel *c, const u32 *iov, int count,
                 struct file **files, int *file_count, int packet, int peek,
                 int *truncated);
int io_syscall(struct regs *r, int *handled);

int sound_write(struct file *f, const void *data, u32 size);
int sound_control(struct file *f, u32 command, u32 *argument);
void sound_close(struct file *f);

void net_update_dns(void);
int net_socket(int type, int flags);
void net_close(struct file *f);
int net_connect(struct file *f, const u8 *address, u32 length);
int net_send(struct file *f, const u32 *iov, int count);
int net_receive(struct file *f, const u32 *iov, int count, int peek);
int net_ready(struct file *f);
void net_init(void);
u32 net_setting(u32 item);
u32 net_name_server(void);


#endif
