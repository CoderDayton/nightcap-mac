// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/darwin/coreaudio.h"

#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

#include "libsystem/clock.h"
#include "coreaudio_types.h"
#include "foundation/fnd.h"
#include "nightcap/darwin/libsystem.h"
#include "registry.h"

#ifdef NIGHTCAP_HAVE_SDL3
#include <SDL3/SDL_audio.h>

#include "nightcap/audio/capture_clock.h"
#include "nightcap/audio/host_audio.h"
#endif

namespace nightcap::darwin {

void ensure_foundation_defined();

namespace ca {

std::uint64_t host_now() {
    timespec now{};
    clock_gettime(kUptimeClock, &now);
    return static_cast<std::uint64_t>(now.tv_sec) * 1000000000u + static_cast<std::uint64_t>(now.tv_nsec);
}

}  // namespace ca

namespace {

using ca::fourcc;
using fnd::Id;

constexpr std::int32_t kNoError = 0;
constexpr std::int32_t kUnknownProperty = static_cast<std::int32_t>(fourcc("who?"));
constexpr std::int32_t kBadPropertySize = static_cast<std::int32_t>(fourcc("!siz"));
constexpr std::int32_t kBadObject = static_cast<std::int32_t>(fourcc("!obj"));
constexpr std::int32_t kBadDevice = static_cast<std::int32_t>(fourcc("!dev"));
constexpr std::int32_t kIllegalOperation = static_cast<std::int32_t>(fourcc("nope"));
constexpr std::int32_t kUnspecified = static_cast<std::int32_t>(fourcc("what"));

constexpr std::uint32_t kSystemObject = 1;
constexpr std::uint32_t kDefaultOutputId = 2, kDefaultInputId = 3, kFirstDeviceId = 16;
constexpr std::uint32_t kWildcard = fourcc("****");
constexpr std::uint32_t kElementWildcard = 0xffffffff;
constexpr std::uint32_t kScopeGlobal = fourcc("glob"), kScopeInput = fourcc("inpt"), kScopeOutput = fourcc("outp");

struct Address {
    std::uint32_t selector;
    std::uint32_t scope;
    std::uint32_t element;
};

struct Device {
    std::uint32_t id = 0;
    bool output = false;
    std::uint32_t sdl_id = 0;
    std::string name;
    std::string uid;
    int channels = 2;
    int sample_rate = 48000;
    int buffer_frames = 512;
    std::uint32_t buffer_bytes = 0;  // the IOProc buffer ('bsiz'); zero until set
    float volume = 1;
    bool muted = false;
};

std::mutex g_mutex;
bool g_started = false;
std::atomic<bool> g_input_enabled{true};
std::vector<Device> g_devices;
std::map<std::string, std::uint32_t>
    g_ids;  // uid -> device ID, kept for the process so a returning device keeps its ID
std::uint32_t g_next_id = kFirstDeviceId;

const Device* find_locked(std::uint32_t id) {
    for (const Device& device : g_devices) {
        if (device.id == id) return &device;
    }
    return nullptr;
}
Device* find_mutable_locked(std::uint32_t id) { return const_cast<Device*>(find_locked(id)); }

std::uint32_t frame_bytes(const Device& device) { return static_cast<std::uint32_t>(device.channels) * 4; }

#ifdef NIGHTCAP_HAVE_SDL3
bool read_format(SDL_AudioDeviceID sdl, Device& device) {
    SDL_AudioSpec spec{};
    int frames = 0;
    if (!SDL_GetAudioDeviceFormat(sdl, &spec, &frames)) return false;
    device.channels = std::clamp(spec.channels, 1, 64);
    device.sample_rate = spec.freq > 0 ? spec.freq : 48000;
    device.buffer_frames = frames > 0 ? frames : 512;
    return true;
}

std::uint32_t id_for(const std::string& uid) {
    const auto found = g_ids.find(uid);
    if (found != g_ids.end()) return found->second;
    const std::uint32_t id = g_next_id++;
    g_ids.emplace(uid, id);
    return id;
}

template <typename List>
void add_devices(const List& listed, bool output, std::vector<Device>& out) {
    std::map<std::string, int> seen;
    for (const auto& entry : listed) {
        Device device;
        device.output = output;
        device.sdl_id = entry.id;
        device.name = entry.name;
        const int count = seen[entry.name]++;
        device.uid = std::string(output ? "nightcap-output:" : "nightcap-input:") + entry.name +
                     (count > 0 ? "#" + std::to_string(count) : "");
        if (!read_format(static_cast<SDL_AudioDeviceID>(entry.id), device)) continue;
        device.id = id_for(device.uid);
        out.push_back(std::move(device));
    }
}

std::vector<Device> scan_locked() {
    std::vector<Device> devices;
    for (const bool output : {true, false}) {
        if (!output && !g_input_enabled) continue;
        Device fallback;
        fallback.output = output;
        fallback.id = output ? kDefaultOutputId : kDefaultInputId;
        fallback.name = output ? "System Default Output" : "System Default Input";
        fallback.uid = output ? "nightcap-default-output" : "nightcap-default-input";
        if (read_format(output ? SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK : SDL_AUDIO_DEVICE_DEFAULT_RECORDING, fallback))
            devices.push_back(fallback);
    }
    if (const auto playback = audio::list_devices(audio::Direction::kPlayback)) add_devices(*playback, true, devices);
    if (g_input_enabled) {
        if (const auto recording = audio::list_devices(audio::Direction::kRecording))
            add_devices(*recording, false, devices);
    }
    // Settings the client made survive a rescan.
    for (Device& device : devices) {
        if (const Device* old = find_locked(device.id)) {
            device.buffer_bytes = old->buffer_bytes;
            device.volume = old->volume;
            device.muted = old->muted;
        }
    }
    return devices;
}
#endif

// ---- Listeners. They run on a thread of their own, as the HAL's do when the run loop is NULL.

using ListenerProc = std::int32_t (*)(std::uint32_t object, std::uint32_t count, const Address* addresses, void* data);

struct Listener {
    std::uint32_t object;
    Address address;
    ListenerProc proc;
    void* data;
};

struct Notifier {
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<std::function<void()>> jobs;
    std::vector<Listener> listeners;
    bool running = false;

