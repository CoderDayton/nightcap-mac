// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>
#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "darwin/foundation/fnd.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/foundation.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

namespace fs = std::filesystem;
using testing::probe;

void write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path) << text;
}

std::string plist(const std::string& entries) {
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\">\n<dict>\n" + entries +
           "</dict>\n</plist>\n";
}

std::string entry(const std::string& key, const std::string& value) {
    return "<key>" + key + "</key><string>" + value + "</string>\n";
}

constexpr unsigned four(const char (&code)[5]) {
    return static_cast<unsigned>(code[0]) << 24 | static_cast<unsigned>(code[1]) << 16 |
           static_cast<unsigned>(code[2]) << 8 | static_cast<unsigned>(code[3]);
}

// An app laid out as Studio's is: a Plugins folder spelled as on a Mac volume, a framework inside.
class DarwinBundle : public ::testing::Test {
protected:
    void SetUp() override {
        root_ = fs::temp_directory_path() / ("nightcap-bundle-" + std::to_string(getpid()));
        app_ = root_ / "Fake.app";
        framework_ = app_ / "Contents/Frameworks/Thing.framework";
        write(app_ / "Contents/Info.plist", plist(entry("CFBundleIdentifier", "com.example.fake") +
                                                  entry("CFBundleExecutable", "Fake") + entry("CFBundleName", "Fake")));
        write(app_ / "Contents/PkgInfo", "APPLFAKE");
        fs::create_directories(app_ / "Contents/Plugins/Qt5");
        write(app_ / "Contents/Resources/docs/note.txt", "note");
        write(framework_ / "Resources/Info.plist",
              plist(entry("CFBundleIdentifier", "com.example.thing") + entry("CFBundlePackageType", "FMWK")));
        set_main_bundle_path(app_.string());

        attach_thread();
        linker_ = new loader::Linker({});
        linker_->add_host_library(make_libsystem());
        linker_->add_host_library(make_libobjc());
        linker_->add_host_library(make_foundation());
        linker_->add_host_library(make_corefoundation());
        attach_objc(*linker_);
        const Result<void> loaded = linker_->load_executable(fs::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / "bundle_probe");
        ASSERT_TRUE(loaded) << loaded.error().message;
        set_loaded_images(linker_->images());
        set_linker(linker_);
        char* argv[] = {const_cast<char*>("bundle_probe"), nullptr};
        char* envp[] = {nullptr};
        const Result<void> initialized = linker_->run_initializers(1, argv, envp);
        ASSERT_TRUE(initialized) << initialized.error().message;
    }
    void TearDown() override {
        set_main_bundle_path({});
        std::error_code ignored;
        fs::remove_all(root_, ignored);
    }

    template <typename Fn>
    Fn fn(const char* name) {
        const Fn found = probe<Fn>(linker_, name);
        EXPECT_NE(found, nullptr) << name;
        return found;
    }

    fs::path root_, app_, framework_;
    loader::Linker* linker_ = nullptr;
    char out_[4096] = {};
};

TEST_F(DarwinBundle, NamesItsOwnFolders) {
    ASSERT_EQ(fn<int (*)(char*, long)>("_probe_bundle_url")(out_, sizeof out_), 1);
    EXPECT_EQ(fs::path(out_), app_);
    // Apple's name is PlugIns; the folder on disk is Plugins, as a Mac volume allows.
    ASSERT_EQ(fn<int (*)(char*, long)>("_probe_plugins_url")(out_, sizeof out_), 1);
    EXPECT_EQ(fs::path(out_), app_ / "Contents/Plugins");
}

// Each place Studio opens is another Studio, all with one preferences file.
TEST_F(DarwinBundle, AStudiosSaveKeepsWhatAnotherStudioSaved) {
    const fs::path file = root_ / "home/Library/Preferences/com.example.fake.plist";
    write(file, plist(entry("Theme", "Dark") + entry("Gone", "yes")));
    const char* const old_home = std::getenv("HOME");
    const std::string home = old_home != nullptr ? old_home : "";
    setenv("HOME", (root_ / "home").c_str(), 1);
    use_host_displays(true);
    const auto set = [](const char* key, const char* value) {
        fnd::user_defaults_set(fnd::string_utf8(key), fnd::string_utf8(value));
    };
    set("Mine", "1");
    write(file, plist(entry("Theme", "Light") + entry("Font", "Big") + entry("Mine", "0")));
    set("Mine", "2");
    fnd::user_defaults_save();
    use_host_displays(false);
    old_home != nullptr ? setenv("HOME", home.c_str(), 1) : unsetenv("HOME");

    std::ifstream in(file, std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(in), {}};
    if (bytes.starts_with("<?xml")) GTEST_SKIP() << "an earlier test in this process already opened the preferences";
    const fnd::Id saved = fnd::plist_read(bytes);
    ASSERT_NE(saved, nullptr);
    const auto text = [&](const char* key) {
        const fnd::Id value = fnd::msg(saved, "objectForKey:", fnd::string_utf8(key));
        return value != nullptr ? fnd::utf8_of(value) : std::string("-");
    };
    EXPECT_EQ(text("Theme"), "Light");
    EXPECT_EQ(text("Font"), "Big");
    EXPECT_EQ(text("Mine"), "2");
    EXPECT_EQ(text("Gone"), "-");
}

