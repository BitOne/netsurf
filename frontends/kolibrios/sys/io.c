#include "system.h"

#define LAZY_SIZE 32768u

#define CHANNEL_LIMIT (512u << 10)
#define MAX_EPOLLS 64

struct msghdr {
    void *name;
    u32 name_length;
    u32 *iov;
    u32 iov_count;
    u32 *control;
    u32 control_length;
    u32 flags;
};

struct file *fd_table[MAX_FDS];
static u8 fd_cloexec[MAX_FDS];
static struct file *epolls[MAX_EPOLLS];

struct file *file_new(enum file_type type, int flags) {
    struct file *f = kmalloc(sizeof *f);
    f->type = type;
    f->flags = flags;
    f->deadline = NEVER;
    return f;
}

struct file *file_get(int fd) {
    return (u32)fd < MAX_FDS ? fd_table[fd] : 0;
}

void file_ref(struct file *f) { f->refs++; }

/* Puts the file in the first free slot and takes one use of it. */
int fd_install(struct file *f, int from, int cloexec) {
    for (int i = from; i < MAX_FDS; i++) {
        if (fd_table[i]) continue;
        fd_table[i] = f;
        fd_cloexec[i] = !!cloexec;
        file_ref(f);
        return i;
    }
    return -EMFILE;
}

struct channel *channel_new(void) {
    struct channel *c = kmalloc(sizeof *c);
    c->readers = c->writers = 1;
    return c;
}

static void channel_release(struct channel *c) {
    c->sequence++;
    if (c->readers || c->writers) return;
    while (c->head) {
        struct message *m = c->head;
        c->head = m->next;
        for (int i = 0; i < m->file_count; i++) if (m->files[i]) file_unref(m->files[i]);
        kfree(m);
    }
    kfree(c);
}

/* Wakes every thread that waits for a descriptor to become ready. */
void notify(struct file *f) {
    if (f) f->sequence++;
    for (int i = 0; i < MAX_THREADS; i++)
        if (threads[i].polling) thread_wake(&threads[i]);
}

/* Sleeps until notify or the deadline. The big lock is held by the caller. */
void poll_sleep(u64 deadline) {
    struct thread *t = current();
    t->wake = 0;
    t->polling = 1;
    unlock(&big_lock);
    thread_block(deadline);
    lock(&big_lock);
    t->polling = 0;
}

static void epoll_forget(struct file *epoll, struct file *f, int fd) {
    struct epoll_item **p = &epoll->items;
    while (*p) {
        struct epoll_item *item = *p;
        if (item->file == f && (fd < 0 || item->fd == fd)) {
            *p = item->next;
            kfree(item);
        } else {
            p = &item->next;
        }
    }
}

void file_unref(struct file *f) {
    if (--f->refs > 0) return;
    for (int i = 0; i < MAX_EPOLLS; i++) {
        if (epolls[i] == f) epolls[i] = 0;
        else if (epolls[i]) epoll_forget(epolls[i], f, -1);
    }
    while (f->items) {
        struct epoll_item *next = f->items->next;
        kfree(f->items);
        f->items = next;
    }
    if (f->in) { f->in->readers--; channel_release(f->in); }
    if (f->out) { f->out->writers--; channel_release(f->out); }
    if (f->node) node_unref(f->node);
    if (f->inet) net_close(f);
    sound_close(f);
    kfree(f);
    notify(0);
}

static u32 iov_total(const u32 *iov, int count) {
    u32 total = 0;
    for (int i = 0; i < count; i++) total += iov[2 * i + 1];
    return total;
}

/* Copies between a flat buffer and an iov, starting at skip bytes. */
static u32 iov_copy(const u32 *iov, int count, u32 skip, u8 *flat, u32 size, int to_iov) {
    u32 done = 0;
    for (int i = 0; i < count && done < size; i++) {
        u32 length = iov[2 * i + 1];
        if (skip >= length) { skip -= length; continue; }
        u32 part = MIN(length - skip, size - done);
        u8 *user = (u8 *)iov[2 * i] + skip;
        if (to_iov) memcpy(user, flat + done, part);
        else memcpy(flat + done, user, part);
        done += part;
        skip = 0;
    }
    return done;
}

