// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Darwin's xlocale. A Darwin locale_t points to a Locale holding a glibc
// locale; null is the C locale and LC_GLOBAL_LOCALE (-1) the global one. Each
// _l function runs its plain glibc counterpart under uselocale, which also
// covers the _l forms glibc lacks.

#include <langinfo.h>
#include <locale.h>
#include <wctype.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwchar>

#include "errno.h"
#include "generated/abi.h"
#include "generated/translate.h"
#include "nightcap/darwin/coregraphics.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

struct Locale {
    locale_t host;
    abi::lconv conventions;  // filled by newlocale; read-only after, so threads may share it
};

Locale* const kGlobal = reinterpret_cast<Locale*>(std::intptr_t{-1});

locale_t host_of(Locale* locale) {
    static const locale_t c_locale = ::newlocale(LC_ALL_MASK, "C", nullptr);
    if (locale == nullptr) return c_locale;
    if (locale == kGlobal) return LC_GLOBAL_LOCALE;
    return locale->host;
}

// Runs f, a host call, in locale, copying any errno it sets.
template <typename F>
auto in_locale(Locale* locale, F f) {
    const locale_t previous = ::uselocale(host_of(locale));
    errno = 0;
    auto result = f();
    store_host_errno();
    ::uselocale(previous);
    return result;
}

// glibc orders int_n_cs_precedes and int_p_sep_by_space the other way round.
abi::lconv conventions_of(Locale* locale) {
    const ::lconv& from = *in_locale(locale, [] { return ::localeconv(); });
    return {from.decimal_point,      from.thousands_sep,      from.grouping,          from.int_curr_symbol,
            from.currency_symbol,    from.mon_decimal_point,  from.mon_thousands_sep, from.mon_grouping,
            from.positive_sign,      from.negative_sign,      from.int_frac_digits,   from.frac_digits,
            from.p_cs_precedes,      from.p_sep_by_space,     from.n_cs_precedes,     from.n_sep_by_space,
            from.p_sign_posn,        from.n_sign_posn,        from.int_p_cs_precedes, from.int_n_cs_precedes,
            from.int_p_sep_by_space, from.int_n_sep_by_space, from.int_p_sign_posn,   from.int_n_sign_posn};
}

// POSIX leaves base unusable after a successful call, so its object is reused.
Locale* darwin_newlocale(int mask, const char* name, Locale* base) {
    locale_t host_base = nullptr;
    if (base == kGlobal) {
        host_base = ::duplocale(LC_GLOBAL_LOCALE);
        if (host_base == nullptr) {
            store_host_errno();
            return nullptr;
        }
    } else if (base != nullptr) {
        host_base = base->host;
    }
    errno = 0;
    // Darwin takes a null name as "C"; glibc doesn't.
    const locale_t made = ::newlocale(generated::locale_mask_to_host(mask), name == nullptr ? "C" : name, host_base);
    if (made == nullptr) {
        store_host_errno();
        if (base == kGlobal) ::freelocale(host_base);
        return nullptr;
    }
    Locale* out = base != nullptr && base != kGlobal ? base : new Locale{};
    out->host = made;
    out->conventions = conventions_of(out);
    return out;
}

int darwin_freelocale(Locale* locale) {
    if (locale == nullptr || locale == kGlobal) return darwin_error(abi::DARWIN_EINVAL);
    ::freelocale(locale->host);
    delete locale;
    return 0;
}

abi::lconv* darwin_localeconv_l(Locale* locale) {
    static abi::lconv c_conventions = conventions_of(nullptr);
    // setlocale can change the global locale, so it is read on each call.
    thread_local abi::lconv global_conventions;
    if (locale == nullptr) return &c_conventions;
    if (locale != kGlobal) return &locale->conventions;
    global_conventions = conventions_of(kGlobal);
    return &global_conventions;
}

abi::lconv* darwin_localeconv() { return darwin_localeconv_l(kGlobal); }

char* darwin_nl_langinfo_l(int item, Locale* locale) {
    const int host = generated::langinfo_to_host(item, -1);
    if (host < 0) return const_cast<char*>("");
    return in_locale(locale, [&] { return ::nl_langinfo(host); });
}

// Darwin's ctype class and width bits, answered by the host's wide classifiers.
unsigned long classes(wint_t c) {
    struct Test {
        int bit;
        int (*test)(wint_t);
    };
    static constexpr Test tests[] = {
        {abi::DARWIN__CTYPE_A, ::iswalpha}, {abi::DARWIN__CTYPE_C, ::iswcntrl}, {abi::DARWIN__CTYPE_D, ::iswdigit},
        {abi::DARWIN__CTYPE_G, ::iswgraph}, {abi::DARWIN__CTYPE_L, ::iswlower}, {abi::DARWIN__CTYPE_P, ::iswpunct},
        {abi::DARWIN__CTYPE_S, ::iswspace}, {abi::DARWIN__CTYPE_U, ::iswupper}, {abi::DARWIN__CTYPE_X, ::iswxdigit},
        {abi::DARWIN__CTYPE_B, ::iswblank}, {abi::DARWIN__CTYPE_R, ::iswprint}};
    unsigned long bits = 0;
    for (const Test& t : tests) {
        if (t.test(c)) bits |= static_cast<unsigned long>(t.bit);
    }
    const int width = ::wcwidth(static_cast<wchar_t>(c));
    if (width == 0) bits |= abi::DARWIN__CTYPE_SW0;
    if (width > 0) bits |= static_cast<unsigned long>(width) << abi::DARWIN__CTYPE_SWS;
    return bits;
}

