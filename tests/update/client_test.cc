// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/update/client.h"

#include <fcntl.h>
#include <gtest/gtest.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "../instance/test_support.h"

namespace nightcap::update {
namespace {

namespace fs = std::filesystem;
using instance::testing::put;
using instance::testing::ScopedVariable;
using instance::testing::slurp;
using instance::testing::TempDir;

std::string reference_failure(std::string_view input) {
  std::string failure;
  std::size_t start = 0;
  while (start < input.size()) {
    std::size_t end = input.find('\n', start);
    const bool terminated = end != std::string_view::npos;
    if (!terminated) end = input.size();
    std::string_view line = input.substr(start, end - start);
    if (line.ends_with('\r')) line.remove_suffix(1);
    constexpr std::string_view kPrefix = "[native-updater] ";
    if (line.starts_with(kPrefix)) {
      const std::string_view rest = line.substr(kPrefix.size());
      if (!rest.empty() && !rest.starts_with("warning: ")) failure = std::string(utf8_prefix(rest, 400));
    }
    start = end + 1;
  }
  return failure;
}

std::string failure_of(const std::vector<std::string_view>& chunks) {
  UpdaterOutput output;
  for (const auto chunk : chunks) output.feed(chunk);
  output.finish();
  return output.failure();
}

std::string random_output(std::mt19937& engine) {
  static const std::vector<std::string> kPieces = {
      "[native-updater] ", "warning: ", "boom", "\n", "\r", "\r\n", "x", "[native-updater]", " ", "\xc3\xa9",
      "\xe2\x82\xac", std::string(390, 'a'), std::string(20, 'b'), "[native-updater] warning: careful\n"};
  std::string text;
  const std::size_t count = engine() % 24;
  for (std::size_t i = 0; i < count; ++i) text += kPieces[engine() % kPieces.size()];
  return text;
}

TEST(Utf8PrefixTest, KnownCuts) {
  EXPECT_EQ(utf8_prefix("", 0), "");
  EXPECT_EQ(utf8_prefix("abc", 0), "");
  EXPECT_EQ(utf8_prefix("abc", 2), "ab");
  EXPECT_EQ(utf8_prefix("abc", 3), "abc");
  EXPECT_EQ(utf8_prefix("a\xc3\xa9", 2), "a");
  EXPECT_EQ(utf8_prefix("a\xc3\xa9z", 3), "a\xc3\xa9");
  EXPECT_EQ(utf8_prefix("\xe2\x82\xac\xe2\x82\xac", 4), "\xe2\x82\xac");
  EXPECT_EQ(utf8_prefix("\xe2\x82\xac\xe2\x82\xac", 5), "\xe2\x82\xac");
  EXPECT_EQ(utf8_prefix("\xf0\x9f\x98\x80!", 3), "");
  EXPECT_EQ(utf8_prefix("\x80\x80\x80\x80", 2), "");
}

TEST(Utf8PrefixTest, InvariantsHoldForEveryCutOfARandomCorpus) {
  std::mt19937 engine(7);
  for (int i = 0; i < 400; ++i) {
    std::string text;
    const std::size_t length = engine() % 40;
    while (text.size() < length) text += static_cast<char>(engine() & 0xff);
    for (std::size_t max = 0; max <= text.size() + 2; ++max) {
      const std::string_view prefix = utf8_prefix(text, max);
      ASSERT_LE(prefix.size(), max);
      ASSERT_EQ(std::string_view(text).substr(0, prefix.size()), prefix);
      if (text.size() <= max) {
        ASSERT_EQ(prefix, text);
      } else {
        if (!prefix.empty()) {
          ASSERT_NE(static_cast<unsigned char>(text[prefix.size()]) & 0xC0, 0x80);
        }
        for (std::size_t longer = prefix.size() + 1; longer <= max; ++longer) {
          ASSERT_EQ(static_cast<unsigned char>(text[longer]) & 0xC0, 0x80);
        }
      }
    }
  }
}

TEST(UpdaterOutputTest, TheLastCountingLineWins) {
  EXPECT_EQ(failure_of({"[native-updater] first\n[native-updater] second\n"}), "second");
  EXPECT_EQ(failure_of({"[native-updater] only"}), "only");
  EXPECT_EQ(failure_of({"[native-updater] crlf\r\n"}), "crlf");
  EXPECT_EQ(failure_of({"[native-updater] real\n[native-updater] warning: ignored\n"}), "real");
  EXPECT_EQ(failure_of({"[native-updater] real\n[native-updater] \n"}), "real");
  EXPECT_EQ(failure_of({"[native-updater] real\n[native-updater] \r\n"}), "real");
  EXPECT_EQ(failure_of({"[native-updater] real\nplain line\n"}), "real");
  EXPECT_EQ(failure_of({"[native-updater]x\n [native-updater] y\n[NATIVE-UPDATER] z\n"}), "");
  EXPECT_EQ(failure_of({"[native-updater] warning:no space\n"}), "warning:no space");
  EXPECT_EQ(failure_of({"[native-updater] a\r\r\n"}), "a\r");
  EXPECT_EQ(failure_of({}), "");
}

TEST(UpdaterOutputTest, LongLinesAreCutAtACharacterBoundary) {
  const std::string long_reason = std::string(399, 'x') + "\xc3\xa9" + std::string(5000, 'y');
  EXPECT_EQ(failure_of({"[native-updater] " + long_reason + "\r\n"}), std::string(399, 'x'));
  EXPECT_EQ(failure_of({"[native-updater] " + std::string(400, 'z') + "\r\n"}), std::string(400, 'z'));
  EXPECT_EQ(failure_of({"[native-updater] " + std::string(401, 'z') + "\r"}), std::string(400, 'z'));
}

TEST(UpdaterOutputTest, FinishCompletesTheLastLineOnce) {
  UpdaterOutput output;
  output.feed("[native-updater] tail");
  EXPECT_EQ(output.failure(), "");
  output.finish();
  EXPECT_EQ(output.failure(), "tail");
  output.finish();
  EXPECT_EQ(output.failure(), "tail");
  output.feed("[native-updater] warning: later\n");
  output.finish();
  EXPECT_EQ(output.failure(), "tail");
}

TEST(UpdaterOutputTest, EverySplitOfShortInputsGivesTheSameFailure) {
  const std::vector<std::string> inputs = {
      "[native-updater] a\n[native-updater] warning: b\r\n[native-updater] c\r",
      "[native-updater] \xc3\xa9t\xc3\xa9\n\r\n[native-updater] \r\n",
      "x\n[native-updater] warning: \n[native-updater] w\n",
  };
  for (const std::string& input : inputs) {
    const std::string expected = reference_failure(input);
    ASSERT_EQ(failure_of({input}), expected);
    for (std::size_t first = 0; first <= input.size(); ++first) {
      for (std::size_t second = first; second <= input.size(); ++second) {
        const std::string_view text(input);
        ASSERT_EQ(failure_of({text.substr(0, first), text.substr(first, second - first), text.substr(second)}),
                  expected)
            << first << " " << second;
      }
    }
    std::vector<std::string_view> bytes;
    for (std::size_t i = 0; i < input.size(); ++i) bytes.push_back(std::string_view(input).substr(i, 1));
    EXPECT_EQ(failure_of(bytes), expected);
  }
}

TEST(UpdaterOutputTest, RandomInputsMatchTheReferenceUnderRandomChunking) {
  std::mt19937 engine(1118);
  for (int i = 0; i < 1500; ++i) {
    const std::string input = random_output(engine);
    const std::string expected = reference_failure(input);
    for (int split = 0; split < 4; ++split) {
      std::vector<std::string_view> chunks;
      std::size_t at = 0;
      while (at < input.size()) {
        const std::size_t size = std::min<std::size_t>(input.size() - at, engine() % 600);
        chunks.push_back(std::string_view(input).substr(at, size));
        at += size;
      }
      ASSERT_EQ(failure_of(chunks), expected) << i;
    }
  }
}

TEST(DescribeUpdateFailureTest, Rules) {
  EXPECT_EQ(describe_update_failure(""), "");
  EXPECT_EQ(describe_update_failure("disk full"), "Disk full");
  EXPECT_EQ(describe_update_failure("Already upper"), "Already upper");
  EXPECT_EQ(describe_update_failure("\xc3\xa9t\xc3\xa9"), "\xc3\xa9t\xc3\xa9");
  EXPECT_EQ(describe_update_failure("no Roblox payload could be installed; disk full"), "Disk full");
  EXPECT_EQ(describe_update_failure("no Roblox payload could be installed; "), "");
  EXPECT_EQ(describe_update_failure("Roblox 1.2 could not be prepared: bad hash"), "Bad hash");
  EXPECT_EQ(describe_update_failure("Roblox 1.2 could not be prepared: a could not be prepared: b"),
            "A could not be prepared: b");
  EXPECT_EQ(describe_update_failure("roblox 1.2 could not be prepared: bad hash"),
            "Roblox 1.2 could not be prepared: bad hash");
  EXPECT_EQ(describe_update_failure("Roblox 1.2 failed"), "Roblox 1.2 failed");
  EXPECT_EQ(describe_update_failure("no Roblox payload could be installed; Roblox 9 could not be prepared: "
                                    "hash mismatch; a; see Updates in the FAQ"),
            "See Updates in the FAQ.\n\nDetails: hash mismatch; a");
  EXPECT_EQ(describe_update_failure("x; see in the FAQ"), "See in the FAQ.\n\nDetails: x");
  EXPECT_EQ(describe_update_failure("see Updates in the FAQ"), "See Updates in the FAQ");
  EXPECT_EQ(describe_update_failure("x; see the FAQ."), "X; see the FAQ.");
  EXPECT_EQ(describe_update_failure("; in the FAQ"), "In the FAQ.\n\nDetails: ");
}

TEST(DescribeUpdateFailureTest, IsTotal) {
  std::mt19937 engine(99);
  for (int i = 0; i < 2000; ++i) {
    std::string text;
    const std::size_t length = engine() % 32;
    while (text.size() < length) text += static_cast<char>(engine() & 0xff);
    (void)describe_update_failure(text);
  }
}

int status_of_child(int code, int signal_number) {
  const pid_t pid = ::fork();
  if (pid == 0) {
    if (signal_number != 0) {
      ::signal(signal_number, SIG_DFL);
      ::raise(signal_number);
    }
    ::_exit(code);
  }
  int status = 0;
  while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
  }
  return status;
}

TEST(ExitDetailsTest, FromRealChildren) {
  EXPECT_EQ(exit_details(status_of_child(0, 0), ""), "");
  EXPECT_EQ(exit_details(status_of_child(0, 0), "ignored"), "");
  EXPECT_EQ(exit_details(status_of_child(3, 0), "disk full"), "disk full");
  EXPECT_EQ(exit_details(status_of_child(3, 0), ""), "the updater exited with status 3 without reporting a reason");
  EXPECT_EQ(exit_details(status_of_child(255, 0), ""),
            "the updater exited with status 255 without reporting a reason");
  const std::string kill_name = ::strsignal(SIGKILL);
  EXPECT_EQ(exit_details(status_of_child(0, SIGKILL), ""),
            "the updater was killed by signal 9 (" + kill_name + ") before it reported a reason");
  EXPECT_EQ(exit_details(status_of_child(0, SIGKILL), "disk full"),
            "disk full; then the updater was killed by signal 9 (" + kill_name + ")");
  const std::string term_name = ::strsignal(SIGTERM);
  EXPECT_EQ(exit_details(status_of_child(0, SIGTERM), ""),
            "the updater was killed by signal 15 (" + term_name + ") before it reported a reason");
}

class MapEnvironment final : public runtime::Environment {
 public:
  explicit MapEnvironment(std::map<std::string, std::string, std::less<>> values = {}) : values_(std::move(values)) {}
  std::optional<std::string> Get(std::string_view name) const override {
    const auto found = values_.find(name);
    if (found == values_.end()) return std::nullopt;
    return found->second;
  }

