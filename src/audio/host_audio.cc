// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/audio/host_audio.h"

#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace nightcap::audio {

namespace {

struct HostState {
    std::mutex mutex;
    bool started = false;
    SDL_AudioDeviceID target[2] = {SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, SDL_AUDIO_DEVICE_DEFAULT_RECORDING};
    int open_streams[2] = {0, 0};
    // Open streams that asked for a device period while the hint was ours.
    int period_holders = 0;
};

HostState& host() {
    static HostState* state = new HostState;
    return *state;
}

std::size_t slot(Direction direction) { return direction == Direction::kPlayback ? 0 : 1; }

SDL_AudioDeviceID default_device(Direction direction) {
    return direction == Direction::kPlayback ? SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK : SDL_AUDIO_DEVICE_DEFAULT_RECORDING;
}

std::unexpected<Error> sdl_fail(const std::string& function) {
    const char* reason = SDL_GetError();
    return fail(function + " failed: " + (reason != nullptr && *reason != '\0' ? reason : "unknown SDL error"));
}

std::unexpected<Error> not_started() { return fail("audio not started"); }
std::unexpected<Error> shut_down() { return fail("audio stream is shut down"); }

SDL_AudioSpec sdl_spec(const PcmFormat& format) {
    SDL_AudioSpec spec{};
    switch (format.sample) {
    case SampleFormat::kU8: spec.format = SDL_AUDIO_U8; break;
    case SampleFormat::kS16: spec.format = SDL_AUDIO_S16LE; break;
    case SampleFormat::kS32: spec.format = SDL_AUDIO_S32LE; break;
    case SampleFormat::kF32: spec.format = SDL_AUDIO_F32LE; break;
    }
    spec.channels = format.channels;
    spec.freq = format.rate;
    return spec;
}

Result<std::vector<DeviceEntry>> sdl_list(Direction direction) {
    const bool playback = direction == Direction::kPlayback;
    int count = 0;
    SDL_AudioDeviceID* ids = playback ? SDL_GetAudioPlaybackDevices(&count) : SDL_GetAudioRecordingDevices(&count);
    if (ids == nullptr) return sdl_fail(playback ? "SDL_GetAudioPlaybackDevices" : "SDL_GetAudioRecordingDevices");
    const std::unique_ptr<SDL_AudioDeviceID, decltype(&SDL_free)> owned(ids, &SDL_free);
    std::vector<DeviceEntry> devices;
    devices.reserve(static_cast<std::size_t>(count > 0 ? count : 0));
    for (int i = 0; i < count; ++i) {
        const SDL_AudioDeviceID id = ids[i];
        if (id == 0 || id == SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK || id == SDL_AUDIO_DEVICE_DEFAULT_RECORDING) continue;
        const char* name = SDL_GetAudioDeviceName(id);
        if (name == nullptr || *name == '\0') return sdl_fail("SDL_GetAudioDeviceName(" + std::to_string(id) + ")");
        devices.push_back({id, name});
    }
    return devices;
}

Result<SDL_AudioDeviceID> reserve_stream(Direction direction, std::uint32_t device) {
    HostState& state = host();
    std::lock_guard lock(state.mutex);
    if (!state.started) return not_started();
    ++state.open_streams[slot(direction)];
    return device == kConfiguredDevice ? state.target[slot(direction)] : device;
}

// device_frames > 0 asks SDL for that device period, unless the user set
// SDL_AUDIO_DEVICE_SAMPLE_FRAMES; *holds_hint then says the stream must call
// release_period_hint when it closes. SDL reads the hint again when it moves
// a stream to a new default device (a headset plugged in), so it stays set
// while such a stream is open. It is process-wide: a playback device opened
// or moved meanwhile gets the same short period. On PipeWire it sets the whole
// graph's cycle, since the graph runs at the shortest period any stream asks for.
SDL_AudioStream* open_sdl_stream(SDL_AudioDeviceID target, const SDL_AudioSpec& spec, SDL_AudioStreamCallback callback,
                                 void* userdata, std::size_t device_frames, bool* holds_hint) {
    HostState& state = host();
    std::lock_guard lock(state.mutex);
    const bool ours =
        device_frames > 0 && (state.period_holders > 0 || SDL_GetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES) == nullptr);
    if (ours && state.period_holders == 0) {
        SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, std::to_string(device_frames).c_str());
    }
    SDL_AudioStream* stream = SDL_OpenAudioDeviceStream(target, &spec, callback, userdata);
    if (ours && stream != nullptr) ++state.period_holders;
    if (ours && state.period_holders == 0) SDL_ResetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES);
    if (holds_hint != nullptr) *holds_hint = ours && stream != nullptr;
    return stream;
}

