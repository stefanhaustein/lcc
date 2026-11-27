#ifndef _TIME_H
#define _TIME_H

#ifndef _SIZE_T_DEFINED
#define _SIZE_T_DEFINED
#ifdef __IR4_16X24__
typedef unsigned long size_t;
#else
typedef unsigned int size_t;
#endif
#endif

#ifndef NULL
#define NULL ((void *)0)
#endif

typedef long clock_t;
typedef long time_t;

#define CLOCKS_PER_SEC 60L

struct tm {
    int tm_sec;
    int tm_min;
    int tm_hour;
    int tm_mday;
    int tm_mon;
    int tm_year;
    int tm_wday;
    int tm_yday;
    int tm_isdst;
};

extern clock_t clock(void);
extern time_t time(time_t *t);

#endif