 private:
  std::map<std::string, std::string, std::less<>> values_;
};

constexpr const char* kFakeUpdater =
    "#!/bin/sh\n"
    "if [ -n \"$FAKE_RUNS\" ]; then\n"
    "  printf '%s|%s|%s|%s|%s\\n' \"$*\" \"$NIGHTCAP_UPDATE_PARENT_PID\" \"$NIGHTCAP_DATA_ROOT\" "
    "\"$$\" \"$(cut -d' ' -f19 /proc/$$/stat)\" >> \"$FAKE_RUNS\"\n"
    "fi\n"
    "if [ -n \"$FAKE_OUT\" ]; then\n"
    "  {\n"
    "    for argument in \"$@\"; do printf 'arg=%s\\n' \"$argument\"; done\n"
    "    printf 'config=%s\\n' \"$NIGHTCAP_CONFIG_ROOT\"\n"
    "    printf 'data=%s\\n' \"$NIGHTCAP_DATA_ROOT\"\n"
    "    printf 'cache=%s\\n' \"$NIGHTCAP_CACHE_ROOT\"\n"
    "    printf 'state=%s\\n' \"$NIGHTCAP_STATE_ROOT\"\n"
    "    printf 'progress=%s\\n' \"${NIGHTCAP_UPDATE_PROGRESS_FD-unset}\"\n"
    "    printf 'parent=%s\\n' \"${NIGHTCAP_UPDATE_PARENT_PID-unset}\"\n"
    "    printf 'config_entries=%s\\n' \"$(env | grep -c '^NIGHTCAP_CONFIG_ROOT=')\"\n"
    "    printf 'progress_entries=%s\\n' \"$(env | grep -c '^NIGHTCAP_UPDATE_PROGRESS_FD=')\"\n"
    "    if [ -n \"$NIGHTCAP_UPDATE_PROGRESS_FD\" ] && [ -e /proc/$$/fd/$NIGHTCAP_UPDATE_PROGRESS_FD ]; then\n"
    "      echo progress_open=yes\n"
    "    fi\n"
    "    ls -l /proc/$$/fd | awk 'NF >= 11 { print \"fd=\" $9 \" \" $11 }'\n"
    "  } > \"$FAKE_OUT.tmp\"\n"
    "  mv \"$FAKE_OUT.tmp\" \"$FAKE_OUT\"\n"
    "fi\n"
    "if [ -n \"$NIGHTCAP_UPDATE_PROGRESS_FD\" ]; then printf 'Pchecking' >&$NIGHTCAP_UPDATE_PROGRESS_FD; fi\n"
    "if [ -n \"$FAKE_STDERR\" ]; then printf '%b' \"$FAKE_STDERR\" >&2; fi\n"
    "if [ -n \"$FAKE_BIG\" ]; then head -c \"$FAKE_BIG\" /dev/zero | tr '\\000' 'z' >&2; fi\n"
    "if [ -n \"$FAKE_IGNORE_TERM\" ]; then trap '' TERM; fi\n"
    "if [ -n \"$FAKE_PID\" ]; then echo $$ > \"$FAKE_PID.tmp\"; mv \"$FAKE_PID.tmp\" \"$FAKE_PID\"; fi\n"
    "if [ -n \"$FAKE_SLEEP\" ]; then exec sleep \"$FAKE_SLEEP\"; fi\n"
    "if [ -n \"$FAKE_SIGNAL\" ]; then kill -\"$FAKE_SIGNAL\" $$; fi\n"
    "exit \"${FAKE_EXIT:-0}\"\n";

constexpr const char* kFakeProgressHelper =
    "#!/bin/sh\n"
    "printf '%s\\n' \"$*\" > \"$PROGRESS_OUT.args\"\n"
    "cat > \"$PROGRESS_OUT.tmp\"\n"
    "mv \"$PROGRESS_OUT.tmp\" \"$PROGRESS_OUT\"\n";

fs::path write_script(const fs::path& path, std::string_view text) {
  put(path, text);
  fs::permissions(path, fs::perms::owner_all);
  return path;
}

std::map<std::string, std::string> read_report(const fs::path& path) {
  std::map<std::string, std::string> values;
  const std::string text = slurp(path);
  std::size_t start = 0;
  while (start < text.size()) {
    std::size_t end = text.find('\n', start);
    if (end == std::string::npos) end = text.size();
    const std::string line = text.substr(start, end - start);
    const std::size_t equals = line.find('=');
    if (equals != std::string::npos) {
      std::string& value = values[line.substr(0, equals)];
      value += value.empty() ? line.substr(equals + 1) : "\n" + line.substr(equals + 1);
    }
    start = end + 1;
  }
  return values;
}

class UpdaterProcessTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_FALSE(directory_.path().empty());
    updater_ = write_script(directory_.path() / "fake-updater", kFakeUpdater);
    report_ = directory_.path() / "report";
    const fs::path roots = directory_.path() / "roots";
    paths_ = runtime::Paths::FromEnvironment(MapEnvironment({{"HOME", directory_.path().string()},
                                                             {"NIGHTCAP_CONFIG_ROOT", (roots / "config").string()},
                                                             {"NIGHTCAP_DATA_ROOT", (roots / "data").string()},
                                                             {"NIGHTCAP_CACHE_ROOT", (roots / "cache").string()},
                                                             {"NIGHTCAP_STATE_ROOT", (roots / "state").string()}}));
    for (const char* name :
         {"DISPLAY", "WAYLAND_DISPLAY", "NIGHTCAP_SKIP_UPDATE_CHECK", "NIGHTCAP_ISOLATED_CANARY", "NIGHTCAP_HEADLESS",
          "NIGHTCAP_DISABLE_UPDATE_PROGRESS", "NIGHTCAP_DISABLE_FAILURE_DIALOG", "NIGHTCAP_PROJECT_ROOT",
          "NIGHTCAP_UPDATE_PROGRESS_HELPER", "NIGHTCAP_UPDATE_PARENT_PID", "FAKE_RUNS", "FAKE_STDERR", "FAKE_BIG",
          "FAKE_PID", "FAKE_IGNORE_TERM", "FAKE_SLEEP", "FAKE_SIGNAL", "FAKE_EXIT", "PROGRESS_OUT"}) {
      set(name, std::nullopt);
    }
    set("NIGHTCAP_UPDATE_HELPER", updater_.string());
    set("FAKE_OUT", report_.string());
    set("NIGHTCAP_CONFIG_ROOT", "/inherited/config");
    set("NIGHTCAP_DATA_ROOT", "/inherited/data");
    set("NIGHTCAP_UPDATE_PROGRESS_FD", "77");
  }

  void set(const char* name, std::optional<std::string> value) {
    variables_.push_back(std::make_unique<ScopedVariable>(name, std::move(value)));
  }

  Result<bool> run() { return run_startup_update(runtime::ProcessEnvironment(), paths_); }

  TempDir directory_;
  fs::path updater_;
  fs::path report_;
  runtime::Paths paths_;
  std::vector<std::unique_ptr<ScopedVariable>> variables_;
};

