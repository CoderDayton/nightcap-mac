// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/audio/host_audio.h"

#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_hints.h>
#include <gtest/gtest.h>
#include <stdlib.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace nightcap::audio {
namespace {

using namespace std::chrono_literals;

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

bool g_started_here = false;

bool start_here() {
    g_started_here = true;
    return static_cast<bool>(start());
}

template <typename Done>
bool wait_for(Done done, std::chrono::milliseconds limit = 3000ms) {
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (!done()) {
        if (std::chrono::steady_clock::now() > deadline) return false;
        std::this_thread::sleep_for(5ms);
    }
    return true;
}

struct Provider {
    std::atomic<int> calls{0};
    std::atomic<bool> stopped{false};
    std::atomic<bool> late{false};
    std::vector<float> samples = std::vector<float>(512 * 2, 0.25f);
};

bool provide(void* context, const void** data, std::size_t* size) {
    auto& p = *static_cast<Provider*>(context);
    if (p.stopped.load()) p.late.store(true);
    p.calls.fetch_add(1);
    *data = p.samples.data();
    *size = p.samples.size() * sizeof(float);
    return true;
}

struct Receiver {
    std::atomic<int> frames{0};
    std::atomic<bool> stopped{false};
    std::atomic<bool> late{false};
    std::atomic<bool> wrong_size{false};
    std::atomic<bool> moved{false};
    std::size_t expected = 0;
    RecordingStream* stream = nullptr;
    std::atomic<void*> first_buffer{nullptr};
};

void receive(void* context, std::size_t size) {
    auto& r = *static_cast<Receiver*>(context);
    if (r.stopped.load()) r.late.store(true);
    if (size != r.expected) r.wrong_size.store(true);
    void* expected = nullptr;
    void* now = r.stream->buffer();
    if (!r.first_buffer.compare_exchange_strong(expected, now) && expected != now) r.moved.store(true);
    r.frames.fetch_add(1);
}

PlaybackOptions playback_options(Provider& provider) {
    PlaybackOptions options;
    options.format = {SampleFormat::kF32, 48000, 2};
    options.pull = &provide;
    options.context = &provider;
    return options;
}

class AudioHost : public ::testing::Test {
protected:
    static void SetUpTestSuite() { ::setenv("SDL_AUDIO_DRIVER", "dummy", 1); }
};

TEST_F(AudioHost, EverythingFailsBeforeStart) {
    if (g_started_here) GTEST_SKIP() << "audio already started in this process";
    const auto listed = list_devices(Direction::kPlayback);
    ASSERT_FALSE(listed);
    EXPECT_TRUE(contains(listed.error().message, "not started")) << listed.error().message;

    std::vector<DeviceEntry> devices;
    const auto configured = configure_device(Direction::kRecording, "default", &devices);
    ASSERT_FALSE(configured);
    EXPECT_TRUE(contains(configured.error().message, "not started")) << configured.error().message;

    Provider provider;
    const auto playback = PlaybackStream::open(playback_options(provider));
    ASSERT_FALSE(playback);
    EXPECT_TRUE(contains(playback.error().message, "not started")) << playback.error().message;

    Receiver receiver;
    RecordingOptions options;
    options.on_frame = &receive;
    options.context = &receiver;
    const auto recording = RecordingStream::open(options);
    ASSERT_FALSE(recording);
    EXPECT_TRUE(contains(recording.error().message, "not started")) << recording.error().message;
}

TEST_F(AudioHost, StartsOnceOnTheMainThread) {
    ASSERT_TRUE(start_here());
    EXPECT_TRUE(start());
    Result<void> elsewhere;
    std::thread([&] { elsewhere = start(); }).join();
    ASSERT_FALSE(elsewhere);
    EXPECT_TRUE(contains(elsewhere.error().message, "main thread")) << elsewhere.error().message;
}

TEST_F(AudioHost, ListsDevicesWithoutTheVirtualDefault) {
    ASSERT_TRUE(start_here());
    for (const Direction direction : {Direction::kPlayback, Direction::kRecording}) {
        const auto listed = list_devices(direction);
        ASSERT_TRUE(listed) << listed.error().message;
        ASSERT_FALSE(listed->empty());
        for (const DeviceEntry& device : *listed) {
            EXPECT_NE(device.id, 0u);
            EXPECT_NE(device.id, SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK);
            EXPECT_NE(device.id, SDL_AUDIO_DEVICE_DEFAULT_RECORDING);
            EXPECT_FALSE(device.name.empty());
        }
    }
}

TEST_F(AudioHost, ConfiguresByDefaultNameAndId) {
    ASSERT_TRUE(start_here());
    std::vector<DeviceEntry> playback;
    auto resolved = configure_device(Direction::kPlayback, "default", &playback);
    ASSERT_TRUE(resolved) << resolved.error().message;
    ASSERT_FALSE(playback.empty());

    resolved = configure_device(Direction::kPlayback, playback.front().name, &playback);
    ASSERT_TRUE(resolved) << resolved.error().message;
    EXPECT_EQ(*resolved, playback.front().name);

    std::vector<DeviceEntry> listed;
    resolved = configure_device(Direction::kPlayback, "No Such Speaker", &listed);
    ASSERT_FALSE(resolved);
    EXPECT_TRUE(contains(resolved.error().message, "\"No Such Speaker\"")) << resolved.error().message;
    EXPECT_EQ(listed.size(), playback.size());

    resolved = configure_device(Direction::kPlayback, "", &listed);
    EXPECT_FALSE(resolved);

    std::vector<DeviceEntry> recording;
    resolved = configure_device(Direction::kRecording, "default", &recording);
    ASSERT_TRUE(resolved) << resolved.error().message;
    ASSERT_FALSE(recording.empty());
    resolved = configure_device(Direction::kRecording, "id:" + std::to_string(recording.front().id), &recording);
    ASSERT_TRUE(resolved) << resolved.error().message;
    EXPECT_EQ(*resolved, recording.front().name);

    EXPECT_TRUE(configure_device(Direction::kPlayback, "default", &listed));
    EXPECT_TRUE(configure_device(Direction::kRecording, "default", &listed));
}

TEST_F(AudioHost, ConfiguringWhileAStreamIsOpenFails) {
    ASSERT_TRUE(start_here());
    Provider provider;
    auto stream = PlaybackStream::open(playback_options(provider));
    ASSERT_TRUE(stream) << stream.error().message;
    std::vector<DeviceEntry> listed;
    const auto blocked = configure_device(Direction::kPlayback, "default", &listed);
    ASSERT_FALSE(blocked);
    EXPECT_TRUE(contains(blocked.error().message, "open")) << blocked.error().message;
    EXPECT_TRUE(configure_device(Direction::kRecording, "default", &listed));
    (*stream)->shutdown();
    EXPECT_TRUE(configure_device(Direction::kPlayback, "default", &listed));
}

TEST_F(AudioHost, RejectsBadStreamOptions) {
    ASSERT_TRUE(start_here());
    Provider provider;
    auto options = playback_options(provider);
    options.pull = nullptr;
    EXPECT_FALSE(PlaybackStream::open(options));
    options = playback_options(provider);
    options.format.channels = 9;
    EXPECT_FALSE(PlaybackStream::open(options));

    Receiver receiver;
    RecordingOptions recording;
    recording.on_frame = &receive;
    recording.context = &receiver;
    recording.format = {SampleFormat::kF32, 44100, 2};
    recording.frame_ms = 1;
    EXPECT_FALSE(RecordingStream::open(recording));
    recording.frame_ms = 10;
    recording.on_frame = nullptr;
    EXPECT_FALSE(RecordingStream::open(recording));
}

TEST_F(AudioHost, PlaybackPullsOnlyAfterPlayAndNotAfterShutdown) {
    ASSERT_TRUE(start_here());
    Provider provider;
    auto opened = PlaybackStream::open(playback_options(provider));
    ASSERT_TRUE(opened) << opened.error().message;
    PlaybackStream& stream = **opened;

    std::this_thread::sleep_for(100ms);
    EXPECT_EQ(provider.calls.load(), 0);

    EXPECT_TRUE(stream.set_gain(0.0f));
    EXPECT_TRUE(stream.set_gain(1.0f));
    EXPECT_FALSE(stream.set_gain(-0.5f));
    EXPECT_FALSE(stream.set_gain(std::nanf("")));
    EXPECT_FALSE(stream.set_gain(INFINITY));

    ASSERT_TRUE(stream.play());
    EXPECT_TRUE(stream.play());
    ASSERT_TRUE(wait_for([&] { return provider.calls.load() >= 3; }));

    std::vector<std::thread> stoppers;
    for (int i = 0; i < 4; ++i) stoppers.emplace_back([&] { stream.shutdown(); });
    stream.shutdown();
    provider.stopped.store(true);
    for (auto& t : stoppers) t.join();
    const int calls = provider.calls.load();
    std::this_thread::sleep_for(100ms);
    EXPECT_EQ(provider.calls.load(), calls);
    EXPECT_FALSE(provider.late.load());

    const auto after = stream.play();
    ASSERT_FALSE(after);
    EXPECT_TRUE(contains(after.error().message, "shut down")) << after.error().message;
    EXPECT_FALSE(stream.set_gain(1.0f));
    stream.shutdown();
}

TEST_F(AudioHost, PlaybackToAListedDevice) {
    ASSERT_TRUE(start_here());
    const auto listed = list_devices(Direction::kPlayback);
    ASSERT_TRUE(listed) << listed.error().message;
    ASSERT_FALSE(listed->empty());
    Provider provider;
    auto options = playback_options(provider);
    options.device = listed->front().id;
    options.format = {SampleFormat::kS16, 22050, 1};
    auto opened = PlaybackStream::open(options);
    ASSERT_TRUE(opened) << opened.error().message;
    ASSERT_TRUE((*opened)->play());
    ASSERT_TRUE(wait_for([&] { return provider.calls.load() >= 1; }));
}

TEST_F(AudioHost, DestroyingAPlaybackStreamShutsItDown) {
    ASSERT_TRUE(start_here());
    Provider provider;
    auto opened = PlaybackStream::open(playback_options(provider));
    ASSERT_TRUE(opened) << opened.error().message;
    ASSERT_TRUE((*opened)->play());
    ASSERT_TRUE(wait_for([&] { return provider.calls.load() >= 1; }));
    opened->reset();
    provider.stopped.store(true);
    std::this_thread::sleep_for(50ms);
    EXPECT_FALSE(provider.late.load());
    std::vector<DeviceEntry> listed;
    EXPECT_TRUE(configure_device(Direction::kPlayback, "default", &listed));
}

TEST_F(AudioHost, RecordingDeliversWholeFramesFromAFixedBuffer) {
    ASSERT_TRUE(start_here());
    Receiver receiver;
    RecordingOptions options;
    options.format = {SampleFormat::kF32, 48000, 2};
    options.frame_ms = 10;
    options.on_frame = &receive;
    options.context = &receiver;
    receiver.expected = 480 * 8;
    auto opened = RecordingStream::open(options);
    ASSERT_TRUE(opened) << opened.error().message;
    RecordingStream& stream = **opened;
    receiver.stream = &stream;
    EXPECT_EQ(stream.buffer_bytes(), receiver.expected);
    ASSERT_NE(stream.buffer(), nullptr);

    std::vector<DeviceEntry> listed;
    EXPECT_FALSE(configure_device(Direction::kRecording, "default", &listed));

    ASSERT_TRUE(stream.start());
    EXPECT_TRUE(stream.start());
    if (!wait_for([&] { return receiver.frames.load() >= 5; })) {
        GTEST_SKIP() << "the dummy driver delivered no recorded audio";
    }
    EXPECT_FALSE(receiver.wrong_size.load());
    EXPECT_FALSE(receiver.moved.load());
    EXPECT_EQ(receiver.first_buffer.load(), stream.buffer());

    EXPECT_TRUE(stream.stop());
    stream.shutdown();
    receiver.stopped.store(true);
    stream.shutdown();
    const int frames = receiver.frames.load();
    std::this_thread::sleep_for(100ms);
    EXPECT_EQ(receiver.frames.load(), frames);
    EXPECT_FALSE(receiver.late.load());
    EXPECT_TRUE(stream.stop());
    const auto after = stream.start();
    ASSERT_FALSE(after);
    EXPECT_TRUE(contains(after.error().message, "shut down")) << after.error().message;
    EXPECT_TRUE(configure_device(Direction::kRecording, "default", &listed));
}

struct Timing {
    std::mutex mutex;
    std::vector<std::chrono::steady_clock::time_point> times;
};

void time_frame(void* context, std::size_t) {
    auto& timing = *static_cast<Timing*>(context);
    std::lock_guard lock(timing.mutex);
    timing.times.push_back(std::chrono::steady_clock::now());
}

TEST_F(AudioHost, TheMicPeriodHoldsWhileAMicStreamIsOpen) {
    ASSERT_TRUE(start_here());
    Timing timing;
    RecordingOptions options;
    options.format = {SampleFormat::kF32, 48000, 1};
    options.frame_ms = 10;
    options.on_frame = &time_frame;
    options.context = &timing;
    // The period is sized from the device's rate before it opens.
    SDL_AudioSpec device{};
    ASSERT_TRUE(SDL_GetAudioDeviceFormat(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &device, nullptr));
    auto first = RecordingStream::open(options);
    ASSERT_TRUE(first) << first.error().message;
    auto second = RecordingStream::open(options);
    ASSERT_TRUE(second) << second.error().message;
    // SDL reads it again when it moves the stream to a new default device.
    ASSERT_NE(SDL_GetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES), nullptr);
    // One whole slice per wake-up: half a slice left ALSA a 10 ms buffer, and robotic voice.
    EXPECT_EQ(std::stoi(SDL_GetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES)), 480 * device.freq / 48000);
    (*first)->shutdown();
    EXPECT_NE(SDL_GetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES), nullptr);
    (*second)->shutdown();
    EXPECT_EQ(SDL_GetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES), nullptr);

    ASSERT_TRUE(SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "512"));
    auto users = RecordingStream::open(options);
    ASSERT_TRUE(users) << users.error().message;
    (*users)->shutdown();
    EXPECT_STREQ(SDL_GetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES), "512") << "the user's own value is kept";
    SDL_ResetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES);
}

