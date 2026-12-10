// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// CFLocale, dates, number formatting and CFPreferences as Qt's system locale asks for them, built without an SDK.

typedef const struct __CFString* CFStringRef;
typedef const struct __CFLocale* CFLocaleRef;
typedef const struct __CFDate* CFDateRef;
typedef const struct __CFArray* CFArrayRef;
typedef const struct __CFNumber* CFNumberRef;
typedef const void* CFTypeRef;
typedef unsigned char Boolean;
typedef long CFIndex;
typedef double CFAbsoluteTime;

static const unsigned kUtf8 = 0x08000100;

extern CFStringRef CFStringCreateWithCString(const void* allocator, const char* text, unsigned encoding);
extern Boolean CFStringGetCString(CFStringRef string, char* buffer, CFIndex size, unsigned encoding);
extern CFIndex CFArrayGetCount(CFArrayRef array);
extern void* objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void* pool);
extern void* objc_getClass(const char* name);
extern void* sel_registerName(const char* name);
extern void objc_msgSend(void);
extern const void* CFArrayGetValueAtIndex(CFArrayRef array, CFIndex index);
extern CFNumberRef CFNumberCreate(const void* allocator, CFIndex type, const void* value);
extern void CFRelease(CFTypeRef object);

extern CFLocaleRef CFLocaleCopyCurrent(void);
extern CFStringRef CFLocaleGetIdentifier(CFLocaleRef locale);
extern CFTypeRef CFLocaleGetValue(CFLocaleRef locale, CFStringRef key);
extern CFStringRef CFLocaleCopyDisplayNameForPropertyValue(CFLocaleRef locale, CFStringRef key, CFStringRef value);
extern const CFStringRef kCFLocaleDecimalSeparator, kCFLocaleGroupingSeparator, kCFLocaleCurrencySymbol,
    kCFLocaleCurrencyCode, kCFLocaleMeasurementSystem, kCFLocaleQuotationBeginDelimiterKey;

extern const CFAbsoluteTime kCFAbsoluteTimeIntervalSince1970;
extern CFAbsoluteTime CFAbsoluteTimeGetCurrent(void);
extern CFDateRef CFDateCreate(const void* allocator, CFAbsoluteTime at);
extern CFAbsoluteTime CFDateGetAbsoluteTime(CFDateRef date);
extern CFTypeRef CFCalendarCopyCurrent(void);
extern CFIndex CFCalendarGetFirstWeekday(CFTypeRef calendar);

extern CFTypeRef CFDateFormatterCreate(const void* allocator, CFLocaleRef locale, CFIndex date_style,
                                       CFIndex time_style);
extern CFStringRef CFDateFormatterGetFormat(CFTypeRef formatter);
extern CFStringRef CFDateFormatterCreateStringWithDate(const void* allocator, CFTypeRef formatter, CFDateRef date);
extern CFTypeRef CFDateFormatterCopyProperty(CFTypeRef formatter, CFStringRef key);
extern const CFStringRef kCFDateFormatterMonthSymbols, kCFDateFormatterPMSymbol;

extern CFTypeRef CFNumberFormatterCreate(const void* allocator, CFLocaleRef locale, CFIndex style);
extern void CFNumberFormatterSetProperty(CFTypeRef formatter, CFStringRef key, CFTypeRef value);
extern CFStringRef CFNumberFormatterCreateStringWithNumber(const void* allocator, CFTypeRef formatter,
                                                           CFNumberRef number);
extern CFStringRef CFNumberFormatterCreateStringWithValue(const void* allocator, CFTypeRef formatter, CFIndex type,
                                                          const void* value);
extern const CFStringRef kCFNumberFormatterCurrencySymbol;
extern CFIndex CFNumberGetType(CFNumberRef number);
extern Boolean CFNumberIsFloatType(CFNumberRef number);

extern CFTypeRef CFPreferencesCopyValue(CFStringRef key, CFStringRef app, CFStringRef user, CFStringRef host);
extern void CFPreferencesSetValue(CFStringRef key, CFTypeRef value, CFStringRef app, CFStringRef user,
                                  CFStringRef host);
extern CFArrayRef CFPreferencesCopyKeyList(CFStringRef app, CFStringRef user, CFStringRef host);
extern Boolean CFPreferencesSynchronize(CFStringRef app, CFStringRef user, CFStringRef host);
extern const CFStringRef kCFPreferencesAnyApplication, kCFPreferencesCurrentUser, kCFPreferencesAnyHost;

static CFStringRef text(const char* value) { return CFStringCreateWithCString(0, value, kUtf8); }
static int copy_out(CFStringRef string, char* out, long size) {
    return string != 0 && CFStringGetCString(string, out, size, kUtf8);
}