TEST_F(UpdaterProcessTest, TheSkipVariableRunsNothing) {
  set("NIGHTCAP_SKIP_UPDATE_CHECK", "1");
  EXPECT_EQ(run(), false);
  EXPECT_FALSE(fs::exists(report_));
  for (const char* off : {"", "0"}) {
    set("NIGHTCAP_SKIP_UPDATE_CHECK", off);
    EXPECT_EQ(run(), true) << off;
  }
}

TEST_F(UpdaterProcessTest, AMissingOrUnusableUpdaterIsNotRun) {
  for (const std::string& helper :
       {(directory_.path() / "missing").string(), std::string(""), std::string("fake-updater")}) {
    set("NIGHTCAP_UPDATE_HELPER", helper);
    EXPECT_EQ(run(), false) << helper;
  }
  const fs::path plain = directory_.path() / "not-executable";
  put(plain, kFakeUpdater);
  set("NIGHTCAP_UPDATE_HELPER", plain.string());
  EXPECT_EQ(run(), false);
  const fs::path link = directory_.path() / "link";
  fs::create_symlink(updater_, link);
  set("NIGHTCAP_UPDATE_HELPER", link.string());
  EXPECT_EQ(run(), false);
  set("NIGHTCAP_UPDATE_HELPER", directory_.path().string());
  EXPECT_EQ(run(), false);
  EXPECT_FALSE(fs::exists(report_));
}

