// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/instance/spawn.h"

#include <gtest/gtest.h>
#include <pthread.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "nightcap/instance/install.h"
#include "fixtures.h"

namespace nightcap::instance {
namespace {

namespace fs = std::filesystem;
using testing::ScopedVariable;
using testing::TempDir;

constexpr unsigned long long kUsr1Bit = 1ULL << (SIGUSR1 - 1);

unsigned long long ignored_mask(const std::string& report) {
    const std::size_t at = report.find("SigIgn:");
    if (at == std::string::npos) return ~0ULL;
    return std::strtoull(report.c_str() + at + 7, nullptr, 16);
}

TEST(SpawnTest, ThisLaunchStripsLaunchLinks) {
    const ScopedVariable mark("NIGHTCAP_SPAWN_TEST_MARK", "present");
    std::vector<std::string> storage = {"nightcap",     "--headless", "roblox-player:1+gameinfo:SECRET",
                                        "--launch-uri", "roblox://x", "--windowed",
                                        "ROBLOX:abc"};
    std::vector<char*> argv;
    for (std::string& argument : storage) argv.push_back(argument.data());
    argv.push_back(nullptr);
    const LaunchCommand launch = this_launch(static_cast<int>(storage.size()), argv.data());
    EXPECT_EQ(launch.program, install_identity());
    EXPECT_EQ(launch.arguments, (std::vector<std::string>{"nightcap", "--headless", "--windowed"}));
    bool found = false;
    for (const std::string& entry : launch.environment) found = found || entry == "NIGHTCAP_SPAWN_TEST_MARK=present";
    EXPECT_TRUE(found);
    EXPECT_EQ(launch.working_directory, fs::current_path());
}

TEST(SpawnTest, ThisLaunchLeavesOutTheAppImageMount) {
    const ScopedVariable appdir("APPDIR", "/tmp/.mount_nightcapTEST");
    const ScopedVariable appimage("APPIMAGE", "/home/user/Nightcap.AppImage");
    const ScopedVariable helper("NIGHTCAP_SPAWN_TEST_HELPER", "/tmp/.mount_nightcapTEST/usr/bin/nightcap_launcher");
    const ScopedVariable paths("NIGHTCAP_SPAWN_TEST_PATH",
                               "/tmp/.mount_nightcapTEST/usr/lib:/usr/local/lib:/tmp/.mount_nightcapTEST:/opt/lib");
    const ScopedVariable sibling("NIGHTCAP_SPAWN_TEST_SIBLING", "/tmp/.mount_nightcapTESTER/lib");
    const ScopedVariable plain("NIGHTCAP_SPAWN_TEST_PLAIN", "kept");
    std::vector<std::string> storage = {"nightcap"};
    std::vector<char*> argv = {storage[0].data(), nullptr};
    const LaunchCommand launch = this_launch(1, argv.data());
    const auto value_of = [&launch](std::string_view name) -> std::optional<std::string> {
        const std::string prefix = std::string(name) + "=";
        for (const std::string& entry : launch.environment) {
            if (entry.starts_with(prefix)) return entry.substr(prefix.size());
        }
        return std::nullopt;
    };
    EXPECT_FALSE(value_of("APPDIR"));
    EXPECT_FALSE(value_of("APPIMAGE"));
    EXPECT_FALSE(value_of("NIGHTCAP_SPAWN_TEST_HELPER"));
    EXPECT_EQ(value_of("NIGHTCAP_SPAWN_TEST_PATH"), "/usr/local/lib:/opt/lib");
    EXPECT_EQ(value_of("NIGHTCAP_SPAWN_TEST_SIBLING"), "/tmp/.mount_nightcapTESTER/lib");
    EXPECT_EQ(value_of("NIGHTCAP_SPAWN_TEST_PLAIN"), "kept");
}

TEST(SpawnTest, SpawnDetachedRunsTheProgramAsDescribed) {
    TempDir temp;
    const fs::path script = testing::write_report_script(temp.path());
    const fs::path work = temp.path() / "work";
    fs::create_directory(work);
    const fs::path out = temp.path() / "out.txt";
    struct sigaction ignore{};
    struct sigaction previous{};
    ignore.sa_handler = SIG_IGN;
    sigemptyset(&ignore.sa_mask);
    ASSERT_EQ(::sigaction(SIGUSR1, &ignore, &previous), 0);
    const Result<void> started = spawn_detached(
        {script,
         {script.string(), "one", "two words"},
         {"OUT=" + out.string(), "SPAWN_MARK=hello", "PATH=/usr/bin:/bin"},
         work});
    ::sigaction(SIGUSR1, &previous, nullptr);
    ASSERT_TRUE(started) << started.error().message;
    const std::string report = testing::wait_for_file(out);
    EXPECT_NE(report.find("arg=one\narg=two words\n"), std::string::npos) << report;
    EXPECT_NE(report.find("mark=hello\n"), std::string::npos) << report;
    EXPECT_NE(report.find("cwd=" + fs::canonical(work).string() + "\n"), std::string::npos) << report;
    EXPECT_EQ(ignored_mask(report) & kUsr1Bit, 0u) << report;
}

TEST(SpawnTest, SpawnDetachedUsesOurEnvironmentWhenNoneIsGiven) {
    TempDir temp;
    const fs::path script = testing::write_report_script(temp.path());
    const fs::path out = temp.path() / "out.txt";
    const ScopedVariable out_variable("OUT", out.string());
    const ScopedVariable mark("SPAWN_MARK", "inherited");
    const Result<void> started = spawn_detached({script, {}, {}, {}});
    ASSERT_TRUE(started) << started.error().message;
    const std::string report = testing::wait_for_file(out);
    EXPECT_NE(report.find("mark=inherited\n"), std::string::npos) << report;
    EXPECT_NE(report.find("cwd=" + fs::canonical(fs::current_path()).string() + "\n"), std::string::npos) << report;
}

TEST(SpawnTest, SpawnDetachedReportsAMissingProgram) {
    TempDir temp;
    const fs::path missing = temp.path() / "missing-program";
    const Result<void> started = spawn_detached({missing, {}, {}, {}});
    ASSERT_FALSE(started);
    EXPECT_EQ(started.error().message.rfind("cannot start " + missing.string() + ": ", 0), 0u)
        << started.error().message;
}

TEST(SpawnTest, SpawnAfterExitStartsOnlyOnceTheParentHasExited) {
    TempDir temp;
    const fs::path script = testing::write_report_script(temp.path());
    const fs::path work = temp.path() / "work";
    fs::create_directory(work);
    const fs::path out = temp.path() / "out.txt";
    const fs::path marker = temp.path() / "parent-exited";
    int ready[2];
    ASSERT_EQ(::pipe(ready), 0);
    const pid_t parent = ::fork();
    ASSERT_GE(parent, 0);
    if (parent == 0) {
        ::close(ready[0]);
        const Result<void> started = spawn_after_exit(
            {script,
             {script.string(), "after", "two words"},
             {"OUT=" + out.string(), "MARKER=" + marker.string(), "SPAWN_MARK=after-exit", "PATH=/usr/bin:/bin"},
             work});
        const char byte = started ? 'y' : 'n';
        (void)!::write(ready[1], &byte, 1);
        ::close(ready[1]);
        ::usleep(400 * 1000);
        testing::put(marker, "gone");
        ::_exit(started ? 0 : 2);
    }
    ::close(ready[1]);
    char byte = 0;
    ASSERT_EQ(::read(ready[0], &byte, 1), 1);
    ::close(ready[0]);
    EXPECT_EQ(byte, 'y');
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    EXPECT_FALSE(fs::exists(out));
    int status = 0;
    ASSERT_EQ(::waitpid(parent, &status, 0), parent);
    ASSERT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 0);
    const std::string report = testing::wait_for_file(out);
    EXPECT_NE(report.find("arg=after\narg=two words\n"), std::string::npos) << report;
    EXPECT_NE(report.find("mark=after-exit\n"), std::string::npos) << report;
    EXPECT_NE(report.find("cwd=" + fs::canonical(work).string() + "\n"), std::string::npos) << report;
    EXPECT_NE(report.find("marker=present\n"), std::string::npos) << report;
}

// As the kernel does when the pipe goes before the instance lock.
TEST(SpawnTest, SpawnAfterExitOutwaitsAParentThatClosedEverything) {
    TempDir temp;
    const fs::path script = testing::write_report_script(temp.path());
    const fs::path out = temp.path() / "out.txt";
    const fs::path marker = temp.path() / "gone.txt";
    const pid_t parent = ::fork();
    ASSERT_GE(parent, 0);
    if (parent == 0) {
        const Result<void> started = spawn_after_exit(
            {script,
             {script.string()},
             {"OUT=" + out.string(), "MARKER=" + marker.string(), "PATH=/usr/bin:/bin"},
             temp.path()});
        ::close_range(3, ~0U, 0);
        ::usleep(300 * 1000);
        testing::put(marker, "gone");
        ::_exit(started ? 0 : 2);
    }
    int status = 0;
    ASSERT_EQ(::waitpid(parent, &status, 0), parent);
    ASSERT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 0);
    const std::string report = testing::wait_for_file(out);
    EXPECT_NE(report.find("marker=present\n"), std::string::npos) << report;
}

