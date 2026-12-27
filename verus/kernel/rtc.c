#include "rtc.h"
#include "io.h"

#define CENTURY 2000          /* the clock stores only two digits of the year */

static unsigned char cmos(unsigned char reg) {
    outb(0x70, reg);
    return inb(0x71);
}

static int from_bcd(int v) { return (v >> 4) * 10 + (v & 0x0F); }

/* One snapshot of the raw registers; waits (with a limit) while the clock updates. */
static int snapshot(unsigned char r[6]) {
    static const unsigned char regs[6] = { 0x00, 0x02, 0x04, 0x07, 0x08, 0x09 };
    int tries = 1000000;
    while (cmos(0x0A) & 0x80)
        if (--tries == 0) return -1;
    for (int i = 0; i < 6; i++) r[i] = cmos(regs[i]);
    return 0;
}

int rtc_read(rtc_time_t *t) {
    unsigned char a[6], b[6];
    int same = 0;
    /* Read until two snapshots match, so an update can't give a mixed-up time. */
    for (int n = 0; n < 5 && !same; n++) {
        if (snapshot(a) || snapshot(b)) return -1;
        same = 1;
        for (int i = 0; i < 6; i++) if (a[i] != b[i]) same = 0;
    }
    if (!same) return -1;

    unsigned char fmt = cmos(0x0B);
    int pm = a[2] & 0x80;
    int v[6];
    for (int i = 0; i < 6; i++) {
        int raw = (i == 2) ? (a[i] & 0x7F) : a[i];
        v[i] = (fmt & 0x04) ? raw : from_bcd(raw);
    }
    if (!(fmt & 0x02)) v[2] = v[2] % 12 + (pm ? 12 : 0);   /* 12-hour clock */

    t->second = v[0]; t->minute = v[1]; t->hour = v[2];
    t->day = v[3]; t->month = v[4]; t->year = CENTURY + v[5];
    if (t->month < 1 || t->month > 12 || t->day < 1 || t->day > 31 ||
        t->hour > 23 || t->minute > 59 || t->second > 59) return -1;
    return 0;
}
