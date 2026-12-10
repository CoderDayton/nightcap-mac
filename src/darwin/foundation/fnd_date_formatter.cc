// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// NSDateFormatter: Unicode (TR35) date patterns over the proleptic Gregorian
// calendar. Month, day and AM/PM names come from the C library's locale for
// the formatter's locale; eras, quarters and the date and time styles are
// English. Week fields count weeks from Sunday, with week 1 holding January 1.

#include <langinfo.h>
#include <locale.h>
#include <strings.h>

#include <array>
#include <chrono>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <optional>

#include "fnd_string.h"

namespace nightcap::darwin::fnd {

namespace {

constexpr std::int64_t kSecondsPerDay = 86400;

struct Names {
    std::array<std::string, 12> months, short_months, standalone_months, standalone_short_months;
    std::array<std::string, 7> days, short_days;
    std::string am, pm;
};

std::string glibc_locale_name(std::string identifier) {
    for (char& c : identifier) {
        if (c == '-') c = '_';
    }
    return identifier;
}

const Names& names_for(const std::string& identifier) {
    static std::mutex lock;
    static std::map<std::string, std::unique_ptr<Names>> cache;
    const std::lock_guard guard(lock);
    std::unique_ptr<Names>& names = cache[identifier];
    if (names != nullptr) return *names;
    names = std::make_unique<Names>();
    locale_t loc = nullptr;
    const std::string name = glibc_locale_name(identifier);
    if (!name.empty() && name.find("POSIX") == std::string::npos) {
        loc = newlocale(LC_TIME_MASK, (name + ".UTF-8").c_str(), nullptr);
        if (loc == nullptr) loc = newlocale(LC_TIME_MASK, name.c_str(), nullptr);
    }
    if (loc == nullptr) loc = newlocale(LC_TIME_MASK, "C", nullptr);
    const auto item = [&](int which) { return std::string(nl_langinfo_l(static_cast<nl_item>(which), loc)); };
    for (int i = 0; i < 12; ++i) {
        const auto at = static_cast<std::size_t>(i);
        names->months[at] = item(MON_1 + i);
        names->short_months[at] = item(ABMON_1 + i);
#ifdef ALTMON_1
        names->standalone_months[at] = item(ALTMON_1 + i);
        names->standalone_short_months[at] = item(_NL_ABALTMON_1 + i);
#endif
        if (names->standalone_months[at].empty()) names->standalone_months[at] = names->months[at];
        if (names->standalone_short_months[at].empty()) names->standalone_short_months[at] = names->short_months[at];
    }
    for (int i = 0; i < 7; ++i) {
        names->days[static_cast<std::size_t>(i)] = item(DAY_1 + i);
        names->short_days[static_cast<std::size_t>(i)] = item(ABDAY_1 + i);
    }
    names->am = item(AM_STR);
    names->pm = item(PM_STR);
    if (names->am.empty() || names->pm.empty()) names->am = "AM", names->pm = "PM";
    freelocale(loc);
    return *names;
}

std::string first_glyph(const std::string& text) {
    if (text.empty()) return text;
    std::size_t length = 1;
    while (length < text.size() && (static_cast<unsigned char>(text[length]) & 0xc0) == 0x80) ++length;
    return text.substr(0, length);
}

// ---- Calendar.

std::int64_t days_of(std::int64_t year, unsigned month, unsigned day) {
    const std::chrono::year_month_day date{
        std::chrono::year{static_cast<int>(year)}, std::chrono::month{month}, std::chrono::day{day}};
    return std::chrono::sys_days{date}.time_since_epoch().count();
}
unsigned weekday_of(std::int64_t days) {
    return static_cast<unsigned>(((days % 7) + 11) % 7);
}  // 1970-01-01 was a Thursday
unsigned month_length(std::int64_t year, unsigned month) {
    const std::chrono::year_month_day_last last{
        std::chrono::year{static_cast<int>(year)} / std::chrono::month{month} / std::chrono::last};
    return static_cast<unsigned>(last.day());
}

struct Moment {
    std::int64_t year = 0;  // 0 is 1 BC
    unsigned month = 1, day = 1, weekday = 0, day_of_year = 1;
    std::int64_t days = 0, second_of_day = 0, millisecond = 0, offset = 0;
    std::string abbreviation, zone_name;
};

std::int64_t floor_div(std::int64_t a, std::int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

Moment moment_of(Id date, Id zone) {
    // To the nearest millisecond, as CFDateFormatter rounds before ICU sees the time.
    const auto milliseconds =
        static_cast<std::int64_t>(std::floor(msg<double>(date, "timeIntervalSince1970") * 1000.0 + 0.5));
    const std::int64_t whole = floor_div(milliseconds, 1000);
    Moment m;
    m.offset = msg<std::int64_t>(zone, "secondsFromGMTForDate:", date);
    m.abbreviation = utf8_of(msg(zone, "abbreviationForDate:", date));
    m.zone_name = utf8_of(msg(zone, "name"));
    m.millisecond = milliseconds - whole * 1000;
    const std::int64_t local = whole + m.offset;
    m.days = floor_div(local, kSecondsPerDay);
    m.second_of_day = local - m.days * kSecondsPerDay;
    const std::chrono::year_month_day ymd{std::chrono::sys_days{std::chrono::days{m.days}}};
    m.year = static_cast<int>(ymd.year());
    m.month = static_cast<unsigned>(ymd.month());
    m.day = static_cast<unsigned>(ymd.day());
    m.weekday = weekday_of(m.days);
    m.day_of_year = static_cast<unsigned>(m.days - days_of(m.year, 1, 1) + 1);
    return m;
}

std::pair<std::int64_t, std::int64_t> week_of_year(const Moment& m) {
    const std::int64_t week_start = m.days - m.weekday;
    if (days_of(m.year + 1, 1, 1) - week_start <= 6) return {m.year + 1, 1};
    const std::int64_t jan1 = days_of(m.year, 1, 1);
    return {m.year, (week_start - (jan1 - weekday_of(jan1))) / 7 + 1};
}
std::int64_t week_of_month(const Moment& m) {
    const std::int64_t first = m.days - (m.day - 1);
    return (m.days - m.weekday - (first - weekday_of(first))) / 7 + 1;
}

// ---- Patterns.

struct Token {
    char letter = 0;  // 0 for literal text
    int count = 0;
    std::string literal;
};

bool is_pattern_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

std::vector<Token> tokenize(const std::string& pattern) {
    std::vector<Token> tokens;
    const auto literal = [&](const std::string& text) {
        if (tokens.empty() || tokens.back().letter != 0) tokens.push_back({});
        tokens.back().literal += text;
    };
    for (std::size_t i = 0; i < pattern.size();) {
        const char c = pattern[i];
        if (c == '\'') {
            if (i + 1 < pattern.size() && pattern[i + 1] == '\'') {
                literal("'");
                i += 2;
                continue;
            }
            std::string quoted;
            for (++i; i < pattern.size(); ++i) {
                if (pattern[i] != '\'') {
                    quoted += pattern[i];
                } else if (i + 1 < pattern.size() && pattern[i + 1] == '\'') {
                    quoted += '\'';
                    ++i;
                } else {
                    ++i;
                    break;
                }
            }
            literal(quoted);
        } else if (is_pattern_letter(c)) {
            std::size_t end = i;
            while (end < pattern.size() && pattern[end] == c) ++end;
            tokens.push_back({c, static_cast<int>(end - i), {}});
            i = end;
        } else {
            literal(std::string(1, c));
            ++i;
        }
    }
    return tokens;
}

std::string padded(std::int64_t value, int count) {
    std::string digits = std::to_string(value < 0 ? -value : value);
    if (digits.size() < static_cast<std::size_t>(count))
        digits.insert(0, static_cast<std::size_t>(count) - digits.size(), '0');
    return value < 0 ? "-" + digits : digits;
}

std::string gmt_long(std::int64_t offset) {
    if (offset == 0) return "GMT";
    const std::int64_t a = offset < 0 ? -offset : offset;
    std::string text =
        std::string("GMT") + (offset < 0 ? '-' : '+') + padded(a / 3600, 2) + ":" + padded(a / 60 % 60, 2);
    if (a % 60 != 0) text += ":" + padded(a % 60, 2);
    return text;
}
std::string gmt_short(std::int64_t offset) {
    if (offset == 0) return "GMT";
    const std::int64_t a = offset < 0 ? -offset : offset;
    std::string text = std::string("GMT") + (offset < 0 ? '-' : '+') + std::to_string(a / 3600);
    if (a % 3600 != 0) text += ":" + padded(a / 60 % 60, 2);
    return text;
}
// ISO 8601 offsets for X and x; count picks the form.
std::string iso_offset(std::int64_t offset, int count, bool z_for_zero) {
    if (offset == 0 && z_for_zero) return "Z";
    const std::int64_t a = offset < 0 ? -offset : offset;
    const std::string sign = offset < 0 ? "-" : "+";
    const std::string hours = padded(a / 3600, 2), minutes = padded(a / 60 % 60, 2), seconds = padded(a % 60, 2);
    switch (count) {
    case 1: return sign + hours + (a / 60 % 60 != 0 ? minutes : "");
    case 2: return sign + hours + minutes;
    case 3: return sign + hours + ":" + minutes;
    case 4: return sign + hours + minutes + (a % 60 != 0 ? seconds : "");
    default: return sign + hours + ":" + minutes + (a % 60 != 0 ? ":" + seconds : "");
    }
}
std::string exemplar_city(const std::string& zone) {
    const std::size_t slash = zone.rfind('/');
    if (slash == std::string::npos) return {};
    std::string city = zone.substr(slash + 1);
    for (char& c : city) {
        if (c == '_') c = ' ';
    }
    return city;
}

std::string month_name(const Names& names, unsigned month, int count, bool standalone) {
    const std::size_t at = month - 1;
    if (count == 3) return standalone ? names.standalone_short_months[at] : names.short_months[at];
    const std::string& full = standalone ? names.standalone_months[at] : names.months[at];
    return count == 4 ? full : first_glyph(full);
}
std::string day_name(const Names& names, unsigned weekday, int count) {
    if (count <= 3) return names.short_days[weekday];
    if (count == 4) return names.days[weekday];
    if (count == 5) return first_glyph(names.days[weekday]);
    return names.short_days[weekday].substr(0, 2);
}

std::string format_field(const Token& t, const Moment& m, const Names& names) {
    const int n = t.count;
    const std::int64_t era_year = m.year > 0 ? m.year : 1 - m.year;
    const std::int64_t hour = m.second_of_day / 3600, minute = m.second_of_day / 60 % 60, second = m.second_of_day % 60;
    const std::int64_t quarter = (m.month - 1) / 3 + 1;
    switch (t.letter) {
    case 'G':
        if (n == 4) return m.year > 0 ? "Anno Domini" : "Before Christ";
        if (n == 5) return m.year > 0 ? "A" : "B";
        return m.year > 0 ? "AD" : "BC";
    case 'y': return n == 2 ? padded(era_year % 100, 2) : padded(era_year, n);
    case 'Y': {
        const std::int64_t year = week_of_year(m).first;
        return n == 2 ? padded((year > 0 ? year : 1 - year) % 100, 2) : padded(year > 0 ? year : 1 - year, n);
    }
    case 'u':
    case 'r': return padded(m.year, n);
    case 'Q':
    case 'q':
        if (n <= 2) return padded(quarter, n);
        if (n == 3) return "Q" + std::to_string(quarter);
        if (n == 4)
            return std::array<const char*, 4>{
                "1st quarter", "2nd quarter", "3rd quarter", "4th quarter"}[static_cast<std::size_t>(quarter - 1)];
        return std::to_string(quarter);
    case 'M':
    case 'L': return n <= 2 ? padded(m.month, n) : month_name(names, m.month, n, t.letter == 'L');
    case 'w': return padded(week_of_year(m).second, n);
    case 'W': return padded(week_of_month(m), n);
    case 'd': return padded(m.day, n);
    case 'D': return padded(m.day_of_year, n);
    case 'F': return padded((m.day - 1) / 7 + 1, n);
    case 'g': return padded(m.days + 2440588, n);  // Julian day number
    case 'E': return day_name(names, m.weekday, n);
    case 'e':
    case 'c':
        if (n <= 2) return padded(m.weekday + 1, t.letter == 'c' ? 1 : n);
        return day_name(names, m.weekday, n);
    case 'a':
    case 'b':
    case 'B': {
        const std::string& text = hour < 12 ? names.am : names.pm;
        return n == 5 ? first_glyph(text) : text;
    }
    case 'h': return padded(hour % 12 == 0 ? 12 : hour % 12, n);
    case 'H': return padded(hour, n);
    case 'K': return padded(hour % 12, n);
    case 'k': return padded(hour == 0 ? 24 : hour, n);
    case 'm': return padded(minute, n);
    case 's': return padded(second, n);
    case 'S':
        if (n <= 3) return padded(m.millisecond / (n == 1 ? 100 : n == 2 ? 10 : 1), n);
        return padded(m.millisecond, 3) + std::string(static_cast<std::size_t>(n - 3), '0');
    case 'A': return padded(m.second_of_day * 1000 + m.millisecond, n);
    case 'z': return n <= 3 ? m.abbreviation : gmt_long(m.offset);
    case 'Z':
        if (n <= 3) return iso_offset(m.offset, 2, false);
        return n == 4 ? gmt_long(m.offset) : iso_offset(m.offset, 5, true);
    case 'O': return n == 1 ? gmt_short(m.offset) : gmt_long(m.offset);
    case 'v': return n == 1 ? gmt_short(m.offset) : gmt_long(m.offset);
    case 'V':
        if (n == 1) return "unk";
        if (n == 2) return m.zone_name;
        if (n == 3) return exemplar_city(m.zone_name).empty() ? "Unknown City" : exemplar_city(m.zone_name);
        return exemplar_city(m.zone_name).empty() ? gmt_long(m.offset) : exemplar_city(m.zone_name) + " Time";
    case 'X': return iso_offset(m.offset, n, true);
    case 'x': return iso_offset(m.offset, n, false);
    default: return std::string(static_cast<std::size_t>(n), t.letter);
    }
}

// ---- Parsing.

bool is_numeric(const Token& t) {
    switch (t.letter) {
    case 'y':
    case 'Y':
    case 'u':
    case 'r':
    case 'g':
    case 'w':
    case 'W':
    case 'd':
    case 'D':
    case 'F':
    case 'h':
    case 'H':
    case 'K':
    case 'k':
    case 'm':
    case 's':
    case 'S':
    case 'A': return true;
    case 'Q':
    case 'q':
    case 'M':
    case 'L':
    case 'e':
    case 'c': return t.count <= 2;
    default: return false;
    }
}

struct Reader {
    const std::string& text;
    std::size_t at = 0;

    bool done() const { return at >= text.size(); }
    std::optional<std::int64_t> number(std::size_t max_digits, std::size_t* digits = nullptr) {
        std::size_t end = at;
        const bool negative = end < text.size() && text[end] == '-';
        if (negative) ++end;
        const std::size_t start = end;
        std::int64_t value = 0;
        while (end < text.size() && end - start < max_digits && text[end] >= '0' && text[end] <= '9')
            value = value * 10 + (text[end++] - '0');
        if (end == start) return std::nullopt;
        if (digits != nullptr) *digits = end - start;
        at = end;
        return negative ? -value : value;
    }
    // The longest candidate matching here, case-insensitively.
    std::optional<std::size_t> choice(const std::vector<std::string>& candidates) {
        std::optional<std::size_t> best;
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            const std::string& c = candidates[i];
            if (c.empty() || text.size() - at < c.size() || strncasecmp(text.c_str() + at, c.c_str(), c.size()) != 0)
                continue;
            if (!best || c.size() > candidates[*best].size()) best = i;
        }
        if (best) at += candidates[*best].size();
        return best;
    }
    bool literal(const std::string& expected) {
        if (text.compare(at, expected.size(), expected) != 0) return false;
        at += expected.size();
        return true;
    }
    // "Z", "GMT", "UTC", or an offset after them or alone: +H, +HH, +HHMM, +HH:MM[:SS].
    std::optional<std::int64_t> offset() {
        if (literal("Z")) return 0;
        const bool named = literal("GMT") || literal("UTC") || literal("UT");
        if (done() || (text[at] != '+' && text[at] != '-'))
            return named ? std::optional<std::int64_t>(0) : std::nullopt;
        const std::int64_t sign = text[at++] == '-' ? -1 : 1;
        std::size_t digits = 0;
        const std::optional<std::int64_t> head = number(4, &digits);
        if (!head) return std::nullopt;
        std::int64_t hours = *head, minutes = 0, seconds = 0;
        if (digits > 2) hours = *head / 100, minutes = *head % 100;
        if (digits <= 2 && !done() && text[at] == ':') {
            ++at;
            const std::optional<std::int64_t> m = number(2);
            if (!m) return std::nullopt;
            minutes = *m;
            if (!done() && text[at] == ':') {
                ++at;
                const std::optional<std::int64_t> s = number(2);
                if (!s) return std::nullopt;
                seconds = *s;
            }
        }
        if (hours > 18 || minutes > 59 || seconds > 59) return std::nullopt;
        return sign * (hours * 3600 + minutes * 60 + seconds);
    }
};

struct Parsed {
    std::optional<std::int64_t> year, month, day, day_of_year, hour24, hour12, hour0_11, minute, second, offset;
    std::optional<bool> pm;
    bool bc = false, two_digit_year = false;
    double fraction = 0;
    Id zone = nullptr;
};

std::vector<std::string> as_vector(const auto& names) { return std::vector<std::string>(names.begin(), names.end()); }

bool parse_field(const Token& t, bool abutting, Reader& r, Parsed& p, const Names& names, Id zone) {
    const auto max_digits = static_cast<std::size_t>(abutting ? t.count : (t.letter == 'S' ? 9 : 10));
    if (is_numeric(t)) {
        std::size_t digits = 0;
        const std::optional<std::int64_t> value = r.number(max_digits, &digits);
        if (!value) return false;
        switch (t.letter) {
        case 'y': p.year = *value, p.two_digit_year = t.count == 2 && digits == 2; break;
        case 'u':
        case 'r': p.year = *value; break;
        case 'M':
        case 'L': p.month = *value; break;
        case 'd': p.day = *value; break;
        case 'D': p.day_of_year = *value; break;
        case 'H': p.hour24 = *value; break;
        case 'k': p.hour24 = *value == 24 ? 0 : *value; break;
        case 'h': p.hour12 = *value; break;
        case 'K': p.hour0_11 = *value; break;
        case 'm': p.minute = *value; break;
        case 's': p.second = *value; break;
        case 'S': p.fraction = static_cast<double>(*value) / std::pow(10.0, static_cast<double>(digits)); break;
        default: break;  // week, quarter and weekday numbers do not decide the date here
        }
        return true;
    }
    switch (t.letter) {
    case 'G': {
        const std::optional<std::size_t> era = r.choice({"Anno Domini", "Before Christ", "AD", "BC", "A", "B"});
        if (!era) return false;
        p.bc = *era % 2 == 1;
        return true;
    }
    case 'M':
    case 'L': {
        std::optional<std::size_t> month =
            r.choice(as_vector(t.letter == 'L' ? names.standalone_months : names.months));
        if (!month) month = r.choice(as_vector(t.letter == 'L' ? names.standalone_short_months : names.short_months));
        if (!month) return false;
        p.month = static_cast<std::int64_t>(*month) + 1;
        return true;
    }
    case 'E':
    case 'e':
    case 'c': return r.choice(as_vector(names.days)).has_value() || r.choice(as_vector(names.short_days)).has_value();
    case 'a':
    case 'b':
    case 'B': {
        const std::optional<std::size_t> half = r.choice({names.am, names.pm, "AM", "PM"});
        if (!half) return false;
        p.pm = *half % 2 == 1;
        return true;
    }
    case 'Q':
    case 'q':
        return r.choice({"Q1", "Q2", "Q3", "Q4", "1st quarter", "2nd quarter", "3rd quarter", "4th quarter"})
            .has_value();
    case 'z':
    case 'v': {
        // The formatter zone's own abbreviations, standard and daylight, or an offset.
        const std::size_t start = r.at;
        std::size_t end = start;
        while (end < r.text.size() &&
               ((r.text[end] >= 'A' && r.text[end] <= 'Z') || (r.text[end] >= 'a' && r.text[end] <= 'z')))
            ++end;
        const std::string word = r.text.substr(start, end - start);
        if (!word.empty() && word != "GMT" && word != "UTC" && word != "UT" && word != "Z") {
            for (const double when : {0.0, 15552000.0}) {
                Id date = cmsg(g_classes.date, "dateWithTimeIntervalSince1970:", when);
                if (utf8_of(msg(zone, "abbreviationForDate:", date)) == word) {
                    r.at = end;
                    p.zone = zone;
                    return true;
                }
            }
            return false;
        }
        [[fallthrough]];
    }
    case 'Z':
    case 'O':
    case 'X':
    case 'x': {
        const std::optional<std::int64_t> offset = r.offset();
        if (!offset) return false;
        p.offset = *offset;
        return true;
    }
    case 'V': {
        std::size_t end = r.at;
        while (end < r.text.size() && r.text[end] != ' ') ++end;
        Id named =
            cmsg(objc::class_named("NSTimeZone"), "timeZoneWithName:", string_utf8(r.text.substr(r.at, end - r.at)));
        if (named == nullptr) return false;
        r.at = end;
        p.zone = named;
        return true;
    }
    default: return r.literal(std::string(static_cast<std::size_t>(t.count), t.letter));
    }
}

Id parse(const std::string& format, const std::string& text, Id zone, const Names& names) {
    const std::vector<Token> tokens = tokenize(format);
    Reader r{text};
    Parsed p;
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        const Token& t = tokens[i];
        if (t.letter == 0) {
            if (!r.literal(t.literal)) return nullptr;
            continue;
        }
        const bool abutting = is_numeric(t) && i + 1 < tokens.size() && is_numeric(tokens[i + 1]);
        if (!parse_field(t, abutting, r, p, names, zone)) return nullptr;
    }
    if (!r.done()) return nullptr;

