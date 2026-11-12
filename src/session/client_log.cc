// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/session/client_log.h"

#include <time.h>

#include <charconv>
#include <cstring>
#include <fstream>
#include <system_error>
#include <utility>

#include "nightcap/session/server_info.h"

namespace nightcap::session {
namespace {

namespace fs = std::filesystem;

constexpr std::uintmax_t kMaximumRead = 1 << 20;

std::optional<GameEvent> ParseJoining(std::string_view line) {
  constexpr std::string_view kJoining = "! Joining game '";
  constexpr std::string_view kPlace = "' place ";
  constexpr std::string_view kAt = " at ";
  const std::size_t begin = line.find(kJoining);
  if (begin == std::string_view::npos) return std::nullopt;
  std::string_view rest = line.substr(begin + kJoining.size());
  const std::size_t quote = rest.find(kPlace);
  if (quote == std::string_view::npos || quote == 0) return std::nullopt;
  GameEvent event;
  event.job_id = std::string(rest.substr(0, quote));
  rest.remove_prefix(quote + kPlace.size());
  const auto [end, error] = std::from_chars(rest.data(), rest.data() + rest.size(), event.place_id);
  if (error != std::errc() || event.place_id <= 0) return std::nullopt;
  rest.remove_prefix(static_cast<std::size_t>(end - rest.data()));
  if (rest.starts_with(kAt)) {
    rest.remove_prefix(kAt.size());
    event.address = std::string(rest.substr(0, rest.find_first_of(" \r\n")));
  }
  return event;
}

std::optional<GameEvent> ParseJoinRequest(std::string_view line) {
  if (line.find("[FLog::GameJoinUtil]") == std::string_view::npos) return std::nullopt;
  constexpr std::string_view kPublic[] = {
      "::joinGamePostStandard:",        "::joinGamePostGameInstance:",  "::joinGamePostSpecificUser:",
      "::joinGamePostPlayTogetherGame:", "::initiateTeleportToPlace:",    "::initiateTeleportToInstance:",
  };
  constexpr std::string_view kPrivate[] = {
      "::joinGamePostPrivateServer:", "::joinGamePostReservedServer:", "::joinGamePostPrivateParty:",
      "::joinGamePostParty:",         "joinGamePostTeamTest:",          "joinGamePostIsolatedTeamTest:",
      "::joinGamePostCrossExpVoice:", "::initiateTeleportToReservedServer:",
  };
  GameEvent event;
  event.kind = GameEvent::Kind::kJoinRequest;
  for (const std::string_view name : kPrivate) {
    if (line.find(name) != std::string_view::npos) return event;
  }
  for (const std::string_view name : kPublic) {
    if (line.find(name) != std::string_view::npos) {
      event.public_server = true;
      return event;
    }
  }
  return std::nullopt;
}

}

std::optional<GameEvent> ParseGameEvent(std::string_view line) {
  if (std::optional<GameEvent> request = ParseJoinRequest(line)) return request;
  if (std::optional<GameEvent> joining = ParseJoining(line)) return joining;
  if (const std::optional<GameServerEndpoint> server = ParseGameServerLog(line)) {
    GameEvent event;
    event.kind = GameEvent::Kind::kServer;
    event.address = server->address;
    event.port = server->port;
    return event;
  }
  if (line.find("Report game_join_loadtime") != std::string_view::npos) {
    GameEvent event;
    event.kind = GameEvent::Kind::kPlaying;
    return event;
  }
  if (line.find("leaveUGCGameInternal") != std::string_view::npos ||
      line.find("Time to disconnect replication data") != std::string_view::npos) {
    GameEvent event;
    event.kind = GameEvent::Kind::kLeft;
    return event;
  }
  return std::nullopt;
}

ClientLogTail::~ClientLogTail() { Stop(); }

void ClientLogTail::PrepareForTesting(fs::path folder, std::function<void(std::string_view)> on_line) {
  folder_ = std::move(folder);
  on_line_ = std::move(on_line);
  started_ = fs::file_time_type::clock::now() - std::chrono::seconds(1);
}

bool ClientLogTail::Start(fs::path folder, std::function<void(std::string_view)> on_line, std::string* error) {
  if (running_) return true;
  PrepareForTesting(std::move(folder), std::move(on_line));
  stop_ = false;
  const int started = worker_.Start(&ClientLogTail::ThreadEntry, this, 0);
  if (started != 0) {
    *error = std::string("cannot start the client log reader: ") + std::strerror(started);
    return false;
  }
  running_ = true;
  return true;
}

void ClientLogTail::Stop() {
  if (!running_) return;
  stop_ = true;
  (void)worker_.WaitFor(-1, 10);
  running_ = false;
}

void* ClientLogTail::ThreadEntry(void* context) {
  static_cast<ClientLogTail*>(context)->Run();
  return nullptr;
}

void ClientLogTail::Run() {
  constexpr timespec kStep{0, 50'000'000};
  while (!stop_) {
    Poll();
    for (int step = 0; step < 5 && !stop_; ++step) nanosleep(&kStep, nullptr);
  }
}

void ClientLogTail::Poll() {
  std::error_code error;
  fs::path newest;
  fs::file_time_type newest_time = started_;
  for (fs::directory_iterator it(folder_, error), end; !error && it != end; it.increment(error)) {
    if (it->path().extension() != ".log" || !it->is_regular_file(error)) continue;
    const fs::file_time_type written = it->last_write_time(error);
    if (!error && written >= newest_time) {
      newest = it->path();
      newest_time = written;
    }
  }
  if (newest.empty()) return;
  if (newest != file_) {
    if (!file_.empty()) offsets_[file_] = offset_ - partial_.size();
    file_ = newest;
    const auto seen = offsets_.find(file_);
    offset_ = seen != offsets_.end() ? seen->second : 0;
    partial_.clear();
  }
  const std::uintmax_t size = fs::file_size(file_, error);
  if (error) return;
  if (size < offset_) {
    offset_ = 0;
    partial_.clear();
  }
  if (size == offset_) return;
  std::ifstream input(file_, std::ios::binary);
  input.seekg(static_cast<std::streamoff>(offset_));
  std::string chunk(static_cast<std::size_t>(std::min(size - offset_, kMaximumRead)), '\0');
  input.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
  chunk.resize(static_cast<std::size_t>(input.gcount()));
  offset_ += chunk.size();
  partial_ += chunk;
  std::size_t begin = 0;
  for (std::size_t end = partial_.find('\n'); end != std::string::npos; end = partial_.find('\n', begin)) {
    on_line_(std::string_view(partial_).substr(begin, end - begin));
    begin = end + 1;
  }
  partial_.erase(0, begin);
  if (partial_.size() > kMaximumRead) partial_.clear();
}

}
