// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// AVFoundation camera capture. Frames come from a platform::CameraSource as NV12
// and reach the client's sample buffer delegate as '420v' pixel buffers.
// The camera is off unless NIGHTCAP_CAMERA=1.

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <optional>
#include <thread>

#include "media/capture.h"
#include "media/media_types.h"
#include "fnd.h"
#include "nightcap/darwin/coreaudio.h"
#include "nightcap/darwin/dispatch.h"
#include "nightcap/darwin/libsystem.h"

namespace nightcap::darwin {

void* block_copy(const void* raw);
void block_release(const void* raw);

namespace fnd {
namespace {

using media::Time;

constexpr std::int64_t kDenied = 2, kAuthorized = 3;
constexpr const char* kTimeTypes = "v40@0:8{?=qiIq}16";

std::mutex g_lock;
std::shared_ptr<platform::CameraSource> g_source;
bool g_source_set = false;
std::optional<bool> g_allowed;
std::vector<Id> g_devices;
Class g_device, g_format, g_range, g_input, g_session, g_output;

bool camera_allowed() {
    const std::lock_guard guard(g_lock);
    if (g_allowed) return *g_allowed;
    const char* value = std::getenv("NIGHTCAP_CAMERA");
    return value != nullptr && std::strcmp(value, "1") == 0;
}

std::shared_ptr<platform::CameraSource> source() {
    const std::lock_guard guard(g_lock);
#if NIGHTCAP_HAVE_SDL3
    if (!g_source_set) g_source = platform::make_sdl_camera_source();
#endif
    g_source_set = true;
    return g_source;
}

Id error_of(std::int64_t code, const std::string& text) {
    Id info = dictionary_from({{constant_string("NSLocalizedDescription"), string_utf8(text)}});
    return msg(as_id(objc::class_named("NSError")),
               "errorWithDomain:code:userInfo:", constant_string("AVFoundationErrorDomain"), code, info);
}
constexpr std::int64_t kErrorDeviceNotConnected = -11814, kErrorUnknown = -11800;

template <typename T>
void dealloc_state(Id self, Sel) {
    delete state<T>(self);
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

// ---- AVFrameRateRange, AVCaptureDeviceFormat.

struct Range {
    double low = 0, high = 0;
};
double range_low(Id self, Sel) { return state<Range>(self)->low; }
double range_high(Id self, Sel) { return state<Range>(self)->high; }

struct Format {
    Id description = nullptr, ranges = nullptr;
    std::vector<platform::CameraMode> modes;  // one size, every rate the device has for it
    ~Format() {
        for (Id held : {description, ranges}) {
            if (held != nullptr) objc::release(held);
        }
    }
};
Id format_description(Id self, Sel) { return state<Format>(self)->description; }
Id format_ranges(Id self, Sel) { return state<Format>(self)->ranges; }

double rate_of(const platform::CameraMode& mode) {
    return static_cast<double>(mode.fps_numerator) / mode.fps_denominator;
}

// Frames above the wanted rate are dropped here, so any rate up to the device's fastest can be served.
Id new_format(std::vector<platform::CameraMode> modes) {
    auto* format = new Format;
    media::FormatDescription description;
    description.codec = media::kPixelNv12Video;
    description.width = modes.front().width;
    description.height = modes.front().height;
    format->description = media::format_description_new(std::move(description));
    double fastest = 1;
    for (const platform::CameraMode& mode : modes) fastest = std::max(fastest, rate_of(mode));
    Id range = make_instance(g_range);
    state_slot(range) = new Range{1, fastest};
    format->ranges = new_array({range});
    objc::release(range);
    format->modes = std::move(modes);
    Id object = make_instance(g_format);
    state_slot(object) = format;
    return object;
}

// ---- AVCaptureDevice.

struct Device {
    std::string id;
    Id unique_id = nullptr, name = nullptr, formats = nullptr, active = nullptr;
    Time min_duration{};
    bool present = true;
};

Id new_device(const platform::CameraInfo& info) {
    auto* device = new Device;
    device->id = info.id;
    device->unique_id = new_string_utf8(info.id);
    device->name = new_string_utf8(info.name);
    std::vector<Id> formats;
    for (const platform::CameraMode& mode : info.modes) {
        if (mode.width <= 0 || mode.height <= 0 || mode.fps_numerator <= 0 || mode.fps_denominator <= 0) continue;
        std::vector<platform::CameraMode> same;
        bool seen = false;
        for (Id earlier : formats)
            seen = seen || (state<Format>(earlier)->modes.front().width == mode.width &&
                            state<Format>(earlier)->modes.front().height == mode.height);
        if (seen) continue;
        for (const platform::CameraMode& other : info.modes) {
            if (other.width == mode.width && other.height == mode.height && other.fps_numerator > 0 &&
                other.fps_denominator > 0)
                same.push_back(other);
        }
        formats.push_back(new_format(std::move(same)));
    }
    device->formats = new_array(formats);
    for (Id format : formats) objc::release(format);
    Id object = make_instance(g_device);
    state_slot(object) = device;
    return object;
}

// Devices are kept for good: the client compares uniqueID pointers and may hold a device past its unplugging.
std::vector<Id> present_devices() {
    if (!camera_allowed()) return {};
    const std::shared_ptr<platform::CameraSource> cameras = source();
    if (cameras == nullptr) return {};
    const std::vector<platform::CameraInfo> listed = cameras->list();
    const std::lock_guard guard(g_lock);
    std::vector<Id> result;
    for (Id device : g_devices) state<Device>(device)->present = false;
    for (const platform::CameraInfo& info : listed) {
        Id found = nullptr;
        for (Id device : g_devices) {
            if (state<Device>(device)->id == info.id) found = device;
        }
        if (found == nullptr) g_devices.push_back(found = new_device(info));
        state<Device>(found)->present = true;
        result.push_back(found);
    }
    return result;
}

bool is_video(Id type) { return type != nullptr && utf8_of(type) == "vide"; }

std::int64_t authorization(Id, Sel, Id type) {
    return (is_video(type) ? camera_allowed() : microphone_enabled()) ? kAuthorized : kDenied;
}
struct Answer {
    void* handler;
    signed char granted;
};
// Nothing can ask the user, so the answer is the current state; the client only needs its block called once.
void request_access(Id cls, Sel, Id type, const void* handler) {
    if (handler == nullptr) return;
    auto* answer =
        new Answer{block_copy(handler), static_cast<signed char>(authorization(cls, nullptr, type) == kAuthorized)};
    queue_async_f(main_queue_object(), answer, [](void* raw) {
        auto* a = static_cast<Answer*>(raw);
        call_block<void, signed char>(a->handler, a->granted);
        block_release(a->handler);
        delete a;
    });
}
Id devices_of(Id, Sel, Id type) { return is_video(type) ? array_from(present_devices()) : array_from({}); }
Id devices_all(Id, Sel) { return array_from(present_devices()); }
Id default_device(Id, Sel, Id type) {
    if (!is_video(type)) return nullptr;
    const std::vector<Id> devices = present_devices();
    return devices.empty() ? nullptr : devices.front();
}
Id device_with_id(Id, Sel, Id unique) {
    if (unique == nullptr) return nullptr;
    const std::string wanted = utf8_of(unique);
    for (Id device : present_devices()) {
        if (state<Device>(device)->id == wanted) return device;
    }
    return nullptr;
}

Id device_unique_id(Id self, Sel) { return state<Device>(self)->unique_id; }
Id device_name(Id self, Sel) { return state<Device>(self)->name; }
Id device_formats(Id self, Sel) { return state<Device>(self)->formats; }
signed char device_connected(Id self, Sel) {
    const std::lock_guard guard(g_lock);
    return state<Device>(self)->present;
}
signed char device_has_type(Id, Sel, Id type) { return is_video(type); }
signed char device_lock(Id, Sel, Id* error) {
    if (error != nullptr) *error = nullptr;
    return 1;
}
void device_unlock(Id, Sel) {}
Id device_active(Id self, Sel) {
    const std::lock_guard guard(g_lock);
    Device* device = state<Device>(self);
    if (device->active != nullptr) return device->active;
    const std::vector<Id>* formats = array_items(device->formats);
    return formats != nullptr && !formats->empty() ? formats->front() : nullptr;
}
void device_set_active(Id self, Sel, Id format) {
    if (!is_kind(format, g_format)) return;
    const std::lock_guard guard(g_lock);
    Device* device = state<Device>(self);
    objc::retain(format);
    if (device->active != nullptr) objc::release(device->active);
    device->active = format;
}
void device_set_min_duration(Id self, Sel, Time duration) {
    const std::lock_guard guard(g_lock);
    state<Device>(self)->min_duration = duration;
}
void device_set_max_duration(Id, Sel, Time) {}

Id input_with_device(Id, Sel, Id device, Id* error) {
    if (error != nullptr) *error = nullptr;
    if (!is_kind(device, g_device) || !device_connected(device, nullptr)) {
        if (error != nullptr) *error = error_of(kErrorDeviceNotConnected, "The camera is not connected.");
        return nullptr;
    }
    Id input = make_instance(g_input);
    state_slot(input) = objc::retain(device);
    return keep(input);
}
Id input_device(Id self, Sel) { return state<objc::Object>(self); }
void input_dealloc(Id self, Sel) {
    if (Id device = state<objc::Object>(self)) objc::release(device);
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

// ---- AVCaptureVideoDataOutput.

struct Output {
    std::mutex lock;
    Id delegate = nullptr;  // weak
    const void* queue = nullptr;
    Id settings = nullptr;
    bool discard_late = true;
    std::atomic<int> pending{0};
};

Id output_init(Id self, Sel) {
    state_slot(self) = new Output;
    return self;
}
void output_dealloc(Id self, Sel) {
    if (Output* output = state<Output>(self)) {
        objc::weak_store(&output->delegate, nullptr);
        if (output->queue != nullptr) release_object(output->queue);
        if (output->settings != nullptr) objc::release(output->settings);
        delete output;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}
// The one format frames are produced in; the client asserts unless it knows at least one listed type.
Id output_formats(Id, Sel) { return array_from({number_integer(media::kPixelNv12Video)}); }
Id output_settings(Id self, Sel) {
    Output* output = state<Output>(self);
    const std::lock_guard guard(output->lock);
    return output->settings;
}
void output_set_settings(Id self, Sel, Id settings) {
    Output* output = state<Output>(self);
    Id copy = settings != nullptr ? msg(settings, "copy") : nullptr;
    const std::lock_guard guard(output->lock);
    if (output->settings != nullptr) objc::release(output->settings);
    output->settings = copy;
}
signed char output_discards(Id self, Sel) { return state<Output>(self)->discard_late; }
void output_set_discards(Id self, Sel, signed char discard) {
    Output* output = state<Output>(self);
    const std::lock_guard guard(output->lock);
    output->discard_late = discard != 0;
}
void output_set_delegate(Id self, Sel, Id delegate, const void* queue) {
    Output* output = state<Output>(self);
    if (queue != nullptr) retain_object(queue);
    const std::lock_guard guard(output->lock);
    objc::weak_store(&output->delegate, delegate);
    if (output->queue != nullptr) release_object(output->queue);
    output->queue = delegate != nullptr ? queue : nullptr;
    if (delegate == nullptr && queue != nullptr) release_object(queue);
}
Id output_delegate(Id self, Sel) {
    Output* output = state<Output>(self);
    const std::lock_guard guard(output->lock);
    return keep(objc::weak_load_retained(&output->delegate));
}

struct Delivery {
    Id output, sample;
};
void deliver(void* raw) {
    auto* delivery = static_cast<Delivery*>(raw);
    Output* output = state<Output>(delivery->output);
    Id delegate = nullptr;
    {
        const std::lock_guard guard(output->lock);
        delegate = objc::weak_load_retained(&output->delegate);
    }
    if (delegate != nullptr) {
        msg<void>(delegate, "captureOutput:didOutputSampleBuffer:fromConnection:", delivery->output, delivery->sample,
                  Id{nullptr});
        objc::release(delegate);
    }
    output->pending.fetch_sub(1);
    objc::release(delivery->sample);
    objc::release(delivery->output);
    delete delivery;
}

// A queue that is behind keeps at most this many frames when late frames are not discarded.
constexpr int kMostPending = 4;

void offer(Id object, Id sample) {
    Output* output = state<Output>(object);
    const void* queue = nullptr;
    {
        const std::lock_guard guard(output->lock);
        if (output->queue == nullptr || output->pending.load() >= (output->discard_late ? 1 : kMostPending)) return;
        queue = output->queue;
        retain_object(queue);
    }
    output->pending.fetch_add(1);
    queue_async_f(queue, new Delivery{objc::retain(object), objc::retain(sample)}, deliver);
    release_object(queue);
}

// ---- AVCaptureSession.

struct Session {
    std::mutex lock;
    std::vector<Id> inputs, outputs;
    std::thread worker;
    std::atomic<bool> running{false}, stop{false};
};

void post(const char* name, Id session, Id info) {
    Id center = cmsg(g_classes.notification_center, "defaultCenter");
    msg<void>(center, "postNotificationName:object:userInfo:", constant_string(name), session, info);
}

Id new_sample(const platform::CameraFrame& frame, Id* description) {
    Id image = media::pixel_buffer_new(media::kPixelNv12Video, static_cast<std::size_t>(frame.width),
                                       static_cast<std::size_t>(frame.height));
    media::PixelBuffer* pixels = media::pixel_buffer(image);
    if (pixels == nullptr || pixels->planes.size() < 2) return nullptr;
    const auto copy = [](const media::Plane& to, const std::uint8_t* from, int stride) {
        const std::size_t bytes = std::min(to.stride, static_cast<std::size_t>(stride));
        for (std::size_t row = 0; row < to.height; ++row)
            std::memcpy(to.data + row * to.stride, from + row * static_cast<std::size_t>(stride), bytes);
    };
    copy(pixels->planes[0], frame.luma, frame.luma_stride);
    copy(pixels->planes[1], frame.chroma, frame.chroma_stride);
    const media::FormatDescription* current = media::format_description(*description);
    if (current == nullptr || current->width != frame.width || current->height != frame.height) {
        if (*description != nullptr) objc::release(*description);
        media::FormatDescription made;
        made.codec = media::kPixelNv12Video;
        made.width = frame.width;
        made.height = frame.height;
        *description = media::format_description_new(std::move(made));
    }
    const Time when{static_cast<std::int64_t>(frame.timestamp_ns), 1000000000, media::kTimeValid, 0};
    Id sample = media::sample_buffer_new(nullptr, *description, when, Time{}, 0);
    media::sample_buffer(sample)->image = image;
    return sample;
}

void run_session(Id self, std::string id, platform::CameraMode mode, std::uint64_t interval_ns) {
    attach_thread();
    Session* session = state<Session>(self);
    std::string error;
    const std::shared_ptr<platform::CameraSource> cameras = source();
    std::unique_ptr<platform::CameraStream> stream = cameras != nullptr ? cameras->open(id, mode, &error) : nullptr;
    if (stream == nullptr) {
        Id pool = msg(msg(as_id(g_classes.pool), "alloc"), "init");
        std::fprintf(stderr, "[nightcap] camera %s did not open: %s\n", id.c_str(), error.c_str());
        post("AVCaptureSessionRuntimeErrorNotification", self,
             dictionary_from(
                 {{constant_string("AVCaptureSessionErrorKey"),
                   error_of(kErrorUnknown, "The camera did not open: " + error)}}));
        msg<void>(pool, "drain");
        return;
    }
    Id description = nullptr;
    std::uint64_t last = 0;
    bool first = true;
    while (!session->stop.load()) {
        stream->next(std::chrono::milliseconds(100), [&](const platform::CameraFrame& frame) {
            // A tenth of slack keeps a 30 fps device from losing every other frame to jitter.
            if (!first && frame.timestamp_ns - last < interval_ns - interval_ns / 10) return;
            first = false;
            last = frame.timestamp_ns;
            Id sample = new_sample(frame, &description);
            if (sample == nullptr) return;
            std::vector<Id> outputs;
            {
                const std::lock_guard guard(session->lock);
                outputs = session->outputs;
                for (Id output : outputs) objc::retain(output);
            }
            for (Id output : outputs) {
                offer(output, sample);
                objc::release(output);
            }
            objc::release(sample);
        });
    }
    if (description != nullptr) objc::release(description);
}

Id session_init(Id self, Sel) {
    state_slot(self) = new Session;
    return self;
}
void session_stop(Id self, Sel) {
    Session* session = state<Session>(self);
    if (!session->running.exchange(false)) return;
    session->stop.store(true);
    if (session->worker.joinable()) session->worker.join();
    post("AVCaptureSessionDidStopRunningNotification", self, nullptr);
}
void session_dealloc(Id self, Sel) {
    if (Session* session = state<Session>(self)) {
        session->stop.store(true);
        if (session->worker.joinable()) session->worker.join();
        for (Id held : session->inputs) objc::release(held);
        for (Id held : session->outputs) objc::release(held);
        delete session;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}
// Without an input the session runs and produces nothing, as the client expects after a failed input.
void session_start(Id self, Sel) {
    Session* session = state<Session>(self);
    if (session->running.exchange(true)) return;
    if (session->worker.joinable()) session->worker.join();
    session->stop.store(false);
    Id device = nullptr;
    {
        const std::lock_guard guard(session->lock);
        if (!session->inputs.empty()) device = state<objc::Object>(session->inputs.front());
    }
    if (device != nullptr) {
        Id active = device_active(device, nullptr);
        const std::lock_guard guard(g_lock);
        const Device* d = state<Device>(device);
        const Time duration = d->min_duration;
        const bool timed = (duration.flags & media::kTimeValid) != 0 && duration.value > 0 && duration.timescale > 0;
        const double wanted = timed ? static_cast<double>(duration.timescale) / static_cast<double>(duration.value) : 0;
        platform::CameraMode mode{0, 0, 30, 1};
        if (active != nullptr) {
            // The slowest rate that still reaches the wanted one, else the fastest there is.
            const std::vector<platform::CameraMode>& modes = state<Format>(active)->modes;
            mode = modes.front();
            for (const platform::CameraMode& candidate : modes) {
                const bool enough = rate_of(candidate) >= wanted, best_enough = rate_of(mode) >= wanted;
                if (enough != best_enough
                        ? enough
                        : (enough ? rate_of(candidate) < rate_of(mode) : rate_of(candidate) > rate_of(mode)))
                    mode = candidate;
            }
        }
        const auto interval = timed ? static_cast<std::uint64_t>(1e9 / wanted) : 0;
        session->worker = std::thread(run_session, self, d->id, mode, interval);
    }
    post("AVCaptureSessionDidStartRunningNotification", self, nullptr);
}
signed char session_running(Id self, Sel) { return state<Session>(self)->running.load(); }
void session_noop(Id, Sel) {}

std::vector<Id>& list_of(Session* session, Class kind) { return kind == g_input ? session->inputs : session->outputs; }
signed char can_add(Id self, Class kind, Id item) {
    Session* session = state<Session>(self);
    if (!is_kind(item, kind)) return 0;
    const std::lock_guard guard(session->lock);
    const std::vector<Id>& list = list_of(session, kind);
    return std::find(list.begin(), list.end(), item) == list.end();
}
void add(Id self, Class kind, Id item) {
    if (!can_add(self, kind, item)) return;
    Session* session = state<Session>(self);
    const std::lock_guard guard(session->lock);
    list_of(session, kind).push_back(objc::retain(item));
}
void remove(Id self, Class kind, Id item) {
    Session* session = state<Session>(self);
    const std::lock_guard guard(session->lock);
    std::vector<Id>& list = list_of(session, kind);
    const auto at = std::find(list.begin(), list.end(), item);
    if (at == list.end()) return;
    list.erase(at);
    objc::release(item);
}
Id items(Id self, Class kind) {
    Session* session = state<Session>(self);
    const std::lock_guard guard(session->lock);
    return array_from(list_of(session, kind));
}
signed char can_add_input(Id self, Sel, Id input) { return can_add(self, g_input, input); }
signed char can_add_output(Id self, Sel, Id output) { return can_add(self, g_output, output); }
void add_input(Id self, Sel, Id input) { add(self, g_input, input); }
void add_output(Id self, Sel, Id output) { add(self, g_output, output); }
void remove_input(Id self, Sel, Id input) { remove(self, g_input, input); }
void remove_output(Id self, Sel, Id output) { remove(self, g_output, output); }
Id session_inputs(Id self, Sel) { return items(self, g_input); }
Id session_outputs(Id self, Sel) { return items(self, g_output); }

}  // namespace

void define_capture() {
    g_range = Builder("AVFrameRateRange", &objc::g_nsobject_class)
                  .ivar("_impl")
                  .method("dealloc", dealloc_state<Range>)
                  .method("minFrameRate", range_low)
                  .method("maxFrameRate", range_high)
                  .finish();
    g_format = Builder("AVCaptureDeviceFormat", &objc::g_nsobject_class)
                   .ivar("_impl")
                   .method("dealloc", dealloc_state<Format>)
                   .method("formatDescription", format_description)
                   .method("videoSupportedFrameRateRanges", format_ranges)
                   .finish();
    g_device = Builder("AVCaptureDevice", &objc::g_nsobject_class)
                   .ivar("_impl")
                   .cmethod("authorizationStatusForMediaType:", authorization)
                   .cmethod("requestAccessForMediaType:completionHandler:", request_access)
                   .cmethod("devicesWithMediaType:", devices_of)
                   .cmethod("devices", devices_all)
                   .cmethod("defaultDeviceWithMediaType:", default_device)
                   .cmethod("deviceWithUniqueID:", device_with_id)
                   .method("uniqueID", device_unique_id)
                   .method("localizedName", device_name)
                   .method("formats", device_formats)
                   .method("isConnected", device_connected)
                   .method("hasMediaType:", device_has_type)
                   .method("lockForConfiguration:", device_lock)
                   .method("unlockForConfiguration", device_unlock)
                   .method("activeFormat", device_active)
                   .method("setActiveFormat:", device_set_active)
                   .method("setActiveVideoMinFrameDuration:", device_set_min_duration, kTimeTypes)
                   .method("setActiveVideoMaxFrameDuration:", device_set_max_duration, kTimeTypes)
                   .finish();
    g_input = Builder("AVCaptureDeviceInput", &objc::g_nsobject_class)
                  .ivar("_impl")
                  .cmethod("deviceInputWithDevice:error:", input_with_device)
                  .method("device", input_device)
                  .method("dealloc", input_dealloc)
                  .finish();
    g_output = Builder("AVCaptureVideoDataOutput", &objc::g_nsobject_class)
                   .ivar("_impl")
                   .method("init", output_init)
                   .method("dealloc", output_dealloc)
                   .method("availableVideoCVPixelFormatTypes", output_formats)
                   .method("videoSettings", output_settings)
                   .method("setVideoSettings:", output_set_settings)
                   .method("alwaysDiscardsLateVideoFrames", output_discards)
                   .method("setAlwaysDiscardsLateVideoFrames:", output_set_discards)
                   .method("setSampleBufferDelegate:queue:", output_set_delegate)
                   .method("sampleBufferDelegate", output_delegate)
                   .finish();
    g_session = Builder("AVCaptureSession", &objc::g_nsobject_class)
                    .ivar("_impl")
                    .method("init", session_init)
                    .method("dealloc", session_dealloc)
                    .method("canAddInput:", can_add_input)
                    .method("addInput:", add_input)
                    .method("removeInput:", remove_input)
                    .method("canAddOutput:", can_add_output)
                    .method("addOutput:", add_output)
                    .method("removeOutput:", remove_output)
                    .method("inputs", session_inputs)
                    .method("outputs", session_outputs)
                    .method("beginConfiguration", session_noop)
                    .method("commitConfiguration", session_noop)
                    .method("startRunning", session_start)
                    .method("stopRunning", session_stop)
                    .method("isRunning", session_running)
                    .finish();
}

}  // namespace fnd

namespace capture {

void set_source(std::shared_ptr<platform::CameraSource> source) {
    const std::lock_guard guard(fnd::g_lock);
    fnd::g_source = std::move(source);
    fnd::g_source_set = true;
}

void set_camera_allowed(bool allowed) {
    const std::lock_guard guard(fnd::g_lock);
    fnd::g_allowed = allowed;
}

}  // namespace capture
}  // namespace nightcap::darwin