    // Missing fields are taken from 2000-01-01 00:00:00, as Apple's formatter does.
    std::int64_t year = p.year.value_or(2000);
    if (p.bc) year = 1 - year;
    if (p.two_digit_year) {
        // ICU's window: 80 years before now to 20 after.
        const std::chrono::year_month_day today{
            std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now())};
        const std::int64_t start = static_cast<int>(today.year()) - 80;
        year += start - start % 100;
        if (year < start) year += 100;
    }
    if (year < -32767 || year > 32767) return nullptr;
    std::int64_t days = 0;
    if (!p.month && !p.day && p.day_of_year) {
        const std::int64_t length = days_of(year + 1, 1, 1) - days_of(year, 1, 1);
        if (*p.day_of_year < 1 || *p.day_of_year > length) return nullptr;
        days = days_of(year, 1, 1) + *p.day_of_year - 1;
    } else {
        const std::int64_t month = p.month.value_or(1), day = p.day.value_or(1);
        if (month < 1 || month > 12 || day < 1 || day > month_length(year, static_cast<unsigned>(month)))
            return nullptr;
        days = days_of(year, static_cast<unsigned>(month), static_cast<unsigned>(day));
    }
    std::int64_t hour = 0;
    if (p.hour24) {
        hour = *p.hour24;
    } else if (p.hour12) {
        if (*p.hour12 < 1 || *p.hour12 > 12) return nullptr;
        hour = *p.hour12 % 12 + (p.pm.value_or(false) ? 12 : 0);
    } else if (p.hour0_11) {
        if (*p.hour0_11 > 11) return nullptr;
        hour = *p.hour0_11 + (p.pm.value_or(false) ? 12 : 0);
    } else if (p.pm.value_or(false)) {
        hour = 12;
    }
    const std::int64_t minute = p.minute.value_or(0), second = p.second.value_or(0);
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59) return nullptr;
    const std::int64_t local = days * kSecondsPerDay + hour * 3600 + minute * 60 + second;
    std::int64_t offset = 0;
    if (p.offset) {
        offset = *p.offset;
    } else {
        // The zone's offset at that local time: guess with the offset there, then correct once.
        Id in = p.zone != nullptr ? p.zone : zone;
        const auto offset_at = [&](std::int64_t unix_seconds) {
            return msg<std::int64_t>(
                in, "secondsFromGMTForDate:",
                cmsg(g_classes.date, "dateWithTimeIntervalSince1970:", static_cast<double>(unix_seconds)));
        };
        offset = offset_at(local - offset_at(local));
    }
    return cmsg(g_classes.date, "dateWithTimeIntervalSince1970:", static_cast<double>(local - offset) + p.fraction);
}