void exit_in_forked_child() { ::_exit(86); }

void expect_spawn_skips_fork_handlers(Result<void> (*spawn)(const LaunchCommand&), std::string_view mark) {
    TempDir temp;
    const fs::path script = testing::write_report_script(temp.path());
    const fs::path out = temp.path() / "out.txt";
    const pid_t host = ::fork();
    ASSERT_GE(host, 0);
    if (host == 0) {
        ::pthread_atfork(nullptr, nullptr, exit_in_forked_child);
        const Result<void> started = spawn(
            {script,
             {script.string()},
             {"OUT=" + out.string(), "SPAWN_MARK=" + std::string(mark), "PATH=/usr/bin:/bin"},
             temp.path()});
        ::_exit(started ? 0 : 2);
    }
    int status = 0;
    ASSERT_EQ(::waitpid(host, &status, 0), host);
    ASSERT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 0);
    const std::string report = testing::wait_for_file(out);
    EXPECT_NE(report.find("mark=" + std::string(mark) + "\n"), std::string::npos) << report;
}

TEST(SpawnTest, SpawnDetachedSkipsTheParentsForkHandlers) {
    expect_spawn_skips_fork_handlers(spawn_detached, "detached");
}

TEST(SpawnTest, SpawnAfterExitSkipsTheParentsForkHandlers) {
    expect_spawn_skips_fork_handlers(spawn_after_exit, "after-exit");
}