/* Appends one message. Returns -EAGAIN when the channel is full. */
int channel_write(struct channel *c, const u32 *iov, int count, struct file **files,
                  int file_count, int packet) {
    u32 total = iov_total(iov, count);
    if (!c->readers) return -EPIPE;
    if (!total && !packet) return 0;
    if (c->bytes >= CHANNEL_LIMIT) return -EAGAIN;
    if (!packet) total = MIN(total, CHANNEL_LIMIT);
    struct message *m = c->tail;
    u32 room = m && !packet && !file_count && !m->file_count && c->head != m &&
               m->offset + m->length + total <= 4000 ? total : 0;
    if (room) {
        iov_copy(iov, count, 0, m->data + m->offset + m->length, total, 0);
        m->length += total;
    } else {
        u32 space = !packet && !file_count && total < 4000 ? 4000 : total;
        m = kmalloc(sizeof *m + space);
        m->length = total;
        m->file_count = file_count;
        for (int i = 0; i < file_count; i++) { m->files[i] = files[i]; file_ref(files[i]); }
        iov_copy(iov, count, 0, m->data, total, 0);
        if (c->tail) c->tail->next = m;
        else c->head = m;
        c->tail = m;
    }
    c->bytes += total;
    c->sequence++;
    notify(0);
    return total;
}

/* Reads bytes, or one message in packet mode. Files are handed over once. */
int channel_read(struct channel *c, const u32 *iov, int count, struct file **files,
                 int *file_count, int packet, int peek, int *truncated) {
    u32 wanted = iov_total(iov, count), done = 0;
    if (file_count) *file_count = 0;
    if (!c->head) return c->writers ? -EAGAIN : 0;
    struct message *m = c->head;
    while (m && (done < wanted || packet)) {
        if (done && m->file_count) break;
        u32 part = MIN(wanted - done, m->length);
        iov_copy(iov, count, done, m->data + m->offset, part, 1);
        done += part;
        if (peek) {
            if (packet) break;
            m = m->next;
            continue;
        }
        int had_files = m->file_count;
        if (had_files) {
            for (int i = 0; i < had_files; i++) {
                if (files && *file_count < 28) files[(*file_count)++] = m->files[i];
                else file_unref(m->files[i]);
            }
            m->file_count = 0;
        }
        if (packet && part < m->length && truncated) *truncated = 1;
        u32 used = packet ? m->length : part;
        m->offset += used;
        m->length -= used;
        c->bytes -= used;
        if (!m->length) {
            c->head = m->next;
            if (!c->head) c->tail = 0;
            kfree(m);
            m = c->head;
        }
        if (packet || had_files) break;
    }
    if (!peek) { c->sequence++; notify(0); }
    return done;
}

static u32 epoll_scan(struct file *f, u32 *events, int limit, u64 *deadline, int *count);

/* Returns the poll events that are ready now. Timers lower the deadline. */
int file_ready(struct file *f, u64 *deadline) {
    int ready = 0;
    switch (f->type) {
    case F_NODE: return POLLIN | POLLOUT;
    case F_PIPE_R:
        if (f->in->head) ready |= POLLIN;
        if (!f->in->writers) ready |= POLLHUP;
        return ready;
    case F_PIPE_W:
        if (f->out->bytes < CHANNEL_LIMIT) ready |= POLLOUT;
        if (!f->out->readers) ready |= POLLERR;
        return ready;
    case F_UNIX:
        if (!f->in) return f->listening ? 0 : POLLOUT | POLLHUP;
        if (f->in->head) ready |= POLLIN;
        if (!f->in->writers) ready |= POLLIN | POLLHUP | POLLRDHUP;
        if (f->out && f->out->bytes < CHANNEL_LIMIT) ready |= POLLOUT;
        return ready;
    case F_INET: return net_ready(f);
    case F_EVENT: return (f->counter ? POLLIN : 0) | POLLOUT;
    case F_TIMER:
        if (f->deadline == NEVER) return 0;
        if (now() >= f->deadline) return POLLIN;
        if (deadline && f->deadline < *deadline) *deadline = f->deadline;
        return 0;
    case F_EPOLL: {
        int count = 0;
        epoll_scan(f, 0, 1, deadline, &count);
        return count ? POLLIN : 0;
    }
    default: return 0;
    }
}

static u32 file_sequence(struct file *f) {
    return f->sequence + (f->in ? f->in->sequence : 0) + (f->out ? f->out->sequence : 0);
}

