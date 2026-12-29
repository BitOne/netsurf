#include "system.h"

#define MAX_AREAS 32768
#define KERNEL_RESERVE (48u << 20)
#define SMALL_CLASSES 12
#define CLUSTER 32768u

struct area { u32 start, end; struct node *owner; u32 file, file_end; };
struct block { u32 class_or_pages; struct block *next; };

static struct lock memory_lock, heap_lock;
static u32 arena, arena_size, used_total;
static struct area areas[MAX_AREAS];
static int area_count;
static struct block *free_blocks[SMALL_CLASSES];
static u8 *chunk;
static u32 chunk_left, stage, file_loaded;

/* Reserves nearly all free address space. Pages are filled on first use. */
void memory_init(void) {
    u32 heap = kos(68, 11, 0, 0, 0, 0);
    for (arena_size = (heap - KERNEL_RESERVE) & ~(PAGE - 1); arena_size > (64u << 20);
         arena_size -= 16u << 20) {
        arena = kos(68, 12, arena_size, 0, 0, 0);
        if (arena) break;
    }
    if (!arena) panic("no address space");
    debug(NAME ": arena %x size %u MB\n", arena, arena_size >> 20);
}

/* Returns the index of the first area that ends after the address. */
static int area_after(u32 address) {
    int low = 0, high = area_count;
    while (low < high) {
        int middle = (low + high) / 2;
        if (areas[middle].end <= address) low = middle + 1;
        else high = middle;
    }
    return low;
}

static int is_plain(struct area *a) { return !a->owner && !a->file_end; }

static void area_insert(int index, u32 start, u32 end, struct node *owner) {
    if (!owner && index > 0 && is_plain(&areas[index - 1]) && areas[index - 1].end == start) {
        areas[index - 1].end = end;
        if (index < area_count && is_plain(&areas[index]) && areas[index].start == end) {
            areas[index - 1].end = areas[index].end;
            memmove(&areas[index], &areas[index + 1],
                    (area_count - index - 1) * sizeof(struct area));
            area_count--;
        }
        return;
    }
    if (!owner && index < area_count && is_plain(&areas[index]) && areas[index].start == end) {
        areas[index].start = start;
        return;
    }
    if (area_count == MAX_AREAS) panic("too many memory areas");
    memmove(&areas[index + 1], &areas[index], (area_count - index) * sizeof(struct area));
    areas[index] = (struct area){start, end, owner, 0, 0};
    area_count++;
}

/* Removes the range from the area list and gives its pages back. */
static void area_carve(u32 start, u32 end) {
    int i = area_after(start);
    while (i < area_count && areas[i].start < end) {
        struct area a = areas[i];
        u32 from = MAX(a.start, start), to = MIN(a.end, end);
        if (a.file_end) kos(68, 36, from, (to - from) / PAGE, 1, 0);
        else memory_release(from, to - from);
        used_total -= to - from;
        if (from == a.start && to == a.end) {
            memmove(&areas[i], &areas[i + 1], (area_count - i - 1) * sizeof(struct area));
            area_count--;
            continue;
        }
        if (from > a.start && to < a.end) {
            areas[i].end = from;
            if (area_count == MAX_AREAS) panic("too many memory areas");
            memmove(&areas[i + 2], &areas[i + 1], (area_count - i - 1) * sizeof(struct area));
            areas[i + 1] = (struct area){to, a.end, a.owner, a.file + to - a.start, a.file_end};
            area_count++;
            return;
        }
        if (from > a.start) areas[i].end = from;
        else { areas[i].start = to; areas[i].file += to - a.start; }
        i++;
    }
}

/* Returns the pages to the reserved state. They read as zero afterwards. */
void memory_release(u32 address, u32 size) {
    if (size) kos(68, 26, arena, address - arena, size, 0);
}

