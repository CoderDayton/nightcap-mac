// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#ifdef NIGHTCAP_DARWIN_FIXTURE_DIR

#include <cstdint>
#include <string>

#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::load_probe;
using testing::probe;

struct DlInfo {
    const char* fname;
    void* fbase;
    const char* sname;
    void* saddr;
};

constexpr int kLazy = 1;
constexpr int kNow = 2;
constexpr int kLocal = 4;
constexpr int kNoLoad = 0x10;
void* const kNext = reinterpret_cast<void*>(-1);
void* const kDefault = reinterpret_cast<void*>(-2);
void* const kMainOnly = reinterpret_cast<void*>(-5);

class DarwinDl : public ::testing::Test {
protected:
    static void SetUpTestSuite() { linker_ = load_probe("dl_probe"); }

    static void* open(const char* path, int mode) {
        return probe<void* (*)(const char*, int)>(linker_, "_probe_dlopen")(path, mode);
    }
    static int close(void* handle) { return probe<int (*)(void*)>(linker_, "_probe_dlclose")(handle); }
    static void* sym(void* handle, const char* name) {
        return probe<void* (*)(void*, const char*)>(linker_, "_probe_dlsym")(handle, name);
    }
    static const char* error() { return probe<const char* (*)()>(linker_, "_probe_dlerror")(); }
    static int addr(const void* address, DlInfo* info) {
        return probe<int (*)(const void*, DlInfo*)>(linker_, "_probe_dladdr")(address, info);
    }

    static loader::Linker* linker_;
};

loader::Linker* DarwinDl::linker_ = nullptr;

constexpr const char* kSystem = "/usr/lib/libSystem.B.dylib";

TEST_F(DarwinDl, OpensHostLibrariesByName) {
    void* handle = open(kSystem, kLazy | kLocal);
    ASSERT_NE(handle, nullptr);
    EXPECT_EQ(open(kSystem, kNow), handle) << "one handle per library";
    void* const getpid_address = sym(handle, "getpid");
    EXPECT_EQ(getpid_address, probe<void* (*)()>(linker_, "_probe_getpid_address")());
    EXPECT_EQ(close(handle), 0);
    EXPECT_EQ(close(handle), 0);
    EXPECT_EQ(close(handle), -1) << "closed more often than opened";
    EXPECT_NE(error(), nullptr);
    EXPECT_EQ(sym(handle, "getpid"), nullptr) << "a closed handle is dead";
    EXPECT_NE(error(), nullptr);

    for (const char* alias : {"libSystem.B.dylib", "/usr/lib/libSystem.dylib", "libSystem.dylib"}) {
        void* const other = open(alias, kLazy);
        EXPECT_NE(other, nullptr) << alias;
        if (other != nullptr) close(other);
    }
}

TEST_F(DarwinDl, FailureSetsDlerrorOnce) {
    EXPECT_EQ(error(), nullptr);
    EXPECT_EQ(open("/usr/lib/libnothere.dylib", kLazy), nullptr);
    const char* const text = error();
    ASSERT_NE(text, nullptr);
    EXPECT_NE(std::string(text).find("libnothere"), std::string::npos) << text;
    EXPECT_EQ(error(), nullptr) << "reading clears it";

    void* const handle = open(kSystem, kLazy);
    EXPECT_EQ(sym(handle, "no_such_symbol_anywhere"), nullptr);
    ASSERT_NE(error(), nullptr);
    EXPECT_EQ(open("/usr/lib/libnothere.dylib", kLazy | kNoLoad), nullptr);
    EXPECT_NE(error(), nullptr);
    close(handle);
}

TEST_F(DarwinDl, SpecialHandlesAndTheMainProgram) {
    EXPECT_EQ(sym(kDefault, "getpid"), probe<void* (*)()>(linker_, "_probe_getpid_address")());
    EXPECT_NE(sym(kDefault, "probe_marker"), nullptr) << "the main program's exports are global";
    EXPECT_NE(sym(kMainOnly, "probe_marker"), nullptr);
    EXPECT_EQ(sym(kMainOnly, "getpid"), nullptr) << "libSystem isn't part of the main image";
    ASSERT_NE(error(), nullptr);

    // The probe is the first image, so RTLD_NEXT skips its own exports.
    EXPECT_EQ(sym(kNext, "probe_marker"), nullptr);
    EXPECT_NE(error(), nullptr);
    EXPECT_EQ(sym(kNext, "getpid"), probe<void* (*)()>(linker_, "_probe_getpid_address")());
    EXPECT_EQ(sym(kDefault, nullptr), nullptr);
    const char* const null_name = error();
    ASSERT_NE(null_name, nullptr);
    EXPECT_NE(std::string(null_name).find("null symbol name"), std::string::npos) << null_name;

    void* const self = open(nullptr, kLazy);
    ASSERT_NE(self, nullptr);
    EXPECT_NE(sym(self, "probe_marker"), nullptr);
    EXPECT_NE(sym(self, "getpid"), nullptr) << "dlopen(NULL) searches everything";
    EXPECT_EQ(close(self), 0);
}

TEST_F(DarwinDl, OpensTheMainImageByPath) {
    const auto images = linker_->images();
    ASSERT_FALSE(images.empty());
    void* const handle = open(images.front().path.c_str(), kLazy | kNoLoad);
    ASSERT_NE(handle, nullptr);
    EXPECT_NE(sym(handle, "probe_marker"), nullptr);
    close(handle);
}

