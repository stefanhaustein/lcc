#ifndef _MATH_H
#define _MATH_H

extern double fabs(double x);
extern double sqrt(double x);
extern double sin(double x);
extern double cos(double x);
extern double arctan(double x);
#define atan(x) arctan(x)
extern double atan2(double y, double x);
extern double exp(double x);
extern double ln(double x);
#define log(x) ln(x)
extern int fround(double x);
extern double fint(double x);
extern double frac(double x);
extern double frexp(double x, int *exp);

#endif
