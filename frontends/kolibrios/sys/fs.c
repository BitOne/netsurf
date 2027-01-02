#include "system.h"

#define READ_PART 32000u

static u32 changes;

/* Counts the changes to files since the start. */
u32 fs_changes(void) { return changes; }

struct request {
    u32 function, position, high, size;
    void *buffer;
    char zero;
    const char *path;
} __attribute__((packed));

struct entry { u32 mode, size, offset, mtime, parent; u16 name_length, link_length; };
struct archive_header { u32 magic, count, index_size, data_offset; };

static const char *archive_path;
static char disk_folder[1024];
static struct node *root, *cwd;
static u32 next_inode = 1;

int archive_read(u32 position, void *buffer, u32 size) {
    u8 *to = buffer;
    while (size) {
        u32 part = MIN(size, 4u << 20);
        struct request q = {0, position, 0, part, to, 0, archive_path};
        u32 got = (u32)&q;
        u32 status = kos_ebx(70, &got, 0, 0, 0, 0);
        if (status || got != part) {
            debug(NAME ": archive read %x+%x failed: %d\n", position, part, status);
            return -EIO;
        }
        position += part;
        to += part;
        size -= part;
    }
    return 0;
}

static u32 seconds(void) { return (u32)(wall_clock() / NS); }

struct node *fs_new(struct node *parent, const char *name, u32 mode) {
    struct node *n = kmalloc(sizeof *n);
    n->name = kmalloc(strlen(name) + 1);
    strcpy(n->name, name);
    n->mode = mode;
    n->ino = next_inode++;
    n->mtime = seconds();
    n->parent = parent;
    if (parent) {
        n->sibling = parent->child;
        parent->child = n;
    }
    return n;
}

void node_ref(struct node *n) { n->refs++; }

/* Drops one use of the node. Deleted files are freed after the last use. */
void node_unref(struct node *n) {
    if (--n->refs > 0 || !n->unlinked || n->maps > 0) return;
    if (n->data) {
        memory_note((u32)n->data, n->capacity, 0);
        memory_unmap((u32)n->data, n->capacity);
    }
    kfree(n->link);
    kfree(n->name);
    kfree(n);
}

static struct node *lookup(struct node *dir, const char *name, u32 length) {
    for (struct node *n = dir->child; n; n = n->sibling)
        if (!strncmp(n->name, name, length) && !n->name[length]) return n;
    return 0;
}

static struct node *fd_link(const char *text, int *error) {
    int fd = 0;
    for (; *text >= '0' && *text <= '9'; text++) fd = fd * 10 + *text - '0';
    struct file *f = file_get(fd);
    if (f && f->node && !*text) return f->node;
    *error = -ENOENT;
    return 0;
}

/* Walks a path. With parent set, stops before the last part and returns it
   in last, even when that part does not exist. */
static struct node *walk(struct node *start, const char *path, int follow,
                         struct node **parent, const char **last, int depth,
                         int *error) {
    struct node *n = *path == '/' ? root : start;
    if (depth > 20) { *error = -ELOOP; return 0; }
    if (!strncmp(path, "/proc/self/fd/", 14)) return fd_link(path + 14, error);
    if (parent) { *parent = 0; *last = ""; }
    for (;;) {
        while (*path == '/') path++;
        if (!*path) return n;
        u32 length = 0;
        while (path[length] && path[length] != '/') length++;
        if ((n->mode & S_IFMT) != S_IFDIR) { *error = -ENOTDIR; return 0; }
        const char *rest = path + length;
        while (*rest == '/') rest++;
        if (length == 1 && path[0] == '.') { path = rest; continue; }
        if (length == 2 && path[0] == '.' && path[1] == '.') {
            if (n->parent) n = n->parent;
            path = rest;
            continue;
        }
        if (parent && !*rest) { *parent = n; *last = path; }
        struct node *next = lookup(n, path, length);
        if (!next) { *error = -ENOENT; return 0; }
        if ((next->mode & S_IFMT) == S_IFLNK && (*rest || follow)) {
            struct node *p2;
            const char *l2;
            next = walk(n, next->link, 1, parent ? &p2 : 0, parent ? &l2 : 0, depth + 1, error);
            if (!next) {
                if (parent && !*rest) { *parent = p2; *last = l2; }
                return 0;
            }
        }
        n = next;
        path = rest;
    }
}

