// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <span>
#include <string_view>

namespace nightcap::settings {

// Which of the launcher's sides shows something: the ones whose app reads it.
enum class Side { kBoth, kPlayer, kStudio };

struct Row {
    std::span<const std::string_view> keys;
    std::string_view label{};
    std::string_view hint{};
    std::string_view unit{};
    std::string_view zero_label{};
    std::string_view joiner{};
    // A short text field kept to the control column, not stretched across the card.
    bool short_text = false;
    // Shown only while Settings runs from an AppImage.
    bool appimage_only = false;
    // A subheading inside the card, shown above this row when it differs from the row before.
    std::string_view section{};
    Side side = Side::kBoth;
    std::string_view studio_hint{};
};

enum class GroupKind {
    kSettings,
    kFont,
    kCursors,
    kSounds,
    kPresence,
    kTemplates,
    kAudio,
    kGpu,
    kStorage,
    kLogs,
    kUpdates,
    kAppIcon,
    kLinks,
    kStudioLinks,
    kLaunch,
    kThemes,
    kBackground,
    kSurface,
};

struct Group {
    std::string_view id;
    std::string_view title;
    std::string_view description{};
    std::span<const Row> rows{};
    std::string_view switch_key{};
    GroupKind kind = GroupKind::kSettings;
    // A heading shown above this card when it differs from the card before.
    std::string_view section{};
    Side side = Side::kBoth;
    // In place of `description` on Studio's side, when set.
    std::string_view studio_description{};
};

enum class PageKind { kSettings, kFlags };

struct Page {
    std::string_view id;
    std::string_view title;
    std::string_view subtitle;
    std::string_view icon;
    std::span<const Group> groups{};
    PageKind kind = PageKind::kSettings;
    // The sidebar heading this page sits under; pages of one section are adjacent.
    std::string_view section{};
    // In place of `section` and `subtitle` on Studio's side, when set.
    std::string_view studio_section{};
    std::string_view studio_subtitle{};
};

std::span<const Page> Layout();

const Page* FindPage(std::string_view id);

struct Placement {
    const Page* page = nullptr;
    const Group* group = nullptr;
    const Row* row = nullptr;
};

Placement FindPlacement(std::string_view key);

}
