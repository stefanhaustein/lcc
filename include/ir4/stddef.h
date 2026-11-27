#ifndef _STDDEF_H
#define _STDDEF_H

#ifndef NULL
#define NULL ((void *)0)
#endif

#ifndef _SIZE_T_DEFINED
#define _SIZE_T_DEFINED
#ifdef __IR4_16X24__
typedef unsigned long size_t;
#else
typedef unsigned int size_t;
#endif
#endif

#ifdef __IR4_16X24__
typedef long ptrdiff_t;
#else
typedef int ptrdiff_t;
#endif

#define offsetof(T, member) ((size_t)&(((T *)0)->member))

#endif