struct node *fs_find(const char *path, int follow, int *error) {
    return walk(cwd, path, follow, 0, 0, 0, error);
}

static struct node *base_of(int dirfd, int *error) {
    if (dirfd == -100) return cwd;
    struct file *f = file_get(dirfd);
    if (!f || !f->node) { *error = -EBADF; return 0; }
    return f->node;
}

struct node *fs_at(int dirfd, const char *path, int follow, int *error) {
    struct node *base = *path == '/' ? root : base_of(dirfd, error);
    return base ? walk(base, path, follow, 0, 0, 0, error) : 0;
}

/* Finds the directory that holds the last part of the path. The part is
   copied to name. Returns the existing node through found, if any. */
static struct node *fs_parent(int dirfd, const char *path, int follow, char *name,
                              struct node **found, int *error) {
    struct node *base = *path == '/' ? root : base_of(dirfd, error), *parent = 0;
    const char *last = "";
    if (!base) return 0;
    *error = 0;
    *found = walk(base, path, follow, &parent, &last, 0, error);
    if (!parent) { if (!*error) *error = -EEXIST; return 0; }
    u32 i = 0;
    for (; last[i] && last[i] != '/' && i < 255; i++) name[i] = last[i];
    name[i] = 0;
    return parent;
}

void fs_path(struct node *n, char *out, u32 size) {
    char part[1024];
    u32 position = sizeof part - 1;
    part[position] = 0;
    if (!n->parent) part[--position] = '/';
    for (; n->parent; n = n->parent) {
        u32 length = strlen(n->name);
        if (position < length + 1) break;
        position -= length;
        memcpy(part + position, n->name, length);
        part[--position] = '/';
    }
    format(out, size, "%s", part + position);
}

static u32 proc_text(struct node *n, char *out, u32 size) {
    u32 used = 0;
    if (n->device == DEV_STATUS)
        return format(out, size, "Name:\tfirefox\nPid:\t1000\nVmSize:\t%u kB\nVmRSS:\t%u kB\n",
                      memory_total() >> 10, memory_total() >> 10);
    u32 start, end;
    struct node *owner;
    for (int i = 0; memory_describe(i, &start, &end, &owner) && used + 80 < size; i++)
        used += format(out + used, size - used, "%x-%x rw-p 00000000 00:00 0 %s\n", start, end,
                       owner ? owner->name : "");
    return used;
}

static void disk_path(struct node *n, char *out) {
    format(out, 1024, "%s/%s", disk_folder, n->name);
}

/* Calls kernel function 70 for a file of /cache. */
static int disk_call(u32 function, struct node *n, u32 position, const void *buffer, u32 size) {
    char path[1024];
    disk_path(n, path);
    return file_call(function, path, position, buffer, size);
}

/* Reads a part of a file that has no memory of its own. */
static int node_read(struct node *n, u32 offset, void *buffer, u32 size) {
    if (!n->disk) return archive_read(n->offset + offset, buffer, size);
    return disk_call(0, n, offset, buffer, size) == (int)size ? 0 : -EIO;
}

/* Writes a part of a file of /cache. */
static int disk_write(struct node *n, u32 offset, const void *buffer, u32 size) {
    u8 *part = memory_has_file((u32)buffer, size) ? kmalloc(READ_PART) : 0;
    u32 done = 0;
    while (done < size) {
        u32 length = part ? MIN(size - done, READ_PART) : size - done;
        const void *from = (const u8 *)buffer + done;
        if (part) from = memcpy(part, from, length);
        if (disk_call(3, n, offset + done, from, length) != (int)length) break;
        done += length;
    }
    if (part) kfree(part);
    if (done && offset + done > n->size) n->size = offset + done;
    n->mtime = seconds();
    return done || !size ? (int)done : -ENOSPC;
}

