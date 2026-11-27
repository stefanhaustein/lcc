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

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

int errno = 0;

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
            if (*S == 'x' || *S == 'X') {
                ++S;
                base = 16;
            } else {
                base = 8;
            }
        } else {
            base = 10;
        }
    } else if (base == 16 && *S == '0' && (S[1] == 'x' || S[1] == 'X')) {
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
            if (*S == 'x' || *S == 'X') {
                ++S;
                base = 16;
            } else {
                base = 8;
            }
        } else {
            base = 10;
        }
    } else if (base == 16 && *S == '0' && (S[1] == 'x' || S[1] == 'X')) {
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
