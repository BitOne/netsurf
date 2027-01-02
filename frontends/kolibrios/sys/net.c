#include "system.h"

#define RING (256u << 10)
#define OUTPUT (64u << 10)
#define DATAGRAM 2048u
#define MAX_DATAGRAM 60000u
#define LATER_SERVER 0x3500007fu
#define MAX_WORKERS 24
enum { IDLE, CONNECTING, CONNECTED, FAILED };

static struct file *sockets;
static struct inet *closed_sockets;
static struct thread *network, *sender;
static u8 scratch[65536], send_buffer[65536];
static u32 dns_server;
static int workers, idle_workers;

static int translate(u32 code) {
    switch (code) {
    case 52: case 53: return ECONNRESET;
    case 60: return ETIMEDOUT;
    case 61: return ECONNREFUSED;
    case 21: return ENETUNREACH;
    case 9: return ENOTCONN;
    default: return EIO;
    }
}

int net_socket(int type, int flags) {
    if (type != 1 && type != 2) return -EOPNOTSUPP;
    struct file *f = file_new(F_INET, O_RDWR | (flags & O_NONBLOCK));
    struct inet *s = f->inet = kmalloc(sizeof *s);
    s->socket = -1;
    s->type = type;
    s->local[0] = s->peer[0] = 2;
    s->in.data = (u8 *)memory_map(0, RING + OUTPUT, 0);
    s->in.size = RING;
    s->out.data = s->in.data + RING;
    s->out.size = OUTPUT;
    s->file = f;
    s->next = sockets;
    sockets = f;
    if (network) thread_wake(network);
    return fd_install(f, 0, flags & O_CLOEXEC);
}

static void wake_sender(void) { if (sender) thread_wake(sender); }

static void ring_put(struct ring *r, const u8 *data, u32 size) {
    u32 tail = (r->head + r->count) % r->size, first = MIN(size, r->size - tail);
    memcpy(r->data + tail, data, first);
    memcpy(r->data, data + first, size - first);
    r->count += size;
}

static void ring_get(const struct ring *r, u32 skip, u8 *data, u32 size) {
    u32 from = (r->head + skip) % r->size, first = MIN(size, r->size - from);
    memcpy(data, r->data + from, first);
    memcpy(data + first, r->data, size - first);
}

static void ring_drop(struct ring *r, u32 size) {
    r->head = (r->head + size) % r->size;
    r->count -= size;
}

/* Frees a closed socket. Closing a connection sends a packet, and the kernel
   can then wait seconds for a router that does not answer. So the sender
   thread does that, after the data that is still in the queue. */
static void release(struct inet *s) {
    if (s->sending || (s->type == 1 && s->socket != -1)) {
        s->drop_time = now() + 10 * NS;
        s->next_closed = closed_sockets;
        closed_sockets = s;
        wake_sender();
        return;
    }
    if (s->socket != -1) kos(75, 1, s->socket, 0, 0, 0);
    memory_unmap((u32)s->in.data, RING + OUTPUT);
    kfree(s);
}

void net_close(struct file *f) {
    for (struct file **p = &sockets; *p; p = &(*p)->inet->next)
        if (*p == f) { *p = f->inet->next; break; }
    f->inet->closed = 1;
    if (!f->inet->busy) release(f->inet);
}

/* Reads an IPv4 setting: 2 is the address, 4 the DNS server. The machine can
   have several network cards. The first one with a link and a value counts. */
u32 net_setting(u32 item) {
    u32 other = 0;
    for (u32 card = 0; card < 16; card++) {
        u32 value = kos(76, 0x10000 | card << 8 | item, 0, 0, 0, 0);
        if (!value || value == ~0u || (value & 0xff) == 127) continue;
        u32 link = kos(74, card << 8 | 10, 0, 0, 0, 0);
        if (link && link != ~0u) return value;
        if (!other) other = value;
    }
    return other;
}