TEST_F(DarwinBundle, ThePlayersPreferencesAreNotSaved) {
    const char* const old_home = std::getenv("HOME");
    const std::string home = old_home != nullptr ? old_home : "";
    setenv("HOME", (root_ / "home").c_str(), 1);
    fnd::user_defaults_set(fnd::string_utf8("Mine"), fnd::string_utf8("1"));
    fnd::user_defaults_save();
    old_home != nullptr ? setenv("HOME", home.c_str(), 1) : unsetenv("HOME");
    EXPECT_FALSE(fs::exists(root_ / "home/Library/Preferences"));
}

TEST_F(DarwinBundle, FindsResourcesInSubfolders) {
    const auto resource = fn<int (*)(const char*, const char*, const char*, char*, long)>("_probe_resource_url");
    ASSERT_EQ(resource("note", "txt", "docs", out_, sizeof out_), 1);
    EXPECT_EQ(fs::path(out_), app_ / "Contents/Resources/docs/note.txt");
    EXPECT_EQ(resource("note", "txt", nullptr, out_, sizeof out_), 0);
    EXPECT_EQ(resource("missing", "txt", "docs", out_, sizeof out_), 0);
}

TEST_F(DarwinBundle, ReadsInfoDictionaries) {
    const auto value = fn<int (*)(const char*, char*, long)>("_probe_info_value");
    ASSERT_EQ(value("CFBundleName", out_, sizeof out_), 1);
    EXPECT_STREQ(out_, "Fake");
    EXPECT_EQ(value("NoSuchKey", out_, sizeof out_), 0);

    // A framework keeps its Info.plist under Resources, with no Contents folder.
    const auto for_url = fn<int (*)(const char*, const char*, char*, long)>("_probe_info_for_url");
    ASSERT_EQ(for_url(framework_.c_str(), "CFBundleIdentifier", out_, sizeof out_), 1);
    EXPECT_STREQ(out_, "com.example.thing");
}

TEST_F(DarwinBundle, KnowsTheMainBundleAndItsFrameworks) {
    EXPECT_EQ(fn<long (*)()>("_probe_bundle_count")(), 2);
    const auto lookup = fn<int (*)(const char*, char*, long)>("_probe_bundle_with_identifier");
    ASSERT_EQ(lookup("com.example.thing", out_, sizeof out_), 1);
    EXPECT_EQ(fs::path(out_), framework_);
    ASSERT_EQ(lookup("com.example.fake", out_, sizeof out_), 1);
    EXPECT_EQ(fs::path(out_), app_);
    EXPECT_EQ(lookup("com.apple.AppKit", out_, sizeof out_), 0);
    // A plain file is no bundle, and a folder without CFBundleExecutable names no program.
    const auto executable = fn<int (*)(const char*)>("_probe_bundle_executable");
    EXPECT_EQ(executable((framework_ / "Resources/Info.plist").c_str()), 0);
    EXPECT_EQ(executable(framework_.c_str()), 1);
    const auto init_with_path = fn<int (*)(const char*)>("_probe_init_with_path");
    EXPECT_EQ(init_with_path((framework_ / "Resources/Info.plist").c_str()), 0);
    EXPECT_EQ(init_with_path((root_ / "nothing").c_str()), 0);
    EXPECT_EQ(init_with_path(framework_.c_str()), 1);
    // One object per folder, however it is asked for.
    EXPECT_EQ(fn<int (*)(const char*, const char*)>("_probe_same_bundle")(framework_.c_str(), "com.example.thing"), 1);
}

TEST_F(DarwinBundle, ReadsPackageTypeAndCreator) {
    const auto info = fn<int (*)(const char*, unsigned*, unsigned*)>("_probe_package_info");
    unsigned type = 0, creator = 0;
    ASSERT_EQ(info(app_.c_str(), &type, &creator), 1);
    EXPECT_EQ(type, four("APPL"));
    EXPECT_EQ(creator, four("FAKE"));
    // No PkgInfo: the type comes from Info.plist, and an absent signature reads as ????.
    ASSERT_EQ(info(framework_.c_str(), &type, &creator), 1);
    EXPECT_EQ(type, four("FMWK"));
    EXPECT_EQ(creator, four("????"));
    EXPECT_EQ(info((root_ / "nothing").c_str(), &type, &creator), 0);
}

}  // namespace
}  // namespace nightcap::darwin
