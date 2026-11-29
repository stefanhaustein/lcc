/*
 * lcc/lib/libc.c - Portable C89 runtime helpers for lcc IR4th targets.
 *
 * Includes adapted implementations from cc65 (libsrc/common/):
 *   - qsort.c, bsearch.c, strtol.c, strtoul.c, strtok.c
 *   - Upstream: https://github.com/cc65/cc65/tree/master/libsrc/common
 *   - License (zlib):
 *       This software is provided 'as-is', without any express or implied warranty.
 *       In no event will the authors be held liable for any damages arising from
 *       the use of this software.
 *       Permission is granted to anyone to use this software for any purpose,
 *       including commercial applications, and to alter it and redistribute it
 *       freely, subject to the following restrictions:
 *       1. The origin of this software must not be misrepresented; you must not
 *          claim that you wrote the original software. If you use this software in
 *          a product, an acknowledgment in the product documentation would be
 *          appreciated but is not required.
 *       2. Altered source versions must be plainly marked as such, and must not
 *          be misrepresented as being the original software.
 *       3. This notice may not be removed or altered from any source distribution.
 *   - Adjustments for lcc/IR4th: removed cc65 __fastcall__ qualifiers, replaced
 *     _seterrno() with errno assignment, added C __swap() for qsort, and used
 *     (const unsigned char *) arithmetic in bsearch instead of (int) casts.
 */

#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int errno = 0;

#ifdef __IR4_16X24__
extern unsigned char *__c_heap_start(void);
extern void *__c_memset(void *dst, int val, unsigned int len);
extern void *__c_memcpy(void *dst, const void *src, unsigned int len);
extern int __c_memcmp(const void *a, const void *b, unsigned int len);
extern unsigned int __c_strlen(const char *s);

typedef struct __c_hdr24 {
    size_t size; /* total block size including 8-byte header */
    struct __c_hdr24 *next;
} __c_hdr24_t;

#define __C_HDR24_SZ 8UL

static unsigned char *__c_brk24 = NULL;
static __c_hdr24_t *__c_free_list24 = NULL;

void *memset(void *dst, int val, size_t len) {
    unsigned char *p = (unsigned char *)dst;
    while (len > 0UL) {
        unsigned int chunk = len > 16384UL ? 16384U : (unsigned int)len;
        __c_memset(p, val, chunk);
        p += chunk;
        len -= (size_t)chunk;
    }
    return dst;
}

void *__c_memcpy_l(void *dst, const void *src, size_t len) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (len > 0UL) {
        unsigned int chunk = len > 16384UL ? 16384U : (unsigned int)len;
        __c_memcpy(d, s, chunk);
        d += chunk;
        s += chunk;
        len -= (size_t)chunk;
    }
    return dst;
}

void *malloc(size_t bytes) {
    size_t pay = (bytes < 8UL) ? 8UL : ((bytes + 7UL) & ~7UL);
    size_t need = __C_HDR24_SZ + pay;
    __c_hdr24_t *prev = NULL;
    __c_hdr24_t *cur;

    if (__c_brk24 == NULL) {
        __c_brk24 = __c_heap_start();
    }
    cur = __c_free_list24;
    while (cur != NULL) {
        if (cur->size >= need) {
            __c_hdr24_t *nxt = cur->next;
            size_t rem = cur->size - need;
            if (rem >= (__C_HDR24_SZ + 8UL)) {
                __c_hdr24_t *split = (__c_hdr24_t *)((unsigned char *)cur + need);
                split->size = rem;
                split->next = nxt;
                cur->size = need;
                nxt = split;
            }
            if (prev == NULL) {
                __c_free_list24 = nxt;
            } else {
                prev->next = nxt;
            }
            return (void *)((unsigned char *)cur + __C_HDR24_SZ);
        }
        prev = cur;
        cur = cur->next;
    }
    cur = (__c_hdr24_t *)__c_brk24;
    __c_brk24 += need;
    cur->size = need;
    return (void *)((unsigned char *)cur + __C_HDR24_SZ);
}

void __c_free24(void *ptr) {
    __c_hdr24_t *blk;
    __c_hdr24_t *prev = NULL;
    __c_hdr24_t *cur;

    if (ptr == NULL) {
        return;
    }
    blk = (__c_hdr24_t *)((unsigned char *)ptr - __C_HDR24_SZ);
    cur = __c_free_list24;
    while (cur != NULL && (unsigned char *)cur < (unsigned char *)blk) {
        prev = cur;
        cur = cur->next;
    }
    blk->next = cur;
    if (prev == NULL) {
        __c_free_list24 = blk;
    } else {
        prev->next = blk;
    }
    if (cur != NULL && ((unsigned char *)blk + blk->size) == (unsigned char *)cur) {
        blk->size += cur->size;
        blk->next = cur->next;
    }
    if (prev != NULL && ((unsigned char *)prev + prev->size) == (unsigned char *)blk) {
        prev->size += blk->size;
        prev->next = blk->next;
    }
}

