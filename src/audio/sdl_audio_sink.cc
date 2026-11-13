#include "nightcap/audio/sdl_audio_sink.h"

#include "nightcap/audio/sdl_audio_capture.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <limits>
#include <mutex>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if !SDL_VERSION_ATLEAST(3, 4, 0)
#error "Nightcap borrowed audio buffers require SDL 3.4 or newer"
#endif

namespace nightcap::audio {
namespace {

class SdlAudioSink;

struct SdlAudioSubsystemState {
  std::mutex mutex;
  std::vector<SdlAudioSink*> live_sinks;
  std::uint32_t configured_playback_device_id = 0;
  std::string configured_playback_device_name = "default";
  bool initialized = false;
};

SdlAudioSubsystemState& AudioSubsystemState() {
  static SdlAudioSubsystemState state;
  return state;
}

Status SdlError(const char* operation) {
  std::string message(operation);
  message.append(": ");
  const char* detail = SDL_GetError();
  message.append(detail != nullptr && detail[0] != '\0' ? detail
                                                        : "unknown SDL error");
  return Status::Error(StatusCode::kPlatformError, std::move(message));
}

Status InvalidArgument(std::string message) {
  return Status::Error(StatusCode::kInvalidArgument, std::move(message));
}

Status FailedPrecondition(std::string message) {
  return Status::Error(StatusCode::kFailedPrecondition, std::move(message));
}

Status ResolveSdlAudioSinkDevice(std::uint32_t requested_device_id,
                                 std::uint32_t* resolved_device_id) {
  if (resolved_device_id == nullptr) {
    return InvalidArgument("resolved SDL playback device pointer is null");
  }
  SdlAudioSubsystemState& state = AudioSubsystemState();
  std::lock_guard<std::mutex> lock(state.mutex);
  if (!state.initialized) {
    return FailedPrecondition(
        "SDL audio subsystem must be initialized by the process owner");
  }
  *resolved_device_id = requested_device_id == 0
                            ? state.configured_playback_device_id
                            : requested_device_id;
  return Status::Ok();
}

Status RegisterSdlAudioSink(SdlAudioSink* sink) {
  if (sink == nullptr) {
    return InvalidArgument("SDL audio sink registration is null");
  }
  SdlAudioSubsystemState& state = AudioSubsystemState();
  std::lock_guard<std::mutex> lock(state.mutex);
  if (!state.initialized) {
    return FailedPrecondition(
        "SDL audio subsystem stopped while opening a sink");
  }
  if (std::find(state.live_sinks.begin(), state.live_sinks.end(), sink) !=
      state.live_sinks.end()) {
    return FailedPrecondition("SDL audio sink is already registered");
  }
  state.live_sinks.push_back(sink);
  return Status::Ok();
}

void ReleaseSdlAudioSink(SdlAudioSink* sink) {
  SdlAudioSubsystemState& state = AudioSubsystemState();
  std::lock_guard<std::mutex> lock(state.mutex);
  const auto found =
      std::find(state.live_sinks.begin(), state.live_sinks.end(), sink);
  if (found != state.live_sinks.end()) {
    state.live_sinks.erase(found);
  }
}

SDL_AudioFormat ToSdlFormat(PcmSampleFormat format) {
  switch (format) {
    case PcmSampleFormat::kUnsigned8:
      return SDL_AUDIO_U8;
    case PcmSampleFormat::kSigned16LittleEndian:
      return SDL_AUDIO_S16LE;
    case PcmSampleFormat::kSigned32LittleEndian:
      return SDL_AUDIO_S32LE;
    case PcmSampleFormat::kFloat32LittleEndian:
      return SDL_AUDIO_F32LE;
  }
  return SDL_AUDIO_UNKNOWN;
}

struct SdlReleaseContext {
  AudioBufferReleaseCallback callback = nullptr;
  void* callback_context = nullptr;
};

void SDLCALL OnSdlBufferReleased(void* userdata, const void* data, int size) {
  auto* release = static_cast<SdlReleaseContext*>(userdata);
  if (release == nullptr) {
    return;
  }
  if (release->callback != nullptr) {
    release->callback(release->callback_context, data,
                      size > 0 ? static_cast<std::size_t>(size) : 0);
  }
  delete release;
}

class SdlAudioSink final : public AudioSink {
 public:
  SdlAudioSink(PcmSpec spec, SDL_AudioStream* stream,
               SDL_AudioDeviceID logical_device_id,
               bool (*data_needed_callback)(void*, const void**,
                                            std::size_t*),
               void* data_needed_context)
      : source_spec_(spec),
        stream_(stream),
        logical_device_id_(logical_device_id),
        data_needed_callback_(data_needed_callback),
        data_needed_context_(data_needed_context) {}

