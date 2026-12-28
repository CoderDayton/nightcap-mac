// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// File keychains and code signing. A keychain lives in memory for the life of
// its object and nothing reaches disk. Code is reported validly signed, but it
// holds no entitlements, so a requirement naming one is not met.

#include <cstdint>
#include <mutex>
#include <string>

#include "registry.h"
#include "security_x509.h"

namespace nightcap::darwin {
namespace {

using namespace fnd;
using sec::kItemNotFound;
using sec::kParam;
using sec::kSuccess;

constexpr std::int32_t kInvalidKeychain = -25295;
constexpr std::int32_t kInvalidItemRef = -25304;
constexpr std::int32_t kRequirementFailed = -67050;

struct TextState {
    std::string text;
};

Class g_keychain_class, g_code_class, g_requirement_class;

void text_dealloc(Id self, Sel) {
    delete state<TextState>(self);
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

void make_classes() {
    static std::once_flag once;
    std::call_once(once, [] {
        for (auto [cls, name] :
             {std::pair{&g_keychain_class, "__NSCFSecKeychain"}, std::pair{&g_code_class, "__NSCFSecStaticCode"},
              std::pair{&g_requirement_class, "__NSCFSecRequirement"}}) {
            *cls = Builder(name, &objc::g_nsobject_class).ivar("_impl").method("dealloc", text_dealloc).finish();
        }
    });
}

Id new_text_object(Class cls, std::string text) {
    Id object = make_instance(cls);
    state_slot(object) = new TextState{std::move(text)};
    return object;
}

std::int32_t keychain_create(const char* path, std::uint32_t, const void*, unsigned char, const void*, Id* out) {
    if (path == nullptr || out == nullptr) return kParam;
    make_classes();
    *out = new_text_object(g_keychain_class, path);
    return kSuccess;
}

std::int32_t keychain_delete(Id keychain) {
    make_classes();
    return is_kind(keychain, g_keychain_class) ? kSuccess : kInvalidKeychain;
}

std::int32_t keychain_set_settings(Id keychain, const void* settings) {
    make_classes();
    if (settings == nullptr) return kParam;
    return is_kind(keychain, g_keychain_class) ? kSuccess : kInvalidKeychain;
}

// Nothing stores internet passwords, so a lookup never finds one.
std::int32_t keychain_find_internet_password(Id, std::uint32_t, const char*, std::uint32_t, const char*, std::uint32_t,
                                             const char*, std::uint32_t, const char*, std::uint16_t, std::uint32_t,
                                             std::uint32_t, std::uint32_t* length, void** data, Id* item) {
    if (length != nullptr) *length = 0;
    if (data != nullptr) *data = nullptr;
    if (item != nullptr) *item = nullptr;
    return kItemNotFound;
}

std::int32_t keychain_item_copy_content(Id, void*, void*, std::uint32_t*, void**) { return kInvalidItemRef; }

std::int32_t keychain_item_free_content(void*, void*) { return kSuccess; }

std::int32_t static_code_create_with_path(Id path, std::uint32_t, Id* out) {
    if (path == nullptr || out == nullptr) return kParam;
    make_classes();
    *out = new_text_object(g_code_class, {});
    return kSuccess;
}

std::int32_t requirement_create_with_string(Id text, std::uint32_t, Id* out) {
    if (!is_kind(text, g_classes.string) || out == nullptr) return kParam;
    make_classes();
    *out = new_text_object(g_requirement_class, utf8_of(text));
    return kSuccess;
}

std::int32_t static_code_check_validity(Id code, std::uint32_t, Id requirement, Id* errors) {
    make_classes();
    if (errors != nullptr) *errors = nullptr;
    if (!is_kind(code, g_code_class)) return kParam;
    if (requirement == nullptr) return kSuccess;
    if (!is_kind(requirement, g_requirement_class)) return kParam;
    return state<TextState>(requirement)->text.find("entitlement") != std::string::npos ? kRequirementFailed : kSuccess;
}

}  // namespace

void register_security_system(loader::HostLibrary& library) {
    define(library, "_SecKeychainCreate", &keychain_create);
    define(library, "_SecKeychainDelete", &keychain_delete);
    define(library, "_SecKeychainSetSettings", &keychain_set_settings);
    define(library, "_SecKeychainFindInternetPassword", &keychain_find_internet_password);
    define(library, "_SecKeychainItemCopyContent", &keychain_item_copy_content);
    define(library, "_SecKeychainItemFreeContent", &keychain_item_free_content);
    define(library, "_SecStaticCodeCreateWithPath", &static_code_create_with_path);
    define(library, "_SecRequirementCreateWithString", &requirement_create_with_string);
    define(library, "_SecStaticCodeCheckValidityWithErrors", &static_code_check_validity);
}

}  // namespace nightcap::darwin
