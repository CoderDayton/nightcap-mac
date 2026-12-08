// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>

#include "settings/editor_fixture.h"

namespace nightcap::settings::testing {
namespace {

int EditMany(const std::filesystem::path& file, std::string_view key) {
    Result<ConfigEditor> editor = ConfigEditor::Open({file, {}, {}, 100});
    if (!editor) return 2;
    for (std::int64_t i = 1; i <= 30; ++i) {
        bool saved = false;
        for (int attempt = 0; attempt < 5 && !saved; ++attempt) {
            saved = editor->Set(key, Value(i)).has_value();
            if (!saved && !editor->Refresh()) return 3;
        }
        if (!saved) return 4;
    }
    return 0;
}

TEST_F(EditorTest, TwoProcessesEditingOneFileLoseNoChange) {
    Open("version: 1\n");
    const pid_t width = ::fork();
    if (width == 0) ::_exit(EditMany(file(), "window.width"));
    const pid_t height = ::fork();
    if (height == 0) ::_exit(EditMany(file(), "window.height"));
    for (const pid_t child : {width, height}) {
        int status = 0;
        ASSERT_EQ(::waitpid(child, &status, 0), child);
        EXPECT_TRUE(WIFEXITED(status) && WEXITSTATUS(status) == 0) << status;
    }
    EXPECT_EQ(Loaded().window.width, 30);
    EXPECT_EQ(Loaded().window.height, 30);
}

TEST_F(EditorTest, OneSaveIsMeasured) {
    Open("version: 1\n");
    std::vector<double> ms;
    for (std::int64_t i = 1; i <= 20; ++i) {
        const auto start = std::chrono::steady_clock::now();
        ASSERT_TRUE(editor().Set("window.width", Value(100 + i)).has_value());
        ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    }
    std::ranges::sort(ms);
    std::printf("[measure] config save in %s: median %.2f ms, max %.2f ms\n", file().parent_path().c_str(),
                (ms[9] + ms[10]) / 2, ms.back());
    EXPECT_EQ(Loaded().window.width, 120);
}

}
}
