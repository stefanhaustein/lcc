#ifndef _STRING_H
#define _STRING_H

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
extern void *__c_memcpy_l(void *dst, const void *src, size_t len);
#define memcpy(d, s, n) __c_memcpy_l((d), (s), (n))
#define memmove(d, s, n) __c_memcpy_l((d), (s), (n))
extern void *memset(void *dst, int val, size_t len);
#else
extern void *__c_memcpy(void *dst, const void *src, size_t len);
#define memcpy(d, s, n) __c_memcpy((d), (s), (n))
#define memmove(d, s, n) __c_memcpy((d), (s), (n))
extern void *__c_memset(void *dst, int val, size_t len);
#define memset(d, v, n) __c_memset((d), (v), (n))
#endif
#ifdef __IR4_16X24__
extern int __c_memcmp_l(const void *a, const void *b, size_t len);
#define memcmp(a, b, n) __c_memcmp_l((a), (b), (n))
#else
extern int memcmp(const void *a, const void *b, size_t len);
#endif
extern void *memchr(const void *s, int c, size_t n);

#ifdef __IR4_16X24__
extern size_t strlen(const char *s);
#else
extern size_t __c_strlen(const char *s);
#define strlen(s) __c_strlen(s)
#endif
extern int strcmp(const char *a, const char *b);
extern int strncmp(const char *a, const char *b, size_t n);
extern char *strcpy(char *dst, const char *src);
extern char *strncpy(char *dst, const char *src, size_t n);
extern char *strcat(char *dst, const char *src);
extern char *strncat(char *dst, const char *src, size_t n);
extern char *strchr(const char *s, int c);
extern char *strrchr(const char *s, int c);
extern char *strstr(const char *haystack, const char *needle);
extern char *strtok(char *s1, const char *s2);

#endif