// ---- NSDateFormatter.

enum Style : std::uint64_t { kNoStyle = 0, kShort = 1, kMedium = 2, kLong = 3, kFull = 4 };

struct Formatter {
    std::string format;
    Id zone = nullptr, locale = nullptr;  // retained; nil means the default
    std::uint64_t date_style = kNoStyle, time_style = kNoStyle;
};

Formatter& formatter_of(Id self) {
    if (state_slot(self) == nullptr) state_slot(self) = new Formatter;
    return *state<Formatter>(self);
}

// en_US patterns as ICU has them; other locales build theirs from the C library's date and time formats.
std::string styled_format(const std::string& identifier, std::uint64_t date_style, std::uint64_t time_style) {
    const std::uint64_t date_at = std::min<std::uint64_t>(date_style, kFull);
    const std::uint64_t time_at = std::min<std::uint64_t>(time_style, kFull);
    const LocaleFacts& facts = locale_facts(identifier);
    if (identifier == "en_US" || (facts.language_name == "English" && facts.territory_name == "United States")) {
        static const std::array<const char*, 5> dates{"", "M/d/yy", "MMM d, y", "MMMM d, y", "EEEE, MMMM d, y"};
        static const std::array<const char*, 5> times{"", "h:mm a", "h:mm:ss a", "h:mm:ss a z", "h:mm:ss a zzzz"};
        const std::string date = dates[date_at], time = times[time_at];
        if (date.empty() || time.empty()) return date + time;
        return date + (date_style >= kLong ? " 'at' " : ", ") + time;
    }
    const std::array<std::string, 5> dates{
        "", facts.short_date, facts.day_first ? "d MMM y" : "MMM d, y", facts.day_first ? "d MMMM y" : "MMMM d, y",
        facts.day_first ? "EEEE d MMMM y" : "EEEE, MMMM d, y"};
    std::string short_time = facts.time;
    for (const char* seconds : {":ss", ".ss"}) {
        if (const std::size_t at = short_time.find(seconds); at != std::string::npos) short_time.erase(at, 3);
    }
    const std::array<std::string, 5> times{"", short_time, facts.time, facts.time + " z", facts.time + " zzzz"};
    const std::string& date = dates[date_at];
    const std::string& time = times[time_at];
    if (date.empty() || time.empty()) return date + time;
    return date + " " + time;
}