int fs_read(struct node *n, u32 offset, void *buffer, u32 size) {
    if ((n->mode & S_IFMT) == S_IFDIR) return -EISDIR;
    if (n->device == DEV_NULL || n->device == DEV_SOUND) return 0;
    if (n->device == DEV_RANDOM) { random_fill(buffer, size); return size; }
    if (n->device == DEV_ZERO || n->device == DEV_FULL) { memset(buffer, 0, size); return size; }
    if (n->device >= DEV_MAPS && !offset) {
        fs_make_writable(n, 1 << 20);
        n->size = proc_text(n, (char *)n->data, 1 << 20);
    }
    if (offset >= n->size) return 0;
    size = MIN(size, n->size - offset);
    if (n->data) { memcpy(buffer, n->data + offset, size); return size; }
    if (!memory_has_file((u32)buffer, size)) {
        int error = node_read(n, offset, buffer, size);
        return error ? error : (int)size;
    }
    u8 *part = kmalloc(READ_PART);
    for (u32 done = 0; done < size; done += READ_PART) {
        u32 length = MIN(size - done, READ_PART);
        int error = node_read(n, offset + done, part, length);
        if (error) { kfree(part); return error; }
        memcpy((u8 *)buffer + done, part, length);
    }
    kfree(part);
    return size;
}

/* Gives the file its own memory with at least the wanted capacity. */
int fs_make_writable(struct node *n, u32 capacity) {
    if (n->disk) return -EINVAL;
    if (n->data && capacity <= n->capacity) return 0;
    capacity = MAX(capacity, n->size);
    if (n->data) capacity = MAX(capacity, n->capacity * 2);
    capacity = PAGE_UP(MAX(capacity, 1u));
    u8 *data = (u8 *)memory_map(0, capacity, 0);
    if (!data) return -ENOMEM;
    if (n->size) {
        int got = n->data ? (memcpy(data, n->data, n->size), 0)
                          : archive_read(n->offset, data, n->size);
        if (got < 0) { memory_unmap((u32)data, capacity); return got; }
    }
    if (n->data && n->maps > 0) {
        debug(NAME ": %s moved while mapped\n", n->name);
    } else if (n->data) {
        memory_note((u32)n->data, n->capacity, 0);
        memory_unmap((u32)n->data, n->capacity);
    }
    n->data = data;
    n->capacity = capacity;
    memory_note((u32)data, capacity, n);
    return 0;
}

int fs_write(struct node *n, u32 offset, const void *buffer, u32 size) {
    if (n->disk) return disk_write(n, offset, buffer, size);
    changes++;
    if (n->device) return n->device == DEV_FULL ? -ENOSPC : (int)size;
    int error = fs_make_writable(n, MAX(offset + size, n->size));
    if (error) return error;
    memcpy(n->data + offset, buffer, size);
    if (offset + size > n->size) n->size = offset + size;
    n->mtime = seconds();
    return size;
}

int fs_resize(struct node *n, u32 size) {
    if (n->disk) {
        if (disk_call(size ? 4 : 2, n, size, 0, 0) < 0) return -EIO;
        n->size = size;
        n->mtime = seconds();
        return 0;
    }
    changes++;
    int error = fs_make_writable(n, size);
    if (error) return error;
    if (size < n->size) memset(n->data + size, 0, n->size - size);
    n->size = size;
    n->mtime = seconds();
    return 0;
}

struct node *fs_make(const char *path, u32 mode, int device) {
    char name[256];
    struct node *found = 0;
    int error;
    struct node *parent = fs_parent(-100, path, 0, name, &found, &error);
    if (found) { found->mode = mode; found->device = device; return found; }
    if (!parent) return 0;
    struct node *n = fs_new(parent, name, mode);
    n->device = device;
    return n;
}

static void write_file(const char *path, const char *text) {
    fs_write(fs_make(path, S_IFREG | 0644, 0), 0, text, strlen(text));
}

