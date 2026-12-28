// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// The HAL output unit (AUHAL): one component, rendering to and capturing
// from the HAL's devices through SDL streams.

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "coreaudio_types.h"
#include "nightcap/darwin/coreaudio.h"
#include "nightcap/darwin/libsystem.h"
#include "registry.h"

#ifdef NIGHTCAP_HAVE_SDL3
#include "nightcap/audio/capture_clock.h"
#include "nightcap/audio/host_audio.h"
#endif

namespace nightcap::darwin {

void register_audioconverter(loader::HostLibrary& library);

namespace {

using ca::fourcc;

constexpr std::int32_t kNoErr = 0;
constexpr std::int32_t kParamError = -50;
constexpr std::int32_t kInvalidProperty = -10879;
constexpr std::int32_t kInvalidParameter = -10878;
constexpr std::int32_t kInvalidElement = -10877;
constexpr std::int32_t kInvalidScope = -10866;
constexpr std::int32_t kFormatNotSupported = -10868;
constexpr std::int32_t kUninitialized = -10867;
constexpr std::int32_t kPropertyNotWritable = -10865;
constexpr std::int32_t kCannotDoInCurrentContext = -10863;
constexpr std::int32_t kInvalidPropertyValue = -10851;
constexpr std::int32_t kInitialized = -10849;
constexpr std::int32_t kInvalidUnit = -10875;

constexpr std::uint32_t kScopeGlobal = 0, kScopeInput = 1, kScopeOutput = 2;
constexpr std::uint32_t kPropStreamFormat = 8, kPropMaxFrames = 14, kPropChannelLayout = 19, kPropRenderCallback = 23;
constexpr std::uint32_t kPropCurrentDevice = 2000, kPropEnableIO = 2003, kPropInputCallback = 2005;
constexpr std::uint32_t kLayout50 = 0x750005, kLayout71C = 0x800008;

struct ComponentDescription {
    std::uint32_t type;
    std::uint32_t subtype;
    std::uint32_t manufacturer;
    std::uint32_t flags;
    std::uint32_t flags_mask;
};

const ComponentDescription kHalOutput{fourcc("auou"), fourcc("ahal"), fourcc("appl"), 0, 0};
struct Component {
    ComponentDescription description;
} g_hal_component{kHalOutput};

using RenderFn = std::int32_t (*)(void* ref, std::uint32_t* flags, const ca::TimeStamp* time, std::uint32_t bus,
                                  std::uint32_t frames, ca::AudioBufferList* data);
struct Callback {
    RenderFn proc;
    void* ref;
};
static_assert(sizeof(Callback) == 16);

struct Unit {
    std::mutex mutex;
    bool output_enabled = true;
    bool input_enabled = false;
    std::uint32_t device = 0;
    bool has_render_format = false, has_capture_format = false;
    ca::Asbd render_format{};   // input scope, bus 0: what the client renders
    ca::Asbd capture_format{};  // output scope, bus 1: what the client receives
    std::uint32_t layout_tag = 0;
    Callback render{};
    Callback input{};
    std::uint32_t max_frames = 4096;
    bool initialized = false;
    std::atomic<bool> running{false};
    std::mutex call;  // held while a client callback runs
    double sample_time = 0;
    audio::CaptureClock capture_clock;
    int device_latency_frames = 512;
    std::vector<std::uint8_t> rendered, mapped;
    std::vector<int> channel_map;  // sink channel -> client channel, -1 silent
    std::uint32_t sample_bytes = 4;
    const std::uint8_t* captured = nullptr;
    std::uint32_t captured_frames = 0;
#ifdef NIGHTCAP_HAVE_SDL3
    std::unique_ptr<audio::PlaybackStream> sink;
    std::unique_ptr<audio::RecordingStream> capture;
#endif
};

std::mutex g_units_mutex;
std::vector<std::shared_ptr<Unit>> g_units;
thread_local Unit* t_current_unit = nullptr;

std::shared_ptr<Unit> unit_for(const void* handle) {
    std::lock_guard lock(g_units_mutex);
    for (const auto& unit : g_units) {
        if (unit.get() == handle) return unit;
    }
    return nullptr;
}

bool field_matches(std::uint32_t wanted, std::uint32_t actual) { return wanted == 0 || wanted == actual; }

Component* find_next(Component* after, const ComponentDescription* wanted) {
    if (after != nullptr || wanted == nullptr) return nullptr;
    const ComponentDescription& have = g_hal_component.description;
    if (!field_matches(wanted->type, have.type) || !field_matches(wanted->subtype, have.subtype) ||
        !field_matches(wanted->manufacturer, have.manufacturer)) {
        return nullptr;
    }
    return &g_hal_component;
}

std::int32_t instance_new(Component* component, void** out) {
    if (component != &g_hal_component || out == nullptr) return kParamError;
    auto unit = std::make_shared<Unit>();
    unit->device = ca::default_device(true);
    std::lock_guard lock(g_units_mutex);
    g_units.push_back(unit);
    *out = unit.get();
    return kNoErr;
}

ca::Asbd device_format(const ca::DeviceInfo& d) {
    const auto bpf = static_cast<std::uint32_t>(d.channels) * 4;
    return {
        static_cast<double>(d.sample_rate),
        ca::kFormatLinearPcm,
        ca::kFlagFloat | ca::kFlagPacked,
        bpf,
        1,
        bpf,
        static_cast<std::uint32_t>(d.channels),
        32,
        0};
}

bool pcm_sample_format(const ca::Asbd& f, std::uint32_t& bytes) {
    if (f.format_id != ca::kFormatLinearPcm || (f.format_flags & (ca::kFlagNonInterleaved | ca::kFlagBigEndian)) != 0)
        return false;
    if (f.channels == 0 || f.channels > 8 || f.frames_per_packet != 1 || !(f.sample_rate > 0)) return false;
    const bool is_float = (f.format_flags & ca::kFlagFloat) != 0;
    if (is_float ? f.bits_per_channel != 32 : (f.bits_per_channel != 16 && f.bits_per_channel != 32)) return false;
    if (!is_float && (f.format_flags & ca::kFlagSignedInteger) == 0) return false;
    bytes = f.bits_per_channel / 8;
    return f.bytes_per_frame == bytes * f.channels && f.bytes_per_packet == f.bytes_per_frame;
}

#ifdef NIGHTCAP_HAVE_SDL3
audio::PcmFormat spec_of(const ca::Asbd& f, int channels) {
    const bool is_float = (f.format_flags & ca::kFlagFloat) != 0;
    return {
        is_float                   ? audio::SampleFormat::kF32
        : f.bits_per_channel == 16 ? audio::SampleFormat::kS16
                                   : audio::SampleFormat::kS32,
        static_cast<int>(f.sample_rate), channels};
}
#endif

// CoreAudio's 5.0 and 7.1 orders differ from SDL's, which has no 5.0 and puts the rear pair before the side pair.
std::vector<int> map_for(std::uint32_t tag, int channels) {
    if (tag == kLayout50 && channels == 5) return {0, 1, 2, -1, 3, 4};
    if (tag == kLayout71C && channels == 8) return {0, 1, 2, 3, 6, 7, 4, 5};
    std::vector<int> identity(static_cast<std::size_t>(channels));
    for (int i = 0; i < channels; ++i) identity[static_cast<std::size_t>(i)] = i;
    return identity;
}

ca::TimeStamp unit_stamp(double sample_time, std::uint64_t host) {
    ca::TimeStamp t{};
    t.sample_time = sample_time;
    t.host_time = host;
    t.rate_scalar = 1;
    t.flags = ca::kTimeStampSampleHostRate;
    return t;
}

std::uint64_t ns_for(std::uint64_t frames, double rate) {
    return rate > 0 ? static_cast<std::uint64_t>(static_cast<double>(frames) * 1e9 / rate) : 0;
}

struct CallbackScope {
    explicit CallbackScope(Unit& unit) {
        attach_thread();
        t_current_unit = &unit;
    }
    ~CallbackScope() { t_current_unit = nullptr; }
    CallbackScope(const CallbackScope&) = delete;
    CallbackScope& operator=(const CallbackScope&) = delete;
};

#ifdef NIGHTCAP_HAVE_SDL3
bool pull_render(void* context, const void** data, std::size_t* size) {
    Unit& u = *static_cast<Unit*>(context);
    if (!u.running.load()) return false;
    const std::uint32_t frames = std::min<std::uint32_t>(512, u.max_frames);
    const std::uint32_t client_bpf = u.render_format.bytes_per_frame;
    u.rendered.assign(static_cast<std::size_t>(frames) * client_bpf, 0);
    {
        std::lock_guard lock(u.call);
        if (!u.running.load()) return false;
        CallbackScope scope(u);
        std::uint32_t flags = 0;
        const ca::TimeStamp time = unit_stamp(
            u.sample_time,
            ca::host_now() + ns_for(static_cast<std::uint64_t>(u.device_latency_frames), u.render_format.sample_rate));
        ca::AudioBufferList list{1, {{u.render_format.channels, frames * client_bpf, u.rendered.data()}}};
        if (u.render.proc(u.render.ref, &flags, &time, 0, frames, &list) != kNoErr)
            std::fill(u.rendered.begin(), u.rendered.end(), 0);
        u.sample_time += frames;
    }
    const std::size_t out_channels = u.channel_map.size();
    u.mapped.assign(static_cast<std::size_t>(frames) * out_channels * u.sample_bytes, 0);
    for (std::size_t f = 0; f < frames; ++f) {
        for (std::size_t c = 0; c < out_channels; ++c) {
            const int from = u.channel_map[c];
            if (from < 0) continue;
            std::memcpy(&u.mapped[(f * out_channels + c) * u.sample_bytes],
                        &u.rendered[f * client_bpf + static_cast<std::size_t>(from) * u.sample_bytes], u.sample_bytes);
        }
    }
    *data = u.mapped.data();
    *size = u.mapped.size();
    return true;
}

void push_capture(void* context, std::size_t size) {
    Unit& u = *static_cast<Unit*>(context);
    if (!u.running.load() || u.capture == nullptr) return;
    const std::uint32_t frames = static_cast<std::uint32_t>(size / u.capture_format.bytes_per_frame);
    std::lock_guard lock(u.call);
    if (!u.running.load()) return;
    CallbackScope scope(u);
    u.captured = static_cast<const std::uint8_t*>(u.capture->buffer());
    u.captured_frames = frames;
    std::uint32_t flags = 0;
    const ca::TimeStamp time =
        unit_stamp(u.sample_time, u.capture_clock.stamp(ca::host_now(), frames, u.capture_format.sample_rate));
    u.input.proc(u.input.ref, &flags, &time, 1, frames, nullptr);
    u.captured = nullptr;
    u.captured_frames = 0;
    u.sample_time += frames;
}
#endif

std::int32_t render(void* handle, std::uint32_t*, const ca::TimeStamp*, std::uint32_t bus, std::uint32_t frames,
                    ca::AudioBufferList* data) {
    const auto u = unit_for(handle);
    if (u == nullptr) return kInvalidUnit;
    if (bus != 1 || t_current_unit != u.get() || u->captured == nullptr) return kCannotDoInCurrentContext;
    if (data == nullptr || data->count < 1 || frames != u->captured_frames) return kParamError;
    const std::uint32_t bytes = frames * u->capture_format.bytes_per_frame;
    ca::AudioBuffer& buffer = data->buffers[0];
    if (buffer.data == nullptr) {
        buffer.data = const_cast<std::uint8_t*>(u->captured);
    } else {
        if (buffer.size < bytes) return kParamError;
        std::memcpy(buffer.data, u->captured, bytes);
    }
    buffer.size = bytes;
    buffer.channels = u->capture_format.channels;
    return kNoErr;
}

// A stop from inside the unit's own callback must not wait on itself; SDL streams shut down on a thread of their own.
std::int32_t stop_unit(const std::shared_ptr<Unit>& u) {
    if (!u->running.exchange(false)) return kNoErr;
    if (t_current_unit != u.get()) std::lock_guard wait(u->call);
#ifdef NIGHTCAP_HAVE_SDL3
    std::thread([keep = u, sink = std::move(u->sink), capture = std::move(u->capture)]() mutable {
        if (sink != nullptr) sink->shutdown();
        if (capture != nullptr) capture->shutdown();
    }).detach();
#endif
    return kNoErr;
}

std::int32_t output_start(void* handle) {
    const auto u = unit_for(handle);
    if (u == nullptr) return kInvalidUnit;
    std::lock_guard lock(u->mutex);
    if (!u->initialized) return kUninitialized;
    if (u->running.load()) return kNoErr;
#ifdef NIGHTCAP_HAVE_SDL3
    ca::DeviceInfo device;
    if (!ca::device_info(u->device, device)) return kInvalidPropertyValue;
    const bool rendering = device.output && u->output_enabled && u->render.proc != nullptr;
    const bool capturing = !device.output && u->input_enabled && u->input.proc != nullptr;
    if (!rendering && !capturing) return kCannotDoInCurrentContext;
    Result<void> status;
    if (rendering) {
        if (!u->has_render_format) u->render_format = device_format(device);
        pcm_sample_format(u->render_format, u->sample_bytes);
        u->channel_map = map_for(u->layout_tag, static_cast<int>(u->render_format.channels));
        u->device_latency_frames = 512;
        audio::PlaybackOptions options;
        options.format = spec_of(u->render_format, static_cast<int>(u->channel_map.size()));
        options.device = device.sdl_id;
        options.pull = &pull_render;
        options.context = u.get();
        auto opened = audio::PlaybackStream::open(options);
        if (opened) {
            u->sink = std::move(*opened);
            status = u->sink->set_gain(ca::device_gain(u->device));
        } else {
            status = std::unexpected(opened.error());
        }
    } else {
        if (!u->has_capture_format) u->capture_format = device_format(device);
        audio::RecordingOptions options;
        options.format = spec_of(u->capture_format, static_cast<int>(u->capture_format.channels));
        options.device = device.sdl_id;
        const double slice_ms = static_cast<double>(u->max_frames) * 1000.0 / u->capture_format.sample_rate;
        options.frame_ms = ca::capture_ms(static_cast<int>(u->capture_format.sample_rate),
                                          static_cast<std::uint32_t>(std::clamp(slice_ms, 1.0, 10.0)));
        options.on_frame = &push_capture;
        options.context = u.get();
        auto opened = audio::RecordingStream::open(options);
        if (opened) {
            u->capture = std::move(*opened);
        } else {
            status = std::unexpected(opened.error());
        }
    }
    if (status) {
        u->sample_time = 0;
        u->capture_clock.reset();
        u->running.store(true);
        status = rendering ? u->sink->play() : u->capture->start();
        if (!status) stop_unit(u);
    }
    if (!status) {
        std::fprintf(stderr, "[nightcap] AudioUnit: device %u did not start: %s\n", u->device,
                     status.error().message.c_str());
        u->sink.reset();
        u->capture.reset();
        return kCannotDoInCurrentContext;
    }
    return kNoErr;
#else
    return kCannotDoInCurrentContext;
#endif
}

std::int32_t output_stop(void* handle) {
    const auto u = unit_for(handle);
    return u == nullptr ? kInvalidUnit : stop_unit(u);
}

std::int32_t initialize(void* handle) {
    const auto u = unit_for(handle);
    if (u == nullptr) return kInvalidUnit;
    ca::DeviceInfo device;
    if (!ca::device_info(u->device, device)) return kInvalidPropertyValue;
    std::lock_guard lock(u->mutex);
    u->initialized = true;
    return kNoErr;
}

std::int32_t uninitialize(void* handle) {
    const auto u = unit_for(handle);
    if (u == nullptr) return kInvalidUnit;
    stop_unit(u);
    std::lock_guard lock(u->mutex);
    u->initialized = false;
    return kNoErr;
}

std::int32_t instance_dispose(void* handle) {
    const auto u = unit_for(handle);
    if (u == nullptr) return kInvalidUnit;
    stop_unit(u);
    std::lock_guard lock(g_units_mutex);
    g_units.erase(std::remove(g_units.begin(), g_units.end(), u), g_units.end());
    return kNoErr;
}

// ---- Properties.

enum class Slot {
    kEnableInput,
    kEnableOutput,
    kDevice,
    kDeviceOutputFormat,
    kDeviceInputFormat,
    kRenderFormat,
    kCaptureFormat,
    kLayout,
    kRenderCallback,
    kInputCallback,
    kMaxFrames
};

std::int32_t slot_for(std::uint32_t id, std::uint32_t scope, std::uint32_t element, Slot& slot) {
    switch (id) {
    case kPropEnableIO:
        if (scope == kScopeInput && element == 1) return slot = Slot::kEnableInput, kNoErr;
        if (scope == kScopeOutput && element == 0) return slot = Slot::kEnableOutput, kNoErr;
        return scope == kScopeInput || scope == kScopeOutput ? kInvalidElement : kInvalidScope;
    case kPropStreamFormat:
        if (element > 1) return kInvalidElement;
        if (scope == kScopeOutput)
            return slot = element == 0 ? Slot::kDeviceOutputFormat : Slot::kCaptureFormat, kNoErr;
        if (scope == kScopeInput) return slot = element == 0 ? Slot::kRenderFormat : Slot::kDeviceInputFormat, kNoErr;
        return kInvalidScope;
    case kPropChannelLayout:
        if (scope != kScopeInput) return kInvalidScope;
        return element == 0 ? (slot = Slot::kLayout, kNoErr) : kInvalidElement;
    case kPropRenderCallback:
        if (scope != kScopeInput && scope != kScopeGlobal) return kInvalidScope;
        return element == 0 ? (slot = Slot::kRenderCallback, kNoErr) : kInvalidElement;
    case kPropCurrentDevice: return scope == kScopeGlobal ? (slot = Slot::kDevice, kNoErr) : kInvalidScope;
    case kPropInputCallback: return scope == kScopeGlobal ? (slot = Slot::kInputCallback, kNoErr) : kInvalidScope;
    case kPropMaxFrames: return scope == kScopeGlobal ? (slot = Slot::kMaxFrames, kNoErr) : kInvalidScope;
    default: return kInvalidProperty;
    }
}

std::vector<std::uint8_t> read_slot(Unit& u, Slot slot) {
    const auto bytes_of = [](const auto& value) {
        std::vector<std::uint8_t> out(sizeof value);
        std::memcpy(out.data(), &value, sizeof value);
        return out;
    };
    const auto device_side = [&u](bool output) {
        ca::DeviceInfo device;
        const std::uint32_t id = u.device;
        if (!ca::device_info(id, device) || device.output != output) {
            if (!ca::device_info(ca::default_device(output), device)) device = {0, output, 0, 2, 48000};
        }
        return device_format(device);
    };
    switch (slot) {
    case Slot::kEnableInput: return bytes_of(static_cast<std::uint32_t>(u.input_enabled));
    case Slot::kEnableOutput: return bytes_of(static_cast<std::uint32_t>(u.output_enabled));
    case Slot::kDevice: return bytes_of(u.device);
    case Slot::kDeviceOutputFormat: return bytes_of(device_side(true));
    case Slot::kDeviceInputFormat: return bytes_of(device_side(false));
    case Slot::kRenderFormat: return bytes_of(u.has_render_format ? u.render_format : device_side(true));
    case Slot::kCaptureFormat: return bytes_of(u.has_capture_format ? u.capture_format : device_side(false));
    case Slot::kLayout: {
        std::uint8_t layout[32] = {};
        std::memcpy(layout, &u.layout_tag, 4);
        return bytes_of(layout);
    }
    case Slot::kRenderCallback: return bytes_of(u.render);
    case Slot::kInputCallback: return bytes_of(u.input);
    case Slot::kMaxFrames: return bytes_of(u.max_frames);
    }
    return {};
}

std::int32_t get_property_info(void* handle, std::uint32_t id, std::uint32_t scope, std::uint32_t element,
                               std::uint32_t* size, unsigned char* writable) {
    const auto u = unit_for(handle);
    if (u == nullptr) return kInvalidUnit;
    Slot slot;
    if (const std::int32_t status = slot_for(id, scope, element, slot); status != kNoErr) return status;
    std::lock_guard lock(u->mutex);
    if (size != nullptr) *size = static_cast<std::uint32_t>(read_slot(*u, slot).size());
    if (writable != nullptr) *writable = slot != Slot::kDeviceOutputFormat && slot != Slot::kDeviceInputFormat;
    return kNoErr;
}

std::int32_t get_property(void* handle, std::uint32_t id, std::uint32_t scope, std::uint32_t element, void* data,
                          std::uint32_t* size) {
    const auto u = unit_for(handle);
    if (u == nullptr) return kInvalidUnit;
    if (data == nullptr || size == nullptr) return kParamError;
    Slot slot;
    if (const std::int32_t status = slot_for(id, scope, element, slot); status != kNoErr) return status;
    std::lock_guard lock(u->mutex);
    const std::vector<std::uint8_t> value = read_slot(*u, slot);
    if (*size < value.size()) return kParamError;
    std::memcpy(data, value.data(), value.size());
    *size = static_cast<std::uint32_t>(value.size());
    return kNoErr;
}

template <typename T>
bool read_value(const void* data, std::uint32_t size, T& out) {
    if (data == nullptr || size < sizeof(T)) return false;
    std::memcpy(&out, data, sizeof(T));
    return true;
}

std::int32_t set_property(void* handle, std::uint32_t id, std::uint32_t scope, std::uint32_t element, const void* data,
                          std::uint32_t size) {
    const auto u = unit_for(handle);
    if (u == nullptr) return kInvalidUnit;
    Slot slot;
    if (const std::int32_t status = slot_for(id, scope, element, slot); status != kNoErr) return status;
    std::lock_guard lock(u->mutex);
    const bool busy = u->running.load();
    switch (slot) {
    case Slot::kEnableInput:
    case Slot::kEnableOutput: {
        std::uint32_t on = 0;
        if (!read_value(data, size, on)) return kParamError;
        if (u->initialized) return kInitialized;
        (slot == Slot::kEnableInput ? u->input_enabled : u->output_enabled) = on != 0;
        return kNoErr;
    }
    case Slot::kDevice: {
        std::uint32_t device = 0;
        ca::DeviceInfo info;
        if (!read_value(data, size, device)) return kParamError;
        if (!ca::device_info(device, info)) return kInvalidPropertyValue;
        if (busy) return kCannotDoInCurrentContext;
        u->device = device;
        return kNoErr;
    }
    case Slot::kDeviceOutputFormat:
    case Slot::kDeviceInputFormat: return kPropertyNotWritable;
    case Slot::kRenderFormat:
    case Slot::kCaptureFormat: {
        ca::Asbd format{};
        std::uint32_t sample_bytes = 0;
        if (!read_value(data, size, format) || size != sizeof(ca::Asbd)) return kParamError;
        if (!pcm_sample_format(format, sample_bytes)) return kFormatNotSupported;
        if (busy) return kCannotDoInCurrentContext;
        if (slot == Slot::kRenderFormat) {
            u->render_format = format;
            u->has_render_format = true;
        } else {
            u->capture_format = format;
            u->has_capture_format = true;
        }
        return kNoErr;
    }
    case Slot::kLayout: {
        std::uint32_t tag = 0;
        if (!read_value(data, size, tag) || size < 12) return kParamError;
        if (busy) return kCannotDoInCurrentContext;
        u->layout_tag = tag;
        return kNoErr;
    }
    case Slot::kRenderCallback:
    case Slot::kInputCallback: {
        Callback callback{};
        if (!read_value(data, size, callback)) return kParamError;
        if (busy) return kCannotDoInCurrentContext;
        (slot == Slot::kRenderCallback ? u->render : u->input) = callback;
        return kNoErr;
    }
    case Slot::kMaxFrames: {
        std::uint32_t frames = 0;
        if (!read_value(data, size, frames)) return kParamError;
        if (frames == 0) return kInvalidParameter;
        if (busy) return kCannotDoInCurrentContext;
        u->max_frames = frames;
        return kNoErr;
    }
    }
    return kInvalidProperty;
}

}  // namespace

loader::HostLibrary make_audiotoolbox() {
    loader::HostLibrary library{std::string(kAudioToolboxInstallName)};
    define(library, "_AudioComponentFindNext", &find_next);
    define(library, "_AudioComponentInstanceNew", &instance_new);
    define(library, "_AudioComponentInstanceDispose", &instance_dispose);
    define(library, "_AudioUnitInitialize", &initialize);
    define(library, "_AudioUnitUninitialize", &uninitialize);
    define(library, "_AudioUnitGetPropertyInfo", &get_property_info);
    define(library, "_AudioUnitGetProperty", &get_property);
    define(library, "_AudioUnitSetProperty", &set_property);
    define(library, "_AudioUnitRender", &render);
    define(library, "_AudioOutputUnitStart", &output_start);
    define(library, "_AudioOutputUnitStop", &output_stop);
    register_audioconverter(library);
    return library;
}

loader::HostLibrary make_audiounit() {
    loader::HostLibrary library{std::string(kAudioUnitInstallName)};
    for (const auto& [name, address] : make_audiotoolbox().symbols())
        library.define(name, reinterpret_cast<const void*>(address));
    return library;
}

}  // namespace nightcap::darwin
