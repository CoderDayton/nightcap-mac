// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "darwin/appkit/keyboard.h"
#include "darwin/foundation/fnd.h"
#include "darwin/graphics/cg.h"
#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/carbon.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/coreservices.h"
#include "nightcap/darwin/foundation.h"
#include "probe_image.h"
#include "support/scratch.h"

namespace nightcap::darwin {
namespace {

using testing::probe;

template <typename F>
F host(const loader::HostLibrary& library, const char* name) {
    const auto address = library.find(name);
    return address ? reinterpret_cast<F>(*address) : nullptr;
}

class DarwinCoreServices : public ::testing::Test {
protected:
    void SetUp() override {
        attach_thread();
        linker_ = new loader::Linker({});
        linker_->add_host_library(make_libsystem());
        linker_->add_host_library(make_libobjc());
        linker_->add_host_library(make_foundation());
        linker_->add_host_library(make_corefoundation());
        linker_->add_host_library(make_carbon());
        linker_->add_host_library(make_coreservices());
        linker_->add_host_library(make_uniformtypeidentifiers());
        attach_objc(*linker_);
        const Result<void> loaded =
            linker_->load_executable(std::filesystem::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / "coreservices_probe");
        ASSERT_TRUE(loaded) << loaded.error().message;
        set_loaded_images(linker_->images());
        set_linker(linker_);
        char* argv[] = {const_cast<char*>("coreservices_probe"), nullptr};
        char* envp[] = {nullptr};
        const Result<void> initialized = linker_->run_initializers(1, argv, envp);
        ASSERT_TRUE(initialized) << initialized.error().message;
    }

    int call(const char* name) {
        const auto fn = probe<int (*)()>(linker_, name);
        return fn != nullptr ? fn() : -999;
    }