void *realloc(void *ptr, size_t size) {
    __c_hdr24_t *blk;
    size_t old_pay;
    void *newp;

    if (ptr == NULL) {
        return malloc(size);
    }
    if (size == 0UL) {
        __c_free24(ptr);
        return NULL;
    }
    blk = (__c_hdr24_t *)((unsigned char *)ptr - __C_HDR24_SZ);
    old_pay = blk->size - __C_HDR24_SZ;
    if (old_pay >= size) {
        return ptr;
    }
    newp = malloc(size);
    if (newp != NULL) {
        memcpy(newp, ptr, old_pay);
        __c_free24(ptr);
    }
    return newp;
}

int __c_memcmp_l(const void *a, const void *b, size_t len) {
    const unsigned char *pa = (const unsigned char *)a;
    const unsigned char *pb = (const unsigned char *)b;
    while (len > 0UL) {
        unsigned int chunk = len > 16384UL ? 16384U : (unsigned int)len;
        int d = __c_memcmp(pa, pb, chunk);
        if (d != 0) {
            return d;
        }
        pa += chunk;
        pb += chunk;
        len -= (size_t)chunk;
    }
    return 0;
}

size_t strlen(const char *s) {
    return (size_t)__c_strlen(s);
}
#endif

/* --- ctype.h ------------------------------------------------------------ */

int isupper(int c) { return c >= 'A' && c <= 'Z'; }
int islower(int c) { return c >= 'a' && c <= 'z'; }
int isalpha(int c) { return isupper(c) || islower(c); }
int isdigit(int c) { return c >= '0' && c <= '9'; }
int isalnum(int c) { return isalpha(c) || isdigit(c); }
int isxdigit(int c) {
    return isdigit(c) || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
}
int isspace(int c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}
int iscntrl(int c) { return (c >= 0 && c < 32) || c == 127; }
int isprint(int c) { return c >= 32 && c <= 126; }
int isgraph(int c) { return c >= 33 && c <= 126; }
int ispunct(int c) { return isgraph(c) && !isalnum(c); }
int tolower(int c) { return isupper(c) ? c + ('a' - 'A') : c; }
int toupper(int c) { return islower(c) ? c - ('a' - 'A') : c; }

/* --- string.h ----------------------------------------------------------- */

void *memchr(const void *s, int c, size_t n) {
    const unsigned char *p = (const unsigned char *)s;
    unsigned char uc = (unsigned char)c;
    while (n > 0) {
        if (*p == uc) return (void *)p;
        p++;
        n--;
    }
    return NULL;
}

int strncmp(const char *a, const char *b, size_t n) {
    while (n > 0) {
        unsigned char ca = (unsigned char)*a++;
        unsigned char cb = (unsigned char)*b++;
        if (ca != cb) return (int)ca - (int)cb;
        if (ca == '\0') return 0;
        n--;
    }
    return 0;
}

char *strncpy(char *dst, const char *src, size_t n) {
    char *d = dst;
    while (n > 0 && *src != '\0') {
        *d++ = *src++;
        n--;
    }
    while (n > 0) {
        *d++ = '\0';
        n--;
    }
    return dst;
}

char *strcat(char *dst, const char *src) {
    char *d = dst;
    while (*d != '\0') d++;
    while ((*d++ = *src++) != '\0') ;
    return dst;
}

char *strncat(char *dst, const char *src, size_t n) {
    char *d = dst;
    while (*d != '\0') d++;
    while (n > 0 && *src != '\0') {
        *d++ = *src++;
        n--;
    }
    *d = '\0';
    return dst;
}

char *strchr(const char *s, int c) {
    char ch = (char)c;
    for (;;) {
        if (*s == ch) return (char *)s;
        if (*s == '\0') return NULL;
        s++;
    }
}

char *strrchr(const char *s, int c) {
    char ch = (char)c;
    const char *last = NULL;
    for (;;) {
        if (*s == ch) last = s;
        if (*s == '\0') return (char *)last;
        s++;
    }
}

char *strstr(const char *haystack, const char *needle) {
    size_t nlen = strlen(needle);
    if (nlen == 0) return (char *)haystack;
    while (*haystack != '\0') {
        if (*haystack == *needle && strncmp(haystack, needle, nlen) == 0) {
            return (char *)haystack;
        }
        haystack++;
    }
    return NULL;
}

/* From cc65 libsrc/common/strtok.c (Ullrich von Bassewitz) */
static char *strtok_last = 0;

char *strtok(char *s1, const char *s2) {
    char c;
    char *start;

    if (s1 == 0) {
        s1 = strtok_last;
    }
    if (*s1 == '\0') {
        return 0;
    }
    while ((c = *s1) && strchr(s2, c) != 0) {
        ++s1;
    }
    if (c == '\0') {
        strtok_last = s1;
        return 0;
    }
    start = s1;
    while ((c = *s1) && strchr(s2, c) == 0) {
        ++s1;
    }
    if (c == '\0') {
        strtok_last = s1;
    } else {
        *s1 = '\0';
        strtok_last = s1 + 1;
    }
    return start;
}

/* --- stdlib.h ----------------------------------------------------------- */

void *calloc(size_t nmemb, size_t size) {
    size_t total = nmemb * size;
    void *p = malloc(total);
    if (p) memset(p, 0, total);
    return p;
}

