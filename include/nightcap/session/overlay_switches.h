// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "nightcap/base/fd.h"
#include "nightcap/config/settings.h"
#include "nightcap/config/yaml_document.h"
#include "nightcap/overlay/controls.h"
#include "nightcap/overlay/stack.h"

namespace nightcap::session {

inline constexpr std::uint32_t kFpsPart = 1;
inline constexpr std::uint32_t kPingPart = 2;

// The overlay settings as edit mode changes them. A click shows at once and waits here for the thread that applies and
// saves it.
class OverlaySwitches : public std::enable_shared_from_this<OverlaySwitches> {
public:
    using Change = std::function<void(config::OverlaySettings&)>;

    explicit OverlaySwitches(std::shared_ptr<overlay::Stack> stack);

    // They keep this alive, so a click after the overlay has stopped goes nowhere.
    overlay::Controls Controls();

    int fd() const { return wake_.get(); }
    std::vector<Change> Take();
    // The settings now in use. Changes still waiting stay on top of them.
    void Note(const config::OverlaySettings& now);

    config::OverlaySettings Previewed(config::OverlaySettings settings) const;

private:
    void Turn(overlay::Item item, bool on);
    void Choose(overlay::Item item, std::size_t choice, std::size_t option);
    std::vector<overlay::Choice> Choices(overlay::Item item) const;
    void Add(Change change);
    void Wake() const;

    std::shared_ptr<overlay::Stack> stack_;
    UniqueFd wake_;
    std::atomic<std::uint32_t> stats_parts_;
    // Never held while calling the stack.
    mutable std::mutex lock_;
    config::OverlaySettings wanted_;
    std::vector<Change> waiting_;
};

// Only what edit mode can change.
std::vector<config::Edit> EditsBetween(const config::OverlaySettings& before, const config::OverlaySettings& after);

// Empty, or why it was not saved. The launcher may be saving to the same file.
std::string SaveOverlayEdits(const std::filesystem::path& file, const std::vector<config::Edit>& edits);

}