/* Collects ready items. With events null it only counts them. */
static u32 epoll_scan(struct file *f, u32 *events, int limit, u64 *deadline, int *count) {
    for (struct epoll_item *i = f->items; i && *count < limit; i = i->next) {
        if (i->fired && i->events & (1u << 30)) continue;
        int ready = file_ready(i->file, deadline) & (i->events | POLLERR | POLLHUP);
        u32 sequence = file_sequence(i->file);
        if (!ready || (i->events >> 31 && i->fired && i->seen == sequence)) continue;
        if (events) {
            i->fired = 1;
            i->seen = sequence;
            events[3 * *count] = ready;
            memcpy(&events[3 * *count + 1], &i->data, 8);
        }
        ++*count;
    }
    return 0;
}

static int epoll_wait(struct file *f, u32 *events, int limit, s32 timeout) {
    u64 end = timeout < 0 ? NEVER : now() + (u64)timeout * 1000000;
    for (;;) {
        u64 deadline = end;
        int count = 0;
        epoll_scan(f, events, limit, &deadline, &count);
        if (count || !timeout || now() >= end) return count;
        poll_sleep(deadline);
    }
}

static int epoll_control(struct file *f, int op, int fd, u32 *event) {
    struct file *target = file_get(fd);
    if (!target || f->type != F_EPOLL) return -EBADF;
    struct epoll_item *i = f->items;
    while (i && (i->file != target || i->fd != fd)) i = i->next;
    if (op == 1 && i) return -EEXIST;
    if (op != 1 && !i) return -ENOENT;
    if (op == 2) { epoll_forget(f, target, fd); return 0; }
    if (op == 1) {
        i = kmalloc(sizeof *i);
        i->fd = fd;
        i->file = target;
        i->next = f->items;
        f->items = i;
    }
    i->events = event[0];
    memcpy(&i->data, event + 1, 8);
    i->fired = 0;
    notify(f);
    return 0;
}

static int do_poll(struct { int fd; short events, returned; } *list, u32 count, u64 end) {
    for (;;) {
        u64 deadline = end;
        int ready = 0;
        for (u32 i = 0; i < count; i++) {
            list[i].returned = 0;
            if (list[i].fd < 0) continue;
            struct file *f = file_get(list[i].fd);
            int mask = !f ? POLLNVAL
                          : file_ready(f, &deadline) & (list[i].events | POLLERR | POLLHUP);
            list[i].returned = mask;
            if (mask) ready++;
        }
        if (ready || now() >= end) return ready;
        poll_sleep(deadline);
    }
}

static int do_select(u32 count, u32 *read, u32 *write, u32 *except, u64 end) {
    u32 in[32] = {0}, out[32] = {0}, words = (count + 31) / 32;
    if (count > 1024) return -EINVAL;
    if (read) memcpy(in, read, words * 4);
    if (write) memcpy(out, write, words * 4);
    for (;;) {
        u64 deadline = end;
        int ready = 0;
        if (read) memset(read, 0, words * 4);
        if (write) memset(write, 0, words * 4);
        if (except) memset(except, 0, words * 4);
        for (u32 i = 0; i < count; i++) {
            u32 bit = 1u << (i & 31);
            if (!((in[i / 32] | out[i / 32]) & bit)) continue;
            struct file *f = file_get(i);
            if (!f) return -EBADF;
            int mask = file_ready(f, &deadline);
            if (in[i / 32] & bit && mask & (POLLIN | POLLHUP | POLLERR)) { read[i / 32] |= bit; ready++; }
            if (out[i / 32] & bit && mask & (POLLOUT | POLLERR)) { write[i / 32] |= bit; ready++; }
        }
        if (ready || now() >= end) return ready;
        poll_sleep(deadline);
    }
}