    void post(std::function<void()> job) {
        std::lock_guard lock(mutex);
        jobs.push_back(std::move(job));
        if (!running) {
            running = true;
            std::thread([this] { loop(); }).detach();
        }
        wake.notify_one();
    }

    void loop() {
        attach_thread();
        for (;;) {
            std::function<void()> job;
            {
                std::unique_lock lock(mutex);
                wake.wait(lock, [this] { return !jobs.empty(); });
                job = std::move(jobs.front());
                jobs.pop_front();
            }
            job();
        }
    }
};

Notifier& notifier() {
    static auto* instance = new Notifier;  // never destroyed: its thread outlives static destructors
    return *instance;
}

bool matches(std::uint32_t wanted, std::uint32_t actual, std::uint32_t wildcard) {
    return wanted == wildcard || actual == wildcard || wanted == actual;
}

void notify(std::uint32_t object, std::vector<Address> addresses) {
    Notifier& n = notifier();
    std::vector<Listener> targets;
    {
        std::lock_guard lock(n.mutex);
        for (const Listener& listener : n.listeners) {
            if (listener.object != object) continue;
            for (const Address& address : addresses) {
                if (matches(listener.address.selector, address.selector, kWildcard) &&
                    matches(listener.address.scope, address.scope, kWildcard) &&
                    matches(listener.address.element, address.element, kElementWildcard)) {
                    targets.push_back(listener);
                    break;
                }
            }
        }
    }
    if (targets.empty()) return;
    n.post([object, addresses = std::move(addresses), targets = std::move(targets)] {
        for (const Listener& listener : targets) {
            // A listener removed after the change was posted is not called.
            bool still_registered = false;
            {
                std::lock_guard lock(notifier().mutex);
                for (const Listener& now : notifier().listeners) {
                    if (now.object == listener.object && now.proc == listener.proc && now.data == listener.data &&
                        std::memcmp(&now.address, &listener.address, sizeof(Address)) == 0) {
                        still_registered = true;
                        break;
                    }
                }
            }
            if (still_registered)
                listener.proc(object, static_cast<std::uint32_t>(addresses.size()), addresses.data(), listener.data);
        }
    });
}

std::int32_t add_listener(std::uint32_t object, const Address* address, ListenerProc proc, void* data) {
    if (address == nullptr || proc == nullptr) return kIllegalOperation;
    {
        std::lock_guard lock(g_mutex);
        if (object != kSystemObject && find_locked(object) == nullptr) return kBadObject;
    }
    Notifier& n = notifier();
    std::lock_guard lock(n.mutex);
    n.listeners.push_back({object, *address, proc, data});
    return kNoError;
}

std::int32_t remove_listener(std::uint32_t object, const Address* address, ListenerProc proc, void* data) {
    if (address == nullptr || proc == nullptr) return kIllegalOperation;
    Notifier& n = notifier();
    std::lock_guard lock(n.mutex);
    for (auto it = n.listeners.begin(); it != n.listeners.end(); ++it) {
        if (it->object == object && it->proc == proc && it->data == data &&
            std::memcmp(&it->address, address, sizeof(Address)) == 0) {
            n.listeners.erase(it);
            return kNoError;
        }
    }
    return kNoError;
}

}  // namespace

namespace ca {

bool device_info(std::uint32_t id, DeviceInfo& out) {
    std::lock_guard lock(g_mutex);
    const Device* device = find_locked(id);
    if (device == nullptr) return false;
    out = {device->id, device->output, device->sdl_id, device->channels, device->sample_rate};
    return true;
}

std::uint32_t default_device(bool output) {
    std::lock_guard lock(g_mutex);
    const std::uint32_t id = output ? kDefaultOutputId : kDefaultInputId;
    return find_locked(id) != nullptr ? id : 0;
}

float device_gain(std::uint32_t id) {
    std::lock_guard lock(g_mutex);
    const Device* device = find_locked(id);
    if (device == nullptr) return 1;
    return device->muted ? 0.0f : device->volume;
}

}  // namespace ca

namespace {

// ---- Properties.

struct Value {
    std::vector<std::uint8_t> bytes;
    std::size_t element = 0;  // nonzero: an array, cut to what fits
    std::string text;
    bool is_string = false;  // a CFStringRef made at Get time; the caller releases it
};

template <typename T>
Value value_of(const T& v) {
    Value out;
    out.bytes.resize(sizeof v);
    std::memcpy(out.bytes.data(), &v, sizeof v);
    return out;
}

Value string_value(std::string text) {
    Value out;
    out.text = std::move(text);
    out.is_string = true;
    return out;
}

Value fixed_text(const std::string& text) {
    Value out;
    out.bytes.assign(128, 0);
    std::memcpy(out.bytes.data(), text.data(), std::min<std::size_t>(text.size(), 127));
    return out;
}

void* g_run_loop = nullptr;

std::int32_t system_value(const Address& a, Value& out) {
    std::lock_guard lock(g_mutex);
    switch (a.selector) {
    case fourcc("dOut"):
        out = value_of<std::uint32_t>(find_locked(kDefaultOutputId) != nullptr ? kDefaultOutputId : 0);
        return kNoError;
    case fourcc("dIn "):
        out = value_of<std::uint32_t>(find_locked(kDefaultInputId) != nullptr ? kDefaultInputId : 0);
        return kNoError;
    case fourcc("dev#"):
        out = {};
        out.element = 4;
        for (const Device& device : g_devices) {
            const std::size_t at = out.bytes.size();
            out.bytes.resize(at + 4);
            std::memcpy(out.bytes.data() + at, &device.id, 4);
        }
        return kNoError;
    case fourcc("rnlp"): out = value_of(g_run_loop); return kNoError;
    default: return kUnknownProperty;
    }
}

std::string driver_name() {
#ifdef NIGHTCAP_HAVE_SDL3
    const char* driver = SDL_GetCurrentAudioDriver();
    return driver != nullptr ? driver : "SDL";
#else
    return "SDL";
#endif
}

std::uint32_t layout_tag(int channels) {
    switch (channels) {
    case 1: return 0x640001;                                          // Mono
    case 2: return 0x650002;                                          // Stereo
    case 4: return 0x6c0004;                                          // Quadraphonic
    case 6: return 0x790006;                                          // MPEG_5_1_A, SDL's 5.1 order
    case 8: return 0x800008;                                          // MPEG_7_1_C
    default: return 0x930000 | static_cast<std::uint32_t>(channels);  // DiscreteInOrder
    }
}

std::int32_t device_value(const Device& d, const Address& a, Value& out) {
    const std::uint32_t own = d.output ? kScopeOutput : kScopeInput;
    const bool here = a.scope == own;
    const bool here_or_global = here || a.scope == kScopeGlobal || a.scope == kWildcard;
    const std::uint32_t bpf = frame_bytes(d);
    if ((a.selector == fourcc("volm") || a.selector == fourcc("mute"))
            ? a.element != 0
            : (a.element != 0 && a.element != kElementWildcard)) {
        return kUnknownProperty;
    }
    switch (a.selector) {
    case fourcc("lnam"): out = string_value(d.name); return kNoError;
    case fourcc("uid "): out = string_value(d.uid); return kNoError;
    case fourcc("name"): out = fixed_text(d.name); return kNoError;
    case fourcc("makr"): out = fixed_text("Nightcap " + driver_name()); return kNoError;
    case fourcc("nsrt"): out = value_of(static_cast<double>(d.sample_rate)); return kNoError;
    case fourcc("livn"): out = value_of<std::uint32_t>(1); return kNoError;
    case fourcc("tran"): out = value_of<std::uint32_t>(0); return kNoError;
    case fourcc("ltnc"): out = value_of<std::uint32_t>(static_cast<std::uint32_t>(d.buffer_frames)); return kNoError;
    case fourcc("oink"): out = value_of<std::int32_t>(-1); return kNoError;
    case fourcc("stm#"): {
        out = {};
        out.element = 4;
        if (here_or_global) out = value_of<std::uint32_t>(d.id | 0x10000000), out.element = 4;
        return kNoError;
    }
    case fourcc("slay"): {
        if (!here) {
            out = value_of<std::uint64_t>(0);
            return kNoError;
        }
        ca::AudioBufferList list{1, {{static_cast<std::uint32_t>(d.channels), 0, nullptr}}};
        out = value_of(list);
        return kNoError;
    }
    case fourcc("sfmt"): {
        if (!here) return kUnknownProperty;
        const ca::Asbd format{
            static_cast<double>(d.sample_rate),
            ca::kFormatLinearPcm,
            ca::kFlagFloat | ca::kFlagPacked,
            bpf,
            1,
            bpf,
            static_cast<std::uint32_t>(d.channels),
            32,
            0};
        out = value_of(format);
        return kNoError;
    }
    case fourcc("srnd"): {
        if (!here) return kUnknownProperty;
        std::uint8_t layout[32] = {};
        const std::uint32_t tag = layout_tag(d.channels);
        std::memcpy(layout, &tag, 4);
        out = value_of(layout);
        return kNoError;
    }
    case fourcc("bsz#"): {
        if (!here_or_global) return kUnknownProperty;
        const double range[2] = {64.0 * bpf, 8192.0 * bpf};
        out = value_of(range);
        return kNoError;
    }
    case fourcc("bsiz"): {
        if (!here_or_global) return kUnknownProperty;
        out = value_of<std::uint32_t>(d.buffer_bytes != 0 ? d.buffer_bytes
                                                          : static_cast<std::uint32_t>(d.buffer_frames) * bpf);
        return kNoError;
    }
    case fourcc("volm"): out = value_of(d.volume); return here_or_global ? kNoError : kUnknownProperty;
    case fourcc("mute"):
        out = value_of<std::uint32_t>(d.muted ? 1 : 0);
        return here_or_global ? kNoError : kUnknownProperty;
    default: return kUnknownProperty;
    }
}

std::int32_t value_for(std::uint32_t object, const Address* a, Value& out) {
    if (a == nullptr) return kIllegalOperation;
    if (object == kSystemObject) return system_value(*a, out);
    Device copy;
    {
        std::lock_guard lock(g_mutex);
        const Device* device = find_locked(object);
        if (device == nullptr) return kBadDevice;
        copy = *device;
    }
    return device_value(copy, *a, out);
}

bool settable(std::uint32_t object, const Address& a) {
    if (object == kSystemObject) return a.selector == fourcc("rnlp");
    return a.selector == fourcc("bsiz") || a.selector == fourcc("volm") || a.selector == fourcc("mute");
}

unsigned char has_property(std::uint32_t object, const Address* a) {
    Value unused;
    return value_for(object, a, unused) == kNoError ? 1 : 0;
}

std::int32_t is_settable(std::uint32_t object, const Address* a, std::uint8_t* out) {
    Value unused;
    if (const std::int32_t status = value_for(object, a, unused); status != kNoError) return status;
    if (out != nullptr) *out = settable(object, *a) ? 1 : 0;
    return kNoError;
}

std::int32_t data_size(std::uint32_t object, const Address* a, std::uint32_t, const void*, std::uint32_t* size) {
    Value v;
    if (const std::int32_t status = value_for(object, a, v); status != kNoError) return status;
    if (size == nullptr) return kIllegalOperation;
    *size = v.is_string ? 8 : static_cast<std::uint32_t>(v.bytes.size());
    return kNoError;
}

std::int32_t get_data(std::uint32_t object, const Address* a, std::uint32_t, const void*, std::uint32_t* size,
                      void* data) {
    Value v;
    if (const std::int32_t status = value_for(object, a, v); status != kNoError) return status;
    if (size == nullptr || data == nullptr) return kIllegalOperation;
    if (v.is_string) {
        if (*size < 8) return kBadPropertySize;
        const Id text = fnd::new_string_utf8(v.text);
        std::memcpy(data, &text, 8);
        *size = 8;
        return kNoError;
    }
    if (v.element != 0) {
        const std::size_t count = std::min<std::size_t>(*size / v.element, v.bytes.size() / v.element);
        std::memcpy(data, v.bytes.data(), count * v.element);
        *size = static_cast<std::uint32_t>(count * v.element);
        return kNoError;
    }
    if (*size < v.bytes.size()) return kBadPropertySize;
    std::memcpy(data, v.bytes.data(), v.bytes.size());
    *size = static_cast<std::uint32_t>(v.bytes.size());
    return kNoError;
}

void apply_gain(std::uint32_t device);  // to running IOProcs; units read device_gain when they start

std::int32_t set_data(std::uint32_t object, const Address* a, std::uint32_t, const void*, std::uint32_t size,
                      const void* data) {
    Value current;
    if (const std::int32_t status = value_for(object, a, current); status != kNoError) return status;
    if (!settable(object, *a)) return kIllegalOperation;
    if (data == nullptr) return kIllegalOperation;
    if (object == kSystemObject) {
        if (size != 8) return kBadPropertySize;
        std::lock_guard lock(g_mutex);
        std::memcpy(&g_run_loop, data, 8);
        return kNoError;
    }
    if (size != 4) return kBadPropertySize;
    {
        std::lock_guard lock(g_mutex);
        Device* d = find_mutable_locked(object);
        if (d == nullptr) return kBadDevice;
        if (a->selector == fourcc("bsiz")) {
            std::uint32_t bytes = 0;
            std::memcpy(&bytes, data, 4);
            const std::uint32_t bpf = frame_bytes(*d);
            const std::uint32_t frames = std::clamp<std::uint32_t>(bytes / bpf, 64, 8192);
            d->buffer_bytes = frames * bpf;
        } else if (a->selector == fourcc("volm")) {
            float volume = 0;
            std::memcpy(&volume, data, 4);
            d->volume = volume != volume ? 0.0f : std::clamp(volume, 0.0f, 1.0f);
        } else {
            std::uint32_t muted = 0;
            std::memcpy(&muted, data, 4);
            d->muted = muted != 0;
        }
    }
    if (a->selector != fourcc("bsiz")) apply_gain(object);
    notify(object, {{a->selector, a->scope, a->element}});
    return kNoError;
}

}  // namespace

namespace {

// ---- IOProcs: each started one owns an SDL stream on its device.

using IoProcFn = std::int32_t (*)(std::uint32_t device, const ca::TimeStamp* now, const ca::AudioBufferList* input,
                                  const ca::TimeStamp* input_time, ca::AudioBufferList* output,
                                  const ca::TimeStamp* output_time, void* data);

struct ProcState {
    std::uint32_t device = 0;
    IoProcFn fn = nullptr;
    void* data = nullptr;
    std::atomic<bool> running{false};
    std::mutex call;  // held while the client's proc runs, so a stop from another thread waits it out
    ca::DeviceInfo info;
    std::uint32_t frames = 512;
    std::vector<float> buffer;
    double sample_time = 0;
    audio::CaptureClock capture_clock;
#ifdef NIGHTCAP_HAVE_SDL3
    std::unique_ptr<audio::PlaybackStream> sink;
    std::unique_ptr<audio::RecordingStream> capture;
#endif
};

std::mutex g_proc_mutex;
std::vector<std::shared_ptr<ProcState>> g_procs;
thread_local ProcState* t_current_proc = nullptr;

std::shared_ptr<ProcState> proc_for(const void* id) {
    std::lock_guard lock(g_proc_mutex);
    for (const auto& p : g_procs) {
        if (p.get() == id) return p;
    }
    return nullptr;
}

ca::TimeStamp stamp(double sample_time, std::uint64_t host) {
    ca::TimeStamp t{};
    t.sample_time = sample_time;
    t.host_time = host;
    t.rate_scalar = 1;
    t.flags = ca::kTimeStampSampleHostRate;
    return t;
}

std::uint64_t frames_to_ns(std::uint32_t frames, int rate) {
    return rate > 0 ? static_cast<std::uint64_t>(frames) * 1000000000u / static_cast<std::uint64_t>(rate) : 0;
}

std::int32_t run_proc(ProcState& p, const ca::AudioBufferList* input, ca::AudioBufferList* output,
                      std::uint32_t frames) {
    attach_thread();
    std::lock_guard lock(p.call);
    if (!p.running.load()) return kIllegalOperation;
    const std::uint64_t now = ca::host_now();
    const std::uint64_t latency = frames_to_ns(frames, p.info.sample_rate);
    const ca::TimeStamp now_stamp = stamp(p.sample_time, now);
    const bool capturing = input != nullptr && input->count > 0;
    const ca::TimeStamp input_stamp =
        stamp(p.sample_time,
              capturing ? p.capture_clock.stamp(now, frames, p.info.sample_rate) : now - std::min(now, latency));
    const ca::TimeStamp output_stamp = stamp(p.sample_time, now + latency);
    t_current_proc = &p;
    p.fn(p.device, &now_stamp, input, &input_stamp, output, &output_stamp, p.data);
    t_current_proc = nullptr;
    p.sample_time += frames;
    return kNoError;
}

#ifdef NIGHTCAP_HAVE_SDL3
bool pull_output(void* context, const void** data, std::size_t* size) {
    auto& p = *static_cast<ProcState*>(context);
    if (!p.running.load()) return false;
    std::fill(p.buffer.begin(), p.buffer.end(), 0.0f);
    const auto bytes = static_cast<std::uint32_t>(p.buffer.size() * sizeof(float));
    const ca::AudioBufferList input{0, {}};
    ca::AudioBufferList output{1, {{static_cast<std::uint32_t>(p.info.channels), bytes, p.buffer.data()}}};
    if (run_proc(p, &input, &output, p.frames) != kNoError) return false;
    *data = p.buffer.data();
    *size = bytes;
    return true;
}

void push_input(void* context, std::size_t size) {
    auto& p = *static_cast<ProcState*>(context);
    if (!p.running.load() || p.capture == nullptr) return;
    auto* samples = static_cast<float*>(p.capture->buffer());
    const float gain = ca::device_gain(p.device);
    if (gain != 1.0f) {
        for (std::size_t i = 0; i < size / sizeof(float); ++i) samples[i] *= gain;
    }
    const ca::AudioBufferList input{
        1, {{static_cast<std::uint32_t>(p.info.channels), static_cast<std::uint32_t>(size), samples}}};
    ca::AudioBufferList output{0, {}};
    run_proc(p, &input, &output,
             static_cast<std::uint32_t>(size / (sizeof(float) * static_cast<std::size_t>(p.info.channels))));
}
#endif

void apply_gain(std::uint32_t device) {
#ifdef NIGHTCAP_HAVE_SDL3
    const float gain = ca::device_gain(device);
    std::lock_guard lock(g_proc_mutex);
    for (const auto& p : g_procs) {
        if (p->device == device && p->sink != nullptr) (void)p->sink->set_gain(gain);
    }
#else
    (void)device;
#endif
}

std::int32_t create_proc(std::uint32_t device, IoProcFn fn, void* data, void** id) {
    if (fn == nullptr || id == nullptr) return kIllegalOperation;
    auto p = std::make_shared<ProcState>();
    if (!ca::device_info(device, p->info)) return kBadDevice;
    p->device = device;
    p->fn = fn;
    p->data = data;
    std::lock_guard lock(g_proc_mutex);
    g_procs.push_back(p);
    *id = p.get();
    return kNoError;
}

// Stopping from inside the proc itself must not wait on itself or join the audio thread, so the SDL stream shuts down on a thread of its own.
std::int32_t stop_proc(const std::shared_ptr<ProcState>& p) {
    if (!p->running.exchange(false)) return kNoError;
    if (t_current_proc != p.get()) std::lock_guard wait(p->call);
#ifdef NIGHTCAP_HAVE_SDL3
    std::unique_ptr<audio::PlaybackStream> sink;
    std::unique_ptr<audio::RecordingStream> capture;
    {
        std::lock_guard lock(g_proc_mutex);
        sink = std::move(p->sink);
        capture = std::move(p->capture);
    }
    std::thread([keep = p, sink = std::move(sink), capture = std::move(capture)]() mutable {
        if (sink != nullptr) sink->shutdown();
        if (capture != nullptr) capture->shutdown();
    }).detach();
#endif
    return kNoError;
}

std::int32_t device_start(std::uint32_t device, void* id) {
    if (id == nullptr) {
        ca::DeviceInfo unused;
        return ca::device_info(device, unused) ? kNoError : kBadDevice;
    }
    const auto p = proc_for(id);
    if (p == nullptr || p->device != device) return kIllegalOperation;
    if (p->running.load()) return kNoError;
#ifdef NIGHTCAP_HAVE_SDL3
    if (!ca::device_info(device, p->info)) return kBadDevice;
    Value size;
    const Address bsiz{fourcc("bsiz"), p->info.output ? kScopeOutput : kScopeInput, 0};
    std::uint32_t bytes = 0;
    if (value_for(device, &bsiz, size) == kNoError) std::memcpy(&bytes, size.bytes.data(), 4);
    p->frames = std::max<std::uint32_t>(1, bytes / (static_cast<std::uint32_t>(p->info.channels) * 4));
    p->buffer.assign(static_cast<std::size_t>(p->frames) * static_cast<std::size_t>(p->info.channels), 0.0f);
    const audio::PcmFormat spec{audio::SampleFormat::kF32, p->info.sample_rate, p->info.channels};
    Result<void> status;
    if (p->info.output) {
        audio::PlaybackOptions options;
        options.format = spec;
        options.device = p->info.sdl_id;
        options.pull = &pull_output;
        options.context = p.get();
        auto sink = audio::PlaybackStream::open(options);
        if (sink) {
            (void)(*sink)->set_gain(ca::device_gain(device));
            std::lock_guard lock(g_proc_mutex);
            p->sink = std::move(*sink);
        } else {
            status = std::unexpected(sink.error());
        }
    } else {
        audio::RecordingOptions options;
        options.format = spec;
        options.device = p->info.sdl_id;
        options.frame_ms = ca::capture_ms(
            p->info.sample_rate, static_cast<std::uint32_t>(frames_to_ns(p->frames, p->info.sample_rate) / 1000000u));
        options.on_frame = &push_input;
        options.context = p.get();
        auto capture = audio::RecordingStream::open(options);
        if (capture) {
            std::lock_guard lock(g_proc_mutex);
            p->capture = std::move(*capture);
        } else {
            status = std::unexpected(capture.error());
        }
    }
    if (!status) {
        std::fprintf(stderr, "[nightcap] CoreAudio: device %u did not start: %s\n", device,
                     status.error().message.c_str());
        return kUnspecified;
    }
    p->sample_time = 0;
    p->capture_clock.reset();
    p->running.store(true);
    status = p->info.output ? p->sink->play() : p->capture->start();
    if (!status) {
        stop_proc(p);
        std::fprintf(stderr, "[nightcap] CoreAudio: device %u did not start: %s\n", device,
                     status.error().message.c_str());
        return kUnspecified;
    }
    return kNoError;
#else
    return kUnspecified;
#endif
}

std::int32_t device_stop(std::uint32_t device, void* id) {
    if (id == nullptr) return kNoError;
    const auto p = proc_for(id);
    if (p == nullptr || p->device != device) return kIllegalOperation;
    return stop_proc(p);
}

std::int32_t destroy_proc(std::uint32_t device, void* id) {
    const auto p = proc_for(id);
    if (p == nullptr || p->device != device) return kIllegalOperation;
    stop_proc(p);
    std::lock_guard lock(g_proc_mutex);
    g_procs.erase(std::remove(g_procs.begin(), g_procs.end(), p), g_procs.end());
    return kNoError;
}

std::uint64_t current_host_time() { return ca::host_now(); }
std::uint64_t host_time_to_nanos(std::uint64_t host) { return host; }
std::int32_t hardware_unload() { return kNoError; }

}  // namespace

bool microphone_enabled() { return g_input_enabled; }

void start_audio(const AudioDevices& chosen) {
    g_input_enabled = chosen.input != "disabled";
#ifdef NIGHTCAP_HAVE_SDL3
    if (const auto status = audio::start(); !status) {
        std::fprintf(stderr, "[nightcap] CoreAudio: no audio: %s\n", status.error().message.c_str());
        return;
    }
    std::vector<audio::DeviceEntry> playback;
    auto configured = audio::configure_device(audio::Direction::kPlayback, chosen.output, &playback);
    for (const auto& device : playback) std::fprintf(stderr, "[nightcap] audio output: %s\n", device.name.c_str());
    if (!configured) {
        std::fprintf(stderr, "[nightcap] audio output %s: %s\n", chosen.output.c_str(),
                     configured.error().message.c_str());
    } else if (chosen.output != "default") {
        std::fprintf(stderr, "[nightcap] audio output: playing to %s\n", configured->c_str());
    }
    if (g_input_enabled) {
        std::vector<audio::DeviceEntry> recording;
        configured = audio::configure_device(audio::Direction::kRecording, chosen.input, &recording);
        for (const auto& device : recording) {
            std::fprintf(stderr, "[nightcap] audio input: %s (id:%u)\n", device.name.c_str(), device.id);
        }
        if (!configured) {
            std::fprintf(stderr, "[nightcap] audio input %s: %s\n", chosen.input.c_str(),
                         configured.error().message.c_str());
        } else if (chosen.input != "default") {
            std::fprintf(stderr, "[nightcap] audio input: recording from %s\n", configured->c_str());
        }
    } else {
        std::fputs("[nightcap] audio input: disabled\n", stderr);
    }
    std::lock_guard lock(g_mutex);
    g_devices = scan_locked();
    g_started = true;
    std::fprintf(stderr, "[nightcap] CoreAudio: %zu devices on %s\n", g_devices.size(), driver_name().c_str());
#endif
}

void audio_devices_changed() {
#ifdef NIGHTCAP_HAVE_SDL3
    std::vector<std::uint32_t> removed;
    {
        std::lock_guard lock(g_mutex);
        if (!g_started) return;
        std::vector<Device> fresh = scan_locked();
        for (const Device& old : g_devices) {
            const bool kept = std::any_of(fresh.begin(), fresh.end(), [&](const Device& d) { return d.id == old.id; });
            if (!kept) removed.push_back(old.id);
        }
        g_devices = std::move(fresh);
    }
    for (const std::uint32_t id : removed) notify(id, {{fourcc("livn"), kScopeGlobal, 0}});
    notify(kSystemObject, {{fourcc("dev#"), kScopeGlobal, 0}});
#endif
}

loader::HostLibrary make_coreaudio() {
    ensure_foundation_defined();
    loader::HostLibrary library{std::string(kCoreAudioInstallName)};
    define(library, "_AudioObjectGetPropertyData", &get_data);
    define(library, "_AudioObjectGetPropertyDataSize", &data_size);
    define(library, "_AudioObjectSetPropertyData", &set_data);
    define(library, "_AudioObjectHasProperty", &has_property);
    define(library, "_AudioObjectIsPropertySettable", &is_settable);
    define(library, "_AudioObjectAddPropertyListener", &add_listener);
    define(library, "_AudioObjectRemovePropertyListener", &remove_listener);
    define(library, "_AudioDeviceCreateIOProcID", &create_proc);
    define(library, "_AudioDeviceDestroyIOProcID", &destroy_proc);
    define(library, "_AudioDeviceStart", &device_start);
    define(library, "_AudioDeviceStop", &device_stop);
    define(library, "_AudioGetCurrentHostTime", &current_host_time);
    define(library, "_AudioConvertHostTimeToNanos", &host_time_to_nanos);
    define(library, "_AudioHardwareUnload", &hardware_unload);
    return library;
}

}  // namespace nightcap::darwin