long labs(long n) {
    return n < 0 ? -n : n;
}

int atoi(const char *s) {
    return (int)strtol(s, NULL, 10);
}

long atol(const char *s) {
    return strtol(s, NULL, 10);
}

double strtod(const char *nptr, char **endptr) {
    const char *s = nptr;
    unsigned long mant = 0UL;
    int ndig = 0;
    int dec_exp = 0;
    double val;
    int neg = 0;
    int any = 0;
    int e;

    while (isspace((unsigned char)*s)) {
        s++;
    }
    if (*s == '-') {
        neg = 1;
        s++;
    } else if (*s == '+') {
        s++;
    }
    while (isdigit((unsigned char)*s)) {
        int d = *s - '0';
        any = 1;
        if (mant != 0UL || d != 0) {
            if (ndig < 9) {
                mant = mant * 10UL + (unsigned long)d;
                ndig++;
            } else {
                if (ndig == 9 && d >= 5) {
                    mant++;
                }
                ndig++;
                dec_exp++;
            }
        }
        s++;
    }
    if (*s == '.') {
        s++;
        while (isdigit((unsigned char)*s)) {
            int d = *s - '0';
            any = 1;
            if (mant == 0UL && d == 0) {
                dec_exp--;
            } else if (ndig < 9) {
                mant = mant * 10UL + (unsigned long)d;
                ndig++;
                dec_exp--;
            } else {
                if (ndig == 9 && d >= 5) {
                    mant++;
                }
                ndig++;
            }
            s++;
        }
    }
    if (!any) {
        if (endptr != NULL) {
            *endptr = (char *)nptr;
        }
        return 0.0;
    }
    if (*s == 'e' || *s == 'E') {
        const char *esave = s;
        int exp_neg = 0;
        int exp_val = 0;
        s++;
        if (*s == '-') {
            exp_neg = 1;
            s++;
        } else if (*s == '+') {
            s++;
        }
        if (isdigit((unsigned char)*s)) {
            while (isdigit((unsigned char)*s)) {
                if (exp_val < 1000) {
                    exp_val = exp_val * 10 + (*s - '0');
                }
                s++;
            }
            dec_exp += exp_neg ? -exp_val : exp_val;
        } else {
            s = esave;
        }
    }
    if (endptr != NULL) {
        *endptr = (char *)s;
    }
    if (mant == 0UL) {
        return neg ? -0.0 : 0.0;
    }
    val = (double)(int)(mant >> 15) * 32768.0 + (double)(int)(mant & 0x7FFFUL);
    e = dec_exp < 0 ? -dec_exp : dec_exp;
    while (e > 0) {
        int c = e > 10 ? 10 : e;
        double p10 = 1.0;
        int k;
        for (k = 0; k < c; k++) {
            p10 *= 10.0;
        }
        if (dec_exp < 0) {
            val /= p10;
        } else {
            val *= p10;
        }
        e -= c;
    }
    return neg ? -val : val;
}

static unsigned long rand_state = 1UL;

void srand(unsigned int seed) {
    rand_state = (unsigned long)seed;
}

int rand(void) {
    rand_state = rand_state * 1103515245UL + 12345UL;
    return (int)((rand_state >> 16) & 0x7FFFUL);
}

/* From cc65 libsrc/common/strtol.c (adjusted for standard C89 / lcc) */
long strtol(const char *nptr, char **endptr, int base) {
    const char *S = nptr;
    unsigned long Val = 0;
    unsigned char Minus = 0;
    unsigned char Ovf = 0;
    unsigned CvtCount = 0;
    unsigned char DigitVal;
    unsigned long MaxVal;
    unsigned char MaxDigit;

    while (isspace(*S)) {
        ++S;
    }

    switch (*S) {
    case '-':
        Minus = 1;
        /* FALLTHROUGH */
    case '+':
        ++S;
    }

    if (base == 0) {
        if (*S == '0') {
            ++S;
            if ((*S == 'x' || *S == 'X') && isxdigit((unsigned char)S[1])) {
                ++S;
                base = 16;
            } else {
                base = 8;
                ++CvtCount;
            }
        } else {
            base = 10;
        }
    } else if (base == 16 && *S == '0' && (S[1] == 'x' || S[1] == 'X') &&
               isxdigit((unsigned char)S[2])) {
        S += 2;
    }

    {
        unsigned long umax = 0;
        umax = ~umax;
        MaxVal = umax >> 1;
        if (Minus) {
            MaxVal += 1UL;
        }
    }
    MaxDigit = (unsigned char)(MaxVal % (unsigned long)base);
    MaxVal /= (unsigned long)base;

    while (1) {
        if (isdigit(*S)) {
            DigitVal = (unsigned char)(*S - '0');
        } else if (isupper(*S)) {
            DigitVal = (unsigned char)(*S - ('A' - 10));
        } else if (islower(*S)) {
            DigitVal = (unsigned char)(*S - ('a' - 10));
        } else {
            break;
        }

        if ((int)DigitVal >= base) {
            break;
        }

        if (Val > MaxVal || (Val == MaxVal && DigitVal > MaxDigit)) {
            Ovf = 1;
        }

        if (Ovf == 0) {
            Val = (Val * (unsigned long)base) + (unsigned long)DigitVal;
            ++CvtCount;
        }
        ++S;
    }

    if (endptr) {
        *endptr = (char *)(CvtCount > 0 ? S : nptr);
    }

    if (Ovf) {
        unsigned long umax = 0;
        long lmax;
        umax = ~umax;
        lmax = (long)(umax >> 1);
        errno = ERANGE;
        return Minus ? (-lmax - 1L) : lmax;
    }

    return Minus ? -(long)Val : (long)Val;
}

