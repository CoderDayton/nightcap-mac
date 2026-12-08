// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "app/arguments.h"

namespace nightcap::ui {

enum class DialogEffect { kNone, kShow, kUpdate, kQuit };

class DialogState {
public:
    explicit DialogState(const Arguments& arguments);

    Mode mode() const { return mode_; }
    bool shown() const { return shown_; }
    const std::string& message() const { return message_; }
    const std::string& log_folder() const { return log_folder_; }
    const std::string& heading() const { return heading_; }
    const std::vector<std::string>& buttons() const { return buttons_; }
    int percent() const { return percent_; }

    DialogEffect Start();
    DialogEffect OnPacket(char kind, std::string_view payload);
    DialogEffect OnClosed();

private:
    DialogEffect Show();
    DialogEffect OnAlertPacket(char kind, std::string_view payload);

    Mode mode_;
    bool one_shot_;
    bool shown_ = false;
    bool succeeded_ = false;
    std::string message_;
    std::string log_folder_;
    std::string heading_;
    std::vector<std::string> buttons_;
    int percent_ = -1;
};

}
