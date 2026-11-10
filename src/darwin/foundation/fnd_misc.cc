// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

// NSLocale, NSTimeZone, NSUserDefaults and NSOrderedSet.

#include <unistd.h>

#include <ctime>
#include <filesystem>
#include <mutex>

#include "fnd_string.h"

namespace nightcap::darwin::fnd {

namespace {

// ---- NSLocale.

std::string locale_identifier() {
  for (const char* name : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
    const char* value = std::getenv(name);
    if (value == nullptr || *value == '\0' || std::strcmp(value, "C") == 0 || std::strcmp(value, "POSIX") == 0) continue;
    std::string id(value);
    id.erase(id.find_first_of(".@") == std::string::npos ? id.size() : id.find_first_of(".@"));
    return id;
  }
  return "en_US";
}

Id locale_current(Class cls, Sel) {
  static Id instance = make_instance(cls);
  return instance;
}
Id locale_identifier_get(Id, Sel) { return string_utf8(locale_identifier()); }
Id locale_language(Id, Sel) { return string_utf8(locale_identifier().substr(0, locale_identifier().find('_'))); }
Id locale_country(Id, Sel) {
  const std::string id = locale_identifier();
  const std::size_t underscore = id.find('_');
  return underscore == std::string::npos ? nullptr : string_utf8(id.substr(underscore + 1));
}
Id locale_object_for_key(Id self, Sel, Id key) {
  const std::string name = key != nullptr ? utf8_of(key) : "";
  if (name == "kCFLocaleCountryCodeKey") return locale_country(self, nullptr);
  if (name == "kCFLocaleLanguageCodeKey") return locale_language(self, nullptr);
  if (name == "kCFLocaleIdentifierKey") return locale_identifier_get(self, nullptr);
  return nullptr;
}

// ---- NSTimeZone.

std::string zone_name() {
  if (const char* tz = std::getenv("TZ"); tz != nullptr && *tz != '\0') return tz[0] == ':' ? tz + 1 : tz;
  std::error_code ec;
  const std::string target = std::filesystem::read_symlink("/etc/localtime", ec).string();
  const std::size_t at = target.find("zoneinfo/");
  return ec || at == std::string::npos ? "UTC" : target.substr(at + 9);
}

Id zone_default(Class cls, Sel) {
  static Id instance = make_instance(cls);
  return instance;
}
Id zone_name_get(Id, Sel) { return string_utf8(zone_name()); }
Id zone_abbreviation(Id, Sel) {
  std::time_t now = std::time(nullptr);
  std::tm local{};
  localtime_r(&now, &local);
  return string_utf8(local.tm_zone != nullptr ? local.tm_zone : "UTC");
}
std::int64_t zone_offset(Id, Sel) {
  std::time_t now = std::time(nullptr);
  std::tm local{};
  localtime_r(&now, &local);
  return local.tm_gmtoff;
}

// ---- NSUserDefaults: one in-memory store, shared with CFPreferences.

std::mutex g_defaults_lock;
Id defaults_store() {
  static Id store = objc::retain(msg(cmsg(g_classes.mutable_dictionary, "alloc"), "init"));
  return store;
}

Id defaults_shared(Class cls, Sel) {
  static Id instance = make_instance(cls);
  return instance;
}
Id defaults_object(Id, Sel, Id key) {
  const std::lock_guard guard(g_defaults_lock);
  return key == nullptr ? nullptr : msg(defaults_store(), "objectForKey:", key);
}
void defaults_set(Id, Sel, Id value, Id key) {
  const std::lock_guard guard(g_defaults_lock);
  if (key == nullptr) return;
  if (value == nullptr) msg<void>(defaults_store(), "removeObjectForKey:", key);
  else msg<void>(defaults_store(), "setObject:forKey:", value, key);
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
void defaults_set_integer(Id self, Sel, std::int64_t value, Id key) { defaults_set(self, nullptr, number_integer(value), key); }
void defaults_set_double(Id self, Sel, double value, Id key) { defaults_set(self, nullptr, number_double(value), key); }
bool defaults_sync(Id, Sel) { return true; }
Id defaults_domain(Id, Sel, Id) { return nullptr; }
Id defaults_array(Id self, Sel, Id key) {
  Id value = defaults_object(self, nullptr, key);
  return value != nullptr && is_kind(value, g_classes.array) ? value : nullptr;
}
Id defaults_dictionary(Id self, Sel, Id key) {
  Id value = defaults_object(self, nullptr, key);
  return value != nullptr && is_kind(value, g_classes.dictionary) ? value : nullptr;
}
Id defaults_representation(Id, Sel) { return keep(msg(defaults_store(), "copy")); }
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
  Id store = defaults_store();
  Id keys = msg(dictionary, "allKeys");
  const auto* list = array_items(keys);
  if (list == nullptr) return;
  for (Id key : *list) {
    if (msg(store, "objectForKey:", key) == nullptr) msg<void>(store, "setObject:forKey:", msg(dictionary, "objectForKey:", key), key);
  }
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
std::uint64_t ordered_index_of(Id self, Sel, Id object) { return msg<std::uint64_t>(items_of(self), "indexOfObject:", object); }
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

void define_misc() {
  Class root = &objc::g_nsobject_class;
  Builder("NSLocale", root)
      .cmethod("currentLocale", locale_current)
      .cmethod("systemLocale", locale_current)
      .cmethod("autoupdatingCurrentLocale", locale_current)
      .method("localeIdentifier", locale_identifier_get)
      .method("languageCode", locale_language)
      .method("countryCode", locale_country)
      .method("objectForKey:", locale_object_for_key)
      .finish();
  Builder("NSTimeZone", root)
      .cmethod("defaultTimeZone", zone_default)
      .cmethod("systemTimeZone", zone_default)
      .cmethod("localTimeZone", zone_default)
      .method("name", zone_name_get)
      .method("abbreviation", zone_abbreviation)
      .method("secondsFromGMT", zone_offset)
      .method("description", zone_name_get)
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

}  // namespace nightcap::darwin::fnd