static u32 find_gap(u32 hint, u32 size) {
    if (hint >= arena && hint + size > hint && hint + size <= arena + arena_size) {
        int i = area_after(hint);
        if (i == area_count || areas[i].start >= hint + size) return hint;
    }
    u32 position = arena;
    for (int i = 0; i < area_count; i++) {
        if (areas[i].start - position >= size) return position;
        position = areas[i].end;
    }
    return arena + arena_size - position >= size ? position : 0;
}

/* Maps zeroed memory. Returns 0 when there is no room. */
u32 memory_map(u32 hint, u32 size, int fixed) {
    size = PAGE_UP(size);
    if (!size) return 0;
    lock(&memory_lock);
    u32 address = hint;
    if (fixed) {
        if (hint < arena || hint + size > arena + arena_size || hint + size < hint) address = 0;
        else area_carve(hint, hint + size);
    } else {
        address = find_gap(hint & ~(PAGE - 1), size);
    }
    if (address) {
        area_insert(area_after(address), address, address + size, 0);
        used_total += size;
    }
    unlock(&memory_lock);
    if (!address) debug(NAME ": out of address space, %u KB wanted, %u MB used\n",
                        size >> 10, used_total >> 20);
    return address;
}

/* Unmaps memory. Ranges shared with a file keep the pages of the file. */
int memory_unmap(u32 address, u32 size) {
    size = PAGE_UP(size);
    if (address & (PAGE - 1) || !size || address + size < address) return -EINVAL;
    lock(&memory_lock);
    int i = area_after(address);
    struct node *owner = i < area_count && areas[i].start <= address ? areas[i].owner : 0;
    if (!owner) area_carve(address, address + size);
    unlock(&memory_lock);
    if (owner) {
        lock(&big_lock);
        if (owner->maps > 0) { owner->maps--; node_unref(owner); }
        unlock(&big_lock);
    }
    return 0;
}

/* Marks a mapped range as the content of a file. */
void memory_note(u32 address, u32 size, struct node *owner) {
    size = PAGE_UP(size);
    lock(&memory_lock);
    int i = area_after(address);
    if (i < area_count && areas[i].start <= address && areas[i].end >= address + size) {
        struct area a = areas[i];
        memmove(&areas[i], &areas[i + 1], (area_count - i - 1) * sizeof(struct area));
        area_count--;
        if (a.start < address) area_insert(area_after(a.start), a.start, address, a.owner);
        if (a.end > address + size)
            area_insert(area_after(address + size), address + size, a.end, a.owner);
        area_insert(area_after(address), address, address + size, owner);
    }
    unlock(&memory_lock);
}

/* Makes a new mapping show part of the archive. Pages are read on first use.
   The file continues in the archive from position file up to file_end. */
void memory_attach(u32 address, u32 size, u32 file, u32 file_end) {
    memory_note(address, size, 0);
    lock(&memory_lock);
    int i = area_after(address);
    struct area a = areas[i];
    if (a.start < address) {
        areas[i].end = address;
        if (area_count == MAX_AREAS) panic("too many memory areas");
        memmove(&areas[i + 1], &areas[i], (area_count - i) * sizeof(struct area));
        area_count++;
        i++;
    }
    areas[i] = (struct area){address, address + size, 0, file, file_end};
    if (a.end > address + size) {
        if (area_count == MAX_AREAS) panic("too many memory areas");
        memmove(&areas[i + 1], &areas[i], (area_count - i) * sizeof(struct area));
        area_count++;
        areas[i + 1] = (struct area){address + size, a.end, 0, 0, 0};
    }
    kos(68, 36, address, size / PAGE, 0, 0);
    unlock(&memory_lock);
}

/* Drops the content of a range. File pages are read again on the next use. */
void memory_discard(u32 address, u32 size) {
    u32 end = address + size;
    lock(&memory_lock);
    for (int i = area_after(address); i < area_count && areas[i].start < end; i++) {
        u32 from = MAX(areas[i].start, address), to = MIN(areas[i].end, end);
        if (areas[i].file_end) kos(68, 36, from, (to - from) / PAGE, 0, 0);
        else memory_release(from, to - from);
    }
    unlock(&memory_lock);
}

