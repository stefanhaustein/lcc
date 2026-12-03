#ifndef _STDLIB_H
#define _STDLIB_H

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

#define RAND_MAX 32767

#ifdef __IR4_16X24__
extern void *__c_malloc32(size_t bytes);
extern void *__c_realloc32(void *p, size_t bytes);
#define malloc(bytes) __c_malloc32(bytes)
extern void free(void *p);
#else
extern void *__c_malloc(size_t bytes);
extern void *__c_realloc(void *p, size_t bytes);
#define malloc(bytes) __c_malloc(bytes)
extern void free(void *p);
#endif
extern void *calloc(size_t nmemb, size_t size);
extern void *realloc(void *ptr, size_t size);

extern void __c_exit(int status);
#define exit(c) __c_exit(c)
extern void abort(void);

extern int __c_abs(int n);
#define abs(n) __c_abs(n)
extern long labs(long n);

extern int atoi(const char *s);
extern long atol(const char *s);
extern long strtol(const char *nptr, char **endptr, int base);
extern unsigned long strtoul(const char *nptr, char **endptr, int base);
extern double strtod(const char *nptr, char **endptr);

extern void qsort(void *base, size_t nmemb, size_t size,
                  int (*compare)(const void *, const void *));
extern void *bsearch(const void *key, const void *base, size_t n, size_t size,
                     int (*cmp)(const void *, const void *));

extern int rand(void);
extern void srand(unsigned int seed);

#endif
