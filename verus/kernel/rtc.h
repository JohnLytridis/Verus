#ifndef RTC_H
#define RTC_H

typedef struct { int year, month, day, hour, minute, second; } rtc_time_t;

/* Reads the PC's battery-backed (CMOS) clock. Returns 0 on success. */
int rtc_read(rtc_time_t *t);

#endif
