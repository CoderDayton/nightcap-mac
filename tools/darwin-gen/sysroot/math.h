// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Darwin's <math.h> for building Mach-O code: Apple doesn't publish Libm's
// headers. Classification values are Darwin's, which differ from glibc's.

#ifndef _NIGHTCAP_MATH_H
#define _NIGHTCAP_MATH_H

#include <sys/cdefs.h>

__BEGIN_DECLS

typedef float float_t;
typedef double double_t;

#define HUGE_VAL __builtin_huge_val()
#define HUGE_VALF __builtin_huge_valf()
#define HUGE_VALL __builtin_huge_vall()
#define INFINITY __builtin_inff()
#define NAN __builtin_nanf("0x7fc00000")

#define FP_NAN 1
#define FP_INFINITE 2
#define FP_ZERO 3
#define FP_NORMAL 4
#define FP_SUBNORMAL 5
#define FP_SUPERNORMAL 6

#define FP_ILOGB0 (-2147483647 - 1)
#define FP_ILOGBNAN (-2147483647 - 1)

#define MATH_ERRNO 1
#define MATH_ERREXCEPT 2
#define math_errhandling (__math_errhandling())
extern int __math_errhandling(void);

#define fpclassify(x) __builtin_fpclassify(FP_NAN, FP_INFINITE, FP_NORMAL, FP_SUBNORMAL, FP_ZERO, (x))
#define isfinite(x) __builtin_isfinite(x)
#define isinf(x) __builtin_isinf(x)
#define isnan(x) __builtin_isnan(x)
#define isnormal(x) __builtin_isnormal(x)
#define signbit(x) __builtin_signbit(x)
#define isgreater(x, y) __builtin_isgreater((x), (y))
#define isgreaterequal(x, y) __builtin_isgreaterequal((x), (y))
#define isless(x, y) __builtin_isless((x), (y))
#define islessequal(x, y) __builtin_islessequal((x), (y))
#define islessgreater(x, y) __builtin_islessgreater((x), (y))
#define isunordered(x, y) __builtin_isunordered((x), (y))

// Each name in its double, float (f) and long double (l) forms.
#define __NC_MATH1(n)  \
    double n(double);  \
    float n##f(float); \
    long double n##l(long double);
#define __NC_MATH2(n)         \
    double n(double, double); \
    float n##f(float, float); \
    long double n##l(long double, long double);
#define __NC_MATH_RET(r, n) \
    r n(double);            \
    r n##f(float);          \
    r n##l(long double);

// clang-format off
__NC_MATH1(acos) __NC_MATH1(asin) __NC_MATH1(atan) __NC_MATH2(atan2)
__NC_MATH1(cos) __NC_MATH1(sin) __NC_MATH1(tan)
__NC_MATH1(acosh) __NC_MATH1(asinh) __NC_MATH1(atanh)
__NC_MATH1(cosh) __NC_MATH1(sinh) __NC_MATH1(tanh)
__NC_MATH1(exp) __NC_MATH1(exp2) __NC_MATH1(expm1)
__NC_MATH1(log) __NC_MATH1(log10) __NC_MATH1(log2) __NC_MATH1(log1p) __NC_MATH1(logb)
__NC_MATH1(fabs) __NC_MATH1(cbrt) __NC_MATH2(hypot) __NC_MATH2(pow) __NC_MATH1(sqrt)
__NC_MATH1(erf) __NC_MATH1(erfc) __NC_MATH1(lgamma) __NC_MATH1(tgamma)
__NC_MATH1(ceil) __NC_MATH1(floor) __NC_MATH1(nearbyint) __NC_MATH1(rint) __NC_MATH1(round) __NC_MATH1(trunc)
__NC_MATH2(fmod) __NC_MATH2(remainder) __NC_MATH2(copysign) __NC_MATH2(nextafter)
__NC_MATH2(fdim) __NC_MATH2(fmax) __NC_MATH2(fmin)
__NC_MATH_RET(int, ilogb) __NC_MATH_RET(long, lrint) __NC_MATH_RET(long long, llrint)
__NC_MATH_RET(long, lround) __NC_MATH_RET(long long, llround)
    // clang-format on

    double modf(double, double*);
float modff(float, float*);
long double modfl(long double, long double*);
double ldexp(double, int);
float ldexpf(float, int);
long double ldexpl(long double, int);
double frexp(double, int*);
float frexpf(float, int*);
long double frexpl(long double, int*);
double scalbn(double, int);
float scalbnf(float, int);
long double scalbnl(long double, int);
double scalbln(double, long);
float scalblnf(float, long);
long double scalblnl(long double, long);
double remquo(double, double, int*);
float remquof(float, float, int*);
long double remquol(long double, long double, int*);
double nan(const char*);
float nanf(const char*);
long double nanl(const char*);
double nexttoward(double, long double);
float nexttowardf(float, long double);
long double nexttowardl(long double, long double);
double fma(double, double, double);
float fmaf(float, float, float);
long double fmal(long double, long double, long double);

#undef __NC_MATH1
#undef __NC_MATH2
#undef __NC_MATH_RET

__END_DECLS

#endif