TEST_F(UpdaterProcessTest, TheProjectRootIsSearchedWithoutFallback) {
  set("NIGHTCAP_UPDATE_HELPER", std::nullopt);
  const fs::path root = directory_.path() / "project";
  set("NIGHTCAP_PROJECT_ROOT", root.string());
  EXPECT_EQ(run(), false);
  fs::create_directories(root / "bin");
  write_script(root / "bin" / "nightcap-updater", kFakeUpdater);
  set("FAKE_EXIT", "0");
  EXPECT_EQ(run(), true);
  EXPECT_TRUE(fs::exists(report_));
  fs::remove(report_);
  fs::create_directories(root / "build" / "tools" / "update");
  write_script(root / "build" / "tools" / "update" / "nightcap-updater", "#!/bin/sh\nexit 7\n");
  EXPECT_FALSE(run());
  EXPECT_FALSE(fs::exists(report_));
  set("NIGHTCAP_PROJECT_ROOT", "relative/project");
  EXPECT_EQ(run(), false);
  set("NIGHTCAP_UPDATE_HELPER", updater_.string());
  set("NIGHTCAP_PROJECT_ROOT", root.string());
  EXPECT_EQ(run(), true);
}

TEST_F(UpdaterProcessTest, SuccessPassesTheRootsAndNoProgressChannel) {
  ASSERT_EQ(run(), true);
  auto report = read_report(report_);
  EXPECT_EQ(report["arg"], "update\n--startup-preflight");
  EXPECT_EQ(report["config"], paths_.config_root().string());
  EXPECT_EQ(report["data"], paths_.data_root().string());
  EXPECT_EQ(report["cache"], paths_.cache_root().string());
  EXPECT_EQ(report["state"], paths_.state_root().string());
  EXPECT_EQ(report["config_entries"], "1");
  EXPECT_EQ(report["progress"], "unset");
  EXPECT_EQ(report["progress_entries"], "0");
  EXPECT_EQ(report["parent"], "unset");
}

