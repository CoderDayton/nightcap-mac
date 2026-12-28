// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/darwin/security.h"

#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

#include "fnd.h"
#include "nightcap/auth/keyring.h"
#include "nightcap/auth/private_file.h"
#include "nightcap/auth/secure_string.h"
#include "registry.h"

namespace nightcap::darwin {

void ensure_foundation_defined();

namespace {

using fnd::Id;

constexpr std::int32_t kSuccess = 0;
constexpr std::int32_t kIoError = -36;
constexpr std::int32_t kUnimplemented = -4;
constexpr std::int32_t kParamError = -50;
constexpr std::int32_t kDuplicateItem = -25299;
constexpr std::int32_t kItemNotFound = -25300;

struct Item {
    std::string data;
    std::string accessible;
};

std::mutex g_mutex;
std::map<std::string, Item> g_items;  // by account
std::filesystem::path g_loaded_from;  // the store the table was read from
bool g_loaded = false;
std::string g_name;  // a named keychain, or empty for the default

Id g_class, g_class_generic, g_accessible, g_accessible_after_first_unlock, g_account, g_return_data, g_value_data;

std::string to_hex(std::string_view bytes) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (const char c : bytes) {
        const auto byte = static_cast<unsigned char>(c);
        out.push_back(kDigits[byte >> 4]);
        out.push_back(kDigits[byte & 15]);
    }
    return out;
}

int nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

bool from_hex(std::string_view text, std::string& out) {
    if (text.size() % 2 != 0) return false;
    out.clear();
    for (std::size_t i = 0; i < text.size(); i += 2) {
        const int high = nibble(text[i]), low = nibble(text[i + 1]);
        if (high < 0 || low < 0) return false;
        out.push_back(static_cast<char>(high << 4 | low));
    }
    return true;
}

std::filesystem::path store_path() {
    std::filesystem::path base;
    if (const char* data = std::getenv("XDG_DATA_HOME"); data != nullptr && data[0] == '/') {
        base = data;
    } else if (const char* home = std::getenv("HOME"); home != nullptr && home[0] == '/') {
        base = std::filesystem::path(home) / ".local" / "share";
    } else {
        return {};
    }
    return g_name.empty() ? base / "nightcap" / "keychain" : base / "nightcap" / g_name / "keychain";
}

// One item a line: hex account, hex data, hex accessibility, space-separated.
void load_locked() {
    const std::filesystem::path path = store_path();
    if (g_loaded && path == g_loaded_from) return;
    g_loaded = true;
    g_loaded_from = path;
    g_items.clear();
    if (path.empty()) return;
    std::ifstream file(path);
    std::string line;
    while (std::getline(file, line)) {
        std::istringstream fields(line);
        std::string account_hex, data_hex, accessible_hex, account;
        Item item;
        if (!(fields >> account_hex >> data_hex) || !from_hex(account_hex, account) || !from_hex(data_hex, item.data)) {
            std::fprintf(stderr, "[nightcap] keychain: skipped an unreadable entry in %s\n", path.c_str());
            continue;
        }
        if (fields >> accessible_hex) from_hex(accessible_hex, item.accessible);
        g_items[account] = std::move(item);
    }
}

bool save_locked() {
    const std::filesystem::path path = store_path();
    if (path.empty()) return false;
    std::string text;
    for (const auto& [account, item] : g_items) {
        text += to_hex(account) + ' ' + to_hex(item.data) + ' ' +
                (item.accessible.empty() ? "-" : to_hex(item.accessible)) + '\n';
    }
    if (text.empty()) {
        if (::unlink(path.c_str()) == 0 || errno == ENOENT) return true;
        std::fprintf(stderr, "[nightcap] keychain: cannot remove %s: %s\n", path.c_str(), std::strerror(errno));
        return false;
    }
    const Result<void> written = auth::write_private_file(path, text);
    auth::wipe(text);
    if (!written) {
        std::fprintf(stderr, "[nightcap] keychain: %s\n", written.error().message.c_str());
        return false;
    }
    return true;
}

constexpr std::string_view kKeyringPrefix = "v1:";
constexpr std::string_view kKeyringLabel = "Nightcap keychain item";

bool keyring_selected() { return auth::use_keyring(std::getenv("NIGHTCAP_KEYRING")); }

std::string keyring_account(const std::string& account) { return g_name.empty() ? account : g_name + ':' + account; }

std::int32_t keyring_get(const std::string& account, Item& item) {
    Result<std::optional<std::string>> found =
        auth::desktop_keyring()->lookup(auth::kKeychainSchema, keyring_account(account));
    if (!found) {
        std::fprintf(stderr, "[nightcap] keychain: %s\n", found.error().message.c_str());
        return kIoError;
    }
    if (!found->has_value()) return kItemNotFound;
    const std::string_view password = **found;
    const bool decoded =
        password.starts_with(kKeyringPrefix) && from_hex(password.substr(kKeyringPrefix.size()), item.data);
    auth::wipe(**found);
    return decoded ? kSuccess : kIoError;
}

std::int32_t keyring_put(const std::string& account, const Item& item) {
    std::string password = std::string(kKeyringPrefix) + to_hex(item.data);
    const Result<void> stored = auth::desktop_keyring()->store(auth::kKeychainSchema, keyring_account(account),
                                                               std::string(kKeyringLabel), password);
    auth::wipe(password);
    if (!stored) {
        std::fprintf(stderr, "[nightcap] keychain: %s\n", stored.error().message.c_str());
        return kIoError;
    }
    return kSuccess;
}

std::int32_t keyring_remove(const std::string& account) {
    const Result<bool> removed = auth::desktop_keyring()->clear(auth::kKeychainSchema, keyring_account(account));
    if (!removed) {
        std::fprintf(stderr, "[nightcap] keychain: %s\n", removed.error().message.c_str());
        return kIoError;
    }
    return *removed ? kSuccess : kItemNotFound;
}

void move_file_items_to_keyring_locked() {
    load_locked();
    if (g_items.empty()) return;
    std::size_t moved = 0;
    for (auto entry = g_items.begin(); entry != g_items.end();) {
        if (keyring_put(entry->first, entry->second) != kSuccess) {
            ++entry;
            continue;
        }
        auth::wipe(entry->second.data);
        entry = g_items.erase(entry);
        ++moved;
    }
    if (moved > 0 && save_locked())
        std::fprintf(stderr, "[nightcap] keychain: moved %zu items into the keyring\n", moved);
}

bool keyring_ready_locked() {
    if (!keyring_selected()) return false;
    static std::filesystem::path moved_from;
    if (const std::filesystem::path path = store_path(); !path.empty() && path != moved_from) {
        moved_from = path;
        move_file_items_to_keyring_locked();
    }
    return true;
}

// ---- One store behind both: the keyring or the private file.

std::int32_t store_add(const std::string& account, Item item) {
    std::lock_guard lock(g_mutex);
    if (keyring_ready_locked()) {
        Item existing;
        const std::int32_t found = keyring_get(account, existing);
        if (found == kSuccess) return kDuplicateItem;
        if (found != kItemNotFound) return found;
        return keyring_put(account, item);
    }
    load_locked();
    if (g_items.contains(account)) return kDuplicateItem;
    g_items.emplace(account, std::move(item));
    if (!save_locked()) {
        g_items.erase(account);
        return kIoError;
    }
    return kSuccess;
}

std::int32_t store_get(const std::string& account, Item& item) {
    std::lock_guard lock(g_mutex);
    if (keyring_ready_locked()) return keyring_get(account, item);
    load_locked();
    const auto found = g_items.find(account);
    if (found == g_items.end()) return kItemNotFound;
    item = found->second;
    return kSuccess;
}

std::int32_t store_remove(const std::string& account) {
    std::lock_guard lock(g_mutex);
    if (keyring_ready_locked()) return keyring_remove(account);
    load_locked();
    const auto found = g_items.find(account);
    if (found == g_items.end()) return kItemNotFound;
    Item removed = std::move(found->second);
    g_items.erase(found);
    if (!save_locked()) {
        g_items.emplace(account, std::move(removed));
        return kIoError;
    }
    return kSuccess;
}

Id lookup(Id dictionary, Id key) {
    return dictionary != nullptr ? fnd::msg(dictionary, "objectForKey:", key) : nullptr;
}

bool is_dictionary(Id object) { return fnd::is_kind(object, fnd::g_classes.dictionary); }

// The only item class the client uses; others are refused rather than treated as generic passwords.
bool is_generic_password(Id query) {
    const Id kind = lookup(query, g_class);
    return kind != nullptr && fnd::equal(kind, g_class_generic);
}

bool account_of(Id query, std::string& account) {
    const Id value = lookup(query, g_account);
    if (value == nullptr || !fnd::is_kind(value, fnd::g_classes.string)) return false;
    account = fnd::utf8_of(value);
    return true;
}

std::int32_t item_add(Id attributes, Id* result) {
    if (!is_dictionary(attributes)) return kParamError;
    if (!is_generic_password(attributes)) return kUnimplemented;
    std::string account;
    const Id value = lookup(attributes, g_value_data);
    if (!account_of(attributes, account) || value == nullptr || !fnd::is_kind(value, fnd::g_classes.data))
        return kParamError;
    Item item;
    const std::string_view bytes = fnd::data_view(value);
    item.data.assign(bytes.data(), bytes.size());
    if (const Id accessible = lookup(attributes, g_accessible);
        accessible != nullptr && fnd::is_kind(accessible, fnd::g_classes.string)) {
        item.accessible = fnd::utf8_of(accessible);
    }
    if (const std::int32_t status = store_add(account, std::move(item)); status != kSuccess) return status;
    if (result != nullptr) *result = nullptr;
    return kSuccess;
}

std::int32_t item_copy_matching(Id query, Id* result) {
    if (!is_dictionary(query)) return kParamError;
    if (!is_generic_password(query)) return kUnimplemented;
    std::string account;
    if (!account_of(query, account)) return kParamError;
    Item item;
    if (const std::int32_t status = store_get(account, item); status != kSuccess) return status;
    const std::string& data = item.data;
    const Id wants_data = lookup(query, g_return_data);
    if (result != nullptr) {
        *result = wants_data != nullptr && fnd::msg<signed char>(wants_data, "boolValue") != 0
                      ? objc::retain(fnd::data_from(data.data(), data.size()))
                      : nullptr;
    }
    return kSuccess;
}

std::int32_t item_delete(Id query) {
    if (!is_dictionary(query)) return kParamError;
    if (!is_generic_password(query)) return kUnimplemented;
    std::string account;
    if (!account_of(query, account)) return kParamError;
    return store_remove(account);
}

}  // namespace

