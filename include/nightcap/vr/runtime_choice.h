// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_VR_RUNTIME_CHOICE_H_
#define NIGHTCAP_VR_RUNTIME_CHOICE_H_

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace nightcap::vr {

struct RuntimeChoice {
  // Empty leaves the choice to the OpenXR loader.
  std::filesystem::path manifest;
  std::string error;
};

// `choice` is vr.runtime: auto, steamvr, monado, wivrn or an absolute path.
// A set XR_RUNTIME_JSON (`forced`) always wins.
RuntimeChoice ChooseRuntime(std::string_view choice, std::optional<std::string_view> forced,
                            const std::filesystem::path& home, const std::filesystem::path& data_home,
                            const std::function<bool(const std::filesystem::path&)>& exists);

struct RuntimePlaces {
  std::filesystem::path home;
  std::filesystem::path data_home;
  std::filesystem::path config_home;
  // XDG_CONFIG_DIRS, colon-separated; empty means /etc/xdg.
  std::string config_dirs;
};

// Why the game could not open an OpenXR runtime for this choice, or empty
// when one is installed. Only files are checked: no runtime is started, so a
// headset that is switched off still counts as found.
std::string MissingRuntime(std::string_view choice, std::optional<std::string_view> forced,
                           const RuntimePlaces& places,
                           const std::function<bool(const std::filesystem::path&)>& exists);

}

#endif
