// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/settings/roblox_updates.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <nlohmann/json.hpp>
#include <string_view>
#include <utility>

#include "nightcap/runtime/text_file.h"

extern char** environ;

namespace nightcap::settings {
namespace {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

constexpr std::size_t kStateLimit = 1u << 20;
constexpr std::size_t kOutputLimit = 16u << 10;

std::optional<RobloxBuild> BuildFrom(const nlohmann::json& value) {
  if (!value.is_object()) return std::nullopt;
  const auto name = value.find("version_name");
  const auto client = value.find("client_version");
  if (name == value.end() || client == value.end() || !name->is_string() || !client->is_string()) return std::nullopt;
  RobloxBuild build{name->get<std::string>(), client->get<std::string>()};
  if (build.version_name.empty() && build.client_version.empty()) return std::nullopt;
  return build;
}

Result<std::optional<nlohmann::json>> ReadJson(const fs::path& file) {
  const runtime::TextRead read = runtime::ReadTextFile(file, true, kStateLimit);
  if (!read) return fail(read.error);
  if (read.missing) return std::optional<nlohmann::json>();
  nlohmann::json value = nlohmann::json::parse(read.text, nullptr, false);
  if (value.is_discarded()) return fail(file.string() + " is not valid JSON");
  return std::optional<nlohmann::json>(std::move(value));
}

std::string LastLine(std::string_view text) {
  while (!text.empty() && (text.back() == '\n' || text.back() == ' ')) text.remove_suffix(1);
  const std::size_t start = text.rfind('\n');
  return std::string(start == std::string_view::npos ? text : text.substr(start + 1));
}

struct Finished {
  int status = 0;
  std::string out;
  std::string err;
};

void ReadInto(int descriptor, std::string& into, bool& open) {
  char buffer[4096];
  const ssize_t got = ::read(descriptor, buffer, sizeof(buffer));
  if (got > 0) {
    into.append(buffer, static_cast<std::size_t>(std::min<std::size_t>(static_cast<std::size_t>(got), kOutputLimit - std::min(into.size(), kOutputLimit))));
  } else if (got == 0 || (errno != EINTR && errno != EAGAIN)) {
    open = false;
  }
}

Result<Finished> Run(const fs::path& program, std::stop_token stop, std::chrono::milliseconds timeout) {
  int out[2] = {-1, -1};
  int err[2] = {-1, -1};
  if (::pipe2(out, O_CLOEXEC) != 0) return fail(std::string("cannot start the updater: ") + std::strerror(errno));
  if (::pipe2(err, O_CLOEXEC) != 0) {
    const int saved = errno;
    ::close(out[0]), ::close(out[1]);
    return fail(std::string("cannot start the updater: ") + std::strerror(saved));
  }
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_adddup2(&actions, out[1], STDOUT_FILENO);
  posix_spawn_file_actions_adddup2(&actions, err[1], STDERR_FILENO);
  posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
  const std::string path = program.string();
  char command[] = "check-latest";
  char* argv[] = {const_cast<char*>(path.c_str()), command, nullptr};
  pid_t pid = -1;
  const int spawned = ::posix_spawn(&pid, path.c_str(), &actions, nullptr, argv, environ);
  posix_spawn_file_actions_destroy(&actions);
  ::close(out[1]), ::close(err[1]);
  if (spawned != 0) {
    ::close(out[0]), ::close(err[0]);
    return fail("cannot start the updater: " + std::string(std::strerror(spawned)));
  }
  Finished finished;
  bool out_open = true;
  bool err_open = true;
  bool stopped = false;
  const Clock::time_point deadline = Clock::now() + timeout;
  while (out_open || err_open) {
    if (stop.stop_requested() || Clock::now() >= deadline) {
      stopped = true;
      ::kill(pid, SIGTERM);
      break;
    }
    pollfd fds[2] = {{out_open ? out[0] : -1, POLLIN, 0}, {err_open ? err[0] : -1, POLLIN, 0}};
    if (::poll(fds, 2, 100) < 0 && errno != EINTR) {
      stopped = true;
      ::kill(pid, SIGTERM);
      break;
    }
    if (fds[0].revents != 0) ReadInto(out[0], finished.out, out_open);
    if (fds[1].revents != 0) ReadInto(err[0], finished.err, err_open);
  }
  ::close(out[0]), ::close(err[0]);
  while (::waitpid(pid, &finished.status, 0) < 0 && errno == EINTR) {
  }
  if (stopped) return fail(stop.stop_requested() ? "the check was cancelled" : "the updater did not answer in time");
  return finished;
}

}

Result<RobloxUpdates> ReadRobloxUpdates(const fs::path& data_root) {
  RobloxUpdates updates;
  NIGHTCAP_TRY(current, ReadJson(data_root / "current.json"));
  if (current) updates.installed = BuildFrom(*current);
  NIGHTCAP_TRY(state, ReadJson(data_root / "update.json"));
  if (state && state->is_object()) {
    if (const auto seen = state->find("latest_seen"); seen != state->end()) updates.latest_seen = BuildFrom(*seen);
    if (const auto checked = state->find("checked_at"); checked != state->end() && checked->is_number_integer()) {
      updates.checked_at = checked->get<std::int64_t>();
    }
  }
  return updates;
}

Result<RobloxBuild> CheckLatestRoblox(const fs::path& updater, std::stop_token stop, std::chrono::milliseconds timeout) {
  NIGHTCAP_TRY(finished, Run(updater, std::move(stop), timeout));
  if (!WIFEXITED(finished.status) || WEXITSTATUS(finished.status) != 0) {
    const std::string reason = LastLine(finished.err);
    return fail(reason.empty() ? "the updater could not check for a new Roblox" : reason);
  }
  const std::string line = LastLine(finished.out);
  const std::size_t space = line.find(' ');
  if (space == std::string::npos || space == 0 || space + 1 >= line.size()) {
    return fail("the updater gave an answer Settings cannot read");
  }
  return RobloxBuild{line.substr(0, space), line.substr(space + 1)};
}

}