int darwin_maskrune_l(int c, unsigned long mask, Locale* locale) {
    if (c < 0) return 0;
    return static_cast<int>(in_locale(locale, [&] { return classes(static_cast<wint_t>(c)); }) & mask);
}

int darwin_tolower_l(int c, Locale* locale) {
    if (c < 0) return c;
    return static_cast<int>(in_locale(locale, [&] { return ::towlower(static_cast<wint_t>(c)); }));
}

int darwin_toupper_l(int c, Locale* locale) {
    if (c < 0) return c;
    return static_cast<int>(in_locale(locale, [&] { return ::towupper(static_cast<wint_t>(c)); }));
}

int darwin_mb_cur_max_l(Locale* locale) {
    return static_cast<int>(in_locale(locale, [] { return MB_CUR_MAX; }));
}

// Darwin's 128-byte mbstate_t holds glibc's 8-byte one; both start zeroed.
static_assert(sizeof(std::mbstate_t) <= 128);

wint_t darwin_btowc_l(int c, Locale* l) {
    return in_locale(l, [&] { return ::btowc(c); });
}
int darwin_wctob_l(wint_t c, Locale* l) {
    return in_locale(l, [&] { return ::wctob(c); });
}

int darwin_mbtowc_l(wchar_t* out, const char* s, std::size_t n, Locale* l) {
    return in_locale(l, [&] { return ::mbtowc(out, s, n); });
}

std::size_t darwin_mbrlen_l(const char* s, std::size_t n, std::mbstate_t* state, Locale* l) {
    return in_locale(l, [&] { return ::mbrlen(s, n, state); });
}

std::size_t darwin_mbrtowc_l(wchar_t* out, const char* s, std::size_t n, std::mbstate_t* state, Locale* l) {
    return in_locale(l, [&] { return ::mbrtowc(out, s, n, state); });
}

std::size_t darwin_mbsrtowcs_l(wchar_t* out, const char** s, std::size_t n, std::mbstate_t* state, Locale* l) {
    return in_locale(l, [&] { return ::mbsrtowcs(out, s, n, state); });
}

constexpr auto conversion_failed = [](std::size_t result) { return result == static_cast<std::size_t>(-1); };

std::size_t darwin_mbsrtowcs(wchar_t* out, const char** s, std::size_t n, std::mbstate_t* state) {
    return host_call([&] { return ::mbsrtowcs(out, s, n, state); }, conversion_failed);
}

std::size_t darwin_wcsrtombs(char* out, const wchar_t** s, std::size_t n, std::mbstate_t* state) {
    return host_call([&] { return ::wcsrtombs(out, s, n, state); }, conversion_failed);
}

std::size_t darwin_mbsnrtowcs_l(wchar_t* out, const char** s, std::size_t count, std::size_t n, std::mbstate_t* state,
                                Locale* l) {
    return in_locale(l, [&] { return ::mbsnrtowcs(out, s, count, n, state); });
}

std::size_t darwin_wcrtomb_l(char* out, wchar_t c, std::mbstate_t* state, Locale* l) {
    return in_locale(l, [&] { return ::wcrtomb(out, c, state); });
}

std::size_t darwin_wcsnrtombs_l(char* out, const wchar_t** s, std::size_t count, std::size_t n, std::mbstate_t* state,
                                Locale* l) {
    return in_locale(l, [&] { return ::wcsnrtombs(out, s, count, n, state); });
}

int darwin_strcoll_l(const char* a, const char* b, Locale* l) {
    return in_locale(l, [&] { return ::strcoll(a, b); });
}

std::size_t darwin_strxfrm_l(char* out, const char* s, std::size_t n, Locale* l) {
    return in_locale(l, [&] { return ::strxfrm(out, s, n); });
}

int darwin_wcscoll_l(const wchar_t* a, const wchar_t* b, Locale* l) {
    return in_locale(l, [&] { return ::wcscoll(a, b); });
}

std::size_t darwin_wcsxfrm_l(wchar_t* out, const wchar_t* s, std::size_t n, Locale* l) {
    return in_locale(l, [&] { return ::wcsxfrm(out, s, n); });
}