/* From cc65 libsrc/common/strtoul.c (adjusted for standard C89 / lcc) */
unsigned long strtoul(const char *nptr, char **endptr, int base) {
    const char *S = nptr;
    unsigned long Val = 0;
    unsigned char Minus = 0;
    unsigned char Ovf = 0;
    unsigned CvtCount = 0;
    unsigned char DigitVal;
    unsigned long MaxVal;
    unsigned char MaxDigit;

    while (isspace(*S)) {
        ++S;
    }

    switch (*S) {
    case '-':
        Minus = 1;
        /* FALLTHROUGH */
    case '+':
        ++S;
    }

    if (base == 0) {
        if (*S == '0') {
            ++S;
            if ((*S == 'x' || *S == 'X') && isxdigit((unsigned char)S[1])) {
                ++S;
                base = 16;
            } else {
                base = 8;
                ++CvtCount;
            }
        } else {
            base = 10;
        }
    } else if (base == 16 && *S == '0' && (S[1] == 'x' || S[1] == 'X') &&
               isxdigit((unsigned char)S[2])) {
        S += 2;
    }

    MaxVal = 0;
    MaxVal = ~MaxVal;
    MaxDigit = (unsigned char)(MaxVal % (unsigned long)base);
    MaxVal /= (unsigned long)base;

    while (1) {
        if (isdigit(*S)) {
            DigitVal = (unsigned char)(*S - '0');
        } else if (isupper(*S)) {
            DigitVal = (unsigned char)(*S - ('A' - 10));
        } else if (islower(*S)) {
            DigitVal = (unsigned char)(*S - ('a' - 10));
        } else {
            break;
        }

        if ((int)DigitVal >= base) {
            break;
        }

        if (Val > MaxVal || (Val == MaxVal && DigitVal > MaxDigit)) {
            Ovf = 1;
        }

        if (Ovf == 0) {
            Val = (Val * (unsigned long)base) + (unsigned long)DigitVal;
            ++CvtCount;
        }
        ++S;
    }

    if (endptr) {
        *endptr = (char *)(CvtCount > 0 ? S : nptr);
    }

    if (Ovf) {
        unsigned long umax = 0;
        errno = ERANGE;
        return ~umax;
    }

    return Minus ? (unsigned long)(-(long)Val) : Val;
}

/* From cc65 libsrc/common/qsort.c (Ullrich von Bassewitz, Greg King; adjusted for C89) */
static void __c_swap(unsigned char *a, unsigned char *b, size_t size) {
    while (size > 0) {
        unsigned char t = *a;
        *a++ = *b;
        *b++ = t;
        size--;
    }
}

static void QuickSort(unsigned char *Base, int Lo, int Hi, size_t Size,
                      int (*Compare)(const void *, const void *)) {
    int I, J;

    while (Hi > Lo) {
        I = Lo + (int)Size;
        J = Hi;
        while (I <= J) {
            while (I <= J && Compare(Base + Lo, Base + I) >= 0) {
                I += (int)Size;
            }
            while (I <= J && Compare(Base + Lo, Base + J) < 0) {
                J -= (int)Size;
            }
            if (I <= J) {
                __c_swap(Base + I, Base + J, Size);
                I += (int)Size;
                J -= (int)Size;
            }
        }
        if (J != Lo) {
            __c_swap(Base + J, Base + Lo, Size);
        }
        if (((unsigned)J) * 2 > (unsigned)(Hi + Lo)) {
            QuickSort(Base, J + (int)Size, Hi, Size, Compare);
            Hi = J - (int)Size;
        } else {
            QuickSort(Base, Lo, J - (int)Size, Size, Compare);
            Lo = J + (int)Size;
        }
    }
}

void qsort(void *base, size_t nmemb, size_t size,
           int (*compare)(const void *, const void *)) {
    if (nmemb > 1) {
        QuickSort((unsigned char *)base, 0, (int)((nmemb - 1) * size), size, compare);
    }
}

/* From cc65 libsrc/common/bsearch.c (Ullrich von Bassewitz, Greg King; adjusted for C89) */
void *bsearch(const void *key, const void *base, size_t n, size_t size,
              int (*cmp)(const void *, const void *)) {
    int current;
    int result;
    int found = 0;
    int first = 0;
    int last = (int)n - 1;
    const unsigned char *b = (const unsigned char *)base;

    while (first <= last) {
        current = (last + first) / 2;
        result = cmp((const void *)(b + (size_t)current * size), key);
        if (result < 0) {
            first = current + 1;
        } else {
            last = current - 1;
            if (result == 0) {
                found = 1;
            }
        }
    }

    return (void *)(found ? (b + (size_t)first * size) : 0);
}