/* Tells whether the kernel may find missing file pages in the range. */
int memory_has_file(u32 address, u32 size) {
    int found = 0;
    lock(&memory_lock);
    for (int i = area_after(address); i < area_count && areas[i].start < address + size; i++)
        if (areas[i].file_end) { found = 1; break; }
    unlock(&memory_lock);
    return found;
}

/* Reads the pages around a missing file page. Returns 0 when the address does
   not belong to a file. */
int memory_fault(u32 address) {
    static struct lock page_lock;
    int ok = 0;
    lock(&page_lock);
    if (!stage) stage = memory_map(0, CLUSTER, 0);
    lock(&memory_lock);
    int i = area_after(address);
    struct area a = {0};
    if (i < area_count && areas[i].start <= address) a = areas[i];
    unlock(&memory_lock);
    if (a.file_end) {
        u32 from = MAX(address & ~(CLUSTER - 1), a.start);
        u32 to = MIN((address & ~(CLUSTER - 1)) + CLUSTER, a.end);
        u32 position = a.file + from - a.start;
        u32 length = position < a.file_end ? MIN(to - from, a.file_end - position) : 0;
        memset((void *)stage, 0, to - from);
        if (length && archive_read(position, (void *)stage, length)) panic("cannot read a file page");
        lock(&memory_lock);
        i = area_after(address);
        if (i < area_count && areas[i].start <= from && areas[i].end >= to && areas[i].file_end == a.file_end)
            kos(68, 37, from, (to - from) / PAGE, stage, 0);
        unlock(&memory_lock);
        file_loaded += to - from;
        ok = 1;
    }
    unlock(&page_lock);
    return ok;
}

u32 memory_file_loaded(void) { return file_loaded; }

/* Tells whether every page of the range is mapped. */
int memory_used(u32 address, u32 size) {
    lock(&memory_lock);
    u32 end = address + size;
    int i = area_after(address), ok = 1;
    while (address < end) {
        if (i == area_count || areas[i].start > address) { ok = 0; break; }
        address = areas[i++].end;
    }
    unlock(&memory_lock);
    return ok;
}

u32 memory_total(void) { return used_total; }

int memory_describe(int index, u32 *start, u32 *end, struct node **owner) {
    if (index >= area_count) return 0;
    *start = areas[index].start;
    *end = areas[index].end;
    *owner = areas[index].owner;
    return 1;
}

/* Allocates from size classes of 32 bytes to 64 KB, or whole pages above. */
void *kmalloc(u32 size) {
    int class = 0;
    size += sizeof(struct block);
    while (class < SMALL_CLASSES && (32u << class) < size) class++;
    if (class == SMALL_CLASSES) {
        struct block *b = (struct block *)memory_map(0, size, 0);
        if (!b) panic("out of memory");
        b->class_or_pages = PAGE_UP(size);
        return b + 1;
    }
    size = 32u << class;
    lock(&heap_lock);
    struct block *b = free_blocks[class];
    if (b) {
        free_blocks[class] = b->next;
    } else {
        if (chunk_left < size) {
            chunk = (u8 *)memory_map(0, 1 << 20, 0);
            if (!chunk) panic("out of memory");
            chunk_left = 1 << 20;
        }
        b = (struct block *)chunk;
        chunk += size;
        chunk_left -= size;
    }
    unlock(&heap_lock);
    b->class_or_pages = class;
    memset(b + 1, 0, size - sizeof *b);
    return b + 1;
}

void kfree(void *p) {
    if (!p) return;
    struct block *b = (struct block *)p - 1;
    if (b->class_or_pages >= SMALL_CLASSES) {
        memory_unmap((u32)b, b->class_or_pages);
        return;
    }
    lock(&heap_lock);
    b->next = free_blocks[b->class_or_pages];
    free_blocks[b->class_or_pages] = b;
    unlock(&heap_lock);
}