TEST(SpawnTest, ReplaceProcessExecsInPlace) {
    const pid_t child = ::fork();
    ASSERT_GE(child, 0);
    if (child == 0) {
        struct sigaction ignore{};
        ignore.sa_handler = SIG_IGN;
        sigemptyset(&ignore.sa_mask);
        ::sigaction(SIGUSR1, &ignore, nullptr);
        (void)replace_process({"/bin/sh", {"sh", "-c", "kill -USR1 $$; exit 7"}, {}, "/"});
        ::_exit(99);
    }
    int status = 0;
    ASSERT_EQ(::waitpid(child, &status, 0), child);
    ASSERT_TRUE(WIFSIGNALED(status)) << status;
    EXPECT_EQ(WTERMSIG(status), SIGUSR1);
}

TEST(SpawnTest, ReplaceProcessReturnsTheErrorAndRestoresSignals) {
    const pid_t child = ::fork();
    ASSERT_GE(child, 0);
    if (child == 0) {
        struct sigaction ignore{};
        ignore.sa_handler = SIG_IGN;
        sigemptyset(&ignore.sa_mask);
        ::sigaction(SIGUSR1, &ignore, nullptr);
        const Result<void> replaced = replace_process({"/nonexistent/program", {}, {}, {}});
        struct sigaction now{};
        ::sigaction(SIGUSR1, nullptr, &now);
        if (replaced) ::_exit(1);
        if (replaced.error().message.rfind("cannot start /nonexistent/program: ", 0) != 0) ::_exit(2);
        ::_exit(now.sa_handler == SIG_IGN ? 3 : 4);
    }
    int status = 0;
    ASSERT_EQ(::waitpid(child, &status, 0), child);
    ASSERT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 3);
}

}
}