TEST_F(UpdaterProcessTest, WithoutAStderrPipeTheUpdaterStillRuns) {
  const pid_t child = ::fork();
  ASSERT_GE(child, 0);
  if (child == 0) {
    const rlimit limit{64, 64};
    if (::setrlimit(RLIMIT_NOFILE, &limit) != 0) ::_exit(2);
    while (::fcntl(0, F_DUPFD_CLOEXEC, 0) >= 0) {
    }
    int probe[2];
    if (::pipe2(probe, O_CLOEXEC) == 0) ::_exit(3);
    const auto result = run();
    ::_exit(result && *result ? 0 : 1);
  }
  int status = 0;
  ASSERT_EQ(::waitpid(child, &status, 0), child);
  ASSERT_TRUE(WIFEXITED(status));
  EXPECT_EQ(WEXITSTATUS(status), 0);
  EXPECT_EQ(read_report(report_)["arg"], "update\n--startup-preflight");
}

TEST_F(UpdaterProcessTest, StderrIsCopiedUnchangedAndParsedForTheFailure) {
  set("FAKE_STDERR", "progress\\n[native-updater] payload hash mismatch\\r\\n[native-updater] warning: slow\\n");
  set("FAKE_EXIT", "4");
  ::testing::internal::CaptureStderr();
  const auto result = run();
  const std::string copied = ::testing::internal::GetCapturedStderr();
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message, "payload hash mismatch");
  EXPECT_EQ(copied, "progress\n[native-updater] payload hash mismatch\r\n[native-updater] warning: slow\n");
}

TEST_F(UpdaterProcessTest, AFailureWithoutAReasonNamesTheStatus) {
  set("FAKE_STDERR", "[native-updater] warning: only a warning\\n");
  set("FAKE_EXIT", "9");
  ::testing::internal::CaptureStderr();
  const auto result = run();
  (void)::testing::internal::GetCapturedStderr();
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message, "the updater exited with status 9 without reporting a reason");
}

TEST_F(UpdaterProcessTest, AKilledUpdaterNamesTheSignal) {
  set("FAKE_SIGNAL", "KILL");
  const auto silent = run();
  ASSERT_FALSE(silent);
  EXPECT_EQ(silent.error().message, "the updater was killed by signal 9 (" + std::string(::strsignal(SIGKILL)) +
                                        ") before it reported a reason");
  set("FAKE_STDERR", "[native-updater] disk full");
  ::testing::internal::CaptureStderr();
  const auto reported = run();
  (void)::testing::internal::GetCapturedStderr();
  ASSERT_FALSE(reported);
  EXPECT_EQ(reported.error().message,
            "disk full; then the updater was killed by signal 9 (" + std::string(::strsignal(SIGKILL)) + ")");
}

