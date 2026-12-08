// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>
#include <sys/mman.h>

#include <cstring>
#include <string>
#include <vector>

#include "patches/patches.h"

namespace nightcap::run {
namespace {

TEST(ReplayPrologue, RunsTheCopiedBytesThenTheRest) {
    const unsigned char function[] = {0x55, 0x48, 0x89, 0xe5, 0x5d, 0xb8, 0x2a, 0x00, 0x00, 0x00, 0xc3};
    void* code = mmap(nullptr, sizeof function, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    ASSERT_NE(code, MAP_FAILED);
    std::memcpy(code, function, sizeof function);
    ASSERT_EQ(mprotect(code, sizeof function, PROT_READ | PROT_EXEC), 0);
    auto* original = static_cast<unsigned char*>(code);
    using Answer = int (*)();
    const auto replay = reinterpret_cast<Answer>(replay_prologue(original, 4));
    ASSERT_NE(replay, nullptr);
    EXPECT_EQ(replay(), 42);
    munmap(code, sizeof function);
}

TEST(NamesString, TakesATailTheLinkerMergedAndNeedsTheTerminator) {
    const std::string bytes = std::string("DebugCustomTitleBar\0Other", 25);
    const std::span<const unsigned char> strings(reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size());
    EXPECT_TRUE(names_string(strings, strings.data() + 5, "CustomTitleBar"));
    EXPECT_FALSE(names_string(strings, strings.data() + 5, "CustomTitle"));
    EXPECT_FALSE(names_string(strings, strings.data() + 20, "Other"));
    EXPECT_FALSE(names_string(strings, strings.data() + bytes.size(), ""));
}

TEST(Inside, KeepsTheWholeSpanInTheText) {
    std::vector<unsigned char> text(16);
    const std::span<unsigned char> span(text);
    EXPECT_EQ(inside(span, text.data() + 12, 4), text.data() + 12);
    EXPECT_EQ(inside(span, text.data() + 13, 4), nullptr);
    EXPECT_EQ(inside(span, text.data() + 16, 1), nullptr);
    EXPECT_EQ(inside(span, text.data(), 17), nullptr);
}

TEST(Rel32Target, CountsFromTheInstructionsEnd) {
    const unsigned char call[] = {0xe8, 0xfb, 0xff, 0xff, 0xff};
    EXPECT_EQ(rel32_target(call, 1, 5), call);
}

}
}