/* Returns the name server. Without a network yet it is a local address that
   stands for the server that the system will know later. */
u32 net_name_server(void) {
    u32 server = net_setting(4);
    return server ? server : LATER_SERVER;
}

/* Gives the address to connect to. Returns 0 when it is not known yet. */
static int real_peer(const struct inet *s, u8 *address) {
    u32 server = LATER_SERVER;
    memcpy(address, s->peer, 16);
    if (memcmp(address + 4, &server, 4)) return 1;
    server = net_setting(4);
    memcpy(address + 4, &server, 4);
    return server != 0;
}

static void set_local(struct inet *s) {
    u32 ip = net_setting(2);
    memcpy(s->local + 4, &ip, 4);
    if (!s->local[2] && !s->local[3]) { s->local[2] = 0xc0; s->local[3] = (u8)(s->socket + 1); }
}

static struct inet *next_request(void) {
    for (struct file *f = sockets; f; f = f->inet->next)
        if (f->inet->state == CONNECTING && !f->inet->busy) return f->inet;
    return 0;
}

/* Waits up to ten seconds until the machine has a network address. A program
   that starts with the system can be faster than the network. */
static void wait_for_address(void) {
    for (int i = 0; i < 100 && !net_setting(2); i++) kos(5, 10, 0, 0, 0, 0);
}

/* Counts the connections that no thread works on yet. */
static int open_requests(void) {
    int n = 0;
    for (struct file *f = sockets; f; f = f->inet->next)
        if (f->inet->state == CONNECTING && !f->inet->busy) n++;
    return n;
}

/* Moves data that has arrived into the ring. Returns whether it changed. */
static int pump(struct inet *s) {
    int changed = 0;
    if (s->state != CONNECTED || s->socket == -1 || s->peer_closed || s->error) return 0;
    for (;;) {
        u32 room = RING - s->in.count, error = 7;
        if (room < (s->type == 2 ? DATAGRAM + 2 : 1)) break;
        u32 size = s->type == 2 ? DATAGRAM : MIN(room, (u32)sizeof scratch);
        int n = kos_ebx(75, &error, s->socket, (u32)scratch, size, 0x40);
        if (n > 0) {
            u16 length = n;
            if (s->type == 2) ring_put(&s->in, (u8 *)&length, 2);
            ring_put(&s->in, scratch, n);
            changed = 1;
            continue;
        }
        if (n == 0 && s->type == 1) { s->peer_closed = 1; changed = 1; }
        else if (n < 0 && error != 6) { s->error = translate(error); changed = 1; }
        break;
    }
    return changed;
}

/* Moves the data of the sockets that a thread opened, or of all of them. */
static void pump_all(struct thread *owner) {
    int changed = 0;
    for (struct file *f = sockets; f; f = f->inet->next)
        if ((!owner || f->inet->owner == owner) && pump(f->inet)) { f->sequence++; changed = 1; }
    if (changed) notify(0);
}

static int owns_sockets(struct thread *t) {
    for (struct file *f = sockets; f; f = f->inet->next)
        if (f->inet->owner == t) return 1;
    return 0;
}

/* Connects without blocking. The call that blocks reads freed memory in the
   kernel when the server refuses, which ends the program. The state comes from
   calling connect again: 10 means still busy, 56 means connected, and the
   socket no longer exists after a refusal. */
static int connect_socket(int socket, int type, const u8 *peer, u32 *error) {
    u64 end = now() + 10 * NS;
    *error = 4;
    int result = kos_ebx(75, error, socket, (u32)peer, 16, 0);
    if (type != 1 || result != -1 || *error != 2) return result;
    while (now() < end) {
        kos(23, 2, 0, 0, 0, 0);
        *error = 4;
        kos_ebx(75, error, socket, (u32)peer, 16, 0);
        if (*error == 56) return 0;
        if (*error == 10) continue;
        *error = 61;
        return -1;
    }
    *error = 60;
    return -1;
}