Id zone_or_default(const Formatter& f) {
    return f.zone != nullptr ? f.zone : cmsg(objc::class_named("NSTimeZone"), "defaultTimeZone");
}
Id locale_or_current(const Formatter& f) {
    return f.locale != nullptr ? f.locale : cmsg(objc::class_named("NSLocale"), "currentLocale");
}
std::string identifier_of(const Formatter& f) {
    Id identifier = msg(locale_or_current(f), "localeIdentifier");
    return identifier != nullptr ? utf8_of(identifier) : std::string();
}
const Names& names_of(const Formatter& f) { return names_for(identifier_of(f)); }
void restyle(Formatter& f) {
    if (f.date_style != kNoStyle || f.time_style != kNoStyle)
        f.format = styled_format(identifier_of(f), f.date_style, f.time_style);
}

std::string format_date(const Formatter& f, Id date) {
    const Moment m = moment_of(date, zone_or_default(f));
    const Names& names = names_of(f);
    std::string out;
    for (const Token& t : tokenize(f.format)) out += t.letter == 0 ? t.literal : format_field(t, m, names);
    return out;
}

void replace_retained(Id& slot, Id value) {
    Id copy = value != nullptr ? msg(value, "copy") : nullptr;
    if (slot != nullptr) objc::release(slot);
    slot = copy;
}