/* Loads the index of the archive and adds the special files. */
void fs_init(const char *path) {
    struct archive_header h;
    archive_path = path;
    if (archive_read(0, &h, sizeof h) || h.magic != 0x31584c4b) panic("cannot read %s", path);
    u8 *index = (u8 *)memory_map(0, h.index_size, 0);
    struct node **nodes = (struct node **)memory_map(0, h.count * 4, 0);
    if (archive_read(sizeof h, index, h.index_size)) panic("cannot read the file index");
    u8 *p = index;
    for (u32 i = 0; i < h.count; i++) {
        struct entry *e = (struct entry *)p;
        char name[256];
        memcpy(name, e + 1, e->name_length);
        name[e->name_length] = 0;
        struct node *n = fs_new(i ? nodes[e->parent] : 0, name, e->mode);
        n->size = e->size;
        n->offset = h.data_offset + e->offset;
        n->mtime = e->mtime;
        n->refs = 1;
        if (e->link_length) {
            n->link = kmalloc(e->link_length + 1);
            memcpy(n->link, (u8 *)(e + 1) + e->name_length, e->link_length);
        }
        nodes[i] = n;
        p += (sizeof *e + e->name_length + e->link_length + 3) & ~3;
    }
    root = cwd = nodes[0];
    memory_unmap((u32)index, h.index_size);
    memory_unmap((u32)nodes, h.count * 4);
    static const char *folders[] = {"/dev", "/dev/shm", "/proc", "/proc/self", "/tmp",
                                    "/tmp/run", "/etc", "/home"};
    for (u32 i = 0; i < sizeof folders / sizeof *folders; i++)
        fs_make(folders[i], S_IFDIR | 0700, 0);
    fs_make("/dev/null", S_IFCHR | 0666, DEV_NULL);
    fs_make("/dev/zero", S_IFCHR | 0666, DEV_ZERO);
    fs_make("/dev/full", S_IFCHR | 0666, DEV_FULL);
    fs_make("/dev/urandom", S_IFCHR | 0666, DEV_RANDOM);
    fs_make("/dev/random", S_IFCHR | 0666, DEV_RANDOM);
    fs_make("/dev/dsp", S_IFCHR | 0666, DEV_SOUND);
    fs_make("/proc/self/maps", S_IFREG | 0444, DEV_MAPS);
    fs_make("/proc/self/status", S_IFREG | 0444, DEV_STATUS);
    write_file("/proc/cpuinfo", "processor\t: 0\nvendor_id\t: KolibriOS\n"
               "cpu family\t: 6\nmodel\t\t: 60\nstepping\t: 1\ncpu MHz\t\t: 2000.000\n"
               "flags\t\t: fpu tsc cx8 cmov mmx fxsr sse sse2\n\n");
    write_file("/proc/meminfo", "MemTotal: 2000000 kB\nMemFree: 1200000 kB\n"
               "MemAvailable: 1200000 kB\nSwapTotal: 0 kB\nSwapFree: 0 kB\n");
    u8 *dns = 0;
    u32 server = net_name_server();
    dns = (u8 *)&server;
    char text[64];
    format(text, sizeof text, "nameserver %u.%u.%u.%u\n%s", dns[0], dns[1], dns[2], dns[3],
           net_setting(4) ? "" : "options timeout:4 attempts:3\n");
    write_file("/etc/resolv.conf", text);
    debug(NAME ": %u files, %s", h.count, text);
}

/* Shows the folder "cache" next to the program as /cache. Its files are on the disk and take no memory. */
void fs_disk_init(const char *folder) {
    static u8 block[32 + 32 * 304];
    u32 count = 0;
    format(disk_folder, sizeof disk_folder, "%scache", folder);
    file_call(9, disk_folder, 0, 0, 0);
    for (u32 first = 0;; first += 32) {
        struct { u32 function, first, flags, count; void *to; char zero; const char *path; }
            __attribute__((packed)) q = {1, first, 0, 32, block, 0, disk_folder};
        u32 got = (u32)&q;
        u32 status = kos_ebx(70, &got, 0, 0, 0, 0);
        if (status && status != 6) return;
        struct node *root_folder = fs_make("/cache", S_IFDIR | 0700, 0);
        root_folder->disk = 1;
        for (u32 i = 0; i < got && i < 32; i++) {
            u8 *e = block + 32 + i * 304;
            if (e[0] & 0x18) continue;
            struct node *n = fs_new(root_folder, (char *)e + 40, S_IFREG | 0600);
            n->refs = 1;
            n->disk = 1;
            n->size = *(u32 *)(e + 32);
            n->mtime = utc_seconds(date_seconds(*(u16 *)(e + 30), e[29], e[28]) + e[26] * 3600 + e[25] * 60 + e[24]);
            count++;
        }
        if (got < 32) break;
    }
    debug(NAME ": %u files in %s\n", count, disk_folder);
}

