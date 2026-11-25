// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/dialog_state.h"

#include <charconv>

#include "nightcap/desktop/dialog.h"

namespace nightcap::ui {
namespace {

int ParsePercent(std::string_view text) {
  int value = -1;
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc() || end != text.data() + text.size() || value < 0 || value > 100) return -1;
  return value;
}

}

DialogState::DialogState(const Arguments& arguments)
    : mode_(arguments.mode), one_shot_(arguments.text.has_value()), message_(arguments.text.value_or(std::string())) {}

DialogEffect DialogState::Show() {
  if (shown_) return DialogEffect::kUpdate;
  shown_ = true;
  return DialogEffect::kShow;
}

DialogEffect DialogState::Start() { return one_shot_ ? Show() : DialogEffect::kNone; }

DialogEffect DialogState::OnAlertPacket(char kind, std::string_view payload) {
  if (shown_ || succeeded_) return DialogEffect::kNone;
  switch (kind) {
    case desktop::kPacketHeading:
      heading_ = payload;
      return DialogEffect::kNone;
    case desktop::kPacketMessage:
      message_ = payload;
      return DialogEffect::kNone;
    case desktop::kPacketButton:
      if (buttons_.size() < desktop::kAlertMostButtons) buttons_.emplace_back(payload);
      return DialogEffect::kNone;
    case desktop::kPacketFailure:
      return Show();
    case desktop::kPacketSuccess:
      succeeded_ = true;
      return DialogEffect::kQuit;
    default:
      return DialogEffect::kNone;
  }
}

DialogEffect DialogState::OnPacket(char kind, std::string_view payload) {
  if (one_shot_) return DialogEffect::kNone;
  if (mode_ == Mode::kAlert) return OnAlertPacket(kind, payload);
  if (mode_ == Mode::kProgress) {
    switch (kind) {
      case desktop::kPacketProgress:
        message_ = payload;
        percent_ = -1;
        return Show();
      case desktop::kPacketPercent:
        percent_ = ParsePercent(payload);
        return shown_ ? DialogEffect::kUpdate : DialogEffect::kNone;
      case desktop::kPacketFailure:
      case desktop::kPacketSuccess:
        return DialogEffect::kQuit;
      default:
        return DialogEffect::kNone;
    }
  }
  if (shown_ || succeeded_) return DialogEffect::kNone;
  switch (kind) {
    case desktop::kPacketMessage:
      message_ = payload;
      return DialogEffect::kNone;
    case desktop::kPacketLogFolder:
      log_folder_ = payload;
      return DialogEffect::kNone;
    case desktop::kPacketFailure:
      return Show();
    case desktop::kPacketSuccess:
      succeeded_ = true;
      return DialogEffect::kQuit;
    default:
      return DialogEffect::kNone;
  }
}

DialogEffect DialogState::OnClosed() {
  if (mode_ == Mode::kAlert) return succeeded_ ? DialogEffect::kNone : DialogEffect::kQuit;
  if (one_shot_ || shown_ || succeeded_) return mode_ == Mode::kProgress ? DialogEffect::kQuit : DialogEffect::kNone;
  return mode_ == Mode::kProgress ? DialogEffect::kQuit : Show();
}

}