void release_period_hint() {
    HostState& state = host();
    std::lock_guard lock(state.mutex);
    if (state.period_holders > 0 && --state.period_holders == 0) SDL_ResetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES);
}

void release_stream(Direction direction) {
    HostState& state = host();
    std::lock_guard lock(state.mutex);
    --state.open_streams[slot(direction)];
}

}

Result<void> start() {
    if (!SDL_IsMainThread()) return fail("audio start must run on SDL's main thread");
    HostState& state = host();
    std::lock_guard lock(state.mutex);
    if (state.started) return {};
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) return sdl_fail("SDL_InitSubSystem(SDL_INIT_AUDIO)");
    state.started = true;
    return {};
}

Result<std::vector<DeviceEntry>> list_devices(Direction direction) {
    HostState& state = host();
    std::lock_guard lock(state.mutex);
    if (!state.started) return not_started();
    return sdl_list(direction);
}

Result<std::string> configure_device(Direction direction, std::string_view requested,
                                     std::vector<DeviceEntry>* listed) {
    const std::string setting(requested);
    if (listed != nullptr) listed->clear();
    HostState& state = host();
    std::lock_guard lock(state.mutex);
    if (!state.started) return not_started();
    const char* noun = direction == Direction::kPlayback ? "output" : "input";
    if (state.open_streams[slot(direction)] > 0) {
        return fail(std::string("cannot change the audio ") + noun + " device while an " + noun + " stream is open");
    }
    NIGHTCAP_TRY_VOID(validate_setting(setting));
    auto devices = sdl_list(direction);
    if (!devices) {
        if (setting != "default") return std::unexpected(devices.error());
        state.target[slot(direction)] = default_device(direction);
        return std::string("default");
    }
    if (listed != nullptr) *listed = *devices;
    NIGHTCAP_TRY(choice, match_setting(direction, setting, *devices));
    state.target[slot(direction)] = choice.is_default ? default_device(direction) : choice.id;
    return choice.is_default ? std::string("default") : choice.name;
}

PlaybackStream::PlaybackStream(const PlaybackOptions& options) : pull_(options.pull), context_(options.context) {}

PlaybackStream::~PlaybackStream() { shutdown(); }

Result<std::unique_ptr<PlaybackStream>> PlaybackStream::open(const PlaybackOptions& options) {
    NIGHTCAP_TRY_VOID(validate_format(options.format));
    if (options.pull == nullptr) return fail("invalid playback stream: no pull callback");
    NIGHTCAP_TRY(target, reserve_stream(Direction::kPlayback, options.device));
    std::unique_ptr<PlaybackStream> stream(new PlaybackStream(options));
    const SDL_AudioSpec spec = sdl_spec(options.format);
    stream->stream_ = open_sdl_stream(target, spec, &PlaybackStream::feed, stream.get(), 0, nullptr);
    if (stream->stream_ == nullptr) {
        auto error = sdl_fail("SDL_OpenAudioDeviceStream(playback " + std::to_string(target) + ")");
        release_stream(Direction::kPlayback);
        return error;
    }
    return stream;
}

Result<void> PlaybackStream::play() {
    std::lock_guard lock(mutex_);
    if (closed_.load()) return shut_down();
    if (!SDL_ResumeAudioStreamDevice(stream_)) return sdl_fail("SDL_ResumeAudioStreamDevice");
    return {};
}