/* Opens and connects sockets. The kernel closes a socket when the thread
   that opened it ends, so these threads never end. It also sends the network
   event to that thread, which then moves the data without delay. */
static void connect_worker(void *arg) {
    kos(40, 0x80, 0, 0, 0, 0);
    lock(&big_lock);
    for (;;) {
        struct inet *s = next_request();
        if (!s && owns_sockets(current())) {
            unlock(&big_lock);
            kos(23, 10, 0, 0, 0, 0);
            lock(&big_lock);
            pump_all(current());
            continue;
        }
        if (!s) {
            idle_workers++;
            poll_sleep(NEVER);
            idle_workers--;
            continue;
        }
        s->busy = 1;
        int old = s->socket;
        s->socket = -1;
        unlock(&big_lock);
        wait_for_address();
        u32 error = 0;
        u8 peer[16];
        real_peer(s, peer);
        if (old != -1) kos(75, 1, old, 0, 0, 0);
        int result = -1, socket = kos_ebx(75, &error, 2, s->type == 1 ? 1 | 1u << 31 : s->type, 0, 0);
        if (socket != -1) {
            result = connect_socket(socket, s->type, peer, &error);
        }
        lock(&big_lock);
        s->busy = 0;
        s->socket = socket;
        s->owner = current();
        s->state = result == -1 ? FAILED : CONNECTED;
        s->error = result == -1 ? translate(error) : 0;
        set_local(s);
        if (s->closed) release(s);
        notify(0);
    }
}

/* Opens a datagram socket. This never waits: the browser looks up names with
   these sockets on the thread that also handles the keyboard and the mouse.
   Without a name server yet, the sender thread opens the socket later. */
static int connect_datagram(struct inet *s) {
    u32 error = 0;
    u8 peer[16];
    int known = real_peer(s, peer) && net_setting(2), later = memcmp(peer, s->peer, 16);
    if (!known && !later) return -ENETUNREACH;
    if (s->socket != -1 && !s->sending) kos(75, 1, s->socket, 0, 0, 0);
    s->socket = -1;
    s->connections++;
    s->out.count = 0;
    s->send_full = s->error = 0;
    if (known) {
        s->state = FAILED;
        s->socket = kos_ebx(75, &error, 2, 2, 0, 0);
        if (s->socket == -1 || connect_socket(s->socket, 2, peer, &error) == -1) return -translate(error);
    }
    s->state = CONNECTED;
    set_local(s);
    return 0;
}

int net_connect(struct file *f, const u8 *address, u32 length) {
    struct inet *s = f->inet;
    if (address[0] == 0) { s->state = IDLE; return 0; }
    if (address[0] != 2 || length < 16) return -EAFNOSUPPORT;
    if (s->type == 2 && s->state == CONNECTED && !memcmp(s->peer, address, 8)) return 0;
    if (s->type == 1 && s->state == CONNECTED) return -EISCONN;
    if (s->state == CONNECTING) return -EALREADY;
    u32 later = LATER_SERVER;
    if (address[4] == 127 && memcmp(address + 4, &later, 4)) return -ECONNREFUSED;
    memcpy(s->peer, address, 16);
    if (s->type == 2) return connect_datagram(s);
    s->state = CONNECTING;
    if (idle_workers) notify(0);
    if (open_requests() > idle_workers && workers < MAX_WORKERS) { workers++; thread_spawn(connect_worker, 0, "connect"); }
    if (f->flags & O_NONBLOCK) return -EINPROGRESS;
    while (s->state == CONNECTING) poll_sleep(NEVER);
    int error = s->error;
    s->error = 0;
    return -error;
}

