// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <thread>

#include "darwin/media/capture.h"
#include "darwin/foundation/fnd.h"
#include "darwin/media/media_types.h"
#include "darwin/objc/objc_runtime.h"
#include "nightcap/darwin/dispatch.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libsystem.h"

namespace nightcap::darwin {
void ensure_foundation_defined();
namespace {

// A global block (flag bit 28), so copying it hands back the same object.
struct Block {
    void* isa = nullptr;
    int flags = 1 << 28, reserved = 0;
    void* invoke = nullptr;
    void* descriptor = nullptr;
    int calls = 0;
    signed char granted = 1;
    objc::Id error = nullptr;
    void* pointer = nullptr;
};

void access_answer(Block* block, signed char granted, objc::Id error) {
    block->calls++;
    block->granted = granted;
    block->error = error;
}
void freed(Block* block, void* pointer) {
    block->calls++;
    block->pointer = pointer;
}

void access_only(Block* block, signed char granted) {
    block->calls++;
    block->granted = granted;
}

// One 640x480 camera whose luma bytes all carry the frame number.
class FakeCameras final : public platform::CameraSource {
public:
    std::vector<platform::CameraInfo> list() override {
        return {{"fake:0", "Fake Camera", {{640, 480, 30, 1}, {640, 480, 15, 1}, {320, 240, 30, 1}}}};
    }
    std::unique_ptr<platform::CameraStream> open(const std::string& id, const platform::CameraMode& mode,
                                                 std::string* error) override {
        opened = mode;
        if (fail) {
            *error = "unplugged";
            return nullptr;
        }
        EXPECT_EQ(id, "fake:0");
        return std::make_unique<Stream>(mode);
    }
    bool fail = false;
    platform::CameraMode opened;

private:
    class Stream final : public platform::CameraStream {
    public:
        explicit Stream(platform::CameraMode mode)
            : mode_(mode), pixels_(static_cast<std::size_t>(mode.width * mode.height * 3 / 2)) {}
        bool next(std::chrono::milliseconds, const std::function<void(const platform::CameraFrame&)>& use) override {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            std::fill(pixels_.begin(), pixels_.end(), static_cast<std::uint8_t>(++count_));
            const std::uint8_t* chroma = pixels_.data() + mode_.width * mode_.height;
            use(
                {mode_.width, mode_.height, pixels_.data(), mode_.width, chroma, mode_.width,
                 count_ * 1000000000ull / 30});
            return true;
        }

    private:
        platform::CameraMode mode_;
        std::vector<std::uint8_t> pixels_;
        std::uint64_t count_ = 0;
    };
};

std::atomic<int> g_frames{0}, g_failures{0};
std::atomic<std::uint32_t> g_last_format{0};
std::atomic<std::size_t> g_last_width{0};
std::atomic<int> g_last_luma{0};

void on_frame(objc::Id, objc::Sel, objc::Id, objc::Id sample, objc::Id) {
    const media::SampleBuffer* buffer = media::sample_buffer(sample);
    const media::PixelBuffer* image = buffer != nullptr ? media::pixel_buffer(buffer->image) : nullptr;
    if (image == nullptr) return;
    g_last_format = image->format;
    g_last_width = image->width;
    g_last_luma = image->planes[0].data[image->planes[0].stride * (image->height - 1) + image->width - 1];
    g_frames++;
}
void on_failure(objc::Id, objc::Sel, objc::Id notification) {
    const objc::Id info = objc::send<objc::Id>(notification, objc::sel_register("userInfo"));
    const objc::Id key = objc::send<objc::Id>(reinterpret_cast<objc::Id>(objc::class_named("NSString")),
                                              objc::sel_register("stringWithUTF8String:"), "AVCaptureSessionErrorKey");
    if (objc::send<objc::Id>(info, objc::sel_register("objectForKey:"), key) != nullptr) g_failures++;
}

class DarwinDevices : public ::testing::Test {
protected:
    void SetUp() override {
        attach_thread();
        ensure_foundation_defined();
        static const objc::Class delegate = fnd::Builder("NightcapTestCaptureDelegate", &objc::g_nsobject_class)
                                                .method("captureOutput:didOutputSampleBuffer:fromConnection:", on_frame)
                                                .method("failed:", on_failure)
                                                .finish();
        (void)delegate;
    }
    static objc::Id string(const char* text) {
        return objc::send<objc::Id>(cls("NSString"), objc::sel_register("stringWithUTF8String:"), text);
    }