  ~SdlAudioSink() override { Shutdown(); }

  const PcmSpec& source_spec() const override { return source_spec_; }

  Status Enqueue(const PcmBuffer& buffer) override {
    const std::size_t frame_size = BytesPerFrame(source_spec_);
    if (buffer.data == nullptr || buffer.size_bytes == 0) {
      return Status::Error(StatusCode::kInvalidArgument,
                           "PCM buffer must contain data");
    }
    if (frame_size == 0 || buffer.size_bytes % frame_size != 0) {
      return Status::Error(StatusCode::kInvalidArgument,
                           "PCM buffer size must contain complete frames");
    }
    if (buffer.size_bytes >
        static_cast<std::size_t>(std::numeric_limits<int>::max())) {
      return Status::Error(StatusCode::kInvalidArgument,
                           "PCM buffer exceeds SDL's per-call byte limit");
    }

    SDL_AudioStream* stream = BeginCall();
    if (stream == nullptr) {
      return Status::Error(StatusCode::kFailedPrecondition,
                           "audio sink is shut down");
    }

    bool queued = false;
    if (buffer.release_callback == nullptr) {
      queued = SDL_PutAudioStreamData(stream, buffer.data,
                                      static_cast<int>(buffer.size_bytes));
    } else {
      auto* release = new (std::nothrow)
          SdlReleaseContext{buffer.release_callback, buffer.release_context};
      if (release == nullptr) {
        EndCall();
        return Status::Error(StatusCode::kUnavailable,
                             "unable to allocate SDL buffer release context");
      }
      queued = SDL_PutAudioStreamDataNoCopy(stream, buffer.data,
                                            static_cast<int>(buffer.size_bytes),
                                            OnSdlBufferReleased, release);
      if (!queued) {
        delete release;
      }
    }
    const Status status = queued
                              ? Status::Ok()
                              : SdlError(buffer.release_callback == nullptr
                                             ? "SDL_PutAudioStreamData"
                                             : "SDL_PutAudioStreamDataNoCopy");
    EndCall();
    return status;
  }

  Status Pause() override {
    return WithStream("SDL_PauseAudioStreamDevice",
                      [](SDL_AudioStream* stream) {
                        return SDL_PauseAudioStreamDevice(stream);
                      });
  }

  Status Resume() override {
    return WithStream("SDL_ResumeAudioStreamDevice",
                      [](SDL_AudioStream* stream) {
                        return SDL_ResumeAudioStreamDevice(stream);
                      });
  }

  Status SetGain(float linear_gain) override {
    if (!std::isfinite(linear_gain) || linear_gain < 0.0F) {
      return Status::Error(StatusCode::kInvalidArgument,
                           "audio gain must be finite and non-negative");
    }
    return WithStream("SDL_SetAudioStreamGain",
                      [linear_gain](SDL_AudioStream* stream) {
                        return SDL_SetAudioStreamGain(stream, linear_gain);
                      });
  }

  Status Flush() override {
    return WithStream("SDL_FlushAudioStream", [](SDL_AudioStream* stream) {
      return SDL_FlushAudioStream(stream);
    });
  }