// struct tm has the same layout on both sides; strftime is forwarded too.
std::size_t darwin_strftime_l(char* out, std::size_t n, const char* format, const std::tm* time, Locale* l) {
    return in_locale(l, [&] { return std::strftime(out, n, format, time); });
}

double darwin_strtod_l(const char* s, char** end, Locale* l) {
    return in_locale(l, [&] { return std::strtod(s, end); });
}

float darwin_strtof_l(const char* s, char** end, Locale* l) {
    return in_locale(l, [&] { return std::strtof(s, end); });
}

long double darwin_strtold_l(const char* s, char** end, Locale* l) {
    return in_locale(l, [&] { return std::strtold(s, end); });
}

int darwin_snprintf_l(char* out, std::size_t n, Locale* l, const char* format, ...) {
    va_list args;
    va_start(args, format);
    const int result = in_locale(l, [&] { return std::vsnprintf(out, n, format, args); });
    va_end(args);
    return result;
}

int darwin_asprintf_l(char** out, Locale* l, const char* format, ...) {
    va_list args;
    va_start(args, format);
    const int result = in_locale(l, [&] { return ::vasprintf(out, format, args); });
    va_end(args);
    return result;
}

int darwin_sscanf_l(const char* text, Locale* l, const char* format, ...) {
    va_list args;
    va_start(args, format);
    const int result = in_locale(l, [&] { return std::vsscanf(text, format, args); });
    va_end(args);
    return result;
}

// Darwin's MB_CUR_MAX macro reads this global, so it follows setlocale.
int mb_cur_max = 1;

// A Mac app opened from Finder has no LANG. Only the character set comes from the desktop here, so decimals never
// turn into commas.
char* set_desktop_locale(int host_category) {
    if (host_category == LC_CTYPE) return ::setlocale(LC_CTYPE, "");
    char* result = ::setlocale(host_category, "C");
    if (host_category != LC_ALL) return result;
    return ::setlocale(LC_CTYPE, "") != nullptr ? ::setlocale(LC_ALL, nullptr) : nullptr;
}

char* darwin_setlocale(int category, const char* name) {
    errno = 0;
    const int host_category = generated::locale_to_host(category, -1);
    const bool from_desktop = host_displays() && name != nullptr && *name == '\0';
    char* result = from_desktop ? set_desktop_locale(host_category) : ::setlocale(host_category, name);
    if (result == nullptr) store_host_errno();
    mb_cur_max = static_cast<int>(MB_CUR_MAX);
    return result;
}

}  // namespace

void register_locale(loader::HostLibrary& library) {
    define(library, "_setlocale", &darwin_setlocale);
    define(library, "___mb_cur_max", &mb_cur_max);
    define(library, "_newlocale", &darwin_newlocale);
    define(library, "_freelocale", &darwin_freelocale);
    define(library, "_localeconv", &darwin_localeconv);
    define(library, "_localeconv_l", &darwin_localeconv_l);
    define(library, "_nl_langinfo_l", &darwin_nl_langinfo_l);
    define(library, "___maskrune_l", &darwin_maskrune_l);
    define(library, "____tolower_l", &darwin_tolower_l);
    define(library, "____toupper_l", &darwin_toupper_l);
    define(library, "____mb_cur_max_l", &darwin_mb_cur_max_l);
    define(library, "_btowc_l", &darwin_btowc_l);
    define(library, "_wctob_l", &darwin_wctob_l);
    define(library, "_mbtowc_l", &darwin_mbtowc_l);
    define(library, "_mbrlen_l", &darwin_mbrlen_l);
    define(library, "_mbrtowc_l", &darwin_mbrtowc_l);
    define(library, "_mbsrtowcs_l", &darwin_mbsrtowcs_l);
    define(library, "_mbsrtowcs", &darwin_mbsrtowcs);
    define(library, "_wcsrtombs", &darwin_wcsrtombs);
    define(library, "_mbsnrtowcs_l", &darwin_mbsnrtowcs_l);
    define(library, "_wcrtomb_l", &darwin_wcrtomb_l);
    define(library, "_wcsnrtombs_l", &darwin_wcsnrtombs_l);
    define(library, "_strcoll_l", &darwin_strcoll_l);
    define(library, "_strxfrm_l", &darwin_strxfrm_l);
    define(library, "_wcscoll_l", &darwin_wcscoll_l);
    define(library, "_wcsxfrm_l", &darwin_wcsxfrm_l);
    define(library, "_strftime_l", &darwin_strftime_l);
    define(library, "_strtod_l", &darwin_strtod_l);
    define(library, "_strtof_l", &darwin_strtof_l);
    define(library, "_strtold_l", &darwin_strtold_l);
    define(library, "_snprintf_l", &darwin_snprintf_l);
    define(library, "_asprintf_l", &darwin_asprintf_l);
    define(library, "_sscanf_l", &darwin_sscanf_l);
}

}  // namespace nightcap::darwin
