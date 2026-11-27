#ifndef _STDLIB_H
#define _STDLIB_H

#ifndef NULL
#define NULL ((void *)0)
#endif

#ifndef _SIZE_T_DEFINED
#define _SIZE_T_DEFINED
typedef unsigned int size_t;
#endif

#define RAND_MAX 32767

extern void *malloc(size_t bytes);
extern void *calloc(size_t nmemb, size_t size);
extern void free(void *p);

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

extern void qsort(void *base, size_t nmemb, size_t size,
                  int (*compare)(const void *, const void *));
extern void *bsearch(const void *key, const void *base, size_t n, size_t size,
                     int (*cmp)(const void *, const void *));

extern int rand(void);
extern void srand(unsigned int seed);

#endif