  Status Clear() override {
    return WithStream("SDL_ClearAudioStream", [](SDL_AudioStream* stream) {
      return SDL_ClearAudioStream(stream);
    });
  }

  Status GetQueuedBytes(std::size_t* size_bytes) const override {
    if (size_bytes == nullptr) {
      return Status::Error(StatusCode::kInvalidArgument,
                           "queued-byte output pointer is null");
    }
    *size_bytes = 0;
    SDL_AudioStream* stream = BeginCall();
    if (stream == nullptr) {
      return Status::Error(StatusCode::kFailedPrecondition,
                           "audio sink is shut down");
    }
    const int queued = SDL_GetAudioStreamQueued(stream);
    const Status status =
        queued >= 0 ? Status::Ok() : SdlError("SDL_GetAudioStreamQueued");
    if (queued >= 0) {
      *size_bytes = static_cast<std::size_t>(queued);
    }
    EndCall();
    return status;
  }

  void Shutdown() override {
    SDL_AudioStream* stream = nullptr;
    SDL_AudioDeviceID logical_device_id = 0;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      if (shutting_down_) {
        shutdown_cv_.wait(lock, [this] { return shutdown_complete_; });
        return;
      }
      shutting_down_ = true;
      shutdown_cv_.notify_all();
      shutdown_cv_.wait(lock, [this] { return active_calls_ == 0; });
      stream = std::exchange(stream_, nullptr);
      logical_device_id = std::exchange(logical_device_id_, 0);
    }

    if (stream != nullptr) {
      SDL_PauseAudioStreamDevice(stream);
      // SDL releases borrowed buffers (and runs their release callbacks)
      // before the stream is destroyed.
      SDL_DestroyAudioStream(stream);
      if (logical_device_id != 0) {
        SDL_CloseAudioDevice(logical_device_id);
      }
      ReleaseSdlAudioSink(this);
    }

    {
      std::lock_guard<std::mutex> lock(mutex_);
      shutdown_complete_ = true;
    }
    shutdown_cv_.notify_all();
  }

  static void SDLCALL OnDataNeeded(void* userdata, SDL_AudioStream* stream,
                                   int additional_amount, int) {
    auto* sink = static_cast<SdlAudioSink*>(userdata);
    if (sink == nullptr || sink->data_needed_callback_ == nullptr ||
        additional_amount <= 0) {
      return;
    }
    constexpr std::size_t kMaximumBuffersPerCallback = 32;
    std::size_t supplied = 0;
    for (std::size_t index = 0;
         supplied < static_cast<std::size_t>(additional_amount) &&
         index < kMaximumBuffersPerCallback;
         ++index) {
      const void* data = nullptr;
      std::size_t size_bytes = 0;
      if (!sink->data_needed_callback_(sink->data_needed_context_, &data,
                                       &size_bytes) ||
          data == nullptr || size_bytes == 0 ||
          size_bytes >
              static_cast<std::size_t>(std::numeric_limits<int>::max()) ||
          !SDL_PutAudioStreamData(stream, data, static_cast<int>(size_bytes))) {
        break;
      }
      supplied += size_bytes;
    }
  }

 private:
  template <typename Operation>
  Status WithStream(const char* name, Operation operation) {
    SDL_AudioStream* stream = BeginCall();
    if (stream == nullptr) {
      return Status::Error(StatusCode::kFailedPrecondition,
                           "audio sink is shut down");
    }
    const bool succeeded = operation(stream);
    const Status status = succeeded ? Status::Ok() : SdlError(name);
    EndCall();
    return status;
  }

  SDL_AudioStream* BeginCall() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (shutting_down_ || stream_ == nullptr) {
      return nullptr;
    }
    ++active_calls_;
    return stream_;
  }