/* Puts data in the queue of the sender thread. */
int net_send(struct file *f, const u32 *iov, int count) {
    struct inet *s = f->inet;
    if (s->state == CONNECTING) return -EAGAIN;
    if (s->state != CONNECTED) return -ENOTCONN;
    if (s->error) return -EPIPE;
    u32 total = 0, done = 0, room = s->out.size - s->out.count;
    for (int i = 0; i < count; i++) total += iov[2 * i + 1];
    if (s->type == 2) {
        u16 length = total;
        if (total > MAX_DATAGRAM) return -EMSGSIZE;
        if (room < total + 2) { s->send_full = 1; return -EAGAIN; }
        ring_put(&s->out, (u8 *)&length, 2);
    }
    for (int i = 0; i < count; i++) {
        u32 part = MIN(iov[2 * i + 1], s->out.size - s->out.count);
        ring_put(&s->out, (u8 *)iov[2 * i], part);
        done += part;
    }
    if (done < total) s->send_full = 1;
    if (done || s->type == 2) wake_sender();
    return done || !total ? (int)done : -EAGAIN;
}

/* Sends the next part of the queue of a socket. The kernel can wait seconds
   for a router that does not answer, so the lock is free during the call. */
static void send_part(struct inet *s) {
    u32 connections = s->connections, error = 0, size = MIN(s->out.count, 32768u), skip = 0;
    int socket = s->socket, opened = 0, sent = -1;
    u8 peer[16];
    if (s->type == 2) {
        u16 length;
        ring_get(&s->out, 0, (u8 *)&length, 2);
        size = length;
        skip = 2;
    }
    if (socket == -1 && (!real_peer(s, peer) || !net_setting(2))) { s->send_time = now() + NS / 20; return; }
    ring_get(&s->out, skip, send_buffer, size);
    s->sending = 1;
    unlock(&big_lock);
    if (socket == -1) {
        opened = 1;
        socket = kos_ebx(75, &error, 2, 2, 0, 0);
        if (socket != -1) connect_socket(socket, 2, peer, &error);
    }
    if (socket != -1) sent = kos(75, 6, socket, (u32)send_buffer, size, 0);
    lock(&big_lock);
    s->sending = 0;
    if (s->connections != connections) {
        if (socket != -1) kos(75, 1, socket, 0, 0, 0);
        return;
    }
    if (opened) { s->socket = socket; set_local(s); }
    if (s->type == 2) {
        ring_drop(&s->out, size + 2);
        if (sent < 0) s->error = EHOSTUNREACH;
    } else if (sent > 0) {
        ring_drop(&s->out, sent);
    } else {
        s->send_time = now() + NS / 100;
    }
    if (s->closed) return;
    if (s->error) notify(s->file);
    else if (s->send_full && s->out.count <= s->out.size / 2) { s->send_full = 0; notify(s->file); }
}

static int can_send(const struct inet *s) {
    return s->state == CONNECTED && !s->error && s->out.count;
}

/* Finds a closed socket that has nothing more to send, and takes it from the list. */
static struct inet *next_finished(void) {
    for (struct inet **p = &closed_sockets; *p; p = &(*p)->next_closed) {
        struct inet *s = *p;
        if (s->type == 1 && can_send(s) && !s->peer_closed && now() < s->drop_time) continue;
        *p = s->next_closed;
        return s;
    }
    return 0;
}

/* Finds a socket with data to send, or the time to look again. */
static struct inet *next_output(u64 *deadline) {
    u64 time = now();
    struct inet *s = 0;
    *deadline = NEVER;
    for (struct file *f = sockets; f && !s; f = f->inet->next)
        if (can_send(f->inet)) {
            if (f->inet->send_time <= time) s = f->inet;
            else *deadline = MIN(*deadline, f->inet->send_time);
        }
    for (struct inet *c = closed_sockets; c && !s; c = c->next_closed)
        if (can_send(c)) {
            if (c->send_time <= time) s = c;
            else *deadline = MIN(*deadline, c->send_time);
        }
    return s;
}

/* Sends the data of all sockets and closes connections. Only this thread and
   the ones that connect wait for the network. */