TEST_F(UpdaterProcessTest, LargeStderrDoesNotDeadlock) {
  set("FAKE_BIG", "300000");
  set("FAKE_STDERR", "\\n[native-updater] after the flood\\n");
  set("FAKE_EXIT", "1");
  ::testing::internal::CaptureStderr();
  const auto result = run();
  const std::string copied = ::testing::internal::GetCapturedStderr();
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message, "after the flood");
  EXPECT_EQ(copied, "\n[native-updater] after the flood\n" + std::string(300000, 'z'));
}

TEST_F(UpdaterProcessTest, ProgressStaysOffWhenDisabledOrWithoutADisplay) {
  const fs::path helper = write_script(directory_.path() / "progress-helper", kFakeProgressHelper);
  const fs::path packets = directory_.path() / "packets";
  set("NIGHTCAP_UPDATE_PROGRESS_HELPER", helper.string());
  set("PROGRESS_OUT", packets.string());
  ASSERT_EQ(run(), true);
  EXPECT_EQ(read_report(report_)["progress"], "unset");
  set("DISPLAY", ":99");
  for (const char* name : {"NIGHTCAP_DISABLE_UPDATE_PROGRESS", "NIGHTCAP_DISABLE_FAILURE_DIALOG",
                           "NIGHTCAP_ISOLATED_CANARY", "NIGHTCAP_HEADLESS"}) {
    set(name, "1");
    ASSERT_EQ(run(), true) << name;
    EXPECT_EQ(read_report(report_)["progress"], "unset") << name;
    set(name, std::nullopt);
  }
  set("DISPLAY", "");
  set("WAYLAND_DISPLAY", "");
  ASSERT_EQ(run(), true);
  EXPECT_EQ(read_report(report_)["progress"], "unset");
  EXPECT_FALSE(fs::exists(packets));
}

TEST_F(UpdaterProcessTest, AProgressHelperReceivesTheUpdatesAndTheFinish) {
  const fs::path helper = write_script(directory_.path() / "progress-helper", kFakeProgressHelper);
  const fs::path packets = directory_.path() / "packets";
  set("NIGHTCAP_UPDATE_PROGRESS_HELPER", helper.string());
  set("PROGRESS_OUT", packets.string());
  set("WAYLAND_DISPLAY", "wayland-test");
  ASSERT_EQ(run(), true);
  EXPECT_EQ(slurp(packets), "PcheckingS");
  EXPECT_EQ(slurp(fs::path(packets.string() + ".args")), "--progress-monitor\n");
  auto report = read_report(report_);
  ASSERT_NE(report["progress"], "unset");
  EXPECT_GT(std::stoi(report["progress"]), 2);
  EXPECT_EQ(report["progress_open"], "yes");
  EXPECT_EQ(report["progress_entries"], "1");
  std::map<std::string, std::string> targets;
  std::istringstream lines(report["fd"]);
  for (std::string number, target; lines >> number >> target;) targets[number] = target;
  ASSERT_TRUE(targets.contains("2")) << report["fd"];
  ASSERT_TRUE(targets.contains(report["progress"])) << report["fd"];
  EXPECT_TRUE(targets[report["progress"]].starts_with("socket:"));
  for (const auto& [number, target] : targets) {
    if (number != "2") {
      EXPECT_NE(target, targets["2"]) << number;
    }
    if (number != report["progress"]) {
      EXPECT_FALSE(target.starts_with("socket:")) << number;
    }
  }
}

TEST_F(UpdaterProcessTest, AFailedUpdateStillFinishesTheProgressWindow) {
  const fs::path helper = write_script(directory_.path() / "progress-helper", kFakeProgressHelper);
  const fs::path packets = directory_.path() / "packets";
  set("NIGHTCAP_UPDATE_PROGRESS_HELPER", helper.string());
  set("PROGRESS_OUT", packets.string());
  set("DISPLAY", ":99");
  set("FAKE_EXIT", "2");
  EXPECT_FALSE(run());
  EXPECT_EQ(slurp(packets), "PcheckingS");
}

class ActiveClientTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_FALSE(directory_.path().empty());
    paths_ = runtime::Paths::FromEnvironment(
        MapEnvironment({{"HOME", directory_.path().string()},
                        {"NIGHTCAP_DATA_ROOT", (directory_.path() / "data").string()}}));
    fs::create_directories(paths_.data_root());
  }

  fs::path executable(const std::string& id) {
    return paths_.data_root() / "payloads" / id / "RobloxPlayer.app" / "Contents" / "MacOS" / "RobloxPlayer";
  }

  void install(const std::string& id) {
    fs::create_directories(executable(id).parent_path());
    put(executable(id), "binary");
  }

  void current(std::string_view json) { put(paths_.data_root() / "current.json", json); }

  TempDir directory_;
  runtime::Paths paths_;
};

TEST_F(ActiveClientTest, FindsTheCurrentPayload) {
  install("version-abc");
  current(R"({"payload_id":"version-abc","other":1})");
  EXPECT_EQ(active_client_executable(paths_), executable("version-abc"));
}