Result<void> PlaybackStream::set_gain(float gain) {
    std::lock_guard lock(mutex_);
    if (closed_.load()) return shut_down();
    if (!std::isfinite(gain) || gain < 0.0f) return fail("invalid audio gain " + std::to_string(gain));
    gain_.store(gain);
    return {};
}

void PlaybackStream::shutdown() {
    std::lock_guard lock(mutex_);
    if (closed_.load()) return;
    {
        std::lock_guard in_flight(callback_mutex_);
        closed_.store(true);
    }
    if (stream_ == nullptr) return;
    SDL_PauseAudioStreamDevice(stream_);
    SDL_DestroyAudioStream(stream_);
    stream_ = nullptr;
    release_stream(Direction::kPlayback);
}

void PlaybackStream::feed(void* self, SDL_AudioStream* stream, int additional, int) {
    if (additional <= 0) return;
    auto& owner = *static_cast<PlaybackStream*>(self);
    std::lock_guard in_flight(owner.callback_mutex_);
    if (owner.closed_.load()) return;
    if (const float gain = owner.gain_.load(); gain != owner.applied_gain_ && SDL_SetAudioStreamGain(stream, gain)) {
        owner.applied_gain_ = gain;
    }
    pull_request(static_cast<std::size_t>(additional), owner.pull_, owner.context_,
                 [stream](const void* data, int size) { return SDL_PutAudioStreamData(stream, data, size); });
}

RecordingStream::RecordingStream(const RecordingOptions& options, std::size_t bytes)
    : on_frame_(options.on_frame),
      context_(options.context),
      format_(options.format),
      buffer_bytes_(bytes),
      slice_frames_(bytes / bytes_per_frame(options.format)),
      buffer_(new std::byte[bytes]()) {}

RecordingStream::~RecordingStream() {
    shutdown();
    if (mender_.joinable()) mender_.join();
}

Result<std::unique_ptr<RecordingStream>> RecordingStream::open(const RecordingOptions& options) {
    NIGHTCAP_TRY(bytes, recording_buffer_bytes(options.format, options.frame_ms));
    if (options.on_frame == nullptr) return fail("invalid recording stream: no data callback");
    NIGHTCAP_TRY(target, reserve_stream(Direction::kRecording, options.device));
    std::unique_ptr<RecordingStream> stream(new RecordingStream(options, bytes));
    const SDL_AudioSpec spec = sdl_spec(options.format);
    // A device period of one slice hands over a slice per wake-up instead of
    // SDL's default bursts of 20 to 40 ms. Half a slice was too short: SDL's ALSA
    // driver keeps two periods, so its 10 ms buffer overran under load and
    // voice chat sounded robotic; PipeWire held the whole graph to 5 ms cycles
    // with the client's callback inside them. The hint counts frames at the
    // device's rate, not the stream's.
    std::size_t slice_frames = bytes / bytes_per_frame(options.format);
    SDL_AudioSpec device{};
    if (SDL_GetAudioDeviceFormat(target, &device, nullptr) && device.freq > 0 && options.format.rate > 0) {
        slice_frames =
            slice_frames * static_cast<std::size_t>(device.freq) / static_cast<std::size_t>(options.format.rate);
    }
    stream->device_ = target;
    stream->period_frames_ = std::max<std::size_t>(slice_frames, 1);
    stream->stream_ = open_sdl_stream(target, spec, &RecordingStream::drain, stream.get(), stream->period_frames_,
                                      &stream->holds_period_hint_);
    if (stream->stream_ == nullptr) {
        auto error = sdl_fail("SDL_OpenAudioDeviceStream(recording " + std::to_string(target) + ")");
        release_stream(Direction::kRecording);
        return error;
    }
    stream->holds_device_ = true;
    // Each wake-up costs the audio thread a callback; log the period SDL chose.
    int period = 0;
    if (SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(stream->stream_), &device, &period) && period > 0 &&
        device.freq > 0) {
        std::fprintf(stderr, "[audio] microphone wakes every %d frames (%.1f ms) at %d Hz\n", period,
                     1000.0 * period / device.freq, device.freq);
    }
    return stream;
}