Id formatter_init(Id self, Sel) {
    formatter_of(self);
    return self;
}
void formatter_dealloc(Id self, Sel) {
    if (Formatter* f = state<Formatter>(self)) {
        for (Id held : {f->zone, f->locale}) {
            if (held != nullptr) objc::release(held);
        }
        delete f;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}
Id formatter_format(Id self, Sel) { return string_utf8(formatter_of(self).format); }
void formatter_set_format(Id self, Sel, Id format) {
    formatter_of(self).format = format != nullptr ? utf8_of(format) : std::string();
}
Id formatter_zone(Id self, Sel) { return zone_or_default(formatter_of(self)); }
void formatter_set_zone(Id self, Sel, Id zone) { replace_retained(formatter_of(self).zone, zone); }
Id formatter_locale(Id self, Sel) { return locale_or_current(formatter_of(self)); }
void formatter_set_locale(Id self, Sel, Id locale) {
    Formatter& f = formatter_of(self);
    if (locale != nullptr) objc::retain(locale);
    if (f.locale != nullptr) objc::release(f.locale);
    f.locale = locale;
    restyle(f);
}
std::uint64_t formatter_date_style(Id self, Sel) { return formatter_of(self).date_style; }
std::uint64_t formatter_time_style(Id self, Sel) { return formatter_of(self).time_style; }
void formatter_set_date_style(Id self, Sel, std::uint64_t style) {
    Formatter& f = formatter_of(self);
    f.date_style = style;
    f.format = styled_format(identifier_of(f), f.date_style, f.time_style);
}
void formatter_set_time_style(Id self, Sel, std::uint64_t style) {
    Formatter& f = formatter_of(self);
    f.time_style = style;
    f.format = styled_format(identifier_of(f), f.date_style, f.time_style);
}
Id formatter_string(Id self, Sel, Id date) {
    if (date == nullptr || !is_kind(date, g_classes.date)) return nullptr;
    return string_utf8(format_date(formatter_of(self), date));
}
Id formatter_object_string(Id self, Sel, Id object) { return formatter_string(self, nullptr, object); }

template <std::size_t N>
Id name_list(const std::array<std::string, N>& names) {
    std::vector<Id> items;
    for (const std::string& name : names) items.push_back(string_utf8(name));
    return array_from(items);
}
Id formatter_months(Id self, Sel) { return name_list(names_of(formatter_of(self)).months); }
Id formatter_short_months(Id self, Sel) { return name_list(names_of(formatter_of(self)).short_months); }
Id formatter_standalone_months(Id self, Sel) { return name_list(names_of(formatter_of(self)).standalone_months); }
Id formatter_short_standalone_months(Id self, Sel) {
    return name_list(names_of(formatter_of(self)).standalone_short_months);
}
Id formatter_weekdays(Id self, Sel) { return name_list(names_of(formatter_of(self)).days); }
Id formatter_short_weekdays(Id self, Sel) { return name_list(names_of(formatter_of(self)).short_days); }
Id formatter_am(Id self, Sel) { return string_utf8(names_of(formatter_of(self)).am); }
Id formatter_pm(Id self, Sel) { return string_utf8(names_of(formatter_of(self)).pm); }
Id formatter_date(Id self, Sel, Id text) {
    if (text == nullptr) return nullptr;
    const Formatter& f = formatter_of(self);
    return parse(f.format, utf8_of(text), zone_or_default(f), names_of(f));
}
Id formatter_localized(Class, Sel, Id date, std::uint64_t date_style, std::uint64_t time_style) {
    if (date == nullptr) return nullptr;
    Formatter f;
    f.format = styled_format(current_locale_identifier(), date_style, time_style);
    return string_utf8(format_date(f, date));
}
void formatter_set_behavior(Id, Sel, std::uint64_t) {}

}  // namespace

