/* The sound device /dev/dsp on top of the sound drivers of KolibriOS. */
#include "system.h"

enum { SND_CREATE = 1, SND_DESTROY = 2, SND_RESET = 5, SND_OUT = 9, SND_FREE = 17,
       SND_TIME = 19 };

enum { PCM_OUT = 0x08000000 };

struct sound {
    u32 stream, rate;
    u64 written;
};

static u32 mixer;

/* Asks a driver for something. Returns 0 if it did it. */
static u32 ask(u32 code, void *in, u32 in_size, void *out, u32 out_size) {
    u32 request[6] = {mixer, code, (u32)in, in_size, (u32)out, out_size};
    return kos(68, 17, (u32)request, 0, 0, 0);
}

/* Loads the mixer, which needs the driver of a sound card. */
static int find_mixer(void) {
    if (mixer) return 0;
    u32 card = kos(68, 16, (u32) "SOUND", 0, 0, 0);
    if (card) mixer = kos(68, 16, (u32) "INFINITY", 0, 0, 0);
    if (!mixer) debug(NAME ": no sound, card %x mixer %x\n", card, mixer);
    return mixer ? 0 : -ENODEV;
}

/* Starts the output with one of the rates that the mixer has. */
static int set_rate(struct file *f, u32 rate) {
    static const struct { u16 rate, format; } formats[] = {
        {48000, 1}, {44100, 3}, {32000, 5}, {24000, 7}, {22050, 9}, {16000, 11},
        {12000, 13}, {11025, 15}, {8000, 17}};
    u32 format[2] = {0, 0}, stream = 0, *place = &stream;
    for (u32 i = 0; i < sizeof formats / sizeof *formats; i++)
        if (formats[i].rate == rate) format[0] = formats[i].format | PCM_OUT;
    if (!format[0]) return -EINVAL;
    int error = find_mixer();
    if (error) return error;
    sound_close(f);
    error = ask(SND_CREATE, format, sizeof format, &place, 4);
    debug(NAME ": sound with %d Hz, stream %x, error %d\n", rate, stream, error);
    if (error || !stream) return -ENODEV;
    f->sound = kmalloc(sizeof *f->sound);
    f->sound->stream = stream;
    f->sound->rate = rate;
    f->sound->written = 0;
    return 0;
}

/* Forgets what was not played yet. */
static void reset(struct sound *s) {
    u32 in[3] = {s->stream, 3, 0};
    ask(SND_RESET, in, sizeof in, 0, 0);
    s->written = 0;
}

/* Turns a double of the mixer into a whole number, without the FPU. */
static u64 whole(u64 bits) {
    int power = (int)(bits >> 52 & 0x7ff) - 1075;
    u64 value = (bits & ((1ull << 52) - 1)) | 1ull << 52;
    if (bits >> 63 || power < -52) return 0;
    return power < 0 ? value >> -power : power < 11 ? value << power : ~0ull;
}

/* Returns the bytes that were written but not heard yet. */
static u32 waiting(struct sound *s) {
    u64 time = 0;
    if (!s->written || ask(SND_TIME, &s->stream, 4, &time, 8)) return 0;
    u64 heard = whole(time) * s->rate / 1000 * 4;
    return heard < s->written ? (u32)(s->written - heard) : 0;
}

/* Writes as much as fits. */
int sound_write(struct file *f, const void *data, u32 size) {
    struct sound *s = f->sound;
    u32 room = 0, in[3];
    if (!s) return -EINVAL;
    if (!waiting(s)) reset(s);
    if (ask(SND_FREE, &s->stream, 4, &room, 4)) return -EIO;
    size = MIN(size, room) & ~3u;
    if (!size) return -EAGAIN;
    in[0] = s->stream;
    in[1] = (u32)data;
    in[2] = size;
    if (ask(SND_OUT, in, sizeof in, 0, 0)) return -EIO;
    s->written += size;
    return size;
}

/* The controls of the Open Sound System that programs need. */
int sound_control(struct file *f, u32 command, u32 *argument) {
    switch (command) {
    case 0x5000:
        if (f->sound) reset(f->sound);
        return 0;
    case 0xc0045002: return set_rate(f, *argument);
    case 0xc0045005: *argument = 0x10; return 0;
    case 0xc0045006: *argument = 2; return 0;
    case 0x80045017: *argument = f->sound ? waiting(f->sound) : 0; return 0;
    }
    return -EINVAL;
}

/* Ends the output. */
void sound_close(struct file *f) {
    if (!f->sound) return;
    ask(SND_DESTROY, &f->sound->stream, 4, 0, 0);
    kfree(f->sound);
    f->sound = 0;
}
