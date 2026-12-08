// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "diagnostics/log_writer.h"

#include <fcntl.h>
#include <sys/socket.h>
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

// What stands in for the terminal on stdout. A socket can't be reopened
// through /proc, so it takes the path that shares the caller's descriptor.
enum class Terminal { kFile, kPipe, kSocket };

class Writer {
public:
    explicit Writer(std::uint64_t cap = kSessionLogByteCap, int* terminal_read = nullptr,
                    Terminal terminal = Terminal::kPipe) {
        EXPECT_EQ(::pipe2(out_, O_CLOEXEC), 0);
        EXPECT_EQ(::pipe2(err_, O_CLOEXEC), 0);
        fds_.stdout_in = out_[0];
        fds_.stderr_in = err_[0];
        if (terminal_read != nullptr && terminal != Terminal::kFile) {
            int ends[2] = {-1, -1};
            if (terminal == Terminal::kSocket) {
                EXPECT_EQ(::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends), 0);
            } else {
                EXPECT_EQ(::pipe2(ends, O_CLOEXEC), 0);
            }
            *terminal_read = ends[0];
            fds_.stdout_out = ends[1];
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
        stdout_flags_ = ::fcntl(fds_.stdout_out, F_GETFL);
        for (const int fd : {out_[0], err_[0], fds_.stdout_out, fds_.stderr_out, fds_.file}) ::close(fd);
    }

    int StdoutFlags() const { return stdout_flags_; }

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
    int stdout_flags_ = -1;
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
    for (ssize_t got; (got = ::read(fd, buffer, sizeof(buffer))) > 0;)
        text.append(buffer, static_cast<std::size_t>(got));
    return text;
}

void expect_a_stalled_terminal_never_blocks(Terminal kind) {
    int terminal = -1;
    Writer writer(kSessionLogByteCap, &terminal, kind);
    const int blocking = ::fcntl(terminal, F_GETFL);
    const std::string text = chatter(4 * 1024 * 1024);
    const std::size_t head = 1024 * 1024;
    writer.Out(std::string_view(text).substr(0, head));
    // The terminal takes some, then stops (Ctrl+S): it has room again, but far
    // less than the queued output, so one big write would wait on it forever.
    std::string shown;
    char some[16384];
    while (shown.size() < 128 * 1024) {
        const ssize_t got = ::read(terminal, some, sizeof(some));
        if (got <= 0) break;
        shown.append(some, static_cast<std::size_t>(got));
    }
    auto sent = std::async(std::launch::async, [&] { writer.Out(std::string_view(text).substr(head)); });
    const bool done = sent.wait_for(std::chrono::seconds(10)) == std::future_status::ready;
    EXPECT_TRUE(done) << "the game's pipe stopped draining";
    // Read what the writer left; if it is stuck, this also frees it to finish.
    std::thread reader([&] { shown += read_all(terminal); });
    sent.wait();
    writer.Finish();
    reader.join();
    ::close(terminal);
    EXPECT_EQ(writer.Log(), text);
    // What the terminal got is the start of the output, then the note.
    const std::size_t note = shown.find("[nightcap] the terminal fell behind; ");
    ASSERT_NE(note, std::string::npos);
    EXPECT_LT(note, 2u * 1024 * 1024);
    const std::string start = shown.substr(0, note);
    // The note starts its own line, so a cut-off line gains a newline.
    const std::string_view cut = start.ends_with('\n') ? std::string_view(start).substr(0, start.size() - 1) : start;
    EXPECT_TRUE(text.starts_with(start) || text.starts_with(cut));
    // The shell shares this descriptor; it must be left blocking.
    EXPECT_EQ(writer.StdoutFlags() & O_NONBLOCK, 0);
    EXPECT_EQ(blocking & O_NONBLOCK, 0);
}

TEST(LogWriterTest, AStalledTerminalNeverBlocksTheGame) { expect_a_stalled_terminal_never_blocks(Terminal::kPipe); }

TEST(LogWriterTest, AStalledTerminalItCannotReopenNeverBlocksTheGame) {
    expect_a_stalled_terminal_never_blocks(Terminal::kSocket);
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