void set_keychain_name(std::string_view name) {
    std::lock_guard lock(g_mutex);
    g_name = name;
}

loader::HostLibrary make_security() {
    ensure_foundation_defined();
    g_class = fnd::constant_string("class");
    g_class_generic = fnd::constant_string("genp");
    g_accessible = fnd::constant_string("pdmn");
    g_accessible_after_first_unlock = fnd::constant_string("ck");
    g_account = fnd::constant_string("acct");
    g_return_data = fnd::constant_string("r_Data");
    g_value_data = fnd::constant_string("v_Data");
    loader::HostLibrary library{std::string(kSecurityInstallName)};
    define(library, "_kSecClass", &g_class);
    define(library, "_kSecClassGenericPassword", &g_class_generic);
    define(library, "_kSecAttrAccessible", &g_accessible);
    define(library, "_kSecAttrAccessibleAfterFirstUnlock", &g_accessible_after_first_unlock);
    define(library, "_kSecAttrAccount", &g_account);
    define(library, "_kSecReturnData", &g_return_data);
    define(library, "_kSecValueData", &g_value_data);
    define(library, "_SecItemAdd", &item_add);
    define(library, "_SecItemCopyMatching", &item_copy_matching);
    define(library, "_SecItemDelete", &item_delete);
    register_security_x509(library);
    register_security_tls(library);
    register_security_system(library);
    return library;
}

}  // namespace nightcap::darwin
