// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// NSLocale, NSTimeZone, NSUserDefaults and NSOrderedSet.

#include <fcntl.h>
#include <langinfo.h>
#include <sys/file.h>
#include <unistd.h>
#include <locale.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <vector>

#include "fnd_string.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/libsystem.h"

namespace nightcap::darwin::fnd {

namespace {

// ---- NSLocale.

std::string locale_identifier() {
    for (const char* name : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        const char* value = std::getenv(name);
        if (value == nullptr || *value == '\0' || std::strcmp(value, "C") == 0 || std::strcmp(value, "POSIX") == 0)
            continue;
        std::string id(value);
        id.erase(id.find_first_of(".@") == std::string::npos ? id.size() : id.find_first_of(".@"));
        return id;
    }
    return "en_US";
}

// A strftime pattern from the locale database as a TR35 pattern; letters outside a field are quoted.
std::string tr35_from_strftime(std::string_view pattern, locale_t loc, int depth = 0) {
    std::string out, literal;
    const auto flush = [&] {
        if (literal.empty()) return;
        const bool letters = std::any_of(literal.begin(), literal.end(), [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '\'';
        });
        if (letters) {
            out += '\'';
            for (char c : literal) out += c == '\'' ? std::string("''") : std::string(1, c);
            out += '\'';
        } else {
            out += literal;
        }
        literal.clear();
    };
    for (std::size_t i = 0; i < pattern.size(); ++i) {
        if (pattern[i] != '%' || i + 1 == pattern.size()) {
            literal += pattern[i];
            continue;
        }
        char field = pattern[++i];
        while ((field == 'E' || field == 'O' || field == '-' || field == '_' || field == '0') && i + 1 < pattern.size())
            field = pattern[++i];
        static const std::map<char, const char*> simple{
            {'d', "dd"},  {'e', "d"},        {'m', "MM"},    {'y', "yy"},       {'Y', "y"},      {'b', "MMM"},
            {'h', "MMM"}, {'B', "MMMM"},     {'a', "EEE"},   {'A', "EEEE"},     {'H', "HH"},     {'k', "H"},
            {'I', "hh"},  {'l', "h"},        {'M', "mm"},    {'S', "ss"},       {'p', "a"},      {'P', "a"},
            {'Z', "zzz"}, {'T', "HH:mm:ss"}, {'R', "HH:mm"}, {'D', "MM/dd/yy"}, {'F', "y-MM-dd"}};
        flush();
        if (field == 'r' && depth == 0) {
            out += tr35_from_strftime(nl_langinfo_l(T_FMT_AMPM, loc), loc, depth + 1);
        } else if (field == 'n' || field == 't') {
            out += ' ';
        } else if (field == '%') {
            literal += '%';
        } else if (const auto known = simple.find(field); known != simple.end()) {
            out += known->second;
        }
    }
    flush();
    return out;
}

// Quotation marks are not in the C library's database; these follow CLDR for the languages that differ from English.
void set_quotes(LocaleFacts& facts, std::string_view language) {
    struct Quotes {
        const char *language, *begin, *end, *alt_begin, *alt_end;
    };
    static constexpr Quotes kTable[] = {
        {"de", "\u201e", "\u201c", "\u201a", "\u2018"}, {"fr", "\u00ab", "\u00bb", "\u201c", "\u201d"},
        {"es", "\u00ab", "\u00bb", "\u201c", "\u201d"}, {"it", "\u00ab", "\u00bb", "\u201c", "\u201d"},
        {"ru", "\u00ab", "\u00bb", "\u201e", "\u201c"}, {"pl", "\u201e", "\u201d", "\u00ab", "\u00bb"},
        {"ja", "\u300c", "\u300d", "\u300e", "\u300f"}, {"sv", "\u201d", "\u201d", "\u2019", "\u2019"},
    };
    for (const Quotes& q : kTable) {
        if (language == q.language) {
            facts.quote_begin = q.begin, facts.quote_end = q.end;
            facts.alt_quote_begin = q.alt_begin, facts.alt_quote_end = q.alt_end;
        }
    }
}

LocaleFacts read_facts(const std::string& identifier) {
    LocaleFacts facts;
    facts.language_name = "English";
    facts.territory_name = "United States";
    std::string name = identifier;
    std::replace(name.begin(), name.end(), '-', '_');
    locale_t loc = newlocale(LC_ALL_MASK, (name + ".UTF-8").c_str(), nullptr);
    if (loc == nullptr) loc = newlocale(LC_ALL_MASK, name.c_str(), nullptr);
    if (loc == nullptr) return facts;
    const auto item = [loc](nl_item which) { return std::string(nl_langinfo_l(which, loc)); };
    // The C and POSIX locales leave these empty; the en_US defaults stand for them.
    const auto set_text = [](std::string& field, std::string value) {
        if (!value.empty()) field = std::move(value);
    };
    set_text(facts.decimal, item(RADIXCHAR));
    set_text(facts.grouping, item(THOUSEP));
    // CRNCYSTR starts with '-' when the symbol goes first, '+' after, '.' in place of the decimal point.
    const std::string currency = item(CRNCYSTR);
    if (currency.size() > 1) {
        facts.currency_first = currency[0] != '+';
        facts.currency_symbol = currency.substr(1);
    }
    std::string code = item(__INT_CURR_SYMBOL);
    code.erase(std::find_if(code.rbegin(), code.rend(), [](char c) { return c != ' '; }).base(), code.end());
    if (!code.empty()) facts.currency_code = code;
    facts.currency_spaced = item(__P_SEP_BY_SPACE)[0] == 1;
    facts.metric = item(_NL_MEASUREMENT_MEASUREMENT)[0] != 2;
    // first_weekday counts from week_1stday's day: 1997-11-30 is a Sunday, 1997-12-01 a Monday.
    const int weekday = static_cast<unsigned char>(item(_NL_TIME_FIRST_WEEKDAY)[0]);
    const auto week_start =
        static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(nl_langinfo_l(_NL_TIME_WEEK_1STDAY, loc)));
    if (weekday >= 1 && weekday <= 7) facts.first_weekday = (weekday - 1 + (week_start == 19971201 ? 1 : 0)) % 7 + 1;
    // Native names, as a Mac shows them: "English", "Deutsch".
    set_text(facts.language_name, item(_NL_ADDRESS_LANG_NAME));
    set_text(facts.territory_name, item(_NL_ADDRESS_COUNTRY_NAME));
    facts.short_date = tr35_from_strftime(item(D_FMT), loc);
    facts.time = tr35_from_strftime(item(T_FMT), loc);
    facts.day_first = facts.short_date.find('d') < facts.short_date.find('M');
    set_quotes(facts, std::string_view(name).substr(0, name.find('_')));
    freelocale(loc);
    return facts;
}

Id locale_current(Class cls, Sel) {
    static Id instance = make_instance(cls);
    return instance;
}
// A locale made from a name keeps it; the current one follows the environment.
std::string identifier_of(Id self) {
    const std::string* named = state<std::string>(self);
    return named != nullptr ? *named : locale_identifier();
}
Id locale_init_identifier(Id self, Sel, Id identifier) {
    delete state<std::string>(self);
    state_slot(self) = identifier != nullptr ? new std::string(utf8_of(identifier)) : nullptr;
    return self;
}
void locale_dealloc(Id self, Sel) {
    delete state<std::string>(self);
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}
Id locale_identifier_get(Id self, Sel) { return string_utf8(identifier_of(self)); }
Id locale_language(Id self, Sel) {
    const std::string id = identifier_of(self);
    return string_utf8(id.substr(0, id.find('_')));
}
Id locale_country(Id self, Sel) {
    const std::string id = identifier_of(self);
    const std::size_t underscore = id.find('_');
    return underscore == std::string::npos ? nullptr : string_utf8(id.substr(underscore + 1));
}
Id locale_object_for_key(Id self, Sel, Id key) {
    const std::string name = key != nullptr ? utf8_of(key) : "";
    if (name == "kCFLocaleCountryCodeKey") return locale_country(self, nullptr);
    if (name == "kCFLocaleLanguageCodeKey") return locale_language(self, nullptr);
    if (name == "kCFLocaleIdentifierKey") return locale_identifier_get(self, nullptr);
    const std::string identifier = identifier_of(self);
    const LocaleFacts& facts = locale_facts(identifier);
    static const std::map<std::string, std::string LocaleFacts::*, std::less<>> kText{
        {"kCFLocaleDecimalSeparatorKey", &LocaleFacts::decimal},
        {"kCFLocaleGroupingSeparatorKey", &LocaleFacts::grouping},
        {"kCFLocaleCurrencySymbolKey", &LocaleFacts::currency_symbol},
        {"kCFLocaleCurrencyCodeKey", &LocaleFacts::currency_code},
        {"kCFLocaleQuotationBeginDelimiterKey", &LocaleFacts::quote_begin},
        {"kCFLocaleQuotationEndDelimiterKey", &LocaleFacts::quote_end},
        {"kCFLocaleAlternateQuotationBeginDelimiterKey", &LocaleFacts::alt_quote_begin},
        {"kCFLocaleAlternateQuotationEndDelimiterKey", &LocaleFacts::alt_quote_end}};
    if (const auto text = kText.find(name); text != kText.end()) return string_utf8(facts.*(text->second));
    if (name == "kCFLocaleMeasurementSystemKey") return string_utf8(facts.metric ? "Metric" : "U.S.");
    if (name == "kCFLocaleUsesMetricSystemKey") return boolean_object(facts.metric);
    return nullptr;
}

// ---- NSTimeZone: the local zone (localtime_r, so TZ applies), a tz database zone, or a fixed offset.

struct Zone {
    std::string name;
    const std::chrono::time_zone* tz = nullptr;
    bool fixed = false;
    std::int64_t offset = 0;
};

std::string zone_name() {
    if (const char* tz = std::getenv("TZ"); tz != nullptr && *tz != '\0') return tz[0] == ':' ? tz + 1 : tz;
    std::error_code ec;
    const std::string target = std::filesystem::read_symlink("/etc/localtime", ec).string();
    const std::size_t at = target.find("zoneinfo/");
    return ec || at == std::string::npos ? "UTC" : target.substr(at + 9);
}

std::string gmt_abbreviation(std::int64_t offset) {
    if (offset == 0) return "GMT";
    const std::int64_t minutes = (offset < 0 ? -offset : offset) / 60;
    char text[24];
    if (minutes % 60 == 0)
        std::snprintf(text, sizeof(text), "GMT%c%lld", offset < 0 ? '-' : '+', static_cast<long long>(minutes / 60));
    else
        std::snprintf(text, sizeof(text), "GMT%c%lld:%02lld", offset < 0 ? '-' : '+',
                      static_cast<long long>(minutes / 60), static_cast<long long>(minutes % 60));
    return text;
}

struct ZoneInfo {
    std::int64_t offset;
    std::string abbreviation;
};
ZoneInfo zone_info(const Zone& zone, double unix_seconds) {
    if (zone.fixed) return {zone.offset, gmt_abbreviation(zone.offset)};
    const auto seconds = static_cast<std::int64_t>(std::floor(unix_seconds));
    ZoneInfo info{};
    if (zone.tz != nullptr) {
        const std::chrono::sys_info at = zone.tz->get_info(std::chrono::sys_seconds{std::chrono::seconds{seconds}});
        info = {at.offset.count(), at.abbrev};
    } else {
        const auto when = static_cast<std::time_t>(seconds);
        std::tm local{};
        localtime_r(&when, &local);
        info = {local.tm_gmtoff, local.tm_zone != nullptr ? local.tm_zone : ""};
    }
    // tzdata writes "+0530" for zones without a name.
    if (info.abbreviation.empty() || info.abbreviation[0] == '+' || info.abbreviation[0] == '-')
        info.abbreviation = gmt_abbreviation(info.offset);
    return info;
}

const Zone& zone_of(Id self) {
    static const Zone fallback{"GMT", nullptr, true, 0};
    const Zone* zone = state<Zone>(self);
    return zone != nullptr ? *zone : fallback;
}
double unix_of(Id date) {
    return date != nullptr ? msg<double>(date, "timeIntervalSince1970")
                           : std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
}

Id zone_make(Class cls, Zone zone) {
    Id self = make_instance(cls);
    state_slot(self) = new Zone(std::move(zone));
    return self;
}
Id zone_default(Class cls, Sel) {
    static Id instance = zone_make(cls, Zone{zone_name()});
    return instance;
}
// locate_zone throws, and this code has no exceptions; the database lists are sorted by name.
const std::chrono::time_zone* find_zone(std::string_view name) {
    const std::chrono::tzdb& db = std::chrono::get_tzdb();
    std::string_view target = name;
    const auto link = std::ranges::lower_bound(db.links, name, {}, &std::chrono::time_zone_link::name);
    if (link != db.links.end() && link->name() == name) target = link->target();
    const auto zone = std::ranges::lower_bound(db.zones, target, {}, &std::chrono::time_zone::name);
    return zone != db.zones.end() && zone->name() == target ? &*zone : nullptr;
}
Id zone_with_name(Class cls, Sel, Id name) {
    if (name == nullptr) return nullptr;
    const std::string text = utf8_of(name);
    const std::chrono::time_zone* tz = find_zone(text);
    return tz != nullptr ? keep(zone_make(cls, Zone{text, tz})) : nullptr;
}
Id zone_with_offset(Class cls, Sel, std::int64_t seconds) {
    if (seconds < -18 * 3600 || seconds > 18 * 3600) return nullptr;
    const std::int64_t minutes = (seconds < 0 ? -seconds : seconds) / 60;
    char name[16];
    std::snprintf(name, sizeof(name), "GMT%c%02lld%02lld", seconds < 0 ? '-' : '+',
                  static_cast<long long>(minutes / 60), static_cast<long long>(minutes % 60));
    return keep(zone_make(cls, Zone{seconds == 0 ? "GMT" : name, nullptr, true, seconds}));
}
void zone_dealloc(Id self, Sel) {
    delete state<Zone>(self);
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}
Id zone_name_get(Id self, Sel) { return string_utf8(zone_of(self).name); }
Id zone_abbreviation_for(Id self, Sel, Id date) {
    return string_utf8(zone_info(zone_of(self), unix_of(date)).abbreviation);
}
Id zone_abbreviation(Id self, Sel) { return zone_abbreviation_for(self, nullptr, nullptr); }
std::int64_t zone_offset_for(Id self, Sel, Id date) { return zone_info(zone_of(self), unix_of(date)).offset; }
std::int64_t zone_offset(Id self, Sel) { return zone_offset_for(self, nullptr, nullptr); }
bool zone_equal(Id self, Sel, Id other) {
    if (other == self) return true;
    if (other == nullptr || objc::class_of(other) != objc::class_of(self)) return false;
    const Zone &a = zone_of(self), &b = zone_of(other);
    return a.name == b.name && a.fixed == b.fixed && a.offset == b.offset;
}
std::uint64_t zone_hash(Id self, Sel) { return std::hash<std::string>{}(zone_of(self).name); }
Id zone_copy(Id self, Sel, void*) { return objc::retain(self); }

// Qt searches for transitions from -DBL_MAX, far outside what std::chrono takes.
constexpr double kZoneSecondsLimit = 1e11;

// The stretch of the tz database around a moment; nothing for a fixed offset or a TZ rule string.
std::optional<std::chrono::sys_info> zone_period(const Zone& zone, double unix_seconds) {
    if (zone.fixed) return std::nullopt;
    const std::chrono::time_zone* tz = zone.tz != nullptr ? zone.tz : find_zone(zone.name);
    if (tz == nullptr) return std::nullopt;
    const auto seconds =
        static_cast<std::int64_t>(std::floor(std::clamp(unix_seconds, -kZoneSecondsLimit, kZoneSecondsLimit)));
    return tz->get_info(std::chrono::sys_seconds{std::chrono::seconds{seconds}});
}
double daylight_offset(const Zone& zone, double unix_seconds) {
    const auto period = zone_period(zone, unix_seconds);
    return period ? std::chrono::duration<double>(period->save).count() : 0;
}
std::optional<double> next_transition(const Zone& zone, double after) {
    const auto period = zone_period(zone, after);
    if (!period) return std::nullopt;
    const auto end = static_cast<double>(period->end.time_since_epoch().count());
    return end > after && end < kZoneSecondsLimit ? std::optional<double>(end) : std::nullopt;
}
double zone_daylight_offset_for(Id self, Sel, Id date) { return daylight_offset(zone_of(self), unix_of(date)); }
bool zone_is_daylight_for(Id self, Sel, Id date) { return daylight_offset(zone_of(self), unix_of(date)) != 0; }
Id zone_next_transition_after(Id self, Sel, Id date) {
    const std::optional<double> next = next_transition(zone_of(self), unix_of(date));
    return next ? cmsg(objc::class_named("NSDate"), "dateWithTimeIntervalSince1970:", *next) : nullptr;
}
// The C library has no long zone names, so every style answers the abbreviation of its season.
Id zone_localized_name(Id self, Sel, std::int64_t style, Id) {
    const Zone& zone = zone_of(self);
    const bool daylight = style == 2 || style == 3, generic = style >= 4;
    double at = unix_of(nullptr);
    for (int i = 0; i < 2 && !generic && (daylight_offset(zone, at) != 0) != daylight; ++i)
        at = next_transition(zone, at).value_or(at);
    return string_utf8(zone_info(zone, at).abbreviation);
}
// The default zone is read once, so there is no cache to drop.
void zone_reset_system(Class, Sel) {}
Id zone_known_names(Class, Sel) {
    static Id names = [] {
        const std::chrono::tzdb& db = std::chrono::get_tzdb();
        std::vector<Id> items;
        items.reserve(db.zones.size() + db.links.size());
        for (const std::chrono::time_zone& zone : db.zones) items.push_back(string_utf8(zone.name()));
        for (const std::chrono::time_zone_link& link : db.links) items.push_back(string_utf8(link.name()));
        return new_array(items);
    }();
    return names;
}

// ---- NSUserDefaults: one store, shared with CFPreferences. Studio's is saved where macOS keeps it; the Player's lasts
// for the session.

std::mutex g_defaults_lock;
std::string g_defaults_file;  // empty: memory only
// Studio only: the keys set since the last save.
std::set<std::string> g_defaults_changed;
bool g_defaults_dirty = false;
std::chrono::steady_clock::time_point g_defaults_written;

std::string defaults_file() {
    if (!host_displays()) return {};
    const char* home = home_directory();
    Id bundle = cmsg(objc::class_named("NSBundle"), "mainBundle");
    Id id = bundle != nullptr ? msg(bundle, "bundleIdentifier") : nullptr;
    if (home == nullptr || home[0] != '/' || id == nullptr || !is_string(id)) return {};
    const std::string name = utf8_of(id);
    if (name.empty() || name.starts_with('.') || name.find('/') != std::string::npos) return {};
    return std::string(home) + "/Library/Preferences/" + name + ".plist";
}

Id new_mutable_dictionary() { return msg(cmsg(g_classes.mutable_dictionary, "alloc"), "init"); }

// Null when there is none, or it can't be read.
Id saved_defaults() {
    std::ifstream in(g_defaults_file, std::ios::binary);
    if (g_defaults_file.empty() || !in) return nullptr;
    const std::string bytes{std::istreambuf_iterator<char>(in), {}};
    Id saved = plist_read(bytes);
    return saved != nullptr && is_kind(saved, g_classes.dictionary) ? saved : nullptr;
}

Id defaults_store() {
    static Id store = [] {
        Id dictionary = new_mutable_dictionary();
        g_defaults_file = defaults_file();
        if (Id saved = saved_defaults()) msg<void>(dictionary, "addEntriesFromDictionary:", saved);
        return dictionary;
    }();
    return store;
}
// registerDefaults: values answer only for unset keys and are never saved.
Id defaults_registered() {
    static Id registered = new_mutable_dictionary();
    return registered;
}

// Takes what another Studio saved since, keeping the keys set here.
void merge_saved_defaults() {
    Id saved = saved_defaults();
    if (saved == nullptr) return;
    Id merged = new_mutable_dictionary();
    msg<void>(merged, "addEntriesFromDictionary:", saved);
    for (const std::string& name : g_defaults_changed) {
        Id key = string_utf8(name);
        if (Id value = msg(defaults_store(), "objectForKey:", key))
            msg<void>(merged, "setObject:forKey:", value, key);
        else
            msg<void>(merged, "removeObjectForKey:", key);
    }
    msg<void>(defaults_store(), "setDictionary:", merged);
    objc::release(merged);
}

void write_defaults() {
    const std::optional<std::string> bytes = plist_binary(defaults_store());
    if (!bytes) return;
    const std::string temp = g_defaults_file + "." + std::to_string(::getpid()) + ".tmp";
    const int fd = ::open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return;
    const bool written = ::write(fd, bytes->data(), bytes->size()) == static_cast<ssize_t>(bytes->size());
    ::close(fd);
    if (!written || ::rename(temp.c_str(), g_defaults_file.c_str()) != 0) {
        ::unlink(temp.c_str());
        return;
    }
    g_defaults_dirty = false;
    g_defaults_changed.clear();
    g_defaults_written = std::chrono::steady_clock::now();
}

// Under g_defaults_lock. Written to a temporary file, then renamed over the old one.
void save_defaults() {
    if (!g_defaults_dirty || g_defaults_file.empty()) return;
    const std::filesystem::path folder = std::filesystem::path(g_defaults_file).parent_path();
    std::error_code ignored;
    std::filesystem::create_directories(folder, ignored);
    // Each place Studio opens is another Studio with the same file, so they take turns.
    const int turn = ::open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (turn >= 0) (void)::flock(turn, LOCK_EX);
    merge_saved_defaults();
    write_defaults();
    if (turn >= 0) ::close(turn);
}

Id defaults_shared(Class cls, Sel) {
    static Id instance = make_instance(cls);
    return instance;
}
// Retained and autoreleased under the lock: another thread's set may drop the store's reference.
Id defaults_object(Id, Sel, Id key) {
    const std::lock_guard guard(g_defaults_lock);
    if (key == nullptr) return nullptr;
    Id value = msg(defaults_store(), "objectForKey:", key);
    if (value == nullptr) value = msg(defaults_registered(), "objectForKey:", key);
    return value == nullptr ? nullptr : keep(objc::retain(value));
}
void defaults_set(Id, Sel, Id value, Id key) {
    const std::lock_guard guard(g_defaults_lock);
    if (key == nullptr) return;
    if (value == nullptr)
        msg<void>(defaults_store(), "removeObjectForKey:", key);
    else
        msg<void>(defaults_store(), "setObject:forKey:", value, key);
    g_defaults_dirty = true;
    if (host_displays()) g_defaults_changed.insert(utf8_of(key));
    // At most one write a second; a crash keeps everything set before the last one.
    if (std::chrono::steady_clock::now() - g_defaults_written >= std::chrono::seconds(1)) save_defaults();
}
void defaults_remove(Id self, Sel, Id key) { defaults_set(self, nullptr, nullptr, key); }
bool defaults_bool(Id self, Sel, Id key) {
    Id value = defaults_object(self, nullptr, key);
    return value != nullptr && is_kind(value, g_classes.number) && msg<bool>(value, "boolValue");
}
Id defaults_string(Id self, Sel, Id key) {
    Id value = defaults_object(self, nullptr, key);
    return value != nullptr && is_string(value) ? value : nullptr;
}
std::int64_t defaults_integer(Id self, Sel, Id key) {
    Id value = defaults_object(self, nullptr, key);
    return value != nullptr && is_kind(value, g_classes.number) ? msg<std::int64_t>(value, "longLongValue") : 0;
}
double defaults_double(Id self, Sel, Id key) {
    Id value = defaults_object(self, nullptr, key);
    return value != nullptr && is_kind(value, g_classes.number) ? msg<double>(value, "doubleValue") : 0;
}
void defaults_set_bool(Id self, Sel, bool value, Id key) { defaults_set(self, nullptr, number_bool(value), key); }
void defaults_set_integer(Id self, Sel, std::int64_t value, Id key) {
    defaults_set(self, nullptr, number_integer(value), key);
}
void defaults_set_double(Id self, Sel, double value, Id key) { defaults_set(self, nullptr, number_double(value), key); }
bool defaults_sync(Id, Sel) {
    const std::lock_guard guard(g_defaults_lock);
    save_defaults();
    return true;
}
Id defaults_domain(Id, Sel, Id) { return nullptr; }
Id defaults_array(Id self, Sel, Id key) {
    Id value = defaults_object(self, nullptr, key);
    return value != nullptr && is_kind(value, g_classes.array) ? value : nullptr;
}
Id defaults_dictionary(Id self, Sel, Id key) {
    Id value = defaults_object(self, nullptr, key);
    return value != nullptr && is_kind(value, g_classes.dictionary) ? value : nullptr;
}
Id defaults_representation(Id, Sel) {
    const std::lock_guard guard(g_defaults_lock);
    Id merged = keep(msg(defaults_registered(), "mutableCopy"));
    msg<void>(merged, "addEntriesFromDictionary:", defaults_store());
    return merged;
}
Id defaults_init_suite(Id self, Sel, Id) { return self; }
void defaults_suite(Id, Sel, Id) {}
Id defaults_data(Id self, Sel, Id key) {
    Id value = defaults_object(self, nullptr, key);
    return value != nullptr && is_kind(value, g_classes.data) ? value : nullptr;
}
void defaults_set_domain(Id, Sel, Id, Id) {}
void defaults_remove_domain(Id, Sel, Id) {}
void defaults_register(Id, Sel, Id dictionary) {
    const std::lock_guard guard(g_defaults_lock);
    if (dictionary != nullptr) msg<void>(defaults_registered(), "addEntriesFromDictionary:", dictionary);
}

// ---- NSCalendar: the Gregorian calendar of the current locale.

Id calendar_current(Class cls, Sel) {
    static Id instance = make_instance(cls);
    return instance;
}
std::uint64_t calendar_first_weekday(Id, Sel) {
    const std::string identifier = locale_identifier();
    return static_cast<std::uint64_t>(locale_facts(identifier).first_weekday);
}
Id calendar_identifier(Id, Sel) { return constant_string("gregorian"); }
Id calendar_locale(Id, Sel) { return cmsg(objc::class_named("NSLocale"), "currentLocale"); }

// ---- NSNumberFormatter: the no-style, decimal, currency and percent styles, with the locale's separators.

enum NumberStyle : std::uint64_t { kPlain = 0, kDecimal = 1, kCurrency = 2, kPercent = 3 };

struct NumberFormat {
    std::uint64_t style = kPlain;
    Id locale = nullptr;  // retained; nil means the current locale
    std::optional<std::string> currency_symbol;
};

NumberFormat& number_format_of(Id self) {
    if (state_slot(self) == nullptr) state_slot(self) = new NumberFormat;
    return *state<NumberFormat>(self);
}

std::string grouped(const std::string& digits, const std::string& separator) {
    std::string out;
    for (std::size_t i = 0; i < digits.size(); ++i) {
        if (i != 0 && (digits.size() - i) % 3 == 0) out += separator;
        out += digits[i];
    }
    return out;
}

std::string format_number(const NumberFormat& f, double value) {
    Id identifier = f.locale != nullptr ? msg(f.locale, "localeIdentifier") : nullptr;
    const std::string name = identifier != nullptr ? utf8_of(identifier) : locale_identifier();
    const LocaleFacts& facts = locale_facts(name);
    if (std::isnan(value)) return "NaN";
    if (f.style == kPercent) value *= 100;
    const bool negative = std::signbit(value) && value != 0;
    const int fraction = f.style == kCurrency ? 2 : f.style == kDecimal ? 3 : 0;
    char buffer[512];
    std::snprintf(buffer, sizeof buffer, "%.*f", fraction, std::fabs(value));
    std::string text = buffer;
    if (text == "inf") return negative ? "-\u221e" : "\u221e";
    std::string whole = text.substr(0, text.find('.'));
    std::string part = text.find('.') == std::string::npos ? "" : text.substr(text.find('.') + 1);
    if (f.style == kDecimal) {
        while (!part.empty() && part.back() == '0') part.pop_back();
    }
    std::string number = f.style == kPlain ? whole : grouped(whole, facts.grouping);
    if (!part.empty()) number += facts.decimal + part;
    if (f.style == kPercent) number += "%";
    if (f.style == kCurrency) {
        const std::string symbol = f.currency_symbol.value_or(facts.currency_symbol);
        const std::string gap = facts.currency_spaced ? "\u00a0" : "";
        number = facts.currency_first ? symbol + gap + number : number + gap + symbol;
    }
    return negative && number.find_first_of("123456789") != std::string::npos ? "-" + number : number;
}

Id number_format_init(Id self, Sel) {
    number_format_of(self);
    return self;
}
void number_format_dealloc(Id self, Sel) {
    if (NumberFormat* f = state<NumberFormat>(self)) {
        if (f->locale != nullptr) objc::release(f->locale);
        delete f;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}
std::uint64_t number_format_style(Id self, Sel) { return number_format_of(self).style; }
void number_format_set_style(Id self, Sel, std::uint64_t style) { number_format_of(self).style = style; }
Id number_format_locale(Id self, Sel) {
    Id locale = number_format_of(self).locale;
    return locale != nullptr ? locale : cmsg(objc::class_named("NSLocale"), "currentLocale");
}
void number_format_set_locale(Id self, Sel, Id locale) {
    NumberFormat& f = number_format_of(self);
    if (locale != nullptr) objc::retain(locale);
    if (f.locale != nullptr) objc::release(f.locale);
    f.locale = locale;
}
Id number_format_currency(Id self, Sel) {
    const NumberFormat& f = number_format_of(self);
    if (f.currency_symbol) return string_utf8(*f.currency_symbol);
    Id identifier = f.locale != nullptr ? msg(f.locale, "localeIdentifier") : nullptr;
    const std::string name = identifier != nullptr ? utf8_of(identifier) : locale_identifier();
    return string_utf8(locale_facts(name).currency_symbol);
}
void number_format_set_currency(Id self, Sel, Id symbol) {
    NumberFormat& f = number_format_of(self);
    if (symbol == nullptr)
        f.currency_symbol.reset();
    else
        f.currency_symbol = utf8_of(symbol);
}
Id number_format_string(Id self, Sel, Id number) {
    if (number == nullptr || !is_kind(number, g_classes.number)) return nullptr;
    return string_utf8(format_number(number_format_of(self), msg<double>(number, "doubleValue")));
}

// ---- NSOrderedSet: an array that refuses duplicates.

Id items_of(Id self) { return static_cast<Id>(state_slot(self)); }

Id ordered_alloc_state(Id self) {
    state_slot(self) = objc::retain(msg(cmsg(g_classes.mutable_array, "alloc"), "init"));
    return self;
}
Id ordered_init(Id self, Sel) { return ordered_alloc_state(self); }
void ordered_add(Id self, Sel, Id object);
Id ordered_init_array(Id self, Sel, Id array) {
    ordered_alloc_state(self);
    if (const auto* list = array_items(array)) {
        for (Id item : *list) ordered_add(self, nullptr, item);
    }
    return self;
}
Id ordered_make(Class cls, Sel) { return keep(ordered_alloc_state(make_instance(cls))); }
Id ordered_make_array(Class cls, Sel, Id array) { return keep(ordered_init_array(make_instance(cls), nullptr, array)); }
void ordered_dealloc(Id self, Sel) {
    if (Id items = items_of(self)) objc::release(items);
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}
std::uint64_t ordered_count(Id self, Sel) { return msg<std::uint64_t>(items_of(self), "count"); }
bool ordered_contains(Id self, Sel, Id object) { return msg<bool>(items_of(self), "containsObject:", object); }
Id ordered_object_at(Id self, Sel, std::uint64_t index) { return msg(items_of(self), "objectAtIndex:", index); }
std::uint64_t ordered_index_of(Id self, Sel, Id object) {
    return msg<std::uint64_t>(items_of(self), "indexOfObject:", object);
}
Id ordered_first(Id self, Sel) { return msg(items_of(self), "firstObject"); }
Id ordered_last(Id self, Sel) { return msg(items_of(self), "lastObject"); }
Id ordered_array(Id self, Sel) { return keep(msg(items_of(self), "copy")); }
Id ordered_enumerator(Id self, Sel) { return msg(items_of(self), "objectEnumerator"); }
std::uint64_t ordered_fast(Id self, Sel, FastState* out, Id* buffer, std::uint64_t length) {
    return msg<std::uint64_t>(items_of(self), "countByEnumeratingWithState:objects:count:", out, buffer, length);
}
void ordered_add(Id self, Sel, Id object) {
    if (object != nullptr && !ordered_contains(self, nullptr, object)) msg<void>(items_of(self), "addObject:", object);
}
void ordered_remove(Id self, Sel, Id object) { msg<void>(items_of(self), "removeObject:", object); }
void ordered_remove_all(Id self, Sel) { msg<void>(items_of(self), "removeAllObjects"); }

}  // namespace

std::string current_locale_identifier() { return locale_identifier(); }

const LocaleFacts& locale_facts(const std::string& identifier) {
    static std::mutex lock;
    static std::map<std::string, std::unique_ptr<LocaleFacts>> cache;
    const std::lock_guard guard(lock);
    std::unique_ptr<LocaleFacts>& facts = cache[identifier];
    if (facts == nullptr) facts = std::make_unique<LocaleFacts>(read_facts(identifier));
    return *facts;
}

void define_misc() {
    Class root = &objc::g_nsobject_class;
    Builder("NSLocale", root)
        .ivar("_impl")
        .cmethod("currentLocale", locale_current)
        .cmethod("systemLocale", locale_current)
        .cmethod("autoupdatingCurrentLocale", locale_current)
        .method("initWithLocaleIdentifier:", locale_init_identifier)
        .method("dealloc", locale_dealloc)
        .method("localeIdentifier", locale_identifier_get)
        .method("languageCode", locale_language)
        .method("countryCode", locale_country)
        .method("objectForKey:", locale_object_for_key)
        .finish();
    Builder("NSTimeZone", root)
        .ivar("_impl")
        .cmethod("defaultTimeZone", zone_default)
        .cmethod("systemTimeZone", zone_default)
        .cmethod("localTimeZone", zone_default)
        .cmethod("timeZoneWithName:", zone_with_name)
        .cmethod("timeZoneForSecondsFromGMT:", zone_with_offset)
        .cmethod("knownTimeZoneNames", zone_known_names)
        .cmethod("resetSystemTimeZone", zone_reset_system)
        .method("daylightSavingTimeOffsetForDate:", zone_daylight_offset_for)
        .method("isDaylightSavingTimeForDate:", zone_is_daylight_for)
        .method("nextDaylightSavingTimeTransitionAfterDate:", zone_next_transition_after)
        .method("localizedName:locale:", zone_localized_name)
        .method("name", zone_name_get)
        .method("abbreviation", zone_abbreviation)
        .method("abbreviationForDate:", zone_abbreviation_for)
        .method("secondsFromGMT", zone_offset)
        .method("secondsFromGMTForDate:", zone_offset_for)
        .method("description", zone_name_get)
        .method("isEqual:", zone_equal)
        .method("isEqualToTimeZone:", zone_equal)
        .method("hash", zone_hash)
        .method("copyWithZone:", zone_copy)
        .method("dealloc", zone_dealloc)
        .finish();
    Builder("NSUserDefaults", root)
        .cmethod("standardUserDefaults", defaults_shared)
        .method("objectForKey:", defaults_object)
        .method("setObject:forKey:", defaults_set)
        .method("removeObjectForKey:", defaults_remove)
        .method("boolForKey:", defaults_bool)
        .method("stringForKey:", defaults_string)
        .method("integerForKey:", defaults_integer)
        .method("doubleForKey:", defaults_double)
        .method("setBool:forKey:", defaults_set_bool)
        .method("setInteger:forKey:", defaults_set_integer)
        .method("setDouble:forKey:", defaults_set_double)
        .method("synchronize", defaults_sync)
        .method("volatileDomainForName:", defaults_domain)
        .method("persistentDomainForName:", defaults_domain)
        .method("setVolatileDomain:forName:", defaults_set_domain)
        .method("setPersistentDomain:forName:", defaults_set_domain)
        .method("removeVolatileDomainForName:", defaults_remove_domain)
        .method("removePersistentDomainForName:", defaults_remove_domain)
        .method("initWithSuiteName:", defaults_init_suite)
        .method("addSuiteNamed:", defaults_suite)
        .method("removeSuiteNamed:", defaults_suite)
        .method("dataForKey:", defaults_data)
        .method("stringArrayForKey:", defaults_array)
        .method("arrayForKey:", defaults_array)
        .method("dictionaryForKey:", defaults_dictionary)
        .method("dictionaryRepresentation", defaults_representation)
        .method("registerDefaults:", defaults_register)
        .finish();
    Builder("NSCalendar", root)
        .cmethod("currentCalendar", calendar_current)
        .cmethod("autoupdatingCurrentCalendar", calendar_current)
        .method("firstWeekday", calendar_first_weekday)
        .method("calendarIdentifier", calendar_identifier)
        .method("locale", calendar_locale)
        .finish();
    Builder("NSNumberFormatter", root)
        .ivar("_impl")
        .method("init", number_format_init)
        .method("dealloc", number_format_dealloc)
        .method("numberStyle", number_format_style)
        .method("setNumberStyle:", number_format_set_style)
        .method("locale", number_format_locale)
        .method("setLocale:", number_format_set_locale)
        .method("currencySymbol", number_format_currency)
        .method("setCurrencySymbol:", number_format_set_currency)
        .method("stringFromNumber:", number_format_string)
        .finish();
    Class ordered = Builder("NSOrderedSet", root)
                        .ivar("_impl")
                        .cmethod("orderedSet", ordered_make)
                        .cmethod("orderedSetWithArray:", ordered_make_array)
                        .method("init", ordered_init)
                        .method("initWithArray:", ordered_init_array)
                        .method("count", ordered_count)
                        .method("containsObject:", ordered_contains)
                        .method("objectAtIndex:", ordered_object_at)
                        .method("indexOfObject:", ordered_index_of)
                        .method("firstObject", ordered_first)
                        .method("lastObject", ordered_last)
                        .method("array", ordered_array)
                        .method("objectEnumerator", ordered_enumerator)
                        .method("countByEnumeratingWithState:objects:count:", ordered_fast)
                        .method("dealloc", ordered_dealloc)
                        .finish();
    Builder("NSMutableOrderedSet", ordered)
        .method("addObject:", ordered_add)
        .method("removeObject:", ordered_remove)
        .method("removeAllObjects", ordered_remove_all)
        .finish();
}

Id user_defaults_object(Id key) { return defaults_object(nullptr, nullptr, key); }
void user_defaults_save() { defaults_sync(nullptr, nullptr); }
void user_defaults_set(Id key, Id value) { defaults_set(nullptr, nullptr, value, key); }
Id user_defaults_keys() {
    const std::lock_guard guard(g_defaults_lock);
    return msg(defaults_store(), "allKeys");
}

}  // namespace nightcap::darwin::fnd

namespace nightcap::darwin {
void flush_user_defaults() { fnd::user_defaults_save(); }
}  // namespace nightcap::darwin