static void fill_stat64(struct node *n, struct file *f, u32 *s) {
    memset(s, 0, 96);
    u32 mode = n ? n->mode : S_IFSOCK | 0777;
    s[0] = 1;
    s[3] = n ? n->ino : (u32)f;
    s[4] = mode;
    s[5] = (mode & S_IFMT) == S_IFDIR ? 2 : 1;
    s[8] = n ? n->device : 0;
    s[11] = n ? n->size : 0;
    s[13] = PAGE;
    s[14] = n ? (n->size + 511) / 512 : 0;
    s[16] = s[18] = s[20] = n ? n->mtime : 0;
    s[22] = n ? n->ino : (u32)f;
}

static void fill_statx(struct node *n, struct file *f, u32 *s) {
    memset(s, 0, 256);
    u32 mode = n ? n->mode : S_IFSOCK | 0777;
    s[0] = 0x7ff;
    s[1] = PAGE;
    s[4] = (mode & S_IFMT) == S_IFDIR ? 2 : !n || !n->unlinked;
    s[7] = mode;
    s[8] = n ? n->ino : (u32)f;
    s[10] = n ? n->size : 0;
    s[12] = n ? (n->size + 511) / 512 : 0;
    s[16] = s[20] = s[24] = s[28] = n ? n->mtime : 0;
    s[33] = n ? n->device : 0;
    s[35] = 1;
}

static void detach(struct node *n);

static int do_open(int dirfd, const char *path, int flags, u32 mode) {
    char name[256];
    struct node *found = 0, *n;
    int error = 0;
    if (!strcmp(path, "/etc/resolv.conf")) net_update_dns();
    if (flags & O_CREAT) {
        struct node *parent = fs_parent(dirfd, path, !(flags & O_NOFOLLOW), name, &found, &error);
        if (found && flags & O_EXCL) return -EEXIST;
        if (!found && (!parent || error != -ENOENT)) return error;
        n = found ? found : fs_new(parent, name, S_IFREG | (mode & 0777));
        if (!found) n->refs = 1;
        if (!found && parent->disk) {
            n->disk = 1;
            if (fs_resize(n, 0)) {
                detach(n);
                n->unlinked = 1;
                node_unref(n);
                return -ENOSPC;
            }
        }
    } else {
        n = fs_at(dirfd, path, !(flags & O_NOFOLLOW), &error);
        if (!n) return error;
    }
    if ((n->mode & S_IFMT) == S_IFLNK && !(flags & O_PATH)) return -ELOOP;
    if ((n->mode & S_IFMT) != S_IFDIR && flags & O_DIRECTORY) return -ENOTDIR;
    if ((n->mode & S_IFMT) == S_IFDIR && flags & 3) return -EISDIR;
    if (flags & O_TRUNC && flags & 3 && !n->device) {
        if (!n->data) n->size = 0;
        error = fs_resize(n, 0);
        if (error) return error;
    }
    struct file *f = file_new(F_NODE, flags & ~(O_CREAT | O_EXCL | O_TRUNC | O_CLOEXEC));
    f->node = n;
    node_ref(n);
    return fd_install(f, 0, flags & O_CLOEXEC);
}

static void detach(struct node *n) {
    for (struct node **p = &n->parent->child; *p; p = &(*p)->sibling)
        if (*p == n) { *p = n->sibling; break; }
    n->sibling = 0;
}

static int do_unlink(int dirfd, const char *path, int folder) {
    int error = 0;
    struct node *n = fs_at(dirfd, path, 0, &error);
    if (!n) return error;
    int is_folder = (n->mode & S_IFMT) == S_IFDIR;
    if (folder && !is_folder) return -ENOTDIR;
    if (!folder && is_folder) return -EISDIR;
    if (n->child) return -ENOTEMPTY;
    if (!n->parent) return -EACCES;
    if (n->disk && (is_folder || disk_call(8, n, 0, 0, 0) < 0)) return -EACCES;
    if (!n->disk) changes++;
    detach(n);
    n->unlinked = 1;
    node_unref(n);
    return 0;
}