static int read_once(struct file *f, const u32 *iov, int count) {
    u64 value;
    switch (f->type) {
    case F_NODE: {
        int total = 0;
        for (int i = 0; i < count; i++) {
            int n = fs_read(f->node, (u32)f->position, (void *)iov[2 * i], iov[2 * i + 1]);
            if (n < 0) return total ? total : n;
            f->position += n;
            total += n;
            if ((u32)n < iov[2 * i + 1]) break;
        }
        return total;
    }
    case F_PIPE_R: case F_UNIX:
        if (!f->in) return -ENOTCONN;
        return channel_read(f->in, iov, count, 0, 0, f->type == F_UNIX && f->socket_type != 1, 0, 0);
    case F_INET: return net_receive(f, iov, count, 0);
    case F_EVENT:
        if (!f->counter) return -EAGAIN;
        value = f->socket_type ? 1 : f->counter;
        f->counter -= value;
        memcpy((void *)iov[0], &value, 8);
        notify(f);
        return 8;
    case F_TIMER:
        if (f->deadline == NEVER || now() < f->deadline) return -EAGAIN;
        value = 1;
        if (f->interval) {
            u64 late = now() - f->deadline;
            while (late >= f->interval && value < 1000) { late -= f->interval; value++; }
            f->deadline = now() + f->interval - late;
        } else {
            f->deadline = NEVER;
        }
        memcpy((void *)iov[0], &value, 8);
        return 8;
    case F_DUMMY: return -EAGAIN;
    default: return -EINVAL;
    }
}

static int write_once(struct file *f, const u32 *iov, int count) {
    u64 value;
    switch (f->type) {
    case F_NODE: {
        int total = 0;
        if (f->flags & O_APPEND) f->position = f->node->size;
        for (int i = 0; i < count; i++) {
            int n = f->node->device == DEV_SOUND
                  ? sound_write(f, (void *)iov[2 * i], iov[2 * i + 1])
                  : fs_write(f->node, (u32)f->position, (void *)iov[2 * i], iov[2 * i + 1]);
            if (n < 0) return total ? total : n;
            f->position += n;
            total += n;
            if ((u32)n < iov[2 * i + 1]) break;
        }
        return total;
    }
    case F_PIPE_W: case F_UNIX:
        if (!f->out) return -ENOTCONN;
        return channel_write(f->out, iov, count, 0, 0, f->type == F_UNIX && f->socket_type != 1);
    case F_INET: return net_send(f, iov, count);
    case F_EVENT:
        memcpy(&value, (void *)iov[0], 8);
        f->counter += value;
        notify(f);
        return 8;
    case F_DUMMY: {
        char text[257];
        u32 total = iov_total(iov, count), n = iov_copy(iov, count, 0, (u8 *)text, 256, 0);
        text[n] = 0;
        debug("%s", text);
        return total;
    }
    default: return -EINVAL;
    }
}

int file_readv(struct file *f, const u32 *iov, int count) {
    for (;;) {
        int n = read_once(f, iov, count);
        if (n != -EAGAIN || f->flags & O_NONBLOCK) return n;
        poll_sleep(f->type == F_TIMER ? f->deadline : NEVER);
    }
}

int file_writev(struct file *f, const u32 *iov, int count) {
    u32 total = iov_total(iov, count), done = 0;
    u32 local[2 * 16];
    if (count > 16) {
        int sum = 0;
        for (int i = 0; i < count; i += 16) {
            int n = file_writev(f, iov + 2 * i, MIN(16, count - i));
            if (n < 0) return sum ? sum : n;
            sum += n;
            if ((u32)n < iov_total(iov + 2 * i, MIN(16, count - i))) break;
        }
        return sum;
    }
    memcpy(local, iov, count * 8);
    for (;;) {
        int n = write_once(f, local, count);
        if (n < 0 && n != -EAGAIN) return done ? (int)done : n;
        if (n > 0) done += n;
        if (done >= total || (f->flags & O_NONBLOCK)) return done || !total ? (int)done : n;
        for (int i = 0; i < count && n > 0; i++) {
            u32 part = MIN((u32)n, local[2 * i + 1]);
            local[2 * i] += part;
            local[2 * i + 1] -= part;
            n -= part;
        }
        if (n == -EAGAIN) poll_sleep(NEVER);
    }
}

static int make_pipe(int *fds, int flags) {
    struct channel *c = channel_new();
    struct file *r = file_new(F_PIPE_R, flags & O_NONBLOCK);
    struct file *w = file_new(F_PIPE_W, (flags & O_NONBLOCK) | O_WRONLY);
    r->in = c;
    w->out = c;
    fds[0] = fd_install(r, 0, flags & O_CLOEXEC);
    fds[1] = fd_install(w, 0, flags & O_CLOEXEC);
    return 0;
}