TEST_F(AudioHost, RecordingDeliversOneSliceAtATime) {
    ASSERT_TRUE(start_here());
    Timing timing;
    RecordingOptions options;
    options.format = {SampleFormat::kF32, 48000, 1};
    options.frame_ms = 10;
    options.on_frame = &time_frame;
    options.context = &timing;
    auto opened = RecordingStream::open(options);
    ASSERT_TRUE(opened) << opened.error().message;
    ASSERT_TRUE((*opened)->start());
    constexpr std::size_t kSkip = 5;
    constexpr std::size_t kSamples = 60;
    const auto count = [&] {
        std::lock_guard lock(timing.mutex);
        return timing.times.size();
    };
    if (!wait_for([&] { return count() >= kSkip + kSamples + 1; })) {
        GTEST_SKIP() << "the dummy driver delivered no recorded audio";
    }
    (*opened)->shutdown();
    std::lock_guard lock(timing.mutex);
    // Bursts put about every other slice straight after the one before it. A
    // loaded machine can delay a wake-up so a few arrive close, but far fewer.
    std::size_t back_to_back = 0;
    for (std::size_t i = kSkip + 1; i <= kSkip + kSamples; ++i) {
        if (timing.times[i] - timing.times[i - 1] < 1ms) ++back_to_back;
    }
    EXPECT_LE(back_to_back, kSamples / 4) << "10 ms slices arrived in bursts";
}