// 0 decimal, 1 grouping, 2 currency symbol, 3 currency code, 4 measurement system, 5 opening quote, 6 identifier.
int probe_locale_value(int which, char* out, long size) {
    CFLocaleRef locale = CFLocaleCopyCurrent();
    const CFStringRef keys[] = {kCFLocaleDecimalSeparator,  kCFLocaleGroupingSeparator,
                                kCFLocaleCurrencySymbol,    kCFLocaleCurrencyCode,
                                kCFLocaleMeasurementSystem, kCFLocaleQuotationBeginDelimiterKey};
    const int ok = which == 6 ? copy_out(CFLocaleGetIdentifier(locale), out, size)
                              : copy_out((CFStringRef)CFLocaleGetValue(locale, keys[which]), out, size);
    CFRelease(locale);
    return ok;
}

// 1 when a Get result outlives the pool it was fetched in: the same string comes back and still reads.
// Values too long or too wide to be tagged pointers, so a freed one would show.
int probe_get_outlives_pool(char* out, long size) {
    CFLocaleRef locale = CFLocaleCopyCurrent();
    CFTypeRef formatter = CFDateFormatterCreate(0, locale, 4, 4);
    void* pool = objc_autoreleasePoolPush();
    CFStringRef quote = (CFStringRef)CFLocaleGetValue(locale, kCFLocaleQuotationBeginDelimiterKey);
    CFStringRef format = CFDateFormatterGetFormat(formatter);
    objc_autoreleasePoolPop(pool);
    pool = objc_autoreleasePoolPush();
    const int same = quote == CFLocaleGetValue(locale, kCFLocaleQuotationBeginDelimiterKey) &&
                     format == CFDateFormatterGetFormat(formatter);
    objc_autoreleasePoolPop(pool);
    const int ok = same && copy_out(quote, out, size) && copy_out(format, out, size);
    CFRelease(formatter);
    CFRelease(locale);
    return ok;
}

int probe_display_name(const char* value, char* out, long size) {
    CFLocaleRef locale = CFLocaleCopyCurrent();
    CFStringRef asked = text(value);
    CFStringRef name = CFLocaleCopyDisplayNameForPropertyValue(locale, kCFLocaleCurrencyCode, asked);
    const int ok = copy_out(name, out, size);
    if (name != 0) CFRelease(name);
    CFRelease(asked);
    CFRelease(locale);
    return ok;
}

// style: 0 none, 1 decimal, 2 currency, 3 percent. A non-null symbol replaces the currency symbol.
int probe_number(long style, double value, const char* symbol, char* out, long size) {
    CFLocaleRef locale = CFLocaleCopyCurrent();
    CFTypeRef formatter = CFNumberFormatterCreate(0, locale, style);
    if (symbol != 0) {
        CFStringRef replacement = text(symbol);
        CFNumberFormatterSetProperty(formatter, kCFNumberFormatterCurrencySymbol, replacement);
        CFRelease(replacement);
    }
    CFStringRef result = CFNumberFormatterCreateStringWithValue(0, formatter, 6, &value);
    const int ok = copy_out(result, out, size);
    if (result != 0) CFRelease(result);
    CFRelease(formatter);
    CFRelease(locale);
    return ok;
}

// The CFNumberType of an int and a double, and whether each is a float type, as four digits.
long probe_number_types(void) {
    int whole = 7;
    double real = 1.5;
    CFNumberRef a = CFNumberCreate(0, 9, &whole);
    CFNumberRef b = CFNumberCreate(0, 13, &real);
    const long result =
        CFNumberGetType(a) * 1000 + CFNumberIsFloatType(a) * 100 + CFNumberGetType(b) * 10 + CFNumberIsFloatType(b);
    CFRelease(a);
    CFRelease(b);
    return result;
}

// The short date and time pattern, and the date it formats from the given absolute time, separated by '|'.
int probe_date_format(CFAbsoluteTime at, char* out, long size) {
    CFLocaleRef locale = CFLocaleCopyCurrent();
    CFTypeRef formatter = CFDateFormatterCreate(0, locale, 1, 1);
    char pattern[128], date[128];
    CFDateRef moment = CFDateCreate(0, at);
    CFStringRef formatted = CFDateFormatterCreateStringWithDate(0, formatter, moment);
    const int ok = copy_out(CFDateFormatterGetFormat(formatter), pattern, sizeof pattern) &&
                   copy_out(formatted, date, sizeof date);
    long n = 0;
    for (const char* p = pattern; *p && n + 1 < size; ++p) out[n++] = *p;
    if (n + 1 < size) out[n++] = '|';
    for (const char* p = date; *p && n + 1 < size; ++p) out[n++] = *p;
    out[n] = '\0';
    if (formatted != 0) CFRelease(formatted);
    CFRelease(moment);
    CFRelease(formatter);
    CFRelease(locale);
    return ok;
}

