#ifndef _STDIO_H
#define _STDIO_H

#include <stdarg.h>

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

#define EOF (-1)
#define BUFSIZ 512
#define FILENAME_MAX 128
#define FOPEN_MAX 16

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

typedef struct __c_FILE {
    int fd;
    int flags;
    int eof;
    int err;
    int unget;
} FILE;

extern FILE __c_iob[3];
#define stdin  (&__c_iob[0])
#define stdout (&__c_iob[1])
#define stderr (&__c_iob[2])

extern int __c_putchar(int c);
#define putchar(c) __c_putchar(c)
extern int __c_getchar(void);
#define getchar() __c_getchar()
extern int puts(const char *s);
extern int __c_printf(const char *fmt, ...);
#define printf __c_printf

/* File & stream operations (prefixed where needed to avoid arm64 host libc clashes) */
extern FILE *__c_fopen(const char *path, const char *mode);
extern FILE *__c_freopen(const char *path, const char *mode, FILE *fp);
extern int __c_fclose(FILE *fp);
extern int __c_fflush(FILE *fp);
extern size_t __c_fread(void *ptr, size_t size, size_t nmemb, FILE *fp);
extern size_t __c_fwrite(const void *ptr, size_t size, size_t nmemb, FILE *fp);
extern int __c_fseek(FILE *fp, long offset, int whence);
extern long __c_ftell(FILE *fp);
extern int __c_remove(const char *path);
extern int __c_rename(const char *oldpath, const char *newpath);

#define fopen   __c_fopen
#define freopen __c_freopen
#define fclose  __c_fclose
#define fflush  __c_fflush
#define fread   __c_fread
#define fwrite  __c_fwrite
#define fseek   __c_fseek
#define ftell   __c_ftell
#define remove  __c_remove
#define rename  __c_rename

extern int fgetc(FILE *fp);
extern char *fgets(char *s, int n, FILE *fp);
extern int fputc(int c, FILE *fp);
extern int fputs(const char *s, FILE *fp);
extern int ungetc(int c, FILE *fp);
extern void rewind(FILE *fp);
extern int feof(FILE *fp);
extern int ferror(FILE *fp);
extern void clearerr(FILE *fp);
extern void perror(const char *s);

#define getc(fp) fgetc(fp)
#define putc(c, fp) fputc((c), (fp))

extern int vfprintf(FILE *fp, const char *fmt, va_list ap);
extern int fprintf(FILE *fp, const char *fmt, ...);
extern int vprintf(const char *fmt, va_list ap);
extern int vsprintf(char *buf, const char *fmt, va_list ap);
extern int sprintf(char *buf, const char *fmt, ...);

#endif