static int make_pair(int type, int *fds) {
    struct file *a = file_new(F_UNIX, O_RDWR | (type & O_NONBLOCK));
    struct file *b = file_new(F_UNIX, O_RDWR | (type & O_NONBLOCK));
    a->socket_type = b->socket_type = type & 15;
    a->in = b->out = channel_new();
    a->out = b->in = channel_new();
    fds[0] = fd_install(a, 0, type & O_CLOEXEC);
    fds[1] = fd_install(b, 0, type & O_CLOEXEC);
    return 0;
}

static int do_socket(int domain, int type) {
    struct file *f;
    if (domain == 2) return net_socket(type & 15, type);
    if (domain != 1) return -EAFNOSUPPORT;
    f = file_new(F_UNIX, O_RDWR | (type & O_NONBLOCK));
    f->socket_type = type & 15;
    return fd_install(f, 0, type & O_CLOEXEC);
}

static int do_connect(struct file *f, const u8 *address, u32 length) {
    if (f->type == F_INET) return net_connect(f, address, length);
    if (f->type != F_UNIX) return -ENOTSOCK;
    const char *path = (const char *)address + 2;
    u32 n = length > 2 && *path ? strlen(path) : 0;
    return -ECONNREFUSED;
}

static int do_sendmsg(struct file *f, struct msghdr *m, int flags) {
    struct file *files[28];
    int file_count = 0;
    if (f->type == F_INET) {
        if (m->name && f->inet->type == 2) {
            int error = net_connect(f, m->name, m->name_length);
            if (error) return error;
        }
        for (;;) {
            int n = net_send(f, m->iov, m->iov_count);
            if (n != -EAGAIN || (f->flags & O_NONBLOCK) || flags & 0x40) return n;
            poll_sleep(NEVER);
        }
    }
    if (f->type != F_UNIX) return -ENOTSOCK;
    if (!f->out) return -ENOTCONN;
    u32 *c = m->control, *end = (u32 *)((u8 *)c + m->control_length);
    while (c && c + 3 <= end && c[0] >= 12) {
        if (c[1] == 1 && c[2] == 1)
            for (u32 i = 0; i < (c[0] - 12) / 4 && file_count < 28; i++) {
                files[file_count] = file_get(c[3 + i]);
                if (!files[file_count++]) return -EBADF;
            }
        c = (u32 *)((u8 *)c + ((c[0] + 3) & ~3));
    }
    for (;;) {
        int n = channel_write(f->out, m->iov, m->iov_count, files, file_count, f->socket_type != 1);
        if (n != -EAGAIN || (f->flags & O_NONBLOCK) || flags & 0x40) return n;
        poll_sleep(NEVER);
    }
}

static int do_recvmsg(struct file *f, struct msghdr *m, int flags) {
    struct file *files[28];
    int file_count = 0, n, truncated = 0;
    if (f->type != F_INET && f->type != F_UNIX) return -ENOTSOCK;
    if (f->type == F_UNIX && !f->in) return -ENOTCONN;
    for (;;) {
        if (f->type == F_INET) n = net_receive(f, m->iov, m->iov_count, flags & 2);
        else n = channel_read(f->in, m->iov, m->iov_count, files, &file_count,
                              f->socket_type != 1, flags & 2, &truncated);
        if (n != -EAGAIN || (f->flags & O_NONBLOCK) || flags & 0x40) break;
        poll_sleep(NEVER);
    }
    if (n < 0) return n;
    if (m->name && f->type == F_INET) {
        memcpy(m->name, f->inet->peer, MIN(m->name_length, 16u));
        m->name_length = 16;
    } else {
        m->name_length = 0;
    }
    u32 room = m->control ? m->control_length : 0;
    m->control_length = 0;
    m->flags = truncated ? 0x20 : 0;
    if (file_count) {
        int fit = room >= 12 ? (int)MIN((room - 12) / 4, (u32)file_count) : 0;
        for (int i = 0; i < file_count; i++) {
            if (i < fit) m->control[3 + i] = fd_install(files[i], 0, flags & 0x40000000);
            file_unref(files[i]);
        }
        if (fit) {
            m->control[0] = 12 + 4 * fit;
            m->control[1] = m->control[2] = 1;
            m->control_length = m->control[0];
        }
        if (fit < file_count) m->flags |= 8;
    }
    return n;
}

