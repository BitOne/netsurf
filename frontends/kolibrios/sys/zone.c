/* The clock of KolibriOS shows local time. The zone is in the line timezone= of
   the system settings, in the form of the TZ variable. Without it the clock is UTC. */
#include "system.h"

struct change { int month, week, day, time; };
struct zone { int standard, summer, changes; struct change start, end; };

static const char *zone_number(const char *s, int *v)
{
    for (*v = 0; *s >= '0' && *s <= '9' && *v < 1000; s++)
        *v = *v * 10 + *s - '0';
    return s;
}

/* Skip the name of a zone: letters, or anything between < and >. */
static const char *zone_name(const char *s)
{
    if (*s != '<') {
        while ((*s | 32) >= 'a' && (*s | 32) <= 'z')
            s++;
        return s;
    }
    while (*s && *s != '>')
        s++;
    return *s ? s + 1 : s;
}

/* Read [+-]hours[:minutes[:seconds]] as seconds. */
static const char *zone_time(const char *s, int *seconds)
{
    int minus = *s == '-', unit = 3600, v;

    *seconds = 0;
    for (s += minus || *s == '+'; ; s++, unit /= 60) {
        s = zone_number(s, &v);
        *seconds += v * unit;
        if (*s != ':' || unit == 1)
            break;
    }
    if (minus)
        *seconds = -*seconds;
    return s;
}

/* Read a rule like ,M3.5.0/2: month, week (5 is the last one), day of the week, time. Returns 0 if it is not one. */
static const char *zone_change(const char *s, struct change *c)
{
    if (s[0] != ',' || s[1] != 'M')
        return 0;
    s = zone_number(s + 2, &c->month);
    if (*s++ != '.')
        return 0;
    s = zone_number(s, &c->week);
    if (*s++ != '.')
        return 0;
    s = zone_number(s, &c->day);
    c->time = 7200;
    if (*s == '/')
        s = zone_time(s + 1, &c->time);
    return c->month < 1 || c->month > 12 || c->week < 1 || c->week > 5 || c->day > 6 ? 0 : s;
}

/* Read a time zone in the form of the TZ variable of POSIX, such as CET-1CEST,M3.5.0,M10.5.0/3. */
static void zone_read(struct zone *z, const char *s)
{
    z->changes = 0;
    s = zone_time(zone_name(s), &z->standard);
    z->standard = -z->standard;
    z->summer = z->standard + 3600;
    if ((*s | 32) < 'a' && *s != '<')
        return;
    s = zone_name(s);
    if (*s && *s != ',') {
        s = zone_time(s, &z->summer);
        z->summer = -z->summer;
    }
    if ((s = zone_change(s, &z->start)) && zone_change(s, &z->end))
        z->changes = 1;
}

/* The moment of a change in this year, in the local time before it. */
static u32 zone_moment(const struct change *c, int year)
{
    u32 first = date_seconds(year, c->month, 1);
    u32 next = c->month == 12 ? date_seconds(year + 1, 1, 1) : date_seconds(year, c->month + 1, 1);
    int day = (c->day + 7 - (first / 86400 + 4) % 7) % 7 + (c->week - 1) * 7;

    while (first + day * 86400u >= next)
        day -= 7;
    return first + day * 86400u + c->time;
}

/* Seconds to add to this moment in UTC to get the local time. */
static int zone_offset(const struct zone *z, u32 utc)
{
    u32 start, end, local = utc + z->standard;
    int year = 1970 + local / 31556952u;

    if (!z->changes)
        return z->standard;
    while (local >= date_seconds(year + 1, 1, 1))
        year++;
    while (local < date_seconds(year, 1, 1))
        year--;
    start = zone_moment(&z->start, year) - z->standard;
    end = zone_moment(&z->end, year) - z->summer;
    if (start < end ? utc >= start && utc < end : utc >= start || utc < end)
        return z->summer;
    return z->standard;
}

/* Turn local time into UTC. The hour that comes twice in autumn counts as summer time. */
static u32 zone_utc(const struct zone *z, u32 local)
{
    u32 utc = local - z->summer;

    return z->changes && zone_offset(z, utc) == z->summer ? utc : local - z->standard;
}

/* Find the value of the line timezone= in the text of a settings file, and end it with a zero. Returns 0 if there is none. */
static char *zone_find(char *s)
{
    static const char key[] = "timezone=";
    char *value;
    int i;

    while (*s) {
        for (i = 0; key[i] && s[i] == key[i]; i++)
            ;
        if (!key[i]) {
            value = s += i;
            while ((unsigned char)*s > ' ')
                s++;
            *s = 0;
            return *value ? value : 0;
        }
        while (*s && *s != '\n')
            s++;
        s += *s == '\n';
    }
    return 0;
}

static struct zone zone;
static char setting[128] = "TZ=UTC0";

/* Reads the zone. Returns the TZ variable for the environment. */
char *zone_init(void) {
    static char text[4096];
    struct { u32 function, offset, high, size; void *to; char zero; const char *path; }
        __attribute__((packed)) q = {0, 0, 0, sizeof text - 1, text, 0, "/sys/settings/system.ini"};
    kos(70, (u32)&q, 0, 0, 0, 0);
    char *value = zone_find(text);
    if (value && strlen(value) < sizeof setting - 3) strcpy(setting + 3, value);
    zone_read(&zone, setting + 3);
    return setting;
}

/* Turns a time of the system clock or of a file into UTC. */
u32 utc_seconds(u32 local) { return zone_utc(&zone, local); }