TEST_F(AudioHost, RecordingStopPausesDelivery) {
    ASSERT_TRUE(start_here());
    Receiver receiver;
    RecordingOptions options;
    options.format = {SampleFormat::kS16, 16000, 1};
    options.frame_ms = 20;
    options.on_frame = &receive;
    options.context = &receiver;
    receiver.expected = 320 * 2;
    auto opened = RecordingStream::open(options);
    ASSERT_TRUE(opened) << opened.error().message;
    receiver.stream = opened->get();
    ASSERT_TRUE((*opened)->start());
    if (!wait_for([&] { return receiver.frames.load() >= 2; })) {
        GTEST_SKIP() << "the dummy driver delivered no recorded audio";
    }
    ASSERT_TRUE((*opened)->stop());
    std::this_thread::sleep_for(50ms);
    const int frames = receiver.frames.load();
    std::this_thread::sleep_for(100ms);
    EXPECT_EQ(receiver.frames.load(), frames);
    EXPECT_FALSE(receiver.wrong_size.load());
}

// A restart drops what the system had queued for the mic, the way muting and
// unmuting in game does, and recording carries on.
TEST_F(AudioHost, RecordingCarriesOnAfterARestart) {
    ASSERT_TRUE(start_here());
    Receiver receiver;
    RecordingOptions options;
    options.format = {SampleFormat::kF32, 48000, 1};
    options.frame_ms = 10;
    options.on_frame = &receive;
    options.context = &receiver;
    receiver.expected = 480 * 4;
    auto opened = RecordingStream::open(options);
    ASSERT_TRUE(opened) << opened.error().message;
    RecordingStream& stream = **opened;
    receiver.stream = &stream;
    ASSERT_TRUE(stream.start());
    if (!wait_for([&] { return receiver.frames.load() >= 3; })) {
        GTEST_SKIP() << "the dummy driver delivered no recorded audio";
    }

    const auto restarted = stream.restart();
    ASSERT_TRUE(restarted) << restarted.error().message;
    const int before = receiver.frames.load();
    EXPECT_TRUE(wait_for([&] { return receiver.frames.load() >= before + 3; })) << "the mic went quiet";
    EXPECT_FALSE(receiver.wrong_size.load());

    // A stopped mic stays stopped.
    ASSERT_TRUE(stream.stop());
    ASSERT_TRUE(stream.restart());
    std::this_thread::sleep_for(50ms);
    const int stopped = receiver.frames.load();
    std::this_thread::sleep_for(100ms);
    EXPECT_EQ(receiver.frames.load(), stopped);

    std::vector<DeviceEntry> listed;
    EXPECT_FALSE(configure_device(Direction::kRecording, "default", &listed)) << "the mic still holds the input";
    stream.shutdown();
    EXPECT_TRUE(configure_device(Direction::kRecording, "default", &listed)) << "the input was released once";
    EXPECT_FALSE(stream.restart());
}

}
}