/* --- assert.h & time.h -------------------------------------------------- */

void abort(void) {
    exit(1);
}

#ifndef __IR4_16X24__
void *realloc(void *ptr, size_t size) {
    void *newp;
    if (ptr == NULL) {
        return malloc(size);
    }
    if (size == 0) {
        free(ptr);
        return NULL;
    }
    newp = malloc(size);
    if (newp != NULL) {
        memcpy(newp, ptr, size);
        free(ptr);
    }
    return newp;
}
#endif

void __c_assert_fail(const char *expr, const char *file, int line) {
    fprintf(stderr, "Assertion failed: %s, file %s, line %d\n", expr, file, line);
    abort();
}

clock_t clock(void) {
    return (clock_t)0;
}

time_t time(time_t *t) {
    if (t != NULL) {
        *t = (time_t)-1;
    }
    return (time_t)-1;
}

/* --- stdio.h (FILE * streams & formatted I/O) --------------------------- */

extern int __c_fsopen(const char *path, int len, int mode);
extern int __c_fsclose(int fd);
extern int __c_fsread(int fd, void *buf, int len);
extern int __c_fswrite(int fd, const void *buf, int len);
#ifdef __IR4_16__
extern int __c_fsseek32(int fd, long pos);
extern long __c_fspos32(int fd);
extern long __c_fssize32(int fd);
#define __C_FSSEEK __c_fsseek32
#define __C_FSPOS  __c_fspos32
#define __C_FSSIZE __c_fssize32
#else
extern int __c_fsseek(int fd, long pos);
extern long __c_fspos(int fd);
extern long __c_fssize(int fd);
#define __C_FSSEEK __c_fsseek
#define __C_FSPOS  __c_fspos
#define __C_FSSIZE __c_fssize
#endif
extern int __c_fsflush(int fd);
extern int __c_fsdelete(const char *path, int len);
extern int __c_fsrename(const char *oldp, int oldlen, const char *newp, int newlen);

#define _F_OPEN  1
#define _F_READ  2
#define _F_WRITE 4
#define _F_TTY   8

#define _FSMODE_READ      0
#define _FSMODE_WRITE     1
#define _FSMODE_APPEND    2
#define _FSMODE_READWRITE 3

FILE __c_iob[3] = {
    { -1, _F_OPEN | _F_READ  | _F_TTY, 0, 0, EOF },
    { -2, _F_OPEN | _F_WRITE | _F_TTY, 0, 0, EOF },
    { -3, _F_OPEN | _F_WRITE | _F_TTY, 0, 0, EOF }
};

static FILE __c_files[FOPEN_MAX];

static FILE *__c_alloc_file(void) {
    int i;
    for (i = 0; i < FOPEN_MAX; i++) {
        if ((__c_files[i].flags & _F_OPEN) == 0) {
            return &__c_files[i];
        }
    }
    return NULL;
}

static int __c_parse_mode(const char *mode, int *flags_out) {
    int plus = 0;
    const char *p;
    int flags = 0;
    int fsmode;

    if (mode == NULL || *mode == '\0') {
        return -1;
    }
    for (p = mode + 1; *p != '\0'; p++) {
        if (*p == '+') {
            plus = 1;
        }
    }
    if (*mode == 'r') {
        flags = plus ? (_F_READ | _F_WRITE) : _F_READ;
        fsmode = plus ? _FSMODE_READWRITE : _FSMODE_READ;
    } else if (*mode == 'w') {
        flags = plus ? (_F_READ | _F_WRITE) : _F_WRITE;
        fsmode = _FSMODE_WRITE;
    } else if (*mode == 'a') {
        flags = plus ? (_F_READ | _F_WRITE) : _F_WRITE;
        fsmode = _FSMODE_APPEND;
    } else {
        return -1;
    }
    *flags_out = flags;
    return fsmode;
}

FILE *__c_fopen(const char *path, const char *mode) {
    int flags = 0;
    int fsmode;
    int fd;
    FILE *fp;

    if (path == NULL) {
        errno = EINVAL;
        return NULL;
    }
    fsmode = __c_parse_mode(mode, &flags);
    if (fsmode < 0) {
        errno = EINVAL;
        return NULL;
    }
    fp = __c_alloc_file();
    if (fp == NULL) {
        errno = ENOMEM;
        return NULL;
    }
    fd = __c_fsopen(path, (int)strlen(path), fsmode);
    if (fd < 0) {
        errno = ENOENT;
        return NULL;
    }
    fp->fd = fd;
    fp->flags = _F_OPEN | flags;
    fp->eof = 0;
    fp->err = 0;
    fp->unget = EOF;
    return fp;
}

int __c_fclose(FILE *fp) {
    int rc = 0;
    if (fp == NULL || (fp->flags & _F_OPEN) == 0) {
        return EOF;
    }
    if ((fp->flags & _F_TTY) == 0) {
        rc = __c_fsclose(fp->fd);
        fp->flags = 0;
        fp->fd = -1;
    }
    return rc < 0 ? EOF : 0;
}