  void EndCall() const {
    bool notify = false;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      --active_calls_;
      if (__builtin_expect(shutting_down_, 0)) {
        notify = true;
      }
    }
    if (notify) {
      shutdown_cv_.notify_all();
    }
  }

  const PcmSpec source_spec_;
  mutable std::mutex mutex_;
  mutable std::condition_variable shutdown_cv_;
  mutable std::size_t active_calls_ = 0;
  SDL_AudioStream* stream_ = nullptr;
  SDL_AudioDeviceID logical_device_id_ = 0;
  bool (*data_needed_callback_)(void*, const void**, std::size_t*) = nullptr;
  void* data_needed_context_ = nullptr;
  bool shutting_down_ = false;
  bool shutdown_complete_ = false;
};

}  // namespace

Status InitializeSdlAudioSubsystem() {
  if (!SDL_IsMainThread()) {
    return Status::Error(StatusCode::kFailedPrecondition,
                         "SDL audio initialization requires the main thread");
  }
  SdlAudioSubsystemState& state = AudioSubsystemState();
  std::lock_guard<std::mutex> lock(state.mutex);
  if (state.initialized) {
    return Status::Ok();
  }
  if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
    return SdlError("SDL_InitSubSystem(SDL_INIT_AUDIO)");
  }
  state.initialized = true;
  return Status::Ok();
}

Status ListSdlPlaybackDevices(std::vector<SdlPlaybackDevice>* devices) {
  if (devices == nullptr) {
    return InvalidArgument("SDL playback device output pointer is null");
  }
  devices->clear();
  {
    SdlAudioSubsystemState& state = AudioSubsystemState();
    std::lock_guard<std::mutex> lock(state.mutex);
    if (!state.initialized) {
      return FailedPrecondition(
          "SDL audio subsystem must be initialized before device enumeration");
    }
  }

  int count = 0;
  SDL_AudioDeviceID* ids = SDL_GetAudioPlaybackDevices(&count);
  if (ids == nullptr) {
    return SdlError("SDL_GetAudioPlaybackDevices");
  }
  devices->reserve(count > 0 ? static_cast<std::size_t>(count) : 0U);
  for (int index = 0; index < count; ++index) {
    const char* name = SDL_GetAudioDeviceName(ids[index]);
    if (name == nullptr || name[0] == '\0') {
      SDL_free(ids);
      devices->clear();
      return SdlError("SDL_GetAudioDeviceName");
    }
    devices->push_back(
        {static_cast<std::uint32_t>(ids[index]), std::string(name)});
  }
  SDL_free(ids);
  return Status::Ok();
}

Status ResolveSdlPlaybackDevice(
    std::string_view requested,
    const std::vector<SdlPlaybackDevice>& available_devices,
    std::uint32_t* playback_device_id, std::string* resolved_name) {
  if (playback_device_id == nullptr || resolved_name == nullptr) {
    return InvalidArgument("SDL playback selection output pointer is null");
  }
  *playback_device_id = 0;
  resolved_name->clear();
  if (requested.empty() || requested.size() > 512U) {
    return InvalidArgument(
        "audio output device must be `default` or a bounded device name");
  }
  for (const char c : requested) {
    const auto character = static_cast<unsigned char>(c);
    if (character < 0x20U || character == 0x7fU) {
      return InvalidArgument(
          "audio output device name must not contain control bytes");
    }
  }
  if (requested == "default") {
    *resolved_name = "default";
    return Status::Ok();
  }

  const SdlPlaybackDevice* match = nullptr;
  for (const SdlPlaybackDevice& device : available_devices) {
    if (device.name != requested) {
      continue;
    }
    if (match != nullptr) {
      return InvalidArgument(
          "audio output device name is ambiguous; use `default`");
    }
    match = &device;
  }
  if (match == nullptr) {
    return Status::Error(StatusCode::kUnavailable,
                         "configured audio output device is unavailable: " +
                             std::string(requested));
  }
  *playback_device_id = match->id;
  *resolved_name = match->name;
  return Status::Ok();
}

