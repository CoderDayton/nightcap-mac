// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/audio/device_setting.h"
#include "nightcap/audio/pcm_format.h"
#include "nightcap/audio/pull_request.h"
#include "nightcap/base/result.h"

struct SDL_AudioStream;

namespace nightcap::audio {

inline constexpr std::uint32_t kConfiguredDevice = 0;

Result<void> start();
Result<std::vector<DeviceEntry>> list_devices(Direction direction);
Result<std::string> configure_device(Direction direction, std::string_view setting, std::vector<DeviceEntry>* listed);

struct PlaybackOptions {
    PcmFormat format;
    std::uint32_t device = kConfiguredDevice;
    PullCallback pull = nullptr;
    void* context = nullptr;
};

class PlaybackStream {
public:
    static Result<std::unique_ptr<PlaybackStream>> open(const PlaybackOptions& options);
    ~PlaybackStream();
    PlaybackStream(const PlaybackStream&) = delete;
    PlaybackStream& operator=(const PlaybackStream&) = delete;

    Result<void> play();
    Result<void> set_gain(float gain);
    void shutdown();

private:
    explicit PlaybackStream(const PlaybackOptions& options);
    static void feed(void* self, SDL_AudioStream* stream, int additional, int total);

    PullCallback pull_;
    void* context_;
    std::mutex mutex_;
    std::mutex callback_mutex_;
    std::atomic<bool> closed_{false};
    std::atomic<float> gain_{1.0f};
    float applied_gain_ = 1.0f;
    SDL_AudioStream* stream_ = nullptr;
};

using RecordingCallback = void (*)(void* context, std::size_t size_bytes);

struct RecordingOptions {
    PcmFormat format;
    std::uint32_t device = kConfiguredDevice;
    std::uint32_t frame_ms = 10;
    RecordingCallback on_frame = nullptr;
    void* context = nullptr;
};

class RecordingStream {
public:
    static Result<std::unique_ptr<RecordingStream>> open(const RecordingOptions& options);
    ~RecordingStream();
    RecordingStream(const RecordingStream&) = delete;
    RecordingStream& operator=(const RecordingStream&) = delete;

    Result<void> start();
    Result<void> stop();
    void shutdown();

    void* buffer() const { return buffer_.get(); }
    std::size_t buffer_bytes() const { return buffer_bytes_; }

private:
    RecordingStream(const RecordingOptions& options, std::size_t buffer_bytes);
    static void drain(void* self, SDL_AudioStream* stream, int additional, int total);

    RecordingCallback on_frame_;
    void* context_;
    std::size_t buffer_bytes_;
    std::unique_ptr<std::byte[]> buffer_;
    std::mutex mutex_;
    std::mutex callback_mutex_;
    std::atomic<bool> closed_{false};
    SDL_AudioStream* stream_ = nullptr;
    bool holds_period_hint_ = false;
};

}