static int do_getsockopt(struct file *f, int level, int option, u32 *value, u32 *length) {
    u32 result = 0;
    if (level == 1 && option == 17) {
        u32 credentials[3] = {1000, 0, 0};
        *length = MIN(*length, 12u);
        memcpy(value, credentials, *length);
        return 0;
    }
    if (level == 1 && option == 4 && f->inet) { result = f->inet->error; f->inet->error = 0; }
    if (level == 1 && option == 3) result = f->inet ? f->inet->type : f->socket_type;
    if (level == 1 && (option == 7 || option == 8)) result = 262144;
    *length = MIN(*length, 4u);
    memcpy(value, &result, *length);
    return 0;
}

static int do_name(struct file *f, u8 *address, u32 *length, int peer) {
    u8 name[16] = {1, 0};
    u32 size = 2;
    if (f->inet) {
        if (peer && f->inet->state != 2) return -ENOTCONN;
        memcpy(name, peer ? f->inet->peer : f->inet->local, 16);
        size = 16;
    } else if (peer && !f->out) {
        return -ENOTCONN;
    }
    memcpy(address, name, MIN(*length, size));
    *length = size;
    return 0;
}

static int do_fcntl(int fd, int command, u32 argument) {
    struct file *f = file_get(fd);
    if (!f) return -EBADF;
    switch (command) {
    case 0: return fd_install(f, argument, 0);
    case 1030: return fd_install(f, argument, 1);
    case 1: return fd_cloexec[fd];
    case 2: fd_cloexec[fd] = argument & 1; return 0;
    case 3: return f->flags | 0100000;
    case 4:
        f->flags = (f->flags & ~(O_NONBLOCK | O_APPEND)) | (argument & (O_NONBLOCK | O_APPEND));
        return 0;
    case 5: case 12: case 36: *(u16 *)argument = 2; return 0;
    case 6: case 7: case 13: case 14: case 37: case 38: case 8: case 1033: return 0;
    case 1034: return f->node ? 0 : -EINVAL;
    }
    return -EINVAL;
}

static int do_ioctl(struct file *f, u32 command, u32 *argument) {
    if (command == 0x5421) {
        f->flags = *argument ? f->flags | O_NONBLOCK : f->flags & ~O_NONBLOCK;
        return 0;
    }
    if (command == 0x5451) return 0;
    if (f->node && f->node->device == DEV_SOUND) return sound_control(f, command, argument);
    if (command == 0x541b) {
        *argument = f->type == F_INET ? f->inet->in.count : f->in ? f->in->bytes
                  : f->node ? f->node->size - (u32)f->position : 0;
        return 0;
    }
    return -ENOTTY;
}

static int do_close(int fd) {
    struct file *f = file_get(fd);
    if (!f) return -EBADF;
    fd_table[fd] = 0;
    file_unref(f);
    return 0;
}

static int do_dup(int from, int to, int cloexec) {
    struct file *f = file_get(from);
    if (!f || (u32)to >= MAX_FDS) return -EBADF;
    if (from == to) return to;
    file_ref(f);
    if (fd_table[to]) do_close(to);
    fd_table[to] = f;
    fd_cloexec[to] = !!cloexec;
    return to;
}

/* Maps a file. Shared writable maps return the memory of the file itself. */
static int map_file(struct file *f, u32 hint, u32 size, u32 flags, u32 offset) {
    struct node *n = f->node;
    if (!n) return -ENODEV;
    size = PAGE_UP(size);
    if ((flags & 3) == 1 && !(flags & 16) && (n->data || (f->flags & 3))) {
        int error = fs_make_writable(n, n->data ? offset + size : MAX(offset + size, 1u << 20));
        if (error) return error;
        n->maps++;
        node_ref(n);
        return (int)(n->data + offset);
    }
    u32 address = memory_map(hint, size, flags & 16);
    if (!address) return -ENOMEM;
    if (n->device) return address;
    if (LAZY_MAPS && !n->data && !n->disk && size > LAZY_SIZE) {
        memory_attach(address, size, n->offset + offset, n->offset + n->size);
        return address;
    }
    int got = fs_read(n, offset, (void *)address, size);
    if (got < 0) { memory_unmap(address, size); return got; }
    return address;
}

