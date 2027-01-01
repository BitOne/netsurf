#include "system.h"

#define MAGIC 0x31504c4b
#define FOLDER "/home/profile"
#define WRITE_PART (1u << 20)

struct store_header { u32 magic, count, size, checksum; };
struct record { u32 name_length, mode, size, mtime; };
struct request {
    u32 function, position, high, size;
    const void *buffer;
    char zero;
    const char *path;
} __attribute__((packed));

static char store_path[1024], new_path[1024];
static u32 saved_changes;
static const char *skipped[] = {"user.js", "cache2", "startupCache", "lock", ".parentlock",
                                "parent.lock", "safebrowsing", "crashes", "minidumps",
                                "datareporting", "saved-telemetry-pings"};

static u32 checksum(const u32 *data, u32 size) {
    u32 sum = 2166136261u;
    for (u32 i = 0; i < size / 4; i++) sum = (sum ^ data[i]) * 16777619u;
    return sum;
}

/* Calls kernel function 70. Returns the count of bytes or a negative status. */
int file_call(u32 function, const char *path, u32 position, const void *buffer, u32 size) {
    struct request q = {function, position, 0, size, buffer, 0, path};
    u32 got = (u32)&q;
    u32 status = kos_ebx(70, &got, 0, 0, 0, 0);
    return status ? -(int)status : (int)got;
}

static int is_skipped(struct node *n) {
    u32 type = n->mode & S_IFMT;
    if (type != S_IFREG && type != S_IFDIR) return 1;
    for (u32 i = 0; i < sizeof skipped / sizeof *skipped; i++)
        if (!strcmp(n->name, skipped[i])) return 1;
    return 0;
}

/* Writes the records of a folder to out, or only counts their size when out
   is 0. The name in path is extended for each level. */
static u32 pack(struct node *folder, char *path, u8 *out, u32 *count) {
    u32 total = 0, base = strlen(path);
    for (struct node *n = folder->child; n; n = n->sibling) {
        if (is_skipped(n) || base + strlen(n->name) + 2 > 1024) continue;
        path[base] = '/';
        strcpy(path + base + 1, n->name);
        int file = (n->mode & S_IFMT) == S_IFREG;
        struct record r = {strlen(path) + 1, n->mode, file ? n->size : 0, n->mtime};
        u32 name_size = (r.name_length + 3) & ~3u;
        if (out) {
            memcpy(out + total, &r, sizeof r);
            memcpy(out + total + sizeof r, path, r.name_length);
            if (r.size) fs_read(n, 0, out + total + sizeof r + name_size, r.size);
        }
        total += sizeof r + name_size + ((r.size + 3) & ~3u);
        ++*count;
        if (!file) total += pack(n, path, out ? out + total : 0, count);
        path[base] = 0;
    }
    return total;
}

/* Saves the browser profile next to the program. The old copy is deleted only
   after the new one is complete. Needs big_lock. */
void store_save(void) {
    char path[1024] = FOLDER;
    int error = 0;
    struct node *folder = fs_find(FOLDER, 1, &error);
    if (!folder || fs_changes() == saved_changes) return;
    saved_changes = fs_changes();
    struct store_header h = {MAGIC, 0, 0, 0};
    h.size = pack(folder, path, 0, &h.count);
    u32 size = sizeof h + h.size;
    u8 *data = (u8 *)memory_map(0, size, 0);
    if (!data) return;
    h.count = 0;
    pack(folder, path, data + sizeof h, &h.count);
    h.checksum = checksum((u32 *)(data + sizeof h), h.size);
    memcpy(data, &h, sizeof h);
    int ok = 1;
    for (u32 done = 0; done < size && ok; done += WRITE_PART) {
        u32 part = MIN(size - done, WRITE_PART);
        ok = file_call(done ? 3 : 2, new_path, done, data + done, part) == (int)part;
    }
    if (ok) {
        file_call(8, store_path, 0, 0, 0);
        ok = file_call(10, new_path, 0, "profile.dat", 0) >= 0;
    }
    memory_unmap((u32)data, size);
    debug(NAME ": profile %s, %u files, %u KB\n", ok ? "saved" : "NOT saved", h.count, size >> 10);
}

static int load(const char *path) {
    struct store_header h;
    if (file_call(0, path, 0, &h, sizeof h) != sizeof h || h.magic != MAGIC) return 0;
    if (h.size > 512u << 20) return 0;
    u8 *data = (u8 *)memory_map(0, PAGE_UP(h.size + 1), 0);
    if (!data) return 0;
    int ok = file_call(0, path, sizeof h, data, h.size) == (int)h.size
             && checksum((u32 *)data, h.size) == h.checksum;
    u8 *p = data;
    for (u32 i = 0; i < h.count && ok; i++) {
        struct record *r = (struct record *)p;
        char *name = (char *)(r + 1);
        p += sizeof *r + ((r->name_length + 3) & ~3u);
        struct node *n = fs_make(name, r->mode, 0);
        n->mtime = r->mtime;
        if (r->size) fs_write(n, 0, p, r->size);
        n->mtime = r->mtime;
        p += (r->size + 3) & ~3u;
    }
    memory_unmap((u32)data, PAGE_UP(h.size + 1));
    debug(NAME ": profile %s, %u files\n", ok ? "loaded" : "damaged", h.count);
    return ok;
}

/* Restores the saved profile. Needs the root file system. */
void store_init(const char *folder) {
    format(store_path, sizeof store_path, "%sprofile.dat", folder);
    format(new_path, sizeof new_path, "%sprofile.new", folder);
    fs_make(FOLDER, S_IFDIR | 0700, 0);
    if (!load(store_path)) load(new_path);
    saved_changes = fs_changes();
}