static void send_thread(void *arg) {
    lock(&big_lock);
    sender = current();
    for (;;) {
        u64 deadline;
        current()->wake = 0;
        struct inet *s = next_finished();
        if (s) {
            int socket = s->socket;
            memory_unmap((u32)s->in.data, RING + OUTPUT);
            kfree(s);
            unlock(&big_lock);
            if (socket != -1) kos(75, 1, socket, 0, 0, 0);
            lock(&big_lock);
            continue;
        }
        s = next_output(&deadline);
        if (s) { send_part(s); continue; }
        unlock(&big_lock);
        thread_block(deadline);
        lock(&big_lock);
    }
}

int net_receive(struct file *f, const u32 *iov, int count, int peek) {
    struct inet *s = f->inet;
    u32 available = s->in.count, prefix = 0, done = 0;
    if (s->type == 2 && s->in.count) {
        u16 length;
        ring_get(&s->in, 0, (u8 *)&length, 2);
        available = length;
        prefix = 2;
    }
    if (!s->in.count) {
        if (s->error) { int e = s->error; s->error = 0; return -e; }
        if (s->state != CONNECTED && s->type == 1) return s->state == CONNECTING ? -EAGAIN : -ENOTCONN;
        return s->peer_closed ? 0 : -EAGAIN;
    }
    for (int i = 0; i < count && done < available; i++) {
        u32 part = MIN(iov[2 * i + 1], available - done);
        ring_get(&s->in, prefix + done, (u8 *)iov[2 * i], part);
        done += part;
    }
    if (!peek) ring_drop(&s->in, prefix ? prefix + available : done);
    return done;
}

int net_ready(struct file *f) {
    struct inet *s = f->inet;
    int ready = 0;
    if (s->in.count || s->peer_closed || s->error) ready |= POLLIN;
    if (s->state == CONNECTED && !s->send_full) ready |= POLLOUT;
    if (s->state == FAILED || s->error) ready |= POLLERR | POLLHUP | POLLOUT;
    if (s->peer_closed) ready |= POLLRDHUP;
    if (s->state == IDLE && s->type == 2) ready |= POLLOUT;
    return ready;
}

/* Writes the address of the name server to resolv.conf when it is new. */
void net_update_dns(void) {
    u32 server = net_setting(4);
    if (server == dns_server || !server) return;
    dns_server = server;
    u8 *d = (u8 *)&server;
    char text[64];
    int error = 0;
    struct node *n = fs_find("/etc/resolv.conf", 1, &error);
    format(text, sizeof text, "nameserver %u.%u.%u.%u\n", d[0], d[1], d[2], d[3]);
    if (n) { fs_resize(n, 0); fs_write(n, 0, text, strlen(text)); }
    debug(NAME ": %s", text);
}

/* Polls all sockets, because the kernel has no call to wait for several. */
static void net_thread(void *arg) {
    u64 dns_time = 0, save_time = now() + 300 * NS, report_time = now() + 5 * NS;
    network = current();
    for (;;) {
        lock(&big_lock);
        u64 time = now();
        if (time >= dns_time) {
            net_update_dns();
            dns_time = time + (dns_server ? NS : NS / 20);
        }
        if (time >= save_time) { store_save(); save_time = time + 300 * NS; }
        if (time >= report_time) {
            report_time = time + 5 * NS;
            debug(NAME ": free RAM %u MB, mapped %u MB, file pages %u MB\n",
                  kos(18, 16, 0, 0, 0, 0) >> 10, memory_total() >> 20, memory_file_loaded() >> 20);
        }
        pump_all(0);
        u32 ticks = sockets ? 1 : 5;
        unlock(&big_lock);
        thread_rest(ticks);
    }
}

void net_init(void) {
    thread_spawn(net_thread, 0, "network");
    thread_spawn(send_thread, 0, "sender");
}