Result<void> RecordingStream::start() {
    std::lock_guard lock(mutex_);
    if (closed_.load()) return shut_down();
    {
        // Time spent stopped isn't lag.
        std::lock_guard in_flight(callback_mutex_);
        lag_.reset();
    }
    running_ = true;
    if (!SDL_ResumeAudioStreamDevice(stream_)) return sdl_fail("SDL_ResumeAudioStreamDevice");
    return {};
}

Result<void> RecordingStream::stop() {
    std::lock_guard lock(mutex_);
    if (closed_.load()) return {};
    running_ = false;
    if (!SDL_PauseAudioStreamDevice(stream_)) return sdl_fail("SDL_PauseAudioStreamDevice");
    if (!SDL_ClearAudioStream(stream_)) return sdl_fail("SDL_ClearAudioStream");
    return {};
}

Result<void> RecordingStream::restart() {
    std::lock_guard lock(mutex_);
    if (closed_.load()) return shut_down();
    if (stream_ != nullptr) SDL_DestroyAudioStream(stream_);
    stream_ = nullptr;
    if (holds_period_hint_) release_period_hint();
    holds_period_hint_ = false;
    {
        std::lock_guard in_flight(callback_mutex_);
        lag_.reset();
    }
    stream_ =
        open_sdl_stream(device_, sdl_spec(format_), &RecordingStream::drain, this, period_frames_, &holds_period_hint_);
    if (stream_ == nullptr) return sdl_fail("SDL_OpenAudioDeviceStream(recording " + std::to_string(device_) + ")");
    if (running_ && !SDL_ResumeAudioStreamDevice(stream_)) return sdl_fail("SDL_ResumeAudioStreamDevice");
    return {};
}

void RecordingStream::shutdown() {
    std::lock_guard lock(mutex_);
    if (closed_.load()) return;
    {
        std::lock_guard in_flight(callback_mutex_);
        closed_.store(true);
    }
    if (stream_ != nullptr) {
        SDL_PauseAudioStreamDevice(stream_);
        SDL_DestroyAudioStream(stream_);
        stream_ = nullptr;
    }
    if (holds_period_hint_) release_period_hint();
    holds_period_hint_ = false;
    if (holds_device_) release_stream(Direction::kRecording);
    holds_device_ = false;
}

// Runs on SDL's thread with the callback lock held. SDL 3.4's PulseAudio reader
// takes one fragment per wake-up signal and loses signals sent while it's busy,
// so the system's queue for the mic grows for good; only a reopen empties it.
void RecordingStream::fell_behind() {
    if (mending_.exchange(true)) return;
    if (mender_.joinable()) mender_.join();
    std::fprintf(stderr, "[audio] the microphone fell behind; reopening it\n");
    mender_ = std::thread([this] {
        // Without a stream nothing calls back, so keep trying until one opens.
        bool logged = false;
        while (!closed_.load()) {
            const auto reopened = restart();
            if (reopened || closed_.load()) break;
            if (!logged) {
                std::fprintf(stderr, "[audio] could not reopen the microphone, retrying: %s\n",
                             reopened.error().message.c_str());
                logged = true;
            }
            for (int i = 0; i < 10 && !closed_.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        mending_.store(false);
    });
}

void RecordingStream::drain(void* self, SDL_AudioStream* stream, int, int) {
    auto& owner = *static_cast<RecordingStream*>(self);
    std::lock_guard in_flight(owner.callback_mutex_);
    const int frame = static_cast<int>(owner.buffer_bytes_);
    std::uint64_t frames = 0;
    while (!owner.closed_.load() && SDL_GetAudioStreamAvailable(stream) >= frame) {
        if (SDL_GetAudioStreamData(stream, owner.buffer_.get(), frame) != frame) return;
        owner.on_frame_(owner.context_, owner.buffer_bytes_);
        frames += owner.slice_frames_;
    }
    if (frames > 0 && owner.lag_.behind(SDL_GetTicksNS(), frames, owner.format_.rate)) owner.fell_behind();
}

}