FILE *__c_freopen(const char *path, const char *mode, FILE *fp) {
    FILE *nfp;
    if (fp == NULL) {
        return NULL;
    }
    if ((fp->flags & _F_TTY) == 0 && (fp->flags & _F_OPEN) != 0) {
        __c_fclose(fp);
    }
    if (path == NULL) {
        return fp;
    }
    nfp = __c_fopen(path, mode);
    if (nfp == NULL) {
        return NULL;
    }
    memcpy(fp, nfp, sizeof(FILE));
    nfp->flags = 0;
    nfp->fd = -1;
    return fp;
}

int __c_fflush(FILE *fp) {
    if (fp == NULL) {
        int i;
        int rc = 0;
        for (i = 0; i < FOPEN_MAX; i++) {
            if ((__c_files[i].flags & (_F_OPEN | _F_WRITE)) == (_F_OPEN | _F_WRITE)) {
                if (__c_fsflush(__c_files[i].fd) < 0) {
                    __c_files[i].err = 1;
                    rc = EOF;
                }
            }
        }
        return rc;
    }
    if ((fp->flags & _F_TTY) != 0) {
        return 0;
    }
    if (__c_fsflush(fp->fd) < 0) {
        fp->err = 1;
        return EOF;
    }
    return 0;
}

int fgetc(FILE *fp) {
    unsigned char ch;
    int n;

    if (fp == NULL || (fp->flags & _F_READ) == 0) {
        return EOF;
    }
    if (fp->unget != EOF) {
        int c = fp->unget;
        fp->unget = EOF;
        return c;
    }
    if ((fp->flags & _F_TTY) != 0) {
        return __c_getchar();
    }
    n = __c_fsread(fp->fd, &ch, 1);
    if (n < 0) {
        fp->err = 1;
        return EOF;
    }
    if (n == 0) {
        fp->eof = 1;
        return EOF;
    }
    return (int)ch;
}

int ungetc(int c, FILE *fp) {
    if (fp == NULL || c == EOF || fp->unget != EOF) {
        return EOF;
    }
    fp->unget = (unsigned char)c;
    fp->eof = 0;
    return fp->unget;
}

char *fgets(char *s, int n, FILE *fp) {
    int i = 0;
    int c;

    if (s == NULL || n <= 0 || fp == NULL) {
        return NULL;
    }
    while (i < n - 1) {
        c = fgetc(fp);
        if (c == EOF) {
            if (i == 0) {
                return NULL;
            }
            break;
        }
        s[i++] = (char)c;
        if (c == '\n') {
            break;
        }
    }
    s[i] = '\0';
    return s;
}

int fputc(int c, FILE *fp) {
    unsigned char ch = (unsigned char)c;

    if (fp == NULL || (fp->flags & _F_WRITE) == 0) {
        return EOF;
    }
    if ((fp->flags & _F_TTY) != 0) {
        __c_putchar((int)ch);
        return (int)ch;
    }
    if (__c_fswrite(fp->fd, &ch, 1) != 1) {
        fp->err = 1;
        return EOF;
    }
    return (int)ch;
}

int fputs(const char *s, FILE *fp) {
    size_t len;
    if (s == NULL || fp == NULL) {
        return EOF;
    }
    len = strlen(s);
    if ((fp->flags & _F_TTY) != 0) {
        while (*s != '\0') {
            __c_putchar((unsigned char)*s++);
        }
        return 0;
    }
    return __c_fwrite(s, 1, len, fp) == len ? 0 : EOF;
}

size_t __c_fread(void *ptr, size_t size, size_t nmemb, FILE *fp) {
    size_t total;
    size_t done = 0;
    unsigned char *dst = (unsigned char *)ptr;

    if (ptr == NULL || fp == NULL || size == 0 || nmemb == 0) {
        return 0;
    }
    if ((fp->flags & _F_READ) == 0) {
        fp->err = 1;
        return 0;
    }
    total = size * nmemb;
    if (fp->unget != EOF && total > 0) {
        *dst++ = (unsigned char)fp->unget;
        fp->unget = EOF;
        done = 1;
    }
    if ((fp->flags & _F_TTY) != 0) {
        while (done < total) {
            int c = __c_getchar();
            if (c == EOF) {
                fp->eof = 1;
                break;
            }
            *dst++ = (unsigned char)c;
            done++;
        }
        return done / size;
    }
    while (done < total) {
        size_t rem = total - done;
        int chunk = rem > 16384U ? 16384 : (int)rem;
        int n = __c_fsread(fp->fd, dst, chunk);
        if (n < 0) {
            fp->err = 1;
            break;
        }
        if (n == 0) {
            fp->eof = 1;
            break;
        }
        dst += n;
        done += (size_t)n;
    }
    return done / size;
}