// The month list's length, with its first name in out; PM's name follows after '|'.
long probe_symbols(char* out, long size) {
    CFLocaleRef locale = CFLocaleCopyCurrent();
    CFTypeRef formatter = CFDateFormatterCreate(0, locale, 0, 0);
    CFArrayRef months = (CFArrayRef)CFDateFormatterCopyProperty(formatter, kCFDateFormatterMonthSymbols);
    CFStringRef pm = (CFStringRef)CFDateFormatterCopyProperty(formatter, kCFDateFormatterPMSymbol);
    long count = -1;
    if (months != 0 && pm != 0) {
        count = CFArrayGetCount(months);
        char first[64], evening[64];
        copy_out((CFStringRef)CFArrayGetValueAtIndex(months, 0), first, sizeof first);
        copy_out(pm, evening, sizeof evening);
        long n = 0;
        for (const char* p = first; *p && n + 1 < size; ++p) out[n++] = *p;
        if (n + 1 < size) out[n++] = '|';
        for (const char* p = evening; *p && n + 1 < size; ++p) out[n++] = *p;
        out[n] = '\0';
    }
    if (months != 0) CFRelease(months);
    if (pm != 0) CFRelease(pm);
    CFRelease(formatter);
    CFRelease(locale);
    return count;
}

double probe_since_1970(void) { return kCFAbsoluteTimeIntervalSince1970; }
double probe_now(void) { return CFAbsoluteTimeGetCurrent(); }
double probe_date_round_trip(double at) {
    CFDateRef date = CFDateCreate(0, at);
    const double back = CFDateGetAbsoluteTime(date);
    CFRelease(date);
    return back;
}
long probe_first_weekday(void) {
    CFTypeRef calendar = CFCalendarCopyCurrent();
    const long day = CFCalendarGetFirstWeekday(calendar);
    CFRelease(calendar);
    return day;
}

// Sets a preference, reads it back into out, counts the key list, then removes it. Returns the list's count, or -1.
long probe_preferences(const char* key_text, const char* value_text, char* out, long size) {
    CFStringRef key = text(key_text), value = text(value_text);
    CFPreferencesSetValue(key, value, kCFPreferencesAnyApplication, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
    CFStringRef back = (CFStringRef)CFPreferencesCopyValue(key, kCFPreferencesAnyApplication, kCFPreferencesCurrentUser,
                                                           kCFPreferencesAnyHost);
    copy_out(back, out, size);
    if (back != 0) CFRelease(back);
    CFArrayRef keys =
        CFPreferencesCopyKeyList(kCFPreferencesAnyApplication, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
    const long count = keys != 0 ? CFArrayGetCount(keys) : -1;
    if (keys != 0) CFRelease(keys);
    CFPreferencesSetValue(key, 0, kCFPreferencesAnyApplication, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
    CFPreferencesSynchronize(kCFPreferencesAnyApplication, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
    CFTypeRef gone =
        CFPreferencesCopyValue(key, kCFPreferencesAnyApplication, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
    CFRelease(key);
    CFRelease(value);
    return gone == 0 ? count : -1;
}

// A defaults read while the store holds the only other reference: tens are its retain count after the read,
// units after the key is overwritten. 21 when the read keeps the value alive until the pool drains.
long probe_defaults_read_outlives_overwrite(void) {
    void* const pool = objc_autoreleasePoolPush();
    void* (*send)(void*, void*) = (void* (*)(void*, void*))objc_msgSend;
    const void* (*get)(void*, void*, const void*) = (const void* (*)(void*, void*, const void*))objc_msgSend;
    void (*put)(void*, void*, const void*, const void*) =
        (void (*)(void*, void*, const void*, const void*))objc_msgSend;
    unsigned long (*count)(const void*, void*) = (unsigned long (*)(const void*, void*))objc_msgSend;
    void* const defaults = send(objc_getClass("NSUserDefaults"), sel_registerName("standardUserDefaults"));
    CFStringRef key = text("nightcap.test.lifetime");
    CFStringRef value = text("a preference value on the heap \xE2\x9C\x93");
    put(defaults, sel_registerName("setObject:forKey:"), value, key);
    CFRelease(value);

    const void* const read = get(defaults, sel_registerName("objectForKey:"), key);
    const long held = read != 0 ? (long)count(read, sel_registerName("retainCount")) : 0;
    long after = 0;
    if (held == 2) {  // otherwise the overwrite would free `read` under us
        put(defaults, sel_registerName("setObject:forKey:"), key, key);
        after = (long)count(read, sel_registerName("retainCount"));
    }
    get(defaults, sel_registerName("removeObjectForKey:"), key);
    CFRelease(key);
    objc_autoreleasePoolPop(pool);
    return held * 10 + after;
}

int main(void) { return 0; }
