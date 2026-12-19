// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include "nightcap/darwin/carbon.h"
#include "nightcap/darwin/coreservices.h"
#include "nightcap/darwin/foundation.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::probe;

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

}  // namespace
}  // namespace nightcap::darwin