static int do_rename(int from_fd, const char *from, int to_fd, const char *to) {
    char name[256];
    int error = 0;
    struct node *found, *n = fs_at(from_fd, from, 0, &error);
    if (!n) return error;
    struct node *parent = fs_parent(to_fd, to, 0, name, &found, &error);
    if (!parent) return error;
    if (found == n) return 0;
    if (n->disk || parent->disk) return -EXDEV;
    if (found) {
        if (found->child) return -ENOTEMPTY;
        detach(found);
        found->unlinked = 1;
        node_unref(found);
    }
    changes++;
    detach(n);
    kfree(n->name);
    n->name = kmalloc(strlen(name) + 1);
    strcpy(n->name, name);
    n->parent = parent;
    n->sibling = parent->child;
    parent->child = n;
    return 0;
}

static int do_create(int dirfd, const char *path, u32 mode, const char *link) {
    char name[256];
    struct node *found = 0;
    int error = 0;
    struct node *parent = fs_parent(dirfd, path, 0, name, &found, &error);
    if (found) return -EEXIST;
    if (!parent || error != -ENOENT) return error;
    if (parent->disk) return -EACCES;
    struct node *n = fs_new(parent, name, mode);
    n->refs = 1;
    if (link) {
        n->link = kmalloc(strlen(link) + 1);
        strcpy(n->link, link);
        n->size = strlen(link);
    }
    return 0;
}

static int do_readlink(int dirfd, const char *path, char *out, u32 size) {
    char text[1024];
    int error = 0;
    if (!strncmp(path, "/proc/self/fd/", 14)) {
        struct node *n = fd_link(path + 14, &error);
        if (!n) return error;
        fs_path(n, text, sizeof text);
    } else {
        struct node *n = fs_at(dirfd, path, 0, &error);
        if (!n) return error;
        if ((n->mode & S_IFMT) != S_IFLNK) return -EINVAL;
        format(text, sizeof text, "%s", n->link);
    }
    size = MIN(size, strlen(text));
    memcpy(out, text, size);
    return size;
}

static int do_getdents(struct file *f, u8 *out, u32 size) {
    if (!f || !f->node) return -EBADF;
    if ((f->node->mode & S_IFMT) != S_IFDIR) return -ENOTDIR;
    u32 skip = (u32)f->position, used = 0, index = 2;
    struct node *n = f->node->child;
    for (u32 i = 0; i < 2 || n; i++) {
        const char *name = i == 0 ? "." : i == 1 ? ".." : n->name;
        struct node *item = i < 2 ? f->node : n;
        if (i >= skip) {
            u32 length = (19 + strlen(name) + 1 + 7) & ~7u;
            if (used + length > size) return used ? (int)used : -EINVAL;
            memset(out + used, 0, length);
            *(u32 *)(out + used) = item->ino;
            *(u32 *)(out + used + 8) = i + 1;
            *(u16 *)(out + used + 16) = length;
            out[used + 18] = (item->mode & S_IFMT) >> 12;
            strcpy((char *)out + used + 19, name);
            used += length;
            f->position = i + 1;
        }
        if (i >= 2) n = n->sibling;
        index++;
    }
    return used;
}

static void fill_statfs(u32 *s) {
    memset(s, 0, 84);
    s[0] = 0x01021994;
    s[1] = PAGE;
    s[2] = s[4] = s[6] = 1 << 20;
    s[8] = s[10] = 1 << 16;
    s[14] = 255;
    s[15] = PAGE;
}