size_t __c_fwrite(const void *ptr, size_t size, size_t nmemb, FILE *fp) {
    size_t total;
    size_t done = 0;
    const unsigned char *src = (const unsigned char *)ptr;

    if (ptr == NULL || fp == NULL || size == 0 || nmemb == 0) {
        return 0;
    }
    if ((fp->flags & _F_WRITE) == 0) {
        fp->err = 1;
        return 0;
    }
    total = size * nmemb;
    if ((fp->flags & _F_TTY) != 0) {
        while (done < total) {
            __c_putchar((int)src[done++]);
        }
        return nmemb;
    }
    while (done < total) {
        size_t rem = total - done;
        int chunk = rem > 16384U ? 16384 : (int)rem;
        int n = __c_fswrite(fp->fd, src, chunk);
        if (n <= 0) {
            fp->err = 1;
            break;
        }
        src += n;
        done += (size_t)n;
    }
    return done / size;
}

int __c_fseek(FILE *fp, long offset, int whence) {
    long target;

    if (fp == NULL || (fp->flags & _F_TTY) != 0 || (fp->flags & _F_OPEN) == 0) {
        return -1;
    }
    if (whence == SEEK_SET) {
        target = offset;
    } else if (whence == SEEK_CUR) {
        long cur = __C_FSPOS(fp->fd);
        if (cur < 0) {
            return -1;
        }
        target = cur + offset;
        if (fp->unget != EOF) {
            target -= 1;
        }
    } else if (whence == SEEK_END) {
        long endp = __C_FSSIZE(fp->fd);
        if (endp < 0) {
            return -1;
        }
        target = endp + offset;
    } else {
        errno = EINVAL;
        return -1;
    }
    if (target < 0) {
        errno = EINVAL;
        return -1;
    }
    if (__C_FSSEEK(fp->fd, target) < 0) {
        fp->err = 1;
        return -1;
    }
    fp->unget = EOF;
    fp->eof = 0;
    return 0;
}

long __c_ftell(FILE *fp) {
    long pos;
    if (fp == NULL || (fp->flags & _F_TTY) != 0 || (fp->flags & _F_OPEN) == 0) {
        return -1L;
    }
    pos = __C_FSPOS(fp->fd);
    if (pos < 0) {
        return -1L;
    }
    if (fp->unget != EOF && pos > 0) {
        pos -= 1;
    }
    return pos;
}

void rewind(FILE *fp) {
    if (fp != NULL) {
        __c_fseek(fp, 0L, SEEK_SET);
        fp->err = 0;
    }
}

int feof(FILE *fp) {
    return fp != NULL ? fp->eof : 0;
}

int ferror(FILE *fp) {
    return fp != NULL ? fp->err : 0;
}

void clearerr(FILE *fp) {
    if (fp != NULL) {
        fp->eof = 0;
        fp->err = 0;
    }
}

int __c_remove(const char *path) {
    if (path == NULL) {
        return -1;
    }
    return __c_fsdelete(path, (int)strlen(path));
}

int __c_rename(const char *oldpath, const char *newpath) {
    if (oldpath == NULL || newpath == NULL) {
        return -1;
    }
    return __c_fsrename(oldpath, (int)strlen(oldpath), newpath, (int)strlen(newpath));
}

void perror(const char *s) {
    if (s != NULL && *s != '\0') {
        fprintf(stderr, "%s: error %d\n", s, errno);
    } else {
        fprintf(stderr, "error %d\n", errno);
    }
}

struct __c_fmt_ctx {
    FILE *fp;
    char *buf;
    int count;
};

static void __c_fmt_emit_file(char c, void *raw) {
    struct __c_fmt_ctx *ctx = (struct __c_fmt_ctx *)raw;
    fputc((unsigned char)c, ctx->fp);
    ctx->count++;
}

static void __c_fmt_emit_buf(char c, void *raw) {
    struct __c_fmt_ctx *ctx = (struct __c_fmt_ctx *)raw;
    ctx->buf[ctx->count++] = c;
}

static void __c_fmt_pad(void (*emit)(char, void *), void *ctx, char ch, int n) {
    while (n-- > 0) {
        emit(ch, ctx);
    }
}

static int __c_fmt_uint(char *tmp, unsigned long val, int base, int upper) {
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    int n = 0;
    if (val == 0) {
        tmp[n++] = '0';
        return n;
    }
    while (val != 0) {
        tmp[n++] = digits[val % (unsigned long)base];
        val /= (unsigned long)base;
    }
    return n;
}