static u64 poll_end(const s32 *time, int wide) {
    if (!time) return NEVER;
    u64 length = wide ? *(u64 *)time * NS + time[2] : (u32)time[0] * NS + time[1];
    return now() + length;
}

static u64 timer_value(const u32 *spec, int wide, int at) {
    if (wide) return *(u64 *)(spec + at * 4) * NS + spec[at * 4 + 2];
    return spec[at * 2] * NS + spec[at * 2 + 1];
}

static int timer_set(struct file *f, int flags, const u32 *spec, int wide) {
    if (!f || f->type != F_TIMER) return -EBADF;
    u64 value = timer_value(spec, wide, 1);
    f->interval = timer_value(spec, wide, 0);
    if (!value) f->deadline = NEVER;
    else if (!(flags & 1)) f->deadline = now() + value;
    else if (f->socket_type == 0) f->deadline = value > wall_clock() ? now() + value - wall_clock() : now();
    else f->deadline = value;
    notify(f);
    return 0;
}

static int file_syscall(struct regs *r, struct file *f, int *handled) {
    u32 b = r->ecx, c = r->edx, d = r->esi, e = r->edi;
    u32 pair[2] = {b, c};
    switch (r->eax) {
    case 3: return file_readv(f, pair, 1);
    case 4: return file_writev(f, pair, 1);
    case 145: return file_readv(f, (u32 *)b, c);
    case 146: return file_writev(f, (u32 *)b, c);
    case 180: return f->node ? fs_read(f->node, d, (void *)b, c) : -ESPIPE;
    case 181: return f->node ? fs_write(f->node, d, (void *)b, c) : -ESPIPE;
    case 333: case 334: case 378: case 379: {
        if (d == ~0u && r->eax >= 378)
            return r->eax == 378 ? file_readv(f, (u32 *)b, c) : file_writev(f, (u32 *)b, c);
        if (!f->node) return -ESPIPE;
        int total = 0, writing = r->eax == 334 || r->eax == 379;
        for (u32 i = 0; i < c; i++) {
            u32 *v = (u32 *)b + 2 * i;
            int n = writing ? fs_write(f->node, d, (void *)v[0], v[1])
                            : fs_read(f->node, d, (void *)v[0], v[1]);
            if (n < 0) return total ? total : n;
            total += n;
            d += n;
            if ((u32)n < v[1]) break;
        }
        return total;
    }
    case 19: case 140: {
        if (!f->node) return -ESPIPE;
        s64 offset = r->eax == 19 ? (s32)b : (s64)((u64)b << 32 | c);
        u32 whence = r->eax == 19 ? c : e;
        if (whence == 1) offset += f->position;
        if (whence == 2) offset += f->node->size;
        if (offset < 0 || whence > 2) return -EINVAL;
        f->position = offset;
        if (r->eax == 140) *(u64 *)d = offset;
        return r->eax == 19 ? (int)offset : 0;
    }
    case 54: return do_ioctl(f, b, (u32 *)c);
    case 118: case 148: case 143: return 0;
    case 255: return epoll_control(f, b, c, (u32 *)d);
    case 256: case 319:
        return f->type == F_EPOLL ? epoll_wait(f, (u32 *)b, c, d) : -EINVAL;
    case 325: return timer_set(f, b, (u32 *)c, 0);
    case 411: return timer_set(f, b, (u32 *)c, 1);
    case 361:
        if (f->inet) memcpy(f->inet->local, (void *)b, 16);
        return 0;
    case 362: return do_connect(f, (u8 *)b, c);
    case 363: f->listening = 1; return 0;
    case 364:
        if (f->flags & O_NONBLOCK) return -EAGAIN;
        for (;;) poll_sleep(NEVER);
    case 365: return do_getsockopt(f, b, c, (u32 *)d, (u32 *)e);
    case 366: return 0;
    case 367: return do_name(f, (u8 *)b, (u32 *)c, 0);
    case 368: return do_name(f, (u8 *)b, (u32 *)c, 1);
    case 369: {
        struct msghdr m = {(void *)e, r->ebp, pair, 1, 0, 0, 0};
        return do_sendmsg(f, &m, d);
    }
    case 370: return do_sendmsg(f, (struct msghdr *)b, c);
    case 371: {
        struct msghdr m = {(void *)e, e ? *(u32 *)r->ebp : 0, pair, 1, 0, 0, 0};
        int n = do_recvmsg(f, &m, d);
        if (e && n >= 0) *(u32 *)r->ebp = m.name_length;
        return n;
    }
    case 372: return do_recvmsg(f, (struct msghdr *)b, c);
    case 337: case 417: case 345: {
        u32 i = 0;
        for (; i < c; i++) {
            u32 *item = (u32 *)b + 8 * i;
            int n = r->eax == 345 ? do_sendmsg(f, (struct msghdr *)item, d)
                                  : do_recvmsg(f, (struct msghdr *)item, i ? d | 0x40 : d);
            if (n < 0) return i ? (int)i : n;
            item[7] = n;
        }
        return i;
    }
    case 373:
        if (f->type == F_UNIX && f->out && b) {
            f->out->writers--;
            channel_release(f->out);
            f->out = 0;
            notify(f);
        }
        return 0;
    }
    *handled = 0;
    return 0;
}

