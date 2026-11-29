// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/servers_controller.h"

#include <QDateTime>
#include <QImage>
#include <QLocale>
#include <QUrl>

#include <atomic>
#include <chrono>
#include <optional>
#include <set>
#include <stop_token>

#include "bridge/launch_controller.h"
#include "bridge/value_convert.h"
#include "nightcap/config/load.h"
#include "nightcap/runtime/env.h"
#include "nightcap/session/discord_presence.h"

#ifdef NIGHTCAP_HAS_ONLINE_LOOKUPS
#include "nightcap/network/http_client.h"
#endif

namespace nightcap::ui {

struct ServersController::Loaded {
  session::ServerList servers;
  config::LauncherSettings launcher;
  std::optional<network::Proxy> proxy;
  std::map<std::int64_t, std::int64_t> pictured;
};

struct ServersController::Checked {
  std::map<std::int64_t, session::discord::Place> places;
  std::map<std::string, session::ServerStatus> states;
  std::map<std::int64_t, std::int64_t> pictured;
  std::set<std::int64_t> tried;
};

namespace {

using session::ServerState;

std::int64_t Now() { return QDateTime::currentSecsSinceEpoch(); }

constexpr qsizetype kRecent = 3;
// Twice the largest tile, for 2x screens.
constexpr int kThumbnailPixels = 128;
constexpr std::int64_t kThumbnailFreshSeconds = 7 * 86400;

std::filesystem::path ThumbnailFile(const std::filesystem::path& dir, std::int64_t place) {
  return dir / (std::to_string(place) + ".png");
}

// Only Roblox's image CDN, whatever the history file says.
bool CdnImage(std::string_view url) {
  constexpr std::string_view kScheme = "https://";
  if (!url.starts_with(kScheme)) return false;
  url.remove_prefix(kScheme.size());
  const std::string_view host = url.substr(0, url.find_first_of("/?#\\"));
  return !host.contains('@') && host.ends_with(".rbxcdn.com");
}

// Seconds since the epoch, or nullopt when the file is missing.
std::optional<std::int64_t> Written(const std::filesystem::path& file) {
  std::error_code error;
  const auto written = std::filesystem::last_write_time(file, error);
  if (error) return std::nullopt;
  const auto system = std::chrono::clock_cast<std::chrono::system_clock>(written);
  return std::chrono::duration_cast<std::chrono::seconds>(system.time_since_epoch()).count();
}

bool Fresh(std::int64_t written) { return Now() - written < kThumbnailFreshSeconds; }

bool SaveThumbnail(const std::string& body, const std::filesystem::path& file) {
  QImage image;
  if (!image.loadFromData(QByteArray::fromRawData(body.data(), static_cast<qsizetype>(body.size())))) return false;
  image = image.scaled(kThumbnailPixels, kThumbnailPixels, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
  std::error_code error;
  std::filesystem::create_directories(file.parent_path(), error);
  std::filesystem::path temp = file;
  temp += ".tmp";
  if (!image.save(QString::fromStdString(temp.string()), "PNG")) return false;
  std::filesystem::rename(temp, file, error);
  return !error;
}

std::map<std::int64_t, std::int64_t> KeepThumbnails(const std::filesystem::path& dir,
                                                    const session::ServerList& servers) {
  std::map<std::int64_t, std::int64_t> pictured;
  std::set<std::string> wanted;
  for (const session::PastServer& server : servers) wanted.insert(std::to_string(server.place_id) + ".png");
  std::error_code error;
  // The throwing operator++ would end the worker thread on a read error.
  for (std::filesystem::directory_iterator it(dir, error); !error && it != std::filesystem::directory_iterator();
       it.increment(error)) {
    std::error_code skip;
    const std::string name = it->path().filename().string();
    if (!it->is_regular_file(skip)) continue;
    if (wanted.contains(name)) {
      if (const std::optional<std::int64_t> written = Written(it->path())) {
        pictured[std::stoll(it->path().stem().string())] = *written;
      }
    } else if (name.ends_with(".png") || name.ends_with(".tmp")) {
      std::filesystem::remove(it->path(), skip);
    }
  }
  return pictured;
}

QString StateName(ServerState state) {
  switch (state) {
    case ServerState::kOpen: return QStringLiteral("open");
    case ServerState::kClosed: return QStringLiteral("closed");
    case ServerState::kUnknown: break;
  }
  return {};
}

}

ServersController::ServersController(std::filesystem::path history_file, std::filesystem::path config_file,
                                     LaunchController* launch, bool online, QObject* parent)
    : QObject(parent),
      history_file_(std::move(history_file)),
      config_file_(std::move(config_file)),
      launch_(launch),
      online_(online),
      list_(new RecordList(
          {"placeId", "jobId", "name", "publicServer", "played", "status", "players", "rejoinable", "thumbnail"},
          this)),
      recent_(new RecordList({"placeId", "jobId", "name", "publicServer", "played", "status", "players",
                              "rejoinable", "thumbnail", "row"},
                             this)) {}

ServersController::~ServersController() {
  // A check can wait on several pages per place; only the history writes need to finish.
  StopCheck();
  worker_.Drain();
}

void ServersController::setWatching(bool watching) {
  if (watching == watching_) return;
  watching_ = watching;
  emit watchingChanged();
  if (watching_) refresh();
}

void ServersController::load() {
  worker_.Run(
      this,
      [history = history_file_, config_file = config_file_, thumbnails = thumbnails_](std::stop_token) {
        Loaded loaded;
        loaded.servers = session::ReadServerHistory(history);
        if (!thumbnails.empty()) loaded.pictured = KeepThumbnails(thumbnails, loaded.servers);
        const config::LoadResult config = config::Load(runtime::ProcessEnvironment(), config_file);
        loaded.launcher = config.settings.launcher;
        loaded.proxy = config::EffectiveProxy(config.settings);
        return loaded;
      },
      [this](Loaded loaded) {
        keep_ = static_cast<std::size_t>(loaded.launcher.server_history);
        check_ = loaded.launcher.check_servers;
        remove_closed_ = loaded.launcher.remove_closed_servers;
        // KeepThumbnails deletes icons of unlisted places, so one that comes back needs a new fetch.
        for (const auto& [place, written] : pictured_) {
          if (!loaded.pictured.contains(place)) tried_.erase(place);
        }
        pictured_ = std::move(loaded.pictured);
#ifdef NIGHTCAP_HAS_ONLINE_LOOKUPS
        // Rebuilt when the proxy changes, so lookups never leave by a proxy the user replaced.
        const bool ours = built_ || (!fetch_ && !lookup_);
        if (online_ && ours && (!built_ || proxy_ != loaded.proxy)) {
          built_ = true;
          proxy_ = loaded.proxy;
          network::HttpOptions options;
          options.proxy = loaded.proxy;
          auto http = std::make_shared<network::HttpClient>(options);
          fetch_ = [http](const std::string& url, const std::atomic<bool>& cancel) -> Result<std::string> {
            network::HttpResult got = http->Get(url, &cancel);
            if (!got) return fail(network::DescribeHttpError(got.error()));
            if (got->status != 200) return fail("HTTP " + std::to_string(got->status));
            return std::move(got->body);
          };
          lookup_ = [http](std::int64_t place, const std::atomic<bool>& cancel) {
            return session::discord::LookupPlace(*http, place, cancel);
          };
        }
#endif
        // The game keeps the limit it started with, so a lower one is applied to the file here.
        if (loaded.servers.size() > keep_) {
          Change([keep = keep_](session::ServerList& list) { list.resize(std::min(list.size(), keep)); });
        }
        Show(std::move(loaded.servers));
        refresh();
      },
      OnQuit::kCancel);
}

void ServersController::refresh() {
  if (!watching_ || checking_ || servers_.empty()) return;
  const auto now = std::chrono::steady_clock::now();
  if (checked_once_ && now - last_check_ < interval_) return;
  std::set<std::int64_t> unnamed;
  std::map<std::int64_t, std::set<std::string>> public_jobs;
  std::map<std::int64_t, std::string> pictures;
  for (const session::PastServer& server : servers_) {
    if (server.place_name.empty()) unnamed.insert(server.place_id);
    const auto pictured = pictured_.find(server.place_id);
    const bool fresh = pictured != pictured_.end() && Fresh(pictured->second);
    if (!thumbnails_.empty() && !fresh && !tried_.contains(server.place_id) && CdnImage(server.icon_url)) {
      pictures.emplace(server.place_id, server.icon_url);
    }
    // Turning checks off stops the open/closed check only; names are still looked up.
    if (check_ && server.public_server && !server.job_id.empty()) {
      public_jobs[server.place_id].insert(server.job_id);
    }
  }
  const bool picture = fetch_ && !thumbnails_.empty();
  if ((!fetch_ || public_jobs.empty()) && (!lookup_ || unnamed.empty()) && (!picture || pictures.empty())) return;
  checked_once_ = true;
  last_check_ = now;
  checking_ = true;
  error_.clear();
  emit changed();
  check_id_ = worker_.Run(
      this,
      [unnamed, public_jobs, pictures, picture, dir = thumbnails_, fetch = fetch_, lookup = lookup_](
          std::stop_token stop) mutable {
        std::atomic<bool> cancel{false};
        const std::stop_callback on_stop(stop, [&cancel] { cancel = true; });
        Checked checked;
        if (lookup) {
          for (const std::int64_t place : unnamed) {
            if (cancel) break;
            session::discord::Place found = lookup(place, cancel);
            if (!found.name.empty()) {
              if (CdnImage(found.icon_url)) pictures.emplace(place, found.icon_url);
              checked.places[place] = std::move(found);
            }
          }
        }
        if (picture) {
          for (const auto& [place, url] : pictures) {
            if (cancel) break;
            const std::filesystem::path file = ThumbnailFile(dir, place);
            const std::optional<std::int64_t> before = Written(file);
            const bool fresh = before && Fresh(*before);
            const Result<std::string> body = fresh ? Result<std::string>(std::string()) : fetch(url, cancel);
            // A cancelled fetch is tried again by the next check.
            if (cancel) break;
            checked.tried.insert(place);
            if (!fresh && body && SaveThumbnail(*body, file)) {
              if (const std::optional<std::int64_t> written = Written(file)) checked.pictured[place] = *written;
              continue;
            }
            // A stale icon still beats none when the refetch fails.
            if (before) checked.pictured[place] = *before;
          }
        }
        if (fetch) {
          for (const auto& [place, jobs] : public_jobs) {
            if (cancel) break;
            checked.states.merge(session::CheckServers(place, jobs, fetch, cancel));
          }
        }
        return checked;
      },
      [this](Checked checked) {
        checking_ = false;
        for (auto& [job, status] : checked.states) states_[job] = status;
        tried_.merge(checked.tried);
        for (const auto& [place, written] : checked.pictured) pictured_[place] = written;
        std::set<std::string> closed;
        if (remove_closed_) {
          for (const auto& [job, status] : checked.states) {
            if (status.state == ServerState::kClosed) closed.insert(job);
          }
        }
        if (!checked.places.empty() || !closed.empty()) {
          Change([places = std::move(checked.places), closed](session::ServerList& list) {
            std::erase_if(list, [&](const session::PastServer& server) { return closed.contains(server.job_id); });
            for (session::PastServer& server : list) {
              const auto found = places.find(server.place_id);
              if (found == places.end() || !server.place_name.empty()) continue;
              server.place_name = found->second.name;
              server.icon_url = found->second.icon_url;
            }
          });
        } else {
          Show(servers_);
        }
        emit changed();
      },
      OnQuit::kCancel);
}

void ServersController::Change(std::function<void(session::ServerList&)> change) {
  worker_.Run(
      this,
      [file = history_file_, change = std::move(change)](std::stop_token) {
        const Result<void> saved = session::UpdateServerHistory(file, change);
        return std::make_pair(saved ? std::string() : saved.error().message, session::ReadServerHistory(file));
      },
      [this](std::pair<std::string, session::ServerList> result) {
        error_ = ToQString(result.first);
        Show(std::move(result.second));
        emit changed();
      });
}

void ServersController::Show(session::ServerList servers) {
  if (servers.size() > keep_) servers.resize(keep_);
  servers_ = std::move(servers);
  const std::int64_t now = Now();
  QList<QVariantList> rows;
  QList<QVariantList> recent;
  for (const session::PastServer& server : servers_) {
    const auto status = states_.find(server.job_id);
    const bool known = server.public_server && status != states_.end();
    const QString state = known ? StateName(status->second.state) : QString();
    const QString players = known && status->second.state == ServerState::kOpen && status->second.max_players > 0
                                ? QStringLiteral("%1/%2").arg(status->second.playing).arg(status->second.max_players)
                                : QString();
    const QString name = server.place_name.empty() ? tr("Place %1").arg(server.place_id) : ToQString(server.place_name);
    const bool rejoinable = session::CanRejoin(server);
    QString thumbnail;
    if (const auto pictured = pictured_.find(server.place_id); pictured != pictured_.end()) {
      // The write time in the URL makes QML's image cache drop a replaced icon.
      QUrl url = QUrl::fromLocalFile(QString::fromStdString(ThumbnailFile(thumbnails_, server.place_id).string()));
      url.setQuery(QStringLiteral("v=%1").arg(pictured->second));
      thumbnail = url.toString();
    }
    rows.append({QString::number(server.place_id), ToQString(server.job_id), name, server.public_server,
                 Ago(server.last_played, now), state, players, rejoinable, thumbnail});
    if (rejoinable && state != QLatin1String("closed") && recent.size() < kRecent) {
      recent.append(rows.back() + QVariantList{rows.size() - 1});
    }
  }
  list_->Replace(std::move(rows));
  recent_->Replace(std::move(recent));
}

void ServersController::rejoin(int row) {
  if (row < 0 || row >= static_cast<int>(servers_.size())) return;
  session::PastServer server = servers_[static_cast<std::size_t>(row)];
  const auto status = states_.find(server.job_id);
  // A closed server can't be reached; Roblox puts you in another one of the place.
  if (status != states_.end() && status->second.state == ServerState::kClosed) server.job_id.clear();
  launch_->open(ToQString(session::RejoinLink(server)));
}

bool ServersController::join(const QString& typed) {
  const std::optional<std::string> link = session::JoinLink(typed.toStdString());
  if (!link) return false;
  launch_->open(ToQString(*link));
  return true;
}

void ServersController::remove(int row) {
  if (row < 0 || row >= static_cast<int>(servers_.size())) return;
  StopCheck();
  const session::PastServer gone = servers_[static_cast<std::size_t>(row)];
  Change([gone](session::ServerList& list) {
    std::erase_if(list, [&](const session::PastServer& server) {
      return server.place_id == gone.place_id && server.job_id == gone.job_id;
    });
  });
}

// Edits share the worker with the check, which can wait on 5 pages per place.
void ServersController::StopCheck() {
  if (checking_) worker_.Cancel(check_id_);
}

void ServersController::clear() {
  StopCheck();
  Change([](session::ServerList& list) { list.clear(); });
}

QString ServersController::Ago(std::int64_t then, std::int64_t now) {
  const std::int64_t seconds = now - then;
  if (then <= 0) return {};
  if (seconds < 60) return tr("Just now");
  if (seconds < 3600) return tr("%n min ago", nullptr, static_cast<int>(seconds / 60));
  if (seconds < 86400) return tr("%n h ago", nullptr, static_cast<int>(seconds / 3600));
  if (seconds < 2 * 86400) return tr("Yesterday");
  if (seconds < 7 * 86400) return tr("%n days ago", nullptr, static_cast<int>(seconds / 86400));
  return QLocale().toString(QDateTime::fromSecsSinceEpoch(then).date(), QLocale::ShortFormat);
}

}
