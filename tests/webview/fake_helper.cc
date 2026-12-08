// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <dirent.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <iostream>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#include "nightcap/webview/protocol.h"

namespace {

using namespace nightcap::webview;
namespace fs = std::filesystem;

fs::path out_dir() { return fs::path(std::getenv("FAKE_OUT")); }

void write_file(const fs::path& path, const std::string& bytes) {
    const fs::path temporary = path.string() + ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out << bytes;
    }
    fs::rename(temporary, path);
}

std::string status_line(const char* key) {
    std::ifstream status("/proc/self/status");
    std::string line;
    while (std::getline(status, line)) {
        if (line.starts_with(key)) return line;
    }
    return {};
}

std::string report(int argc) {
    std::string text = "argc=" + std::to_string(argc) + "\nfds=";
    DIR* directory = ::opendir("/proc/self/fd");
    const int own = ::dirfd(directory);
    std::vector<int> fds;
    while (dirent* entry = ::readdir(directory)) {
        if (entry->d_name[0] == '.') continue;
        const int fd = std::atoi(entry->d_name);
        if (fd != own) fds.push_back(fd);
    }
    ::closedir(directory);
    std::sort(fds.begin(), fds.end());
    for (int fd : fds) text += std::to_string(fd) + ",";
    struct sigaction term{};
    ::sigaction(SIGTERM, nullptr, &term);
    text += "\nterm_default=" + std::to_string(term.sa_handler == SIG_DFL);
    text += "\n" + status_line("SigBlk:") + "\n" + status_line("SigIgn:");
    text += "\noverrides=" + std::to_string(std::getenv("NIGHTCAP_CLIENT_SETTINGS_OVERRIDES_JSON") != nullptr);
    text += "\nextra=" + std::string(std::getenv("NIGHTCAP_CLIENT_SETTINGS_OVERRIDES_JSON_EXTRA") ? "yes" : "no");
    text += "\npid=" + std::to_string(::getpid()) + "\n";
    return text;
}

void send_event(const Event& event) {
    const std::string record = encode_event(event).value();
    (void)::send(kChannelFd, record.data(), record.size(), MSG_EOR | MSG_NOSIGNAL);
}

void wait_for(const fs::path& path) {
    while (!fs::exists(path)) std::this_thread::sleep_for(std::chrono::milliseconds(5));
}

int receive_until_close(bool keep) {
    std::string kept;
    std::vector<char> buffer(kMaxRecordBytes + 1);
    for (;;) {
        const ssize_t size = ::recv(kChannelFd, buffer.data(), buffer.size(), 0);
        if (size <= 0) break;
        const std::string_view bytes(buffer.data(), static_cast<std::size_t>(size));
        const auto control = decode_control(bytes);
        if (keep) kept += std::to_string(bytes.size()) + "\n" + std::string(bytes);
        if (control && control->op == ControlOp::kClose) break;
    }
    if (keep) write_file(out_dir() / "controls", kept);
    return 0;
}

}

int main(int argc, char**) {
    std::string request((std::istreambuf_iterator<char>(std::cin.rdbuf())), std::istreambuf_iterator<char>());
    const std::string mode = std::getenv("FAKE_MODE") ? std::getenv("FAKE_MODE") : "report";
    write_file(out_dir() / "request", request);
    write_file(out_dir() / "report", report(argc));
    if (mode == "report") return receive_until_close(false);
    if (mode == "burst") {
        wait_for(out_dir() / "go");
        return receive_until_close(true);
    }
    if (mode == "events") {
        send_event({.kind = EventKind::kReady});
        for (int i = 0; i < 40; ++i)
            send_event({.kind = EventKind::kHybridCommand, .text = "command " + std::to_string(i)});
        send_event({.kind = EventKind::kSignIn, .text = "LAST"});
        return 0;
    }
    if (mode == "ignore_term") {
        ::signal(SIGTERM, SIG_IGN);
        for (;;) ::pause();
    }
    return 3;
}
