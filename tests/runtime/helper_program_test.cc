// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/helper_program.h"

#include <gtest/gtest.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace nightcap::runtime {
namespace {

namespace fs = std::filesystem;

class MapEnvironment final : public Environment {
public:
    explicit MapEnvironment(std::unordered_map<std::string, std::string> values = {}) : values_(std::move(values)) {}

    std::optional<std::string> Get(std::string_view name) const override {
        const auto found = values_.find(std::string(name));
        return found == values_.end() ? std::nullopt : std::optional<std::string>(found->second);
    }

private:
    std::unordered_map<std::string, std::string> values_;
};

class HelperProgramTest : public ::testing::Test {
protected:
    void SetUp() override {
        std::string pattern = (fs::temp_directory_path() / "nightcap-helper-XXXXXX").string();
        ASSERT_NE(::mkdtemp(pattern.data()), nullptr);
        root_ = pattern;
    }
    void TearDown() override {
        std::error_code error;
        fs::remove_all(root_, error);
    }

    fs::path write_program(const fs::path& path, std::string_view body, fs::perms mode = fs::perms::owner_all) {
        fs::create_directories(path.parent_path());
        std::ofstream(path) << "#!/bin/sh\n" << body << "\n";
        fs::permissions(path, mode);
        return path;
    }

    fs::path root_;
};

fs::path this_executable() { return fs::read_symlink("/proc/self/exe"); }

TEST_F(HelperProgramTest, AnOverrideIsUsedWhenItIsAnAbsoluteExecutable) {
    const fs::path helper = write_program(root_ / "helper", "exit 0");
    EXPECT_EQ(FindHelperProgram(MapEnvironment({{"NIGHTCAP_TEST_HELPER", helper.string()}}), "NIGHTCAP_TEST_HELPER",
                                "helper"),
              helper);
}

TEST_F(HelperProgramTest, ABadOverrideFindsNothingAndTriesNothingElse) {
    const std::string name = this_executable().filename().string();
    const fs::path plain = write_program(root_ / "plain", "exit 0", fs::perms::owner_read | fs::perms::owner_write);
    const fs::path link = root_ / "link";
    fs::create_symlink(write_program(root_ / "target", "exit 0"), link);
    for (const std::string& value :
         {std::string("relative/helper"), plain.string(), link.string(), (root_ / "missing").string(),
          (root_).string()}) {
        EXPECT_TRUE(
            FindHelperProgram(MapEnvironment({{"NIGHTCAP_TEST_HELPER", value}}), "NIGHTCAP_TEST_HELPER", name).empty())
            << value;
    }
}

TEST_F(HelperProgramTest, TheProjectRootComesFirst) {
    const std::string name = this_executable().filename().string();
    const fs::path helper = write_program(root_ / "bin" / name, "exit 0");
    EXPECT_EQ(
        FindHelperProgram(MapEnvironment({{"NIGHTCAP_PROJECT_ROOT", root_.string()}}), "NIGHTCAP_TEST_HELPER", name),
        helper);
}

TEST_F(HelperProgramTest, AProjectRootWithoutTheProgramFallsThroughToTheInstall) {
    const std::string name = this_executable().filename().string();
    EXPECT_EQ(
        FindHelperProgram(MapEnvironment({{"NIGHTCAP_PROJECT_ROOT", root_.string()}}), "NIGHTCAP_TEST_HELPER", name),
        this_executable());
    EXPECT_EQ(FindHelperProgram(MapEnvironment({{"NIGHTCAP_PROJECT_ROOT", "relative"}}), "NIGHTCAP_TEST_HELPER", name),
              this_executable());
}

TEST_F(HelperProgramTest, NothingFoundIsEmpty) {
    EXPECT_TRUE(FindHelperProgram(MapEnvironment(), "NIGHTCAP_TEST_HELPER", "nightcap-no-such-helper").empty());
}

TEST_F(HelperProgramTest, TheGameProgramComesFromTheOverrideOrTheProjectRoot) {
    const fs::path game = write_program(root_ / "bin" / "nightcap", "exit 0");
    EXPECT_EQ(FindGameProgram(MapEnvironment({{"NIGHTCAP_GAME_PROGRAM", game.string()}})), game);
    EXPECT_EQ(FindGameProgram(MapEnvironment({{"NIGHTCAP_PROJECT_ROOT", root_.string()}})), game);
    EXPECT_TRUE(FindGameProgram(MapEnvironment({{"NIGHTCAP_GAME_PROGRAM", (root_ / "missing").string()}})).empty());
}

TEST(PendingJoinTest, RoundTripsTheStartsArguments) {
    const std::vector<std::string> join = {
        "roblox-player:1+launchmode:play+gameinfo:abc", "--vr", "--window-mode", "fullscreen"};
    EXPECT_EQ(DecodePendingJoin(EncodePendingJoin(join)), join);
    EXPECT_EQ(DecodePendingJoin(EncodePendingJoin({"--play"})), std::vector<std::string>{"--play"});
}

TEST(PendingJoinTest, NothingUnusableIsCarried) {
    EXPECT_EQ(EncodePendingJoin({}), "");
    EXPECT_EQ(EncodePendingJoin({"a\nb"}), "");
    EXPECT_EQ(EncodePendingJoin({"ok", ""}), "");
    EXPECT_TRUE(DecodePendingJoin("").empty());
    EXPECT_TRUE(DecodePendingJoin("a\n\nb").empty());
    EXPECT_TRUE(DecodePendingJoin(std::string(70000, 'x')).empty());
}

TEST_F(HelperProgramTest, AMissingLauncherIsAnError) {
    const Result<void> opened =
        ExecLauncher(MapEnvironment({{"NIGHTCAP_LAUNCHER_HELPER", (root_ / "missing").string()}}), LauncherPage::kHome);
    ASSERT_FALSE(opened);
    EXPECT_EQ(opened.error().message, "the launcher program (nightcap_launcher) is not installed");
}

TEST_F(HelperProgramTest, TheLauncherReplacesThisProcess) {
    const fs::path out = root_ / "out";
    const fs::path helper =
        write_program(root_ / "nightcap_launcher", "echo \"$0 $*\" > '" + out.string() + "'; exit 7");
    const pid_t child = ::fork();
    ASSERT_GE(child, 0);
    if (child == 0) {
        const Result<void> opened =
            ExecLauncher(MapEnvironment({{"NIGHTCAP_LAUNCHER_HELPER", helper.string()}}), LauncherPage::kSettings);
        ::_exit(opened ? 3 : 4);
    }
    int status = 0;
    ASSERT_EQ(::waitpid(child, &status, 0), child);
    ASSERT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 7);
    std::ifstream input(out);
    std::stringstream text;
    text << input.rdbuf();
    EXPECT_EQ(text.str(), helper.string() + " --page settings\n");
}

}
}
