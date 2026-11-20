// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/config/fflags.h"
#include "nightcap/runtime/file_transaction.h"

namespace nightcap::settings {

enum class FlagGroup { kGraphics, kPerformance, kMenusAndSound, kUsageStats };

struct FlagGroupInfo {
  FlagGroup id;
  std::string_view name;
  std::string_view icon;
};

struct FlagEffect {
  std::string_view text;
  bool cost = false;
};

struct FlagLevel {
  std::string_view label;
  std::string_view description;
  std::span<const std::string_view> values;
};

struct FlagNumber {
  std::int64_t minimum = 0;
  std::int64_t maximum = 0;
  std::int64_t step = 1;
  std::int64_t fallback = 0;
};

struct CatalogFlag {
  std::span<const std::string_view> names;
  FlagGroup group = FlagGroup::kGraphics;
  std::string_view summary;
  std::string_view details;
  std::span<const FlagEffect> effects;
  std::span<const FlagLevel> levels;
  std::size_t default_level = 0;
  std::optional<FlagNumber> number;

  std::string_view name() const { return names.front(); }
};

std::span<const FlagGroupInfo> FlagGroups();
std::span<const CatalogFlag> FlagCatalogue();
const CatalogFlag* FindCatalogFlag(std::string_view any_name);
bool IsRemovedFlag(std::string_view name);

using FlagValue = std::variant<bool, std::int64_t, std::string>;

std::optional<FlagValue> ParseFlagValue(std::string_view json);
std::string FlagValueJson(const FlagValue& value);
bool SameFlagValue(const FlagValue& a, const FlagValue& b);

struct PresetFlag {
  std::string name;
  FlagValue value;
  bool on = true;

  friend bool operator==(const PresetFlag&, const PresetFlag&) = default;
};

struct Preset {
  std::string name;
  std::vector<PresetFlag> flags;

  friend bool operator==(const Preset&, const Preset&) = default;
};

struct PresetState {
  std::string active;
  std::vector<Preset> presets;

  const Preset* Find(std::string_view name) const;
  Preset* Find(std::string_view name);

  friend bool operator==(const PresetState&, const PresetState&) = default;
};

struct FlagRow {
  std::string name;
  const CatalogFlag* catalog = nullptr;
  std::vector<std::string> names;
  FlagValue value;
  bool on = true;
  std::optional<std::size_t> level;
  bool removed = false;
};

enum class PresetError { kEmptyName, kNameTaken, kNoSuchPreset, kActivePreset, kNoSuchFlag, kBadValue };

using PresetResult = std::expected<void, PresetError>;

std::vector<FlagRow> PresetRows(const Preset& preset);
std::string FFlagsText(const Preset& preset);
std::string UniquePresetName(const PresetState& state, std::string_view base);

struct SearchHit {
  std::string name;
  const CatalogFlag* catalog = nullptr;
  bool in_preset = false;
  int score = 0;
};

std::vector<SearchHit> SearchFlags(std::string_view query, std::optional<FlagGroup> group, const Preset* preset);

struct FFlagsFiles {
  std::filesystem::path fflags;
  std::filesystem::path presets;
  std::filesystem::path journal;
  std::filesystem::path lock;

  static FFlagsFiles In(const std::filesystem::path& config_root);
};

enum class FFlagsOpened { kAsSaved, kRegenerated, kTookInHandEdit, kNotFlags };

class FFlagsEditor {
 public:
  static Result<FFlagsEditor> Open(FFlagsFiles files, const runtime::CommitFault& fault = {});

  FFlagsOpened opened() const { return opened_; }
  const std::optional<config::FflagsFault>& text_fault() const { return text_fault_; }
  const PresetState& staged() const { return staged_; }
  const PresetState& saved() const { return saved_; }
  std::vector<FlagRow> Rows(std::string_view preset) const;
  bool IsDirty() const;
  std::size_t ChangeCount() const;
  void Discard();
  Result<bool> ChangedOnDisk() const;

  PresetResult Create(std::string_view name);
  PresetResult Rename(std::string_view from, std::string_view to);
  PresetResult Duplicate(std::string_view from, std::string_view to);
  PresetResult Delete(std::string_view name);
  PresetResult Switch(std::string_view name);
  PresetResult AddCatalogFlag(std::string_view preset, std::string_view flag);
  PresetResult SetFlag(std::string_view preset, std::string_view name, const FlagValue& value);
  PresetResult SetOn(std::string_view preset, std::string_view row, bool on);
  PresetResult SetLevel(std::string_view preset, std::string_view row, std::size_t level);
  PresetResult SetNumber(std::string_view preset, std::string_view row, std::int64_t number);
  PresetResult RemoveRow(std::string_view preset, std::string_view row);

  std::string Text() const;
  std::expected<void, config::FflagsFault> ApplyText(std::string_view text);

  Result<runtime::CommitOutcome> Save(std::stop_token stop = {}, const runtime::CommitFault& fault = {});

 private:
  FFlagsEditor() = default;

  void Touched(std::string_view preset);
  Result<runtime::CommitOutcome> Write(std::string fflags_text, std::string presets_text,
                                       const runtime::CommitFault& fault, std::stop_token stop);

  FFlagsFiles files_;
  PresetState saved_;
  PresetState staged_;
  std::string disk_fflags_;
  std::string disk_presets_;
  std::optional<std::string> staged_text_;
  std::optional<config::FflagsFault> text_fault_;
  FFlagsOpened opened_ = FFlagsOpened::kAsSaved;
};

}