TEST_F(ActiveClientTest, AMissingOrMalformedStateFindsNothing) {
  install("v");
  EXPECT_EQ(active_client_executable(paths_), fs::path());
  for (const char* json : {"", "[]", "\"v\"", "{", "{}", R"({"payload_id":1})", R"({"payload_id":null})",
                           R"({"payload_id":["v"]})", R"({"Payload_id":"v"})"}) {
    current(json);
    EXPECT_EQ(active_client_executable(paths_), fs::path()) << json;
  }
}

TEST_F(ActiveClientTest, UnsafeIdsFindNothing) {
  install("v");
  fs::create_directories(paths_.data_root() / "payloads" / "RobloxPlayer.app" / "Contents" / "MacOS");
  put(paths_.data_root() / "payloads" / "RobloxPlayer.app" / "Contents" / "MacOS" / "RobloxPlayer", "x");
  for (const char* json : {R"({"payload_id":""})", R"({"payload_id":"."})", R"({"payload_id":".."})",
                           R"({"payload_id":"../payloads/v"})", R"({"payload_id":"v/"})",
                           R"({"payload_id":"v\u0000"})"}) {
    current(json);
    EXPECT_EQ(active_client_executable(paths_), fs::path()) << json;
  }
}

TEST_F(ActiveClientTest, TheExecutableMustBeARegularFile) {
  current(R"({"payload_id":"v"})");
  EXPECT_EQ(active_client_executable(paths_), fs::path());
  fs::create_directories(executable("v"));
  EXPECT_EQ(active_client_executable(paths_), fs::path());
  fs::remove(executable("v"));
  put(executable("v"), "binary");
  EXPECT_EQ(active_client_executable(paths_), executable("v"));
}

int thread_count() {
  int count = 0;
  for (const auto& entry : fs::directory_iterator("/proc/self/task")) {
    (void)entry;
    ++count;
  }
  return count;
}