TEST_F(DarwinDl, AddressesNameTheirImageAndSymbol) {
    DlInfo info{};
    void* const here = probe<void* (*)()>(linker_, "_probe_dlopen_address")();
    ASSERT_EQ(addr(here, &info), 1);
    EXPECT_EQ(std::string(info.fname), linker_->images().front().path);
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(info.fbase), linker_->images().front().header_address);
    ASSERT_NE(info.sname, nullptr);
    EXPECT_STREQ(info.sname, "probe_dlopen") << "no Mach-O underscore";
    EXPECT_EQ(info.saddr, here);

    DlInfo inside{};
    ASSERT_EQ(addr(static_cast<char*>(here) + 1, &inside), 1);
    EXPECT_STREQ(inside.sname, "probe_dlopen");
    EXPECT_EQ(inside.saddr, here) << "the nearest export below the address";

    DlInfo host{};
    void* const getpid_address = probe<void* (*)()>(linker_, "_probe_getpid_address")();
    ASSERT_EQ(addr(getpid_address, &host), 1);
    EXPECT_STREQ(host.fname, kSystem);
    EXPECT_EQ(host.fbase, nullptr);
    EXPECT_STREQ(host.sname, "getpid");

    int local = 0;
    EXPECT_EQ(addr(&local, &host), 0) << "the stack belongs to no image";
}

constexpr int kNoDelete = 0x80;  // Qt opens every plugin with it

// dlopen of a library the program never linked, on a linker with the Objective-C runtime attached.
class DarwinDlRuntime : public DarwinDl {
protected:
    static void SetUpTestSuite() { linker_ = load_probe("dl_probe", {}, true); }
    static unsigned image_count() { return probe<unsigned (*)()>(linker_, "_probe_image_count")(); }
    static std::string plugin(const char* name) {
        return std::string(NIGHTCAP_DARWIN_FIXTURE_DIR) + "/plugins/" + name;
    }
};

TEST_F(DarwinDlRuntime, LoadsALibraryNothingLinked) {
    const std::string path = plugin("libplugin_dep.dylib");
    const unsigned before = image_count();
    EXPECT_EQ(open(path.c_str(), kLazy | kNoLoad), nullptr) << "RTLD_NOLOAD never loads";
    EXPECT_NE(error(), nullptr);

    void* const handle = open(path.c_str(), kLazy | kLocal | kNoDelete);
    ASSERT_NE(handle, nullptr) << error();
    const auto value = reinterpret_cast<int (*)()>(sym(handle, "plugin_dep_value"));
    ASSERT_NE(value, nullptr) << error();
    EXPECT_EQ(value(), 100);
    EXPECT_EQ(image_count(), before + 1) << "dyld's image list includes it";
    EXPECT_EQ(open(path.c_str(), kLazy), handle) << "loaded once, one handle";
    EXPECT_EQ(open(path.c_str(), kLazy | kNoLoad), handle);
}

TEST_F(DarwinDlRuntime, RegistersTheObjcClassesOfALaterImage) {
    void* const handle = open(plugin("libplugin_objc.dylib").c_str(), kLazy | kLocal | kNoDelete);
    ASSERT_NE(handle, nullptr) << error();
    const auto answer = reinterpret_cast<int (*)()>(sym(handle, "plugin_objc_answer"));
    ASSERT_NE(answer, nullptr) << error();
    EXPECT_EQ(answer(), 41);
}

TEST_F(DarwinDlRuntime, LocalStaysOutOfGlobalLookupsUntilOpenedGlobal) {
    const std::string path = plugin("libplugin_local.dylib");
    void* const handle = open(path.c_str(), kLazy | kLocal);
    ASSERT_NE(handle, nullptr) << error();
    EXPECT_NE(sym(handle, "plugin_local_value"), nullptr) << "its own handle still finds it";
    EXPECT_EQ(sym(kDefault, "plugin_local_value"), nullptr) << "RTLD_LOCAL hides it from everything else";
    EXPECT_NE(error(), nullptr);

    EXPECT_EQ(open(path.c_str(), kLazy), handle) << "RTLD_GLOBAL is the default and promotes it";
    EXPECT_NE(sym(kDefault, "plugin_local_value"), nullptr);
}

TEST_F(DarwinDlRuntime, AFailedInitializerStillListsTheImage) {
    const std::string path = plugin("libplugin_badinit.dylib");
    const unsigned before = image_count();
    EXPECT_EQ(open(path.c_str(), kLazy), nullptr);
    const char* const text = error();
    ASSERT_NE(text, nullptr);
    EXPECT_NE(std::string(text).find("__mod_init_func"), std::string::npos) << text;
    // It stays loaded, as dyld leaves it, so dyld's list must name it.
    EXPECT_EQ(image_count(), before + 1);
    EXPECT_NE(open(path.c_str(), kLazy | kNoLoad), nullptr);
}

TEST_F(DarwinDlRuntime, ANonLibraryFailsAndSaysWhy) {
    const unsigned before = image_count();
    EXPECT_EQ(open((std::string(NIGHTCAP_DARWIN_FIXTURE_DIR) + "/string_probe").c_str(), kLazy), nullptr);
    const char* const text = error();
    ASSERT_NE(text, nullptr);
    EXPECT_NE(std::string(text).find("not a dylib or bundle"), std::string::npos) << text;
    EXPECT_EQ(image_count(), before);
}

}  // namespace
}  // namespace nightcap::darwin

#endif