    loader::Linker* linker_ = nullptr;
};

TEST_F(DarwinCoreServices, ImageExtensionsConformToImage) { EXPECT_EQ(call("_probe_jpeg_is_image"), 1); }

TEST_F(DarwinCoreServices, MovieExtensionsConformToMovie) { EXPECT_EQ(call("_probe_mp4_is_movie"), 1); }

TEST_F(DarwinCoreServices, UnknownExtensionsConformToNothing) {
    EXPECT_EQ(call("_probe_unknown_extension_conforms_to_nothing"), 1);
}

TEST_F(DarwinCoreServices, OnlyFilenameExtensionTagsResolve) {
    EXPECT_EQ(call("_probe_wrong_tag_class_gives_null"), 1);
}

TEST_F(DarwinCoreServices, MimeTypesResolveToTheirUTType) {
    EXPECT_EQ(call("_probe_mime_image_is_image"), 1);
    EXPECT_EQ(call("_probe_mime_video_is_movie"), 1);
}

TEST_F(DarwinCoreServices, UnknownMimeTypesGiveATypeThatConformsToNothing) {
    EXPECT_EQ(call("_probe_unknown_mime_gives_type_that_conforms_to_nothing"), 1);
}

TEST_F(DarwinCoreServices, UrlContentTypeIsAUTType) { EXPECT_EQ(call("_probe_url_content_type_is_a_uttype"), 1); }

TEST_F(DarwinCoreServices, OnlyUnknownTypesAreDynamic) { EXPECT_EQ(call("_probe_only_unknown_types_are_dynamic"), 1); }

TEST_F(DarwinCoreServices, KeyTranslateTypesUsAnsiCharacters) {
    EXPECT_EQ(call("_probe_translate_letter"), 'a');
    EXPECT_EQ(call("_probe_translate_shifted_letter"), 'A');
    EXPECT_EQ(call("_probe_translate_caps_lock_letter"), 'A');
    EXPECT_EQ(call("_probe_translate_control_letter"), 1);
    EXPECT_EQ(call("_probe_translate_shifted_digit"), '!');
    EXPECT_EQ(call("_probe_translate_return"), '\r');
    EXPECT_EQ(call("_probe_translate_arrow_up"), 0x1e);
    EXPECT_EQ(call("_probe_translate_function_key_types_nothing"), 1);
}

// Qt matches a shortcut by the character its key has in the layout, so a key without one never triggers it.
TEST_F(DarwinCoreServices, StudiosLayoutHasNavigationFunctionAndKeypadKeys) {
    use_host_displays(true);
    const auto translate = probe<int (*)(int)>(linker_, "_probe_translate_key");
    EXPECT_EQ(translate(96), 0x10) << "F5";
    EXPECT_EQ(translate(115), 0x01) << "Home";
    EXPECT_EQ(translate(121), 0x0c) << "Page Down";
    EXPECT_EQ(translate(76), 0x03) << "keypad Enter";
    EXPECT_EQ(translate(89), '7');
    EXPECT_EQ(translate(92), '9');
    use_host_displays(false);
}

// Qt reads a shortcut from the plain character of the key pressed.
TEST_F(DarwinCoreServices, StudiosShortcutsFollowTheDesktopsLayout) {
    auto keyboard = std::make_unique<appkit::HeadlessBackend>();
    auto& typed = keyboard->typed;
    std::unique_ptr<appkit::Backend> previous = set_appkit_backend(std::move(keyboard));
    const auto plain = probe<int (*)(int)>(linker_, "_probe_translate_key");
    const auto shifted = probe<int (*)(int)>(linker_, "_probe_translate_shifted_key");
    constexpr int kA = 0, kZ = 6, kY = 16, k1 = 18, k6 = 22, kReturn = 36;
    use_host_displays(true);

    typed = {{0, {'q', 'Q'}}, {6, {'w', 'W'}}, {12, {'a', 'A'}}, {13, {'z', 'Z'}}, {18, {'&', '1'}}, {22, {'-', '6'}}};
    forget_keyboard_layout();
    EXPECT_EQ(plain(kA), 'q');
    EXPECT_EQ(shifted(kA), 'Q');
    EXPECT_EQ(plain(k1), '1') << "AZERTY's digits need Shift";
    EXPECT_EQ(plain(k6), '-') << "but its minus is a shortcut's";
    EXPECT_EQ(plain(kReturn), '\r');

    typed = {{0, {'a', 'A'}}, {6, {'y', 'Y'}}, {16, {'z', 'Z'}}};
    EXPECT_EQ(plain(kZ), 'w') << "read once for each layout";
    forget_keyboard_layout();
    EXPECT_EQ(plain(kZ), 'y');
    EXPECT_EQ(plain(kY), 'z');

    typed = {{0, {0x444, 0x424}}, {6, {0x44f, 0x42f}}};
    forget_keyboard_layout();
    EXPECT_EQ(plain(kA), 'a') << "Cyrillic keeps the US letters";
    EXPECT_EQ(plain(kZ), 'z');

    typed = {{0, {'q', 'Q'}}, {6, {'w', 'W'}}, {12, {'a', 'A'}}, {13, {'z', 'Z'}}};
    forget_keyboard_layout();
    use_host_displays(false);
    EXPECT_EQ(plain(kA), 'a') << "the Player's keys stay as they were";
    set_appkit_backend(std::move(previous));
    forget_keyboard_layout();
}

// A dead key has its accent as a shortcut, so Ctrl+` works on German and US International keyboards.
TEST_F(DarwinCoreServices, StudiosShortcutsKnowADeadKeyByItsAccent) {
    auto keyboard = std::make_unique<appkit::HeadlessBackend>();
    auto& typed = keyboard->typed;
    auto& dead = keyboard->dead;
    std::unique_ptr<appkit::Backend> previous = set_appkit_backend(std::move(keyboard));
    const auto plain = probe<int (*)(int)>(linker_, "_probe_translate_key");
    const auto shifted = probe<int (*)(int)>(linker_, "_probe_translate_shifted_key");
    constexpr int kEqual = 24, kQuote = 39, kBackslash = 42, kGrave = 50;
    constexpr std::uint32_t kLinuxEqual = 13, kLinuxQuote = 40, kLinuxGrave = 41;
    use_host_displays(true);

    typed = {{0, {'a', 'A'}}, {6, {'z', 'Z'}}};
    dead = {{kLinuxGrave, {0xfe50, 0xfe53}}, {kLinuxQuote, {0xfe51, 0xfe57}}};
    forget_keyboard_layout();
    EXPECT_EQ(plain(kGrave), '`');
    EXPECT_EQ(shifted(kGrave), '~');
    EXPECT_EQ(plain(kQuote), '\'') << "US International has no other key for it";
    EXPECT_EQ(shifted(kQuote), '"');

    typed = {{0, {'a', 'A'}}, {16, {'z', 'Z'}}, {kBackslash, {'#', '\''}}};
    dead = {{kLinuxGrave, {0xfe52}}, {kLinuxEqual, {0xfe51, 0xfe50}}, {kLinuxQuote, {0xff20}}};
    forget_keyboard_layout();
    EXPECT_EQ(plain(kGrave), '^');
    EXPECT_EQ(plain(kEqual), 0xb4) << "German types ' on another key";
    EXPECT_EQ(shifted(kEqual), '`');
    EXPECT_EQ(plain(kQuote), -2) << "Compose has no character";

    use_host_displays(false);
    set_appkit_backend(std::move(previous));
    forget_keyboard_layout();
}

TEST_F(DarwinCoreServices, KeyTranslateChecksItsArguments) {
    EXPECT_EQ(call("_probe_translate_rejects_foreign_layout"), 1);
    EXPECT_EQ(call("_probe_translate_needs_room"), 1);
}

TEST_F(DarwinCoreServices, StreamDeliversFileEventsOnItsDispatchQueue) {
    EXPECT_EQ(call("_probe_fsevents_dispatch_queue_delivery"), 1);
}

TEST_F(DarwinCoreServices, FlushSyncDeliversPendingEventsBeforeReturning) {
    EXPECT_EQ(call("_probe_fsevents_flush_sync_delivers_inline"), 1);
}

TEST_F(DarwinCoreServices, StoppedStreamStaysSilent) { EXPECT_EQ(call("_probe_fsevents_stop_silences_the_stream"), 1); }

TEST_F(DarwinCoreServices, CurrentEventIdAdvancesWithDeliveredEvents) {
    const auto current = host<std::uint64_t (*)()>(make_coreservices(), "_FSEventsGetCurrentEventId");
    ASSERT_NE(current, nullptr);
    const std::uint64_t before = current();
    ASSERT_EQ(call("_probe_fsevents_flush_sync_delivers_inline"), 1);
    EXPECT_GT(current(), before);
}

TEST_F(DarwinCoreServices, CollatorOrdersTextAndKeysAlike) {
    const loader::HostLibrary services = make_coreservices();
    const auto locale_from = host<std::int32_t (*)(const char*, void**)>(services, "_LocaleRefFromLocaleString");
    const auto create =
        host<std::int32_t (*)(void*, std::uint32_t, std::uint32_t, void**)>(services, "_UCCreateCollator");
    const auto dispose = host<std::int32_t (*)(void**)>(services, "_UCDisposeCollator");
    const auto compare = host<std::int32_t (*)(void*, const char16_t*, std::size_t, const char16_t*, std::size_t,
                                               unsigned char*, std::int32_t*)>(services, "_UCCompareText");
    const auto key_of =
        host<std::int32_t (*)(void*, const char16_t*, std::size_t, std::size_t, std::size_t*, std::uint32_t*)>(
            services, "_UCGetCollationKey");
    const auto compare_keys =
        host<std::int32_t (*)(const std::uint32_t*, std::size_t, const std::uint32_t*, std::size_t, unsigned char*,
                              std::int32_t*)>(services, "_UCCompareCollationKeys");

    void* locale = nullptr;
    void* again = nullptr;
    ASSERT_EQ(locale_from("en_US", &locale), 0);
    ASSERT_EQ(locale_from("en_US", &again), 0);
    EXPECT_EQ(locale, again);

    void* collator = nullptr;
    ASSERT_EQ(create(locale, 0, 0, &collator), 0);
    unsigned char equivalent = 2;
    std::int32_t order = 2;
    ASSERT_EQ(compare(collator, u"apple", 5, u"banana", 6, &equivalent, &order), 0);
    EXPECT_EQ(order, -1);
    EXPECT_EQ(equivalent, 0);

    std::uint32_t apple[64];
    std::uint32_t banana[64];
    std::size_t apple_size = 0;
    std::size_t banana_size = 0;
    ASSERT_EQ(key_of(collator, u"apple", 5, 64, &apple_size, apple), 0);
    ASSERT_EQ(key_of(collator, u"banana", 6, 64, &banana_size, banana), 0);
    ASSERT_EQ(compare_keys(apple, apple_size, banana, banana_size, &equivalent, &order), 0);
    EXPECT_EQ(order, -1);
    std::size_t needed = 0;
    EXPECT_EQ(key_of(collator, u"apple", 5, 0, &needed, apple), -25340);
    EXPECT_EQ(needed, apple_size);
    ASSERT_EQ(dispose(&collator), 0);
    EXPECT_EQ(collator, nullptr);

    ASSERT_EQ(create(locale, 0, 1u << 3, &collator), 0);
    ASSERT_EQ(compare(collator, u"ABC", 3, u"abc", 3, &equivalent, &order), 0);
    EXPECT_EQ(equivalent, 1);
    EXPECT_EQ(order, 0);
    ASSERT_EQ(dispose(&collator), 0);

    ASSERT_EQ(create(locale, 0, 1u << 17, &collator), 0);
    ASSERT_EQ(compare(collator, u"Part2", 5, u"Part10", 6, &equivalent, &order), 0);
    EXPECT_EQ(order, -1) << "digits compare as numbers";
    ASSERT_EQ(dispose(&collator), 0);
}

TEST_F(DarwinCoreServices, AFolderIsNoAliasFile) {
    const auto create =
        host<void* (*)(void*, void*, void**)>(make_corefoundation(), "_CFURLCreateBookmarkDataFromFile");
    ASSERT_NE(create, nullptr);
    fnd::Id url = fnd::cmsg(objc::class_named("NSURL"), "fileURLWithPath:", fnd::string_utf8("/tmp"));
    void* error = nullptr;
    EXPECT_EQ(create(nullptr, url, &error), nullptr);
    EXPECT_NE(error, nullptr);
}

// Bytes this process has read so far.
std::uint64_t bytes_read() {
    std::ifstream io("/proc/self/io");
    std::string name;
    std::uint64_t count = 0;
    while (io >> name >> count) {
        if (name == "rchar:") return count;
    }
    return 0;
}

TEST_F(DarwinCoreServices, OnlyAnAliasFileIsReadWhole) {
    const auto create =
        host<void* (*)(void*, void*, void**)>(make_corefoundation(), "_CFURLCreateBookmarkDataFromFile");
    const test_support::ScratchDir scratch;
    const auto bookmark = [&](const std::filesystem::path& file) {
        void* error = nullptr;
        void* data = create(
            nullptr, fnd::cmsg(objc::class_named("NSURL"), "fileURLWithPath:", fnd::string_utf8(file.c_str())), &error);
        EXPECT_EQ(data == nullptr, error != nullptr);
        return static_cast<fnd::Id>(data);
    };

    std::string alias("book\0\0\0\0\0\0\0\0\x10\0\0\0", 16);
    alias.append(100, 'x');
    test_support::WriteFile(scratch.path() / "alias", alias);
    const fnd::Id data = bookmark(scratch.path() / "alias");
    ASSERT_NE(data, nullptr);
    EXPECT_EQ(fnd::data_view(data), alias);
    test_support::WriteFile(scratch.path() / "short", "boo");
    EXPECT_EQ(bookmark(scratch.path() / "short"), nullptr);

    const std::filesystem::path large = scratch.path() / "large";
    test_support::WriteFile(large, "x");
    std::filesystem::resize_file(large, 32u << 20);
    const std::uint64_t before = bytes_read();
    EXPECT_EQ(bookmark(large), nullptr);
    EXPECT_LT(bytes_read() - before, 1u << 20);
}

TEST_F(DarwinCoreServices, LaunchServicesAndIconsFindNothing) {
    const loader::HostLibrary services = make_coreservices();
    const loader::HostLibrary cf = make_corefoundation();
    const auto release = host<void (*)(void*)>(cf, "_CFRelease");
    const auto default_app =
        host<void* (*)(void*, std::uint32_t, void**)>(services, "_LSCopyDefaultApplicationURLForURL");
    const auto icon_ref =
        host<std::int32_t (*)(std::int16_t, std::uint32_t, std::uint32_t, void**)>(services, "_GetIconRef");

    void* error = nullptr;
    EXPECT_EQ(default_app(nullptr, 0xffffffffu, &error), nullptr);
    ASSERT_NE(error, nullptr);
    release(error);
    void* icon = &error;
    EXPECT_EQ(icon_ref(0, 0, 0x6672c7f2, &icon), -2581);
    EXPECT_EQ(icon, nullptr);
}

TEST_F(DarwinCoreServices, StudiosMessageBoxIconsAreDrawn) {
    const loader::HostLibrary services = make_coreservices();
    const loader::HostLibrary application = make_applicationservices();
    const loader::HostLibrary graphics = make_coregraphics();
    const auto icon_ref =
        host<std::int32_t (*)(std::int16_t, std::uint32_t, std::uint32_t, void**)>(services, "_GetIconRef");
    const auto plot =
        host<std::int32_t (*)(void*, const double*, std::int16_t, std::int16_t, const void*, std::uint32_t, void*)>(
            application, "_PlotIconRefInContext");
    const auto new_context =
        host<void* (*)(void*, std::size_t, std::size_t, std::size_t, std::size_t, void*, std::uint32_t)>(
            graphics, "_CGBitmapContextCreate");
    constexpr std::int16_t kOnSystemDisk = -32768;
    constexpr std::uint32_t kSystem = 0x6d616373, kFolder = 0x666c6472;
    constexpr int kSide = 32;
    constexpr std::uint32_t kPremultipliedBgra = 2 | 2u << 12;
    const double rect[4] = {0, 0, kSide, kSide};
    std::set<std::vector<std::uint32_t>> pictures;
    void* icon = nullptr;
    use_host_displays(true);
    for (const std::uint32_t code : {0x6e6f7465u, 0x63617574u, 0x73746f70u, 0x71756573u}) {
        ASSERT_EQ(icon_ref(kOnSystemDisk, kSystem, code, &icon), 0);
        std::vector<std::uint32_t> pixels(kSide * kSide);
        void* context =
            new_context(pixels.data(), kSide, kSide, 8, kSide * 4, cg::device_rgb_space(), kPremultipliedBgra);
        ASSERT_NE(context, nullptr);
        EXPECT_EQ(plot(context, rect, 0, 0, nullptr, 0, icon), 0);
        EXPECT_EQ(pixels[0], 0u) << "the corners stay clear";
        EXPECT_EQ(pixels[kSide * 8 + kSide / 2] >> 24, 0xffu);
        pictures.insert(pixels);
    }
    EXPECT_EQ(pictures.size(), 4u);
    EXPECT_EQ(icon_ref(kOnSystemDisk, kSystem, kFolder, &icon), -2581) << "Qt has a picture for the others";
    EXPECT_EQ(plot(nullptr, rect, 0, 0, nullptr, 0, nullptr), -2581);
    use_host_displays(false);
    EXPECT_EQ(icon_ref(kOnSystemDisk, kSystem, 0x63617574, &icon), -2581) << "the Player's icons stay as they were";
}

TEST_F(DarwinCoreServices, UniformTypesGiveTheirExtensionAndCodes) {
    const loader::HostLibrary services = make_coreservices();
    const loader::HostLibrary cf = make_corefoundation();
    const auto make = host<void* (*)(void*, const char*, std::uint32_t)>(cf, "_CFStringCreateWithCString");
    const auto get = host<unsigned char (*)(void*, char*, long, std::uint32_t)>(cf, "_CFStringGetCString");
    const auto release = host<void (*)(void*)>(cf, "_CFRelease");
    const auto preferred = host<void* (*)(void*, void*)>(services, "_UTTypeCopyPreferredTagWithClass");
    const auto ostype = host<std::uint32_t (*)(void*)>(services, "_UTGetOSTypeFromString");
    constexpr std::uint32_t kUtf8 = 0x08000100;

    void* jpeg = make(nullptr, "public.jpeg", kUtf8);
    void* extension_class = make(nullptr, "public.filename-extension", kUtf8);
    void* tag = preferred(jpeg, extension_class);
    ASSERT_NE(tag, nullptr);
    char buffer[16] = {};
    ASSERT_TRUE(get(tag, buffer, sizeof buffer, kUtf8));
    EXPECT_STREQ(buffer, "jpeg");
    release(tag);

    void* code = make(nullptr, "TEXT", kUtf8);
    EXPECT_EQ(ostype(code), 0x54455854u);
    for (void* s : {jpeg, extension_class, code}) release(s);
}

}  // namespace
}  // namespace nightcap::darwin
