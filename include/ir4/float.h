#ifndef _FLOAT_H
#define _FLOAT_H

/* IEEE-754 single-precision float (32-bit on all IR4th targets) */
#define FLT_RADIX       2
#define FLT_ROUNDS      1

#define FLT_MANT_DIG    24
#define FLT_DIG         6
#define FLT_MIN_EXP     (-125)
#define FLT_MIN_10_EXP  (-37)
#define FLT_MAX_EXP     128
#define FLT_MAX_10_EXP  38
#define FLT_MAX         3.40282347e+38F
#define FLT_MIN         1.17549435e-38F
#define FLT_EPSILON     1.19209290e-07F

/* double matches 32-bit float on 16/32-bit IR4th targets (64-bit on ir4/64) */
#define DBL_MANT_DIG    24
#define DBL_DIG         6
#define DBL_MIN_EXP     (-125)
#define DBL_MIN_10_EXP  (-37)
#define DBL_MAX_EXP     128
#define DBL_MAX_10_EXP  38
#define DBL_MAX         3.40282347e+38
#define DBL_MIN         1.17549435e-38
#define DBL_EPSILON     1.19209290e-07

#define LDBL_MANT_DIG   DBL_MANT_DIG
#define LDBL_DIG        DBL_DIG
#define LDBL_MIN_EXP    DBL_MIN_EXP
#define LDBL_MIN_10_EXP DBL_MIN_10_EXP
#define LDBL_MAX_EXP    DBL_MAX_EXP
#define LDBL_MAX_10_EXP DBL_MAX_10_EXP
#define LDBL_MAX        DBL_MAX
#define LDBL_MIN        DBL_MIN
#define LDBL_EPSILON    DBL_EPSILON

#endif
