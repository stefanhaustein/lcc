#ifndef _ASSERT_H
#define _ASSERT_H

#ifdef NDEBUG
#define assert(ignore) ((void)0)
#else
extern void __c_assert_fail(const char *expr, const char *file, int line);
#define assert(expr) ((expr) ? (void)0 : __c_assert_fail(#expr, __FILE__, __LINE__))
#endif

#endif