/* Handles the system calls that work on descriptors. */
int io_syscall(struct regs *r, int *handled) {
    u32 a = r->ebx, b = r->ecx, c = r->edx, d = r->esi;
    struct file *f;
    *handled = 1;
    switch (r->eax) {
    case 6: return do_close(a);
    case 41: f = file_get(a); return f ? fd_install(f, 0, 0) : -EBADF;
    case 63: return do_dup(a, b, 0);
    case 330: return do_dup(a, b, c);
    case 55: case 221: return do_fcntl(a, b, c);
    case 42: return make_pipe((int *)a, 0);
    case 331: return make_pipe((int *)a, b);
    case 168: return do_poll((void *)a, b, (s32)c < 0 ? NEVER : now() + (u64)c * 1000000);
    case 309: return do_poll((void *)a, b, poll_end((s32 *)c, 0));
    case 414: return do_poll((void *)a, b, poll_end((s32 *)c, 1));
    case 142: {
        u32 *t = (u32 *)r->edi;
        return do_select(a, (u32 *)b, (u32 *)c, (u32 *)d, t ? now() + t[0] * NS + t[1] * 1000ull : NEVER);
    }
    case 308: return do_select(a, (u32 *)b, (u32 *)c, (u32 *)d, poll_end((s32 *)r->edi, 0));
    case 413: return do_select(a, (u32 *)b, (u32 *)c, (u32 *)d, poll_end((s32 *)r->edi, 1));
    case 254: case 329:
        f = file_new(F_EPOLL, O_RDWR);
        for (int i = 0; i < MAX_EPOLLS; i++) if (!epolls[i]) { epolls[i] = f; break; }
        return fd_install(f, 0, r->eax == 329 && a & O_CLOEXEC);
    case 323: case 328:
        f = file_new(F_EVENT, O_RDWR | (r->eax == 328 ? b & O_NONBLOCK : 0));
        f->counter = a;
        f->socket_type = r->eax == 328 && b & 1;
        return fd_install(f, 0, r->eax == 328 && b & O_CLOEXEC);
    case 322:
        f = file_new(F_TIMER, O_RDWR | (b & O_NONBLOCK));
        f->socket_type = a;
        return fd_install(f, 0, b & O_CLOEXEC);
    case 327: case 332: return fd_install(file_new(F_DUMMY, O_NONBLOCK), 0, 1);
    case 292: return 1;
    case 293: return 0;
    case 359: return do_socket(a, b);
    case 360: return make_pair(b, (int *)d);
    case 239: case 377: return -EINVAL;
    case 436: return 0;
    case 192:
        f = file_get(r->edi);
        if (!f) return -EBADF;
        return map_file(f, a, b, d, r->ebp * PAGE);
    }
    f = 0;
    switch (r->eax) {
    case 3: case 4: case 145: case 146: case 180: case 181: case 333: case 334: case 378:
    case 379: case 19: case 140: case 54: case 118: case 148: case 143: case 255: case 256:
    case 319: case 325: case 411: case 361 ... 373: case 337: case 417: case 345:
        f = file_get(a);
        if (!f) return -EBADF;
        file_ref(f);
        int result = file_syscall(r, f, handled);
        file_unref(f);
        return result;
    }
    *handled = 0;
    return 0;
}
