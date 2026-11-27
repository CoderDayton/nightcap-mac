// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "diagnostics/log_writer.h"

#include <fcntl.h>
#include <unistd.h>

#include <gtest/gtest.h>

#include <chrono>
#include <future>
#include <random>
#include <string>
#include <thread>

#include "nightcap/diagnostics/session_log.h"
#include "nightcap/runtime/text_file.h"
#include "support/scratch.h"

namespace nightcap::diagnostics {
namespace {

using nightcap::test_support::ReadFile;
using nightcap::test_support::ScratchDir;

class Writer {
 public:
  // With terminal_read, stdout is a pipe whose read end the test holds.
  explicit Writer(std::uint64_t cap = kSessionLogByteCap, int* terminal_read = nullptr) {
    EXPECT_EQ(::pipe2(out_, O_CLOEXEC), 0);
    EXPECT_EQ(::pipe2(err_, O_CLOEXEC), 0);
    fds_.stdout_in = out_[0];
    fds_.stderr_in = err_[0];
    if (terminal_read != nullptr) {
      int terminal[2] = {-1, -1};
      EXPECT_EQ(::pipe2(terminal, O_CLOEXEC), 0);
      *terminal_read = terminal[0];
      fds_.stdout_out = terminal[1];
    } else {
      fds_.stdout_out = open_file("stdout");
    }
    fds_.stderr_out = open_file("stderr");
    fds_.file = open_file("log");
    thread_ = std::thread([this, cap] { RunLogWriterLoop(fds_, cap); });
  }
  ~Writer() { Finish(); }

  void Out(std::string_view text) { ASSERT_TRUE(runtime::WriteAll(out_[1], text)); }
  void Err(std::string_view text) { ASSERT_TRUE(runtime::WriteAll(err_[1], text)); }

  void Finish() {
    if (!thread_.joinable()) return;
    ::close(out_[1]);
    ::close(err_[1]);
    thread_.join();
    for (const int fd : {out_[0], err_[0], fds_.stdout_out, fds_.stderr_out, fds_.file}) ::close(fd);
  }

  std::string Log() const { return ReadFile(dir_.path() / "log"); }
  std::string Stdout() const { return ReadFile(dir_.path() / "stdout"); }

 private:
  int open_file(const char* name) {
    return ::open((dir_.path() / name).c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  }

  ScratchDir dir_;
  int out_[2] = {-1, -1};
  int err_[2] = {-1, -1};
  LogWriterFds fds_;
  std::thread thread_;
};

TEST(LogWriterTest, RedactsALinkSplitAcrossWrites) {
  Writer writer;
  writer.Out("openURLs:roblox-player:1+gameinfo:SEC");
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  writer.Out("RET+launchmode:play\n");
  writer.Err("Argument 2 = gameinfo:SECRET\n");
  writer.Out("last line");
  writer.Finish();
  const std::string log = writer.Log();
  EXPECT_NE(log.find("openURLs:roblox-player:[redacted]\n"), std::string::npos) << log;
  EXPECT_NE(log.find("Argument 2 = gameinfo:[redacted]"), std::string::npos) << log;
  EXPECT_NE(log.find("last line"), std::string::npos);
  EXPECT_EQ(log.find("SECRET"), std::string::npos);
  EXPECT_EQ(writer.Stdout(), "openURLs:roblox-player:1+gameinfo:SECRET+launchmode:play\nlast line");
}

TEST(LogWriterTest, StopsAtTheCapWithOneLine) {
  Writer writer(200);
  for (int i = 0; i < 50; ++i) writer.Out("line " + std::to_string(i) + " of chatter\n");
  writer.Finish();
  const std::string log = writer.Log();
  EXPECT_LE(log.size(), 200 + kLogTruncatedLine.size());
  ASSERT_GE(log.size(), kLogTruncatedLine.size());
  EXPECT_EQ(log.substr(log.size() - kLogTruncatedLine.size()), kLogTruncatedLine);
  EXPECT_EQ(log.find(kLogTruncatedLine), log.size() - kLogTruncatedLine.size());
  EXPECT_NE(writer.Stdout().find("line 49 of chatter"), std::string::npos);
}

std::string chatter(std::size_t bytes) {
  std::string text;
  for (int i = 0; text.size() < bytes; ++i) text += "[perf] frame " + std::to_string(i) + " took 16 ms\n";
  return text;
}

std::string read_all(int fd) {
  std::string text;
  char buffer[65536];
  for (ssize_t got; (got = ::read(fd, buffer, sizeof(buffer))) > 0;) text.append(buffer, static_cast<std::size_t>(got));
  return text;
}

TEST(LogWriterTest, AStalledTerminalNeverBlocksTheGame) {
  int terminal = -1;
  Writer writer(kSessionLogByteCap, &terminal);
  const std::string text = chatter(4 * 1024 * 1024);
  auto sent = std::async(std::launch::async, [&] { writer.Out(text); });
  const bool done = sent.wait_for(std::chrono::seconds(10)) == std::future_status::ready;
  EXPECT_TRUE(done) << "the game's pipe stopped draining";
  if (!done) {
    // Unblock the writer so the test can finish.
    std::thread([terminal] { (void)read_all(terminal); }).detach();
    sent.wait();
  }
  writer.Finish();
  EXPECT_EQ(writer.Log(), text);
  if (done) {
    const std::string shown = read_all(terminal);
    EXPECT_LT(shown.size(), 2u * 1024 * 1024);
    EXPECT_EQ(text.compare(0, shown.size(), shown), 0);
  }
  ::close(terminal);
}

TEST(LogWriterTest, ATerminalThatCatchesUpSaysWhatItMissed) {
  int terminal = -1;
  Writer writer(kSessionLogByteCap, &terminal);
  writer.Out(chatter(3 * 1024 * 1024));
  auto shown = std::async(std::launch::async, [terminal] { return read_all(terminal); });
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  writer.Out("back on screen\n");
  writer.Finish();
  const std::string text = shown.get();
  EXPECT_NE(text.find("[nightcap] the terminal fell behind; "), std::string::npos);
  EXPECT_TRUE(text.ends_with("back on screen\n")) << text.substr(text.size() > 200 ? text.size() - 200 : 0);
  EXPECT_NE(writer.Log().find("back on screen\n"), std::string::npos);
  ::close(terminal);
}

TEST(LogWriterTest, NeverWritesALaunchSecretWhateverTheChunking) {
  std::mt19937 random(1118);
  for (int round = 0; round < 40; ++round) {
    std::string text;
    std::vector<std::string> secrets;
    for (int line = 0; line < 20; ++line) {
      if (random() % 2 == 0) {
        std::string secret = "Tk" + std::to_string(random()) + "x" + std::to_string(random());
        text += "[nightcap] open roblox-player:1+launchmode:play+gameinfo:" + secret + "+launchtime:1\n";
        secrets.push_back(std::move(secret));
      } else {
        text += "[perf] frame " + std::to_string(random() % 1000) + "\n";
      }
    }
    Writer writer;
    std::size_t at = 0;
    while (at < text.size()) {
      const std::size_t piece = 1 + random() % 64;
      writer.Out(std::string_view(text).substr(at, piece));
      at += piece;
    }
    writer.Finish();
    const std::string log = writer.Log();
    for (const std::string& secret : secrets) ASSERT_EQ(log.find(secret), std::string::npos) << log;
    ASSERT_EQ(writer.Stdout(), text);
  }
}

}
}