static void __c_vformat(void (*emit)(char, void *), void *ctx, const char *fmt, va_list ap) {
    char tmp[36];

    while (*fmt != '\0') {
        int left = 0;
        int plus = 0;
        int space = 0;
        int zero = 0;
        int width = 0;
        int prec = -1;
        int is_long = 0;
        char spec;

        if (*fmt != '%') {
            emit(*fmt++, ctx);
            continue;
        }
        fmt++;
        if (*fmt == '%') {
            emit('%', ctx);
            fmt++;
            continue;
        }

        while (*fmt == '-' || *fmt == '+' || *fmt == ' ' || *fmt == '0' || *fmt == '#') {
            if (*fmt == '-') left = 1;
            else if (*fmt == '+') plus = 1;
            else if (*fmt == ' ') space = 1;
            else if (*fmt == '0') zero = 1;
            fmt++;
        }
        if (left) {
            zero = 0;
        }

        if (*fmt == '*') {
            width = va_arg(ap, int);
            if (width < 0) {
                left = 1;
                width = -width;
            }
            fmt++;
        } else {
            while (isdigit((unsigned char)*fmt)) {
                width = width * 10 + (*fmt - '0');
                fmt++;
            }
        }

        if (*fmt == '.') {
            fmt++;
            prec = 0;
            if (*fmt == '*') {
                prec = va_arg(ap, int);
                if (prec < 0) prec = -1;
                fmt++;
            } else {
                while (isdigit((unsigned char)*fmt)) {
                    prec = prec * 10 + (*fmt - '0');
                    fmt++;
                }
            }
        }

        if (*fmt == 'l') {
            is_long = 1;
            fmt++;
        } else if (*fmt == 'h') {
            fmt++;
        }

        spec = *fmt;
        if (spec == '\0') {
            break;
        }
        fmt++;

        if (spec == 'c') {
            char ch = (char)va_arg(ap, int);
            if (!left && width > 1) __c_fmt_pad(emit, ctx, ' ', width - 1);
            emit(ch, ctx);
            if (left && width > 1) __c_fmt_pad(emit, ctx, ' ', width - 1);
        } else if (spec == 's') {
            const char *s = va_arg(ap, const char *);
            int len = 0;
            int i;
            if (s == NULL) s = "(null)";
            while (s[len] != '\0' && (prec < 0 || len < prec)) {
                len++;
            }
            if (!left && width > len) __c_fmt_pad(emit, ctx, ' ', width - len);
            for (i = 0; i < len; i++) {
                emit(s[i], ctx);
            }
            if (left && width > len) __c_fmt_pad(emit, ctx, ' ', width - len);
        } else if (spec == 'd' || spec == 'i' || spec == 'u' ||
                   spec == 'x' || spec == 'X' || spec == 'o' || spec == 'p') {
            unsigned long uval;
            char sign = 0;
            int base = 10;
            int upper = (spec == 'X');
            int len;
            int zeros = 0;
            int total;

            if (spec == 'p') {
                uval = (unsigned long)(size_t)va_arg(ap, void *);
                base = 16;
            } else if (spec == 'd' || spec == 'i') {
                long sval = is_long ? va_arg(ap, long) : (long)va_arg(ap, int);
                if (sval < 0) {
                    sign = '-';
                    uval = (unsigned long)(-sval);
                } else {
                    if (plus) sign = '+';
                    else if (space) sign = ' ';
                    uval = (unsigned long)sval;
                }
            } else {
                uval = is_long ? va_arg(ap, unsigned long) : (unsigned long)va_arg(ap, unsigned int);
                if (spec == 'x' || spec == 'X') base = 16;
                else if (spec == 'o') base = 8;
            }

            if (uval == 0 && prec == 0) {
                len = 0;
            } else {
                len = __c_fmt_uint(tmp, uval, base, upper);
            }
            if (prec > len) {
                zeros = prec - len;
            }
            total = len + zeros + (sign ? 1 : 0) + (spec == 'p' ? 2 : 0);

            if (!left && !zero && width > total) {
                __c_fmt_pad(emit, ctx, ' ', width - total);
            }
            if (sign) {
                emit(sign, ctx);
            }
            if (spec == 'p') {
                emit('0', ctx);
                emit('x', ctx);
            }
            if (!left && zero && prec < 0 && width > total) {
                __c_fmt_pad(emit, ctx, '0', width - total);
            }
            __c_fmt_pad(emit, ctx, '0', zeros);
            while (len-- > 0) {
                emit(tmp[len], ctx);
            }
            if (left && width > total) {
                __c_fmt_pad(emit, ctx, ' ', width - total);
            }
        } else {
            emit('%', ctx);
            emit(spec, ctx);
        }
    }
}

int vfprintf(FILE *fp, const char *fmt, va_list ap) {
    struct __c_fmt_ctx ctx;
    if (fp == NULL || fmt == NULL) {
        return -1;
    }
    ctx.fp = fp;
    ctx.buf = NULL;
    ctx.count = 0;
    __c_vformat(__c_fmt_emit_file, &ctx, fmt, ap);
    return ctx.count;
}

int fprintf(FILE *fp, const char *fmt, ...) {
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vfprintf(fp, fmt, ap);
    va_end(ap);
    return n;
}

int vprintf(const char *fmt, va_list ap) {
    return vfprintf(stdout, fmt, ap);
}

int __c_printf(const char *fmt, ...) {
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vfprintf(stdout, fmt, ap);
    va_end(ap);
    return n;
}

int vsprintf(char *buf, const char *fmt, va_list ap) {
    struct __c_fmt_ctx ctx;
    if (buf == NULL || fmt == NULL) {
        return -1;
    }
    ctx.fp = NULL;
    ctx.buf = buf;
    ctx.count = 0;
    __c_vformat(__c_fmt_emit_buf, &ctx, fmt, ap);
    buf[ctx.count] = '\0';
    return ctx.count;
}

int sprintf(char *buf, const char *fmt, ...) {
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsprintf(buf, fmt, ap);
    va_end(ap);
    return n;
}