void define_date_formatter() {
    Builder("NSDateFormatter", &objc::g_nsobject_class)
        .ivar("_impl")
        .cmethod("localizedStringFromDate:dateStyle:timeStyle:", formatter_localized)
        .method("init", formatter_init)
        .method("dealloc", formatter_dealloc)
        .method("dateFormat", formatter_format)
        .method("setDateFormat:", formatter_set_format)
        .method("timeZone", formatter_zone)
        .method("setTimeZone:", formatter_set_zone)
        .method("locale", formatter_locale)
        .method("setLocale:", formatter_set_locale)
        .method("dateStyle", formatter_date_style)
        .method("setDateStyle:", formatter_set_date_style)
        .method("timeStyle", formatter_time_style)
        .method("setTimeStyle:", formatter_set_time_style)
        .method("setFormatterBehavior:", formatter_set_behavior)
        .method("stringFromDate:", formatter_string)
        .method("stringForObjectValue:", formatter_object_string)
        .method("dateFromString:", formatter_date)
        .method("monthSymbols", formatter_months)
        .method("shortMonthSymbols", formatter_short_months)
        .method("standaloneMonthSymbols", formatter_standalone_months)
        .method("shortStandaloneMonthSymbols", formatter_short_standalone_months)
        .method("weekdaySymbols", formatter_weekdays)
        .method("shortWeekdaySymbols", formatter_short_weekdays)
        .method("AMSymbol", formatter_am)
        .method("PMSymbol", formatter_pm)
        .finish();
}

}  // namespace nightcap::darwin::fnd
