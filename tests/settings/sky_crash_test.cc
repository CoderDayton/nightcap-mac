// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>

#include "sky_fixture.h"

namespace nightcap::settings::sky_test {
namespace {

class SkyCrashTest : public SkyTest {
protected:
    std::string Tags() const {
        std::string tags;
        for (const char* f : kFaceNames) {
            for (const char* kind : {"sky512", "indoor512"}) {
                const fs::path file = face(kind, f);
                tags += fs::exists(file) ? ReadFile(file).substr(Png(512, 512).size(), 1) : std::string("-");
            }
        }
        return tags;
    }
    bool Leftovers() const {
        std::error_code error;
        for (const auto& entry : fs::directory_iterator(sky(), error)) {
            if (entry.path().filename().string().starts_with('.')) return true;
        }
        return fs::exists(paths().library / ".sky.journal");
    }
};

TEST_F(SkyCrashTest, AKillAtAnyStepOfASwapLeavesTheOldSkyOrTheNewOne) {
    const runtime::CommitStep steps[] = {runtime::CommitStep::kJournalWritten, runtime::CommitStep::kStaged,
                                         runtime::CommitStep::kMovedAside,     runtime::CommitStep::kCommitted,
                                         runtime::CommitStep::kInstalled,      runtime::CommitStep::kCleanedUp};
    Library("A", "a");
    Library("B", "b");
    int kills = 0;
    for (const bool removing : {false, true}) {
        for (const runtime::CommitStep step : steps) {
            for (std::size_t index = 0; index < 13; ++index) {
                ASSERT_TRUE(store().Use("A").has_value());
                bool fired = false;
                SkyStore killed = store([&](runtime::CommitStep at, std::size_t i) {
                    fired = fired || (at == step && i == index);
                    return at == step && i == index;
                });
                (void)(removing ? killed.UseRoblox() : killed.Use("B"));
                if (!fired) continue;
                ++kills;
                const InstalledSky after = Installed();
                const std::string tags = Tags();
                const bool forward = step >= runtime::CommitStep::kCommitted;
                if (!forward) {
                    EXPECT_EQ(tags, "aaaaaaaaaaaa") << static_cast<int>(step) << " " << index;
                    EXPECT_EQ(after.name, "A");
                } else if (removing) {
                    EXPECT_EQ(tags, "------------") << static_cast<int>(step) << " " << index;
                    EXPECT_EQ(after.kind, SkyKind::kRoblox);
                } else {
                    EXPECT_EQ(tags, "bbbbbbbbbbbb") << static_cast<int>(step) << " " << index;
                    EXPECT_EQ(after.name, "B");
                }
                EXPECT_FALSE(Leftovers());
            }
        }
    }
    EXPECT_GT(kills, 40);
}

TEST_F(SkyCrashTest, TwoProcessesPickingSkiesNeverMixThem) {
    Library("A", "a");
    Library("B", "b");
    const pid_t child = ::fork();
    ASSERT_GE(child, 0);
    const char* mine = child == 0 ? "A" : "B";
    bool ok = true;
    for (int i = 0; i < 15; ++i) {
        SkyStore s = store();
        ok = ok && s.Use(mine).has_value();
        const InstalledSky seen = Installed();
        ok = ok && seen.kind == SkyKind::kLibrary;
    }
    if (child == 0) ::_exit(ok ? 0 : 1);
    int status = 0;
    ASSERT_EQ(::waitpid(child, &status, 0), child);
    EXPECT_TRUE(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    EXPECT_TRUE(ok);
    const std::string tags = Tags();
    EXPECT_TRUE(tags == "aaaaaaaaaaaa" || tags == "bbbbbbbbbbbb") << tags;
    EXPECT_FALSE(Leftovers());
}

TEST_F(SkyCrashTest, FindingTheInstalledSkyInA65PackLibraryIsCheap) {
    for (int i = 0; i < 65; ++i) {
        for (const char* f : kFaceNames) {
            std::string bytes = Png(1024, 1024, "p" + std::to_string(i) + f);
            bytes.resize(1 << 20, static_cast<char>(i));
            WriteFile(paths().library / ("Pack " + std::to_string(i)) / (std::string("sky512_") + f + ".png"), bytes);
        }
    }
    SkyStore s = store();
    ASSERT_TRUE(s.Use("Pack 64").has_value());
    const auto time = [&](int rounds) {
        std::vector<double> ms;
        for (int r = 0; r < rounds; ++r) {
            const auto start = std::chrono::steady_clock::now();
            const InstalledSky got = Installed();
            ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
            EXPECT_EQ(got.name, "Pack 64");
        }
        std::ranges::sort(ms);
        return ms[ms.size() / 2];
    };
    const double with_marker = time(20);
    fs::remove(paths().library / ".installed");
    const double without_marker = time(5);
    std::printf("[measure] installed sky, 65 packs of 6 MiB: %.2f ms with marker, %.2f ms by content\n", with_marker,
                without_marker);
    EXPECT_LT(with_marker, 200.0);
}

}
}
