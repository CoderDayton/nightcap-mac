// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace nightcap::run {

// Stands for a byte that differs between client builds: a call target or a RIP-relative offset.
inline constexpr std::int16_t kAnyByte = -1;

// Where `pattern` matches in `code`. Empty when it matches nowhere, and when
// it matches twice, since a patch must not land on a guess.
std::optional<std::size_t> find_unique(std::span<const unsigned char> code, std::span<const std::int16_t> pattern);

// `executable` is the main executable's file name, `header_address` its mapped Mach-O header.
void apply_client_patches(std::string_view executable, std::uintptr_t header_address);

// The wrapper every "Sky.Skybox.." name in `strings` is passed to, found from
// at least six of those loads in `text`. Null when they call more than one.
unsigned char* locate_sky_load(std::span<unsigned char> text, std::span<unsigned char> strings);

// Every sky, a game's included, draws rbxasset://textures/sky/sky512_<face>.tex,
// which the asset overlay holds. Before any client code runs.
void install_sky_hook(std::uintptr_t header_address);

unsigned char* locate_engine_feature(std::span<unsigned char> text, std::span<unsigned char> strings,
                                     std::string_view name);

void install_title_bar_patch(std::uintptr_t header_address);
void install_fflags_trace(std::uintptr_t header_address);

struct LegacyContentTable {
  unsigned char* insert = nullptr;
  std::vector<std::string_view> names;
};

std::optional<LegacyContentTable> locate_legacy_content_table(std::span<unsigned char> text,
                                                              std::span<unsigned char> strings);

void install_legacy_content_hook(std::uintptr_t header_address,
                                 const std::function<bool(std::string_view content_path)>& overlaid);

using QuicRttObserver = void (*)(std::uintptr_t connection, std::uint64_t smoothed_ns);
void set_quic_rtt_observer(QuicRttObserver observer);
void install_rtt_hook(std::uintptr_t header_address);

}  // namespace nightcap::run
