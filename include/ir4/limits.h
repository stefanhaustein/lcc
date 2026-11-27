#ifndef _LIMITS_H
#define _LIMITS_H

#define CHAR_BIT  8
#define SCHAR_MIN (-128)
#define SCHAR_MAX 127
#define UCHAR_MAX 255
#define CHAR_MIN  SCHAR_MIN
#define CHAR_MAX  SCHAR_MAX

#define SHRT_MIN  (-32768)
#define SHRT_MAX  32767
#define USHRT_MAX 65535U

#define UINT_MAX  ((unsigned int)-1)
#define INT_MAX   ((int)(((unsigned int)-1) / 2U))
#define INT_MIN   (-INT_MAX - 1)

#define ULONG_MAX ((unsigned long)-1L)
#define LONG_MAX  ((long)(((unsigned long)-1L) / 2UL))
#define LONG_MIN  (-LONG_MAX - 1L)

#endif