template <typename Condition>
bool eventually(Condition condition, std::chrono::milliseconds wait = std::chrono::seconds(20)) {
  const auto deadline = std::chrono::steady_clock::now() + wait;
  while (!condition()) {
    if (std::chrono::steady_clock::now() >= deadline) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return true;
}

std::vector<std::vector<std::string>> run_lines(const fs::path& path) {
  std::vector<std::vector<std::string>> lines;
  std::istringstream input(slurp(path));
  for (std::string line; std::getline(input, line);) {
    std::vector<std::string> fields;
    std::size_t start = 0;
    for (std::size_t bar = line.find('|'); bar != std::string::npos; bar = line.find('|', start)) {
      fields.push_back(line.substr(start, bar - start));
      start = bar + 1;
    }
    fields.push_back(line.substr(start));
    lines.push_back(fields);
  }
  return lines;
}

bool process_gone(pid_t pid) { return ::kill(pid, 0) != 0 && errno == ESRCH; }

pid_t read_pid(const fs::path& path) {
  const std::string text = slurp(path);
  return text.empty() ? -1 : static_cast<pid_t>(std::stol(text));
}

class BackgroundUpdateTest : public UpdaterProcessTest {
 protected:
  void SetUp() override {
    UpdaterProcessTest::SetUp();
    runs_file_ = directory_.path() / "runs";
    pid_file_ = directory_.path() / "pid";
    set("FAKE_OUT", std::nullopt);
    set("FAKE_RUNS", runs_file_.string());
  }

  fs::path runs_file_;
  fs::path pid_file_;
};

TEST_F(BackgroundUpdateTest, RunsRepeatedlyAtLowPriorityWithTheRoots) {
  errno = 0;
  const int own_nice = ::getpriority(PRIO_PROCESS, 0);
  ASSERT_EQ(errno, 0);
  const int threads = thread_count();
  ::testing::internal::CaptureStderr();
  BackgroundUpdate background;
  background.start(runtime::ProcessEnvironment(), paths_, {std::chrono::milliseconds(0), std::chrono::milliseconds(50)});
  const bool three = eventually([&] { return background.runs() >= 3; });
  background.stop();
  const std::string log = ::testing::internal::GetCapturedStderr();
  ASSERT_TRUE(three);
  const auto lines = run_lines(runs_file_);
  ASSERT_GE(lines.size(), 3u);
  EXPECT_EQ(static_cast<int>(lines.size()), background.runs());
  for (const auto& fields : lines) {
    ASSERT_EQ(fields.size(), 5u);
    EXPECT_EQ(fields[0], "update --download-only");
    EXPECT_EQ(fields[1], std::to_string(::getpid()));
    EXPECT_EQ(fields[2], paths_.data_root().string());
    EXPECT_GE(std::stoi(fields[4]), std::min(own_nice + 10, 19));
  }
  std::size_t logged = 0;
  for (std::size_t at = log.find("  [update] background check took "); at != std::string::npos;
       at = log.find("  [update] background check took ", at + 1)) {
    ++logged;
  }
  EXPECT_EQ(logged, lines.size());
  EXPECT_NE(log.find(" s CPU, peak "), std::string::npos);
  EXPECT_NE(log.find(" MiB, status 0\n"), std::string::npos);
  EXPECT_TRUE(eventually([&] { return thread_count() == threads; }));
}

TEST_F(BackgroundUpdateTest, StopDuringALongFirstWaitIsPrompt) {
  BackgroundUpdate background;
  background.start(runtime::ProcessEnvironment(), paths_, {std::chrono::hours(1), std::chrono::hours(1)});
  const auto started = std::chrono::steady_clock::now();
  background.stop();
  EXPECT_LT(std::chrono::steady_clock::now() - started, std::chrono::seconds(1));
  EXPECT_EQ(background.runs(), 0);
  EXPECT_FALSE(fs::exists(runs_file_));
}

TEST_F(BackgroundUpdateTest, StopEndsARunningCheck) {
  set("FAKE_SLEEP", "60");
  set("FAKE_PID", pid_file_.string());
  ::testing::internal::CaptureStderr();
  BackgroundUpdate background;
  background.start(runtime::ProcessEnvironment(), paths_, {std::chrono::milliseconds(0), std::chrono::hours(1)});
  const bool running = eventually([&] { return fs::exists(pid_file_); });
  const auto started = std::chrono::steady_clock::now();
  background.stop();
  const auto took = std::chrono::steady_clock::now() - started;
  const std::string log = ::testing::internal::GetCapturedStderr();
  ASSERT_TRUE(running);
  EXPECT_LT(took, std::chrono::seconds(2));
  EXPECT_TRUE(process_gone(read_pid(pid_file_)));
  EXPECT_EQ(background.runs(), 1);
  EXPECT_NE(log.find("status -1\n"), std::string::npos) << log;
}

TEST_F(BackgroundUpdateTest, StopKillsACheckThatIgnoresTerm) {
  set("FAKE_SLEEP", "60");
  set("FAKE_IGNORE_TERM", "1");
  set("FAKE_PID", pid_file_.string());
  ::testing::internal::CaptureStderr();
  BackgroundUpdate background;
  background.start(runtime::ProcessEnvironment(), paths_, {std::chrono::milliseconds(0), std::chrono::hours(1)});
  const bool running = eventually([&] { return fs::exists(pid_file_); });
  const auto started = std::chrono::steady_clock::now();
  background.stop();
  const auto took = std::chrono::steady_clock::now() - started;
  (void)::testing::internal::GetCapturedStderr();
  ASSERT_TRUE(running);
  EXPECT_GE(took, std::chrono::milliseconds(4900));
  EXPECT_LT(took, std::chrono::seconds(8));
  EXPECT_TRUE(process_gone(read_pid(pid_file_)));
}

TEST_F(BackgroundUpdateTest, DisablingConditionsStartNothing) {
  const int threads = thread_count();
  const auto expect_nothing = [&](BackgroundSchedule schedule, const std::string& what) {
    BackgroundUpdate background;
    background.start(runtime::ProcessEnvironment(), paths_, schedule);
    EXPECT_EQ(thread_count(), threads) << what;
    background.stop();
    EXPECT_EQ(background.runs(), 0) << what;
  };
  const BackgroundSchedule fast{std::chrono::milliseconds(0), std::chrono::milliseconds(50)};
  expect_nothing({std::chrono::milliseconds(-1), std::chrono::milliseconds(50)}, "negative first");
  expect_nothing({std::chrono::milliseconds(0), std::chrono::milliseconds(0)}, "zero every");
  expect_nothing({std::chrono::milliseconds(0), std::chrono::milliseconds(-5)}, "negative every");
  set("NIGHTCAP_SKIP_UPDATE_CHECK", "1");
  expect_nothing(fast, "skip");
  set("NIGHTCAP_SKIP_UPDATE_CHECK", std::nullopt);
  set("NIGHTCAP_ISOLATED_CANARY", "yes");
  expect_nothing(fast, "canary");
  set("NIGHTCAP_ISOLATED_CANARY", "0");
  set("NIGHTCAP_UPDATE_HELPER", (directory_.path() / "missing").string());
  expect_nothing(fast, "no updater");
  EXPECT_FALSE(fs::exists(runs_file_));
}

TEST_F(BackgroundUpdateTest, StartTwiceStartsOneWorkerAndStopIsIdempotent) {
  const int threads = thread_count();
  BackgroundUpdate idle;
  idle.stop();
  idle.stop();
  {
    BackgroundUpdate background;
    const BackgroundSchedule schedule{std::chrono::hours(1), std::chrono::hours(1)};
    background.start(runtime::ProcessEnvironment(), paths_, schedule);
    background.start(runtime::ProcessEnvironment(), paths_, schedule);
    EXPECT_EQ(thread_count(), threads + 1);
    background.stop();
    background.stop();
    EXPECT_TRUE(eventually([&] { return thread_count() == threads; }));
    background.start(runtime::ProcessEnvironment(), paths_, schedule);
    EXPECT_EQ(thread_count(), threads + 1);
  }
  EXPECT_TRUE(eventually([&] { return thread_count() == threads; }));
}

}
}
