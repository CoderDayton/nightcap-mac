// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// libm and compiler-rt helpers. Their ABI matches the host's, including
// 80-bit long double, so these are the host functions.

#include <math.h>

#include "registry.h"

__extension__ using Int128 = __int128;
__extension__ using UInt128 = unsigned __int128;
__extension__ using ComplexFloat = _Complex float;

extern "C" {
Int128 __divti3(Int128, Int128);
UInt128 __udivti3(UInt128, UInt128);
double __floattidf(Int128);
ComplexFloat __mulsc3(float, float, float, float);
}

namespace nightcap::darwin {
namespace {

using D1 = double(double);
using F1 = float(float);
using D2 = double(double, double);
using F2 = float(float, float);

// Darwin's sincos helpers return {sin, cos}, in xmm0 and xmm1 for doubles
// and packed in xmm0 for floats; these structs get the same classification.
struct SinCos {
    double sin;
    double cos;
};
struct SinCosF {
    float sin;
    float cos;
};

SinCos sincos_stret(double x) {
    SinCos r;
    ::sincos(x, &r.sin, &r.cos);
    return r;
}

SinCosF sincosf_stret(float x) {
    SinCosF r;
    ::sincosf(x, &r.sin, &r.cos);
    return r;
}

}  // namespace

void register_math(loader::HostLibrary& l) {
    define<D1>(l, "_acos", &::acos);
    define<F1>(l, "_acosf", &::acosf);
    define<D1>(l, "_asin", &::asin);
    define<F1>(l, "_asinf", &::asinf);
    define<F1>(l, "_asinhf", &::asinhf);
    define<D1>(l, "_atan", &::atan);
    define<F1>(l, "_atanf", &::atanf);
    define<D2>(l, "_atan2", &::atan2);
    define<F2>(l, "_atan2f", &::atan2f);
    define<D1>(l, "_cbrt", &::cbrt);
    define<F1>(l, "_cbrtf", &::cbrtf);
    define<F1>(l, "_ceilf", &::ceilf);
    define<F1>(l, "_floorf", &::floorf);
    define<D1>(l, "_cos", &::cos);
    define<F1>(l, "_cosf", &::cosf);
    define<D1>(l, "_cosh", &::cosh);
    define<F1>(l, "_coshf", &::coshf);
    define<F1>(l, "_erff", &::erff);
    define<F1>(l, "_erfcf", &::erfcf);
    define<D1>(l, "_exp", &::exp);
    define<F1>(l, "_expf", &::expf);
    define<D1>(l, "_exp2", &::exp2);
    define<F1>(l, "_exp2f", &::exp2f);
    define<D1>(l, "___exp10", &::exp10);
    define<F1>(l, "___exp10f", &::exp10f);
    define<D1>(l, "_expm1", &::expm1);
    define<F1>(l, "_expm1f", &::expm1f);
    define<D1>(l, "_logb", &::logb);
    define<F1>(l, "_logbf", &::logbf);
    define<D2>(l, "_nextafter", &::nextafter);
    define<D1>(l, "_j0", &::j0);
    define<D1>(l, "_j1", &::j1);
    define<double(int, double)>(l, "_jn", &::jn);
    define<D1>(l, "_y0", &::y0);
    define<D1>(l, "_y1", &::y1);
    define<double(int, double)>(l, "_yn", &::yn);
    define<long double(long double, long double, long double)>(l, "_fmal", &::fmal);
    define<D2>(l, "_fmod", &::fmod);
    define<F2>(l, "_fmodf", &::fmodf);
    define<double(double, int*)>(l, "_frexp", &::frexp);
    define<float(float, int*)>(l, "_frexpf", &::frexpf);
    define<long double(long double, int*)>(l, "_frexpl", &::frexpl);
    define<D2>(l, "_hypot", &::hypot);
    define<F2>(l, "_hypotf", &::hypotf);
    define<int(double)>(l, "_ilogb", &::ilogb);
    define<double(double, int)>(l, "_ldexp", &::ldexp);
    define<float(float, int)>(l, "_ldexpf", &::ldexpf);
    define<long double(long double, int)>(l, "_ldexpl", &::ldexpl);
    define<long long(double)>(l, "_llround", &::llround);
    define<long long(float)>(l, "_llroundf", &::llroundf);
    define<long long(long double)>(l, "_llroundl", &::llroundl);
    define<long(double)>(l, "_lround", &::lround);
    define<long(float)>(l, "_lroundf", &::lroundf);
    define<D1>(l, "_log", &::log);
    define<F1>(l, "_logf", &::logf);
    define<D1>(l, "_log10", &::log10);
    define<F1>(l, "_log10f", &::log10f);
    define<D1>(l, "_log2", &::log2);
    define<F1>(l, "_log2f", &::log2f);
    define<double(double, double*)>(l, "_modf", &::modf);
    define<float(float, float*)>(l, "_modff", &::modff);
    define<double(const char*)>(l, "_nan", &::nan);
    define<float(const char*)>(l, "_nanf", &::nanf);
    define<F2>(l, "_nextafterf", &::nextafterf);
    define<D2>(l, "_pow", &::pow);
    define<F2>(l, "_powf", &::powf);
    define<long double(long double, long double)>(l, "_powl", &::powl);
    define<F2>(l, "_remainderf", &::remainderf);
    define<float(float, float, int*)>(l, "_remquof", &::remquof);
    define<D1>(l, "_round", &::round);
    define<long double(long double)>(l, "_roundl", &::roundl);
    define<double(double, int)>(l, "_scalbn", &::scalbn);
    define<float(float, int)>(l, "_scalbnf", &::scalbnf);
    define<D1>(l, "_sin", &::sin);
    define<F1>(l, "_sinf", &::sinf);
    define<D1>(l, "_sinh", &::sinh);
    define<F1>(l, "_sinhf", &::sinhf);
    define<D1>(l, "_tan", &::tan);
    define<F1>(l, "_tanf", &::tanf);
    define<D1>(l, "_tanh", &::tanh);
    define<F1>(l, "_tanhf", &::tanhf);
    define(l, "___sincos_stret", &sincos_stret);
    define(l, "___sincosf_stret", &sincosf_stret);
    define(l, "___divti3", &::__divti3);
    define(l, "___udivti3", &::__udivti3);
    define(l, "___floattidf", &::__floattidf);
    define(l, "___mulsc3", &::__mulsc3);
}

}  // namespace nightcap::darwin