/* Handles the system calls that work on paths and on file information. */
int fs_syscall(struct regs *r, int *handled) {
    u32 a = r->ebx, b = r->ecx, c = r->edx, d = r->esi, e = r->edi;
    int error = 0;
    struct node *n;
    struct file *f;
    *handled = 1;
    switch (r->eax) {
    case 5: return do_open(-100, (char *)a, b, c);
    case 295: return do_open(a, (char *)b, c, d);
    case 8: return do_open(-100, (char *)a, O_CREAT | O_TRUNC | O_WRONLY, b);
    case 10: return do_unlink(-100, (char *)a, 0);
    case 40: return do_unlink(-100, (char *)a, 1);
    case 301: return do_unlink(a, (char *)b, c & 0x200);
    case 38: return do_rename(-100, (char *)a, -100, (char *)b);
    case 302: case 353: return do_rename(a, (char *)b, c, (char *)d);
    case 39: return do_create(-100, (char *)a, S_IFDIR | (b & 0777), 0);
    case 296: return do_create(a, (char *)b, S_IFDIR | (c & 0777), 0);
    case 83: return do_create(-100, (char *)b, S_IFLNK | 0777, (char *)a);
    case 304: return do_create(b, (char *)c, S_IFLNK | 0777, (char *)a);
    case 85: return do_readlink(-100, (char *)a, (char *)b, c);
    case 305: return do_readlink(a, (char *)b, (char *)c, d);
    case 12:
        n = fs_find((char *)a, 1, &error);
        if (n) cwd = n;
        return error;
    case 183:
        if (!a) return -EINVAL;
        fs_path(cwd, (char *)a, b);
        return strlen((char *)a) + 1;
    case 33: case 307: case 439:
        n = r->eax == 33 ? fs_find((char *)a, 1, &error) : fs_at(a, (char *)b, 1, &error);
        if (!n) return error;
        u32 want = r->eax == 33 ? b : c;
        return want & 1 && (n->mode & S_IFMT) == S_IFREG && !(n->mode & 0111) ? -EACCES : 0;
    case 15: case 306:
        n = r->eax == 15 ? fs_find((char *)a, 1, &error) : fs_at(a, (char *)b, 1, &error);
        if (n) n->mode = (n->mode & S_IFMT) | ((r->eax == 15 ? b : c) & 07777);
        return error;
    case 94:
        f = file_get(a);
        if (f && f->node) f->node->mode = (f->node->mode & S_IFMT) | (b & 07777);
        return f ? 0 : -EBADF;
    case 195: case 196:
        n = fs_find((char *)a, r->eax == 195, &error);
        if (n) fill_stat64(n, 0, (u32 *)b);
        return error;
    case 197:
        f = file_get(a);
        if (!f) return -EBADF;
        fill_stat64(f->node, f, (u32 *)b);
        return 0;
    case 300: case 383: {
        f = 0;
        n = 0;
        if (!b || !*(char *)b) {
            f = file_get(a);
            if (!f) return -EBADF;
            n = f->node;
        } else {
            u32 flags = r->eax == 300 ? d : c;
            n = fs_at(a, (char *)b, !(flags & 0x100), &error);
            if (!n) return error;
        }
        if (r->eax == 300) fill_stat64(n, f, (u32 *)c);
        else fill_statx(n, f, (u32 *)e);
        return 0;
    }
    case 268:
        if (!fs_find((char *)a, 1, &error)) return error;
        fill_statfs((u32 *)c);
        return 0;
    case 269: fill_statfs((u32 *)c); return 0;
    case 220: return do_getdents(file_get(a), (u8 *)b, c);
    case 92: case 193:
        n = fs_find((char *)a, 1, &error);
        return n ? fs_resize(n, b) : error;
    case 93: case 194:
        f = file_get(a);
        return f && f->node ? fs_resize(f->node, b) : -EBADF;
    case 324:
        f = file_get(a);
        if (!f || !f->node) return -EBADF;
        if (b & 1) return 0;
        return f->node->size >= c + e ? 0 : fs_resize(f->node, c + e);
    case 355: return random_fill((u8 *)a, b), (int)b;
    case 356: {
        n = fs_new(0, (char *)a, S_IFREG | 0777);
        n->unlinked = 1;
        f = file_new(F_NODE, O_RDWR);
        f->node = n;
        node_ref(n);
        return fd_install(f, 0, b & 1);
    }
    case 9: case 303: return -EPERM;
    case 30: case 271: case 320: case 412: case 182: case 198: case 207: case 212:
    case 298: case 60: case 250: case 272: case 225: return r->eax == 60 ? 022 : 0;
    case 226: case 227: case 228: case 229: case 230: case 231: return -ENODATA;
    }
    *handled = 0;
    return 0;
}

void fs_link(const char *path, const char *target) {
    do_create(-100, path, S_IFLNK | 0777, target);
}