Status ConfigureSdlPlaybackDevice(
    std::string_view requested,
    std::vector<SdlPlaybackDevice>* available_devices,
    std::string* resolved_name) {
  if (available_devices == nullptr || resolved_name == nullptr) {
    return InvalidArgument("SDL playback configuration output pointer is null");
  }
  const std::string requested_copy(requested);
  Status status = ListSdlPlaybackDevices(available_devices);
  if (!status.ok() && requested_copy != "default") {
    return status;
  }
  if (!status.ok()) {
    available_devices->clear();
  }
  std::uint32_t playback_device_id = 0;
  status = ResolveSdlPlaybackDevice(requested_copy, *available_devices,
                                    &playback_device_id, resolved_name);
  if (!status.ok()) {
    return status;
  }

  SdlAudioSubsystemState& state = AudioSubsystemState();
  std::lock_guard<std::mutex> lock(state.mutex);
  if (!state.initialized) {
    return FailedPrecondition(
        "SDL audio subsystem stopped during playback configuration");
  }
  if (!state.live_sinks.empty()) {
    return FailedPrecondition(
        "SDL playback device must be configured before opening a sink");
  }
  state.configured_playback_device_id = playback_device_id;
  state.configured_playback_device_name = *resolved_name;
  return Status::Ok();
}


Status CreateSdlAudioSink(const SdlAudioSinkOptions& options,
                          std::unique_ptr<AudioSink>* sink) {
  if (sink == nullptr) {
    return Status::Error(StatusCode::kInvalidArgument,
                         "audio sink output pointer is null");
  }
  sink->reset();
  Status status = ValidatePcmSpec(options.source_spec);
  if (!status.ok()) {
    return status;
  }

  std::uint32_t playback_device_id = 0;
  status = ResolveSdlAudioSinkDevice(options.playback_device_id,
                                     &playback_device_id);
  if (!status.ok()) {
    return status;
  }

  SDL_AudioSpec source{};
  source.format = ToSdlFormat(options.source_spec.format);
  source.channels = options.source_spec.channels;
  source.freq = options.source_spec.sample_rate_hz;
  const SDL_AudioDeviceID device =
      playback_device_id == 0
          ? SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK
          : static_cast<SDL_AudioDeviceID>(playback_device_id);
  const SDL_AudioDeviceID logical_device = SDL_OpenAudioDevice(device, nullptr);
  if (logical_device == 0) {
    return SdlError("SDL_OpenAudioDevice");
  }
  if (options.start_paused && !SDL_PauseAudioDevice(logical_device)) {
    status = SdlError("SDL_PauseAudioDevice");
    SDL_CloseAudioDevice(logical_device);
    return status;
  }

  SDL_AudioStream* stream = SDL_CreateAudioStream(&source, nullptr);
  if (stream == nullptr) {
    status = SdlError("SDL_CreateAudioStream");
    SDL_CloseAudioDevice(logical_device);
    return status;
  }
  if (!SDL_BindAudioStream(logical_device, stream)) {
    status = SdlError("SDL_BindAudioStream");
    SDL_DestroyAudioStream(stream);
    SDL_CloseAudioDevice(logical_device);
    return status;
  }

  auto* implementation = new (std::nothrow) SdlAudioSink(
      options.source_spec, stream, logical_device,
      options.data_needed_callback, options.data_needed_context);
  if (implementation == nullptr) {
    SDL_DestroyAudioStream(stream);
    SDL_CloseAudioDevice(logical_device);
    return Status::Error(StatusCode::kUnavailable,
                         "unable to allocate SDL audio sink");
  }
  if (options.data_needed_callback != nullptr &&
      !SDL_SetAudioStreamGetCallback(stream, &SdlAudioSink::OnDataNeeded,
                                     implementation)) {
    status = SdlError("SDL_SetAudioStreamGetCallback");
    delete implementation;
    return status;
  }
  status = RegisterSdlAudioSink(implementation);
  if (!status.ok()) {
    delete implementation;
    return status;
  }
  sink->reset(implementation);
  return Status::Ok();
}

}  // namespace nightcap::audio
