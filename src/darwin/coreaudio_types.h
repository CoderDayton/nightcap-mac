// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>

namespace nightcap::darwin::ca {

constexpr std::uint32_t fourcc(const char (&code)[5]) {
  return static_cast<std::uint32_t>(code[0]) << 24 | static_cast<std::uint32_t>(code[1]) << 16 |
         static_cast<std::uint32_t>(code[2]) << 8 | static_cast<std::uint32_t>(code[3]);
}

constexpr std::uint32_t kFormatLinearPcm = fourcc("lpcm");
constexpr std::uint32_t kFormatAac = fourcc("aac ");
constexpr std::uint32_t kFlagFloat = 1, kFlagBigEndian = 2, kFlagSignedInteger = 4, kFlagPacked = 8, kFlagNonInterleaved = 32;

struct Asbd {
  double sample_rate;
  std::uint32_t format_id;
  std::uint32_t format_flags;
  std::uint32_t bytes_per_packet;
  std::uint32_t frames_per_packet;
  std::uint32_t bytes_per_frame;
  std::uint32_t channels;
  std::uint32_t bits_per_channel;
  std::uint32_t reserved;
};
static_assert(sizeof(Asbd) == 40);

struct AudioBuffer {
  std::uint32_t channels;
  std::uint32_t size;
  void* data;
};
static_assert(sizeof(AudioBuffer) == 16);

struct AudioBufferList {
  std::uint32_t count;
  AudioBuffer buffers[1];
};
static_assert(sizeof(AudioBufferList) == 24);

struct TimeStamp {
  double sample_time;
  std::uint64_t host_time;
  double rate_scalar;
  std::uint64_t word_clock_time;
  std::uint8_t smpte[24];
  std::uint32_t flags;
  std::uint32_t reserved;
};
static_assert(sizeof(TimeStamp) == 64);

constexpr std::uint32_t kTimeStampSampleHostRate = 7;

struct PacketDescription {
  std::int64_t start_offset;
  std::uint32_t variable_frames;
  std::uint32_t data_byte_size;
};
static_assert(sizeof(PacketDescription) == 16);

std::uint64_t host_now();

struct DeviceInfo {
  std::uint32_t id = 0;
  bool output = false;
  std::uint32_t sdl_id = 0;  // 0: SDL's default device for the direction
  int channels = 2;
  int sample_rate = 48000;
};
bool device_info(std::uint32_t id, DeviceInfo& out);
std::uint32_t default_device(bool output);

float device_gain(std::uint32_t id);

// SDL capture delivers whole frames per callback, so rate * ms must divide by 1000 (at 44.1 kHz, only multiples of 10 ms).
inline std::uint32_t capture_ms(int rate, std::uint32_t target) {
  const auto fits = [rate](std::uint32_t ms) { return static_cast<std::uint64_t>(rate) * ms % 1000 == 0; };
  for (std::uint32_t ms = std::max<std::uint32_t>(1, std::min<std::uint32_t>(target, 1000)); ms > 0; --ms) {
    if (fits(ms)) return ms;
  }
  for (std::uint32_t ms = target + 1; ms <= 1000; ++ms) {
    if (fits(ms)) return ms;
  }
  return 1000;
}

// The thread that runs client audio callbacks, so stops from inside one don't wait on themselves.
bool on_audio_callback_thread();
void set_audio_callback_thread(bool inside);

}  // namespace nightcap::darwin::ca