    static objc::Id cls(const char* name) { return reinterpret_cast<objc::Id>(objc::class_named(name)); }
    static std::uint64_t count(objc::Id array) { return objc::send<std::uint64_t>(array, objc::sel_register("count")); }
    static objc::Id make(const char* name) {
        return objc::send<objc::Id>(objc::send<objc::Id>(cls(name), objc::sel_register("alloc")),
                                    objc::sel_register("init"));
    }
    static std::int64_t code(objc::Id error) { return objc::send<std::int64_t>(error, objc::sel_register("code")); }
    static objc::Id numbers(std::initializer_list<long long> values) {
        objc::Id array = make("NSMutableArray");
        for (long long value : values) {
            objc::send<void>(array, objc::sel_register("addObject:"),
                             objc::send<objc::Id>(cls("NSNumber"), objc::sel_register("numberWithLongLong:"), value));
        }
        return array;
    }
};

TEST_F(DarwinDevices, ContactsAreDeniedWithoutAskingAndEveryRefusalCarriesAnError) {
    EXPECT_EQ(objc::send<std::int64_t>(cls("CNContactStore"), objc::sel_register("authorizationStatusForEntityType:"),
                                       std::int64_t{0}),
              2);
    const objc::Id store = make("CNContactStore");
    ASSERT_NE(store, nullptr);
    Block handler;
    handler.invoke = reinterpret_cast<void*>(&access_answer);
    objc::send<void>(store, objc::sel_register("requestAccessForEntityType:completionHandler:"), std::int64_t{0},
                     &handler);
    EXPECT_EQ(handler.calls, 1);
    EXPECT_EQ(handler.granted, 0);
    ASSERT_NE(handler.error, nullptr);

    const objc::Id keys = numbers({1, 2, 3});
    const objc::Id request =
        objc::send<objc::Id>(objc::send<objc::Id>(cls("CNContactFetchRequest"), objc::sel_register("alloc")),
                             objc::sel_register("initWithKeysToFetch:"), keys);
    EXPECT_EQ(count(objc::send<objc::Id>(request, objc::sel_register("keysToFetch"))), 3u);
    objc::Id error = nullptr;
    EXPECT_EQ(objc::send<signed char>(store, objc::sel_register("enumerateContactsWithFetchRequest:error:usingBlock:"),
                                      request, &error, &handler),
              0);
    ASSERT_NE(error, nullptr);
    EXPECT_EQ(code(error), 100);
    EXPECT_EQ(handler.calls, 1) << "no contact is enumerated";
    objc::release(request);
    objc::release(store);
}

TEST_F(DarwinDevices, CoreMLModelsFailToLoadWithAnError) {
    const objc::Id url = objc::send<objc::Id>(
        cls("NSURL"), objc::sel_register("fileURLWithPath:"),
        objc::send<objc::Id>(cls("NSString"), objc::sel_register("stringWithUTF8String:"), "/tmp/m.mlmodelc"));
    const objc::Id configuration = make("MLModelConfiguration");
    objc::send<void>(configuration, objc::sel_register("setComputeUnits:"), std::int64_t{2});
    EXPECT_EQ(objc::send<std::int64_t>(configuration, objc::sel_register("computeUnits")), 2);
    objc::Id error = nullptr;
    EXPECT_EQ(objc::send<objc::Id>(cls("MLModel"), objc::sel_register("modelWithContentsOfURL:configuration:error:"),
                                   url, configuration, &error),
              nullptr);
    ASSERT_NE(error, nullptr);
    EXPECT_GT(objc::send<std::uint64_t>(objc::send<objc::Id>(error, objc::sel_register("localizedDescription")),
                                        objc::sel_register("length")),
              0u);
    error = nullptr;
    EXPECT_EQ(objc::send<objc::Id>(cls("MLModel"), objc::sel_register("modelWithContentsOfURL:error:"), url, &error),
              nullptr);
    EXPECT_NE(error, nullptr);
    objc::release(configuration);
    const objc::Id options = make("MLPredictionOptions");
    EXPECT_NE(options, nullptr);
    objc::release(options);
}

TEST_F(DarwinDevices, MultiArraysWrapClientMemoryAndFeatureValuesKeepTheirKind) {
    const objc::Id pool = make("NSAutoreleasePool");
    float values[6] = {1, 2, 3, 4, 5, 6};
    Block deallocator;
    deallocator.invoke = reinterpret_cast<void*>(&freed);
    const objc::Id array = objc::send<objc::Id>(
        objc::send<objc::Id>(cls("MLMultiArray"), objc::sel_register("alloc")),
        objc::sel_register("initWithDataPointer:shape:dataType:strides:deallocator:error:"), static_cast<void*>(values),
        numbers({2, 3}), numbers({3, 1}), std::int64_t{0x10020}, &deallocator, static_cast<objc::Id*>(nullptr));
    ASSERT_NE(array, nullptr);
    EXPECT_EQ(objc::send<void*>(array, objc::sel_register("dataPointer")), values);
    EXPECT_EQ(objc::send<std::int64_t>(array, objc::sel_register("dataType")), 0x10020);
    EXPECT_EQ(objc::send<std::int64_t>(array, objc::sel_register("count")), 6);
    EXPECT_EQ(count(objc::send<objc::Id>(array, objc::sel_register("shape"))), 2u);
    EXPECT_EQ(count(objc::send<objc::Id>(array, objc::sel_register("strides"))), 2u);

    const objc::Id feature =
        objc::send<objc::Id>(cls("MLFeatureValue"), objc::sel_register("featureValueWithMultiArray:"), array);
    EXPECT_EQ(objc::send<std::int64_t>(feature, objc::sel_register("type")), 5);
    EXPECT_EQ(objc::send<objc::Id>(feature, objc::sel_register("multiArrayValue")), array);
    EXPECT_EQ(objc::send<objc::Id>(feature, objc::sel_register("imageBufferValue")), nullptr);

    // The feature value still holds the array, so the client memory is handed back only when it goes too.
    objc::release(array);
    EXPECT_EQ(deallocator.calls, 0);
    objc::send<void>(pool, objc::sel_register("drain"));
    EXPECT_EQ(deallocator.calls, 1);
    EXPECT_EQ(deallocator.pointer, values);
}

TEST_F(DarwinDevices, NoCameraIsListedOrDefault) {
    capture::set_source(std::make_shared<FakeCameras>());
    capture::set_camera_allowed(false);
    const objc::Id video = objc::send<objc::Id>(cls("NSString"), objc::sel_register("stringWithUTF8String:"), "vide");
    const objc::Id all =
        objc::send<objc::Id>(cls("AVCaptureDevice"), objc::sel_register("devicesWithMediaType:"), video);
    ASSERT_NE(all, nullptr);
    EXPECT_EQ(count(all), 0u);
    EXPECT_EQ(objc::send<objc::Id>(cls("AVCaptureDevice"), objc::sel_register("defaultDeviceWithMediaType:"), video),
              nullptr);
    EXPECT_EQ(
        objc::send<std::int64_t>(cls("AVCaptureDevice"), objc::sel_register("authorizationStatusForMediaType:"), video),
        2);

    Block handler;
    handler.invoke = reinterpret_cast<void*>(&access_only);
    objc::send<void>(cls("AVCaptureDevice"), objc::sel_register("requestAccessForMediaType:completionHandler:"), video,
                     &handler);
    while (handler.calls == 0 && drain_main_queue(std::chrono::seconds(5))) {
    }
    EXPECT_EQ(handler.calls, 1);
    EXPECT_EQ(handler.granted, 0);
}

TEST_F(DarwinDevices, AnAllowedCameraListsItsSizesAndKeepsOneIdentity) {
    capture::set_source(std::make_shared<FakeCameras>());
    capture::set_camera_allowed(true);
    const objc::Id video = string("vide");
    EXPECT_EQ(
        objc::send<std::int64_t>(cls("AVCaptureDevice"), objc::sel_register("authorizationStatusForMediaType:"), video),
        3);
    const objc::Id all =
        objc::send<objc::Id>(cls("AVCaptureDevice"), objc::sel_register("devicesWithMediaType:"), video);
    ASSERT_EQ(count(all), 1u);
    const objc::Id device = objc::send<objc::Id>(all, objc::sel_register("objectAtIndex:"), std::uint64_t{0});
    const objc::Id fallback =
        objc::send<objc::Id>(cls("AVCaptureDevice"), objc::sel_register("defaultDeviceWithMediaType:"), video);
    // The client marks the default camera by comparing uniqueID pointers.
    EXPECT_EQ(objc::send<objc::Id>(fallback, objc::sel_register("uniqueID")),
              objc::send<objc::Id>(device, objc::sel_register("uniqueID")));
    EXPECT_EQ(fnd::utf8_of(objc::send<objc::Id>(device, objc::sel_register("localizedName"))), "Fake Camera");

    const objc::Id formats = objc::send<objc::Id>(device, objc::sel_register("formats"));
    ASSERT_EQ(count(formats), 2u) << "one format per size";
    const objc::Id format = objc::send<objc::Id>(formats, objc::sel_register("objectAtIndex:"), std::uint64_t{0});
    const media::FormatDescription* description =
        media::format_description(objc::send<objc::Id>(format, objc::sel_register("formatDescription")));
    ASSERT_NE(description, nullptr);
    EXPECT_EQ(description->codec, media::kPixelNv12Video);
    EXPECT_EQ(description->width, 640);
    EXPECT_EQ(description->height, 480);
    const objc::Id ranges = objc::send<objc::Id>(format, objc::sel_register("videoSupportedFrameRateRanges"));
    ASSERT_EQ(count(ranges), 1u);
    const objc::Id range = objc::send<objc::Id>(ranges, objc::sel_register("objectAtIndex:"), std::uint64_t{0});
    EXPECT_EQ(objc::send<double>(range, objc::sel_register("maxFrameRate")), 30.0);
    EXPECT_LE(objc::send<double>(range, objc::sel_register("minFrameRate")), 15.0);
}

TEST_F(DarwinDevices, ARunningSessionDeliversFramesToTheDelegateOnItsQueue) {
    const auto cameras = std::make_shared<FakeCameras>();
    capture::set_source(cameras);
    capture::set_camera_allowed(true);
    const objc::Id pool = make("NSAutoreleasePool");
    const objc::Id device =
        objc::send<objc::Id>(cls("AVCaptureDevice"), objc::sel_register("defaultDeviceWithMediaType:"), string("vide"));
    ASSERT_NE(device, nullptr);
    objc::Id error = nullptr;
    ASSERT_EQ(objc::send<signed char>(device, objc::sel_register("lockForConfiguration:"), &error), 1);
    const objc::Id formats = objc::send<objc::Id>(device, objc::sel_register("formats"));
    objc::send<void>(device, objc::sel_register("setActiveFormat:"),
                     objc::send<objc::Id>(formats, objc::sel_register("objectAtIndex:"), std::uint64_t{0}));
    objc::send<void>(device, objc::sel_register("setActiveVideoMinFrameDuration:"),
                     media::Time{1, 15, media::kTimeValid, 0});
    objc::send<void>(device, objc::sel_register("unlockForConfiguration"));

    const objc::Id session = make("AVCaptureSession");
    const objc::Id output = make("AVCaptureVideoDataOutput");
    const objc::Id types = objc::send<objc::Id>(output, objc::sel_register("availableVideoCVPixelFormatTypes"));
    ASSERT_EQ(count(types), 1u);
    EXPECT_EQ(
        objc::send<std::uint32_t>(objc::send<objc::Id>(types, objc::sel_register("objectAtIndex:"), std::uint64_t{0}),
                                  objc::sel_register("unsignedIntValue")),
        media::kPixelNv12Video);
    const objc::Id delegate = make("NightcapTestCaptureDelegate");
    objc::send<void>(output, objc::sel_register("setSampleBufferDelegate:queue:"), delegate, main_queue_object());
    ASSERT_EQ(objc::send<signed char>(session, objc::sel_register("canAddOutput:"), output), 1);
    objc::send<void>(session, objc::sel_register("addOutput:"), output);
    EXPECT_EQ(objc::send<signed char>(session, objc::sel_register("canAddOutput:"), output), 0);
    const objc::Id input = objc::send<objc::Id>(cls("AVCaptureDeviceInput"),
                                                objc::sel_register("deviceInputWithDevice:error:"), device, &error);
    ASSERT_NE(input, nullptr);
    ASSERT_EQ(objc::send<signed char>(session, objc::sel_register("canAddInput:"), input), 1);
    objc::send<void>(session, objc::sel_register("addInput:"), input);
    EXPECT_EQ(count(objc::send<objc::Id>(session, objc::sel_register("inputs"))), 1u);
    EXPECT_EQ(count(objc::send<objc::Id>(session, objc::sel_register("outputs"))), 1u);

    g_frames = 0;
    objc::send<void>(session, objc::sel_register("startRunning"));
    EXPECT_EQ(objc::send<signed char>(session, objc::sel_register("isRunning")), 1);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (g_frames < 3 && std::chrono::steady_clock::now() < deadline) drain_main_queue(std::chrono::milliseconds(50));
    objc::send<void>(session, objc::sel_register("stopRunning"));
    EXPECT_EQ(objc::send<signed char>(session, objc::sel_register("isRunning")), 0);
    while (drain_main_queue(std::chrono::milliseconds(20))) {
    }
    EXPECT_GE(g_frames.load(), 3);
    EXPECT_EQ(g_last_format.load(), media::kPixelNv12Video);
    EXPECT_EQ(g_last_width.load(), 640u);
    EXPECT_GT(g_last_luma.load(), 0);
    EXPECT_EQ(cameras->opened.width, 640);
    EXPECT_EQ(cameras->opened.fps_numerator, 15) << "the slowest rate that reaches the wanted one";

    // A camera that does not open reports a runtime error carrying an NSError.
    cameras->fail = true;
    g_failures = 0;
    const objc::Id center = objc::send<objc::Id>(cls("NSNotificationCenter"), objc::sel_register("defaultCenter"));
    objc::send<void>(center, objc::sel_register("addObserver:selector:name:object:"), delegate,
                     objc::sel_register("failed:"), string("AVCaptureSessionRuntimeErrorNotification"), session);
    objc::send<void>(session, objc::sel_register("startRunning"));
    objc::send<void>(session, objc::sel_register("stopRunning"));
    EXPECT_EQ(g_failures.load(), 1);
    objc::send<void>(center, objc::sel_register("removeObserver:"), delegate);

    objc::send<void>(output, objc::sel_register("setSampleBufferDelegate:queue:"), objc::Id{nullptr},
                     static_cast<const void*>(nullptr));
    objc::release(session);
    objc::release(output);
    objc::release(delegate);
    objc::send<void>(pool, objc::sel_register("drain"));
}

TEST_F(DarwinDevices, WebPreferencesAreOneSharedObjectThatTakesFlags) {
    const objc::Id first = objc::send<objc::Id>(cls("WebPreferences"), objc::sel_register("standardPreferences"));
    ASSERT_NE(first, nullptr);
    EXPECT_EQ(objc::send<objc::Id>(cls("WebPreferences"), objc::sel_register("standardPreferences")), first);
    objc::send<void>(first, objc::sel_register("setPlugInsEnabled:"), static_cast<signed char>(1));
}

}  // namespace
}  // namespace nightcap::darwin
