// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#include "identity.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cstddef>
#include <cerrno>
#include <sys/random.h>
#include <cstring>
#include <fstream>
#include <string>

namespace nightcap::darwin::identity {
namespace {

using Digest = std::array<std::uint8_t, 32>;

// FIPS 180-4.
class Sha256 {
 public:
  void update(const std::uint8_t* data, std::size_t size) {
    length_ += size;
    while (size > 0) {
      const std::size_t take = std::min(size, sizeof block_ - used_);
      std::memcpy(block_ + used_, data, take);
      used_ += take;
      data += take;
      size -= take;
      if (used_ == sizeof block_) {
        compress();
        used_ = 0;
      }
    }
  }

  Digest finish() {
    const std::uint64_t bits = length_ * 8;
    const std::uint8_t one = 0x80, zero = 0;
    update(&one, 1);
    while (used_ != 56) update(&zero, 1);
    std::uint8_t tail[8];
    for (std::size_t i = 0; i < 8; ++i) tail[i] = static_cast<std::uint8_t>(bits >> (56 - 8 * i));
    update(tail, sizeof tail);
    Digest out;
    for (std::size_t i = 0; i < 32; ++i) out[i] = static_cast<std::uint8_t>(state_[i / 4] >> (24 - 8 * (i % 4)));
    return out;
  }

 private:
  static constexpr std::uint32_t kRound[64] = {
      0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
      0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
      0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
      0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
      0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
      0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
      0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
      0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
  };

  void compress() {
    std::uint32_t w[64];
    for (std::size_t i = 0; i < 16; ++i) {
      w[i] = std::uint32_t{block_[4 * i]} << 24 | std::uint32_t{block_[4 * i + 1]} << 16 |
             std::uint32_t{block_[4 * i + 2]} << 8 | std::uint32_t{block_[4 * i + 3]};
    }
    for (std::size_t i = 16; i < 64; ++i) {
      const std::uint32_t s0 = std::rotr(w[i - 15], 7) ^ std::rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
      const std::uint32_t s1 = std::rotr(w[i - 2], 17) ^ std::rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    auto [a, b, c, d, e, f, g, h] = state_;
    for (std::size_t i = 0; i < 64; ++i) {
      const std::uint32_t t1 =
          h + (std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25)) + ((e & f) ^ (~e & g)) + kRound[i] + w[i];
      const std::uint32_t t2 = (std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
      h = g;
      g = f;
      f = e;
      e = d + t1;
      d = c;
      c = b;
      b = a;
      a = t1 + t2;
    }
    const std::uint32_t next[8] = {a, b, c, d, e, f, g, h};
    for (std::size_t i = 0; i < 8; ++i) state_[i] += next[i];
  }

  std::array<std::uint32_t, 8> state_ = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                         0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  std::uint8_t block_[64] = {};
  std::size_t used_ = 0;
  std::uint64_t length_ = 0;
};

// Chosen at random once. Changing it changes every machine's UUID.
constexpr std::uint8_t kApplicationId[16] = {0xde, 0xe8, 0x2f, 0xc0, 0xbf, 0xb5, 0x40, 0x0b,
                                             0x73, 0x60, 0xca, 0xd9, 0x7a, 0xad, 0xc8, 0xf9};

std::optional<Uuid> read_machine_id(const char* path) {
  std::ifstream in(path);
  std::string text;
  if (!(in >> text) || text.size() != 32) return std::nullopt;
  Uuid id;
  for (std::size_t i = 0; i < id.size(); ++i) {
    const char* digits = text.data() + 2 * i;
    const auto [end, error] = std::from_chars(digits, digits + 2, id[i], 16);
    if (error != std::errc{} || end != digits + 2) return std::nullopt;
  }
  if (std::all_of(id.begin(), id.end(), [](std::uint8_t byte) { return byte == 0; })) return std::nullopt;
  return id;
}

// Bind a fresh launch nonce to the application-specific machine identity.
// Only the HMAC result is exposed; neither the machine ID nor nonce leaves here.
std::optional<Uuid> derive_host_uuid() {
  std::optional<Uuid> machine = read_machine_id("/etc/machine-id");
  if (!machine) machine = read_machine_id("/var/lib/dbus/machine-id");
  if (!machine) return std::nullopt;
  std::array<std::uint8_t, 32> nonce;
  std::size_t used = 0;
  while (used < nonce.size()) {
    const ssize_t got = ::getrandom(nonce.data() + used, nonce.size() - used, 0);
    if (got < 0 && errno == EINTR) continue;
    if (got <= 0) return std::nullopt;
    used += static_cast<std::size_t>(got);
  }
  const Digest machine_key = hmac_sha256(*machine, kApplicationId);
  const Digest digest = hmac_sha256(machine_key, nonce);
  Uuid out;
  std::copy_n(digest.begin(), out.size(), out.begin());
  out[6] = static_cast<std::uint8_t>((out[6] & 0x0f) | 0x40);
  out[8] = static_cast<std::uint8_t>((out[8] & 0x3f) | 0x80);
  return out;
}

}  // namespace

std::array<std::uint8_t, 32> hmac_sha256(std::span<const std::uint8_t> key, std::span<const std::uint8_t> message) {
  std::uint8_t pad[64] = {};
  std::copy_n(key.begin(), std::min(key.size(), sizeof pad), pad);
  for (std::uint8_t& byte : pad) byte ^= 0x36;
  Sha256 inner;
  inner.update(pad, sizeof pad);
  inner.update(message.data(), message.size());
  const Digest inner_digest = inner.finish();
  for (std::uint8_t& byte : pad) byte ^= 0x36 ^ 0x5c;
  Sha256 outer;
  outer.update(pad, sizeof pad);
  outer.update(inner_digest.data(), inner_digest.size());
  return outer.finish();
}

std::optional<Uuid> host_uuid() {
  static const std::optional<Uuid> value = derive_host_uuid();
  return value;
}

std::optional<std::string> host_serial() {
  const std::optional<Uuid> uuid = host_uuid();
  if (!uuid) return std::nullopt;
  // Apple's serial alphabet leaves out vowels and look-alike letters.
  static constexpr char kAlphabet[] = "0123456789CDFGHJKLMNPQRTVWXY";
  static constexpr std::uint8_t kLabel[] = {'I', 'O', 'P', 'l', 'a', 't', 'f', 'o', 'r', 'm', 'S', 'e', 'r', 'i', 'a', 'l'};
  const Digest digest = hmac_sha256(*uuid, kLabel);
  std::string serial = "C02";
  for (std::size_t i = 0; serial.size() < 12; ++i) serial += kAlphabet[digest[i] % (sizeof kAlphabet - 1)];
  return serial;
}

std::optional<std::string> host_uuid_string() {
  const std::optional<Uuid> uuid = host_uuid();
  if (!uuid) return std::nullopt;
  std::string text;
  for (std::size_t i = 0; i < uuid->size(); ++i) {
    if (i == 4 || i == 6 || i == 8 || i == 10) text += '-';
    static constexpr char kHex[] = "0123456789ABCDEF";
    text += kHex[(*uuid)[i] >> 4];
    text += kHex[(*uuid)[i] & 0x0f];
  }
  return text;
}

}  // namespace nightcap::darwin::identity
