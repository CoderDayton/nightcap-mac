// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/servers_controller.h"

#include <QDateTime>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QLocale>
#include <QUrl>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <optional>
#include <set>
#include <stop_token>
#include <tuple>
#include <utility>

#include "bridge/launch_controller.h"
#include "bridge/value_convert.h"
#include "nightcap/config/load.h"
#include "nightcap/runtime/env.h"
#include "nightcap/session/discord_presence.h"

#ifdef NIGHTCAP_HAS_ONLINE_LOOKUPS
#include <cctype>
#include <cstdlib>

#include "nightcap/auth/cookie_jar.h"
#include "nightcap/auth/credential.h"
#include "nightcap/auth/keyring.h"
#include "nightcap/auth/secure_string.h"
#include "nightcap/network/http_client.h"
#endif

namespace nightcap::ui {

struct ServersController::Loaded {
    session::ServerList servers;
    session::PlayTimes play;
    config::LauncherSettings launcher;
    std::optional<network::Proxy> proxy;
    std::map<std::int64_t, std::int64_t> pictured;
};

struct ServersController::Checked {
    std::map<std::int64_t, session::discord::Place> places;
    std::map<std::string, session::ServerStatus> states;
};

namespace {

using session::ServerState;

std::int64_t Now() { return QDateTime::currentSecsSinceEpoch(); }

constexpr qsizetype kRecent = 3;
// Twice the largest tile, for 2x screens.
constexpr int kThumbnailPixels = 128;
// The tile's corner radius over its width (8 of 48 px), baked in: the launcher's software renderer draws a
// shader-rounded image upside down.
constexpr double kThumbnailCorner = kThumbnailPixels * 8.0 / 48.0;
constexpr std::int64_t kThumbnailFreshSeconds = 7 * 86400;

std::filesystem::path ThumbnailFile(const std::filesystem::path& dir, std::int64_t place) {
    return dir / ("place-" + std::to_string(place) + ".png");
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
    QImage rounded(kThumbnailPixels, kThumbnailPixels, QImage::Format_ARGB32_Premultiplied);
    rounded.fill(Qt::transparent);
    {
        QPainter paint(&rounded);
        paint.setRenderHint(QPainter::Antialiasing);
        paint.setRenderHint(QPainter::SmoothPixmapTransform);
        QPainterPath corners;
        corners.addRoundedRect(rounded.rect(), kThumbnailCorner, kThumbnailCorner);
        paint.setClipPath(corners);
        paint.drawImage(QPoint((kThumbnailPixels - image.width()) / 2, (kThumbnailPixels - image.height()) / 2), image);
    }
    image = std::move(rounded);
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
    std::map<std::string, std::int64_t> wanted;
    for (const session::PastServer& server : servers) {
        wanted.emplace(ThumbnailFile({}, server.place_id).filename().string(), server.place_id);
    }
    std::error_code error;
    // The throwing operator++ would end the worker thread on a read error.
    for (std::filesystem::directory_iterator it(dir, error); !error && it != std::filesystem::directory_iterator();
         it.increment(error)) {
        std::error_code skip;
        const std::string name = it->path().filename().string();
        if (!it->is_regular_file(skip)) continue;
        if (const auto place = wanted.find(name); place != wanted.end()) {
            if (const std::optional<std::int64_t> written = Written(it->path())) pictured[place->second] = *written;
        } else if (name.ends_with(".png") || name.ends_with(".tmp")) {
            std::filesystem::remove(it->path(), skip);
        }
    }
    return pictured;
}

struct Icon {
    std::int64_t place = 0;
    std::optional<std::int64_t> written;
    // False when cancelled, so a later refresh tries again.
    bool done = false;
};

#ifdef NIGHTCAP_HAS_ONLINE_LOOKUPS
session::FetchText MakeFetch(std::shared_ptr<network::HttpClient> http) {
    return [http](const std::string& url, const std::atomic<bool>& cancel) -> Result<std::string> {
        network::HttpResult got = http->Get(url, &cancel);
        if (!got) return fail(network::DescribeHttpError(got.error()));
        if (got->status != 200) return fail("HTTP " + std::to_string(got->status));
        return std::move(got->body);
    };
}
#endif

#ifdef NIGHTCAP_HAS_ONLINE_LOOKUPS
// The sign-in is read for each request and wiped after it; only Roblox's API host ever gets it.
session::PostSignedIn MakeSignedInPost(network::HttpOptions options, std::filesystem::path sign_in_file) {
    auto http = std::make_shared<network::HttpClient>(std::move(options));
    return [http, sign_in_file](const std::string& url, const std::string& body, const std::string& csrf_token,
                                const std::atomic<bool>& cancel) -> Result<session::SignedInReply> {
        if (!url.starts_with("https://apis.roblox.com/")) return fail("the sign-in goes only to apis.roblox.com");
        auth::CredentialStore store({sign_in_file, auth::use_keyring(std::getenv("NIGHTCAP_KEYRING")), nullptr});
        Result<std::optional<std::string>> stored = store.load();
        if (!stored) return fail(stored.error().message);
        if (!stored->has_value()) return session::SignedInReply{401, "", ""};
        network::HttpPost post{body, {"Content-Type: application/json"}};
        post.headers.push_back("Cookie: " + std::string(auth::kSignInCookie) + "=" + **stored);
        auth::wipe(**stored);
        if (!csrf_token.empty()) post.headers.push_back("X-CSRF-TOKEN: " + csrf_token);
        std::string token;
        network::HttpSink sink;
        sink.on_header = [&token](std::string_view line) {
            constexpr std::string_view kName = "x-csrf-token:";
            if (line.size() > kName.size() &&
                std::ranges::equal(line.substr(0, kName.size()), kName,
                                   [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == b; })) {
                std::string_view value = line.substr(kName.size());
                while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.remove_prefix(1);
                token = std::string(value.substr(0, value.find_first_of("\r\n")));
            }
            return true;
        };
        network::HttpResult got = http->Post(url, post, &sink, &cancel);
        for (std::string& header : post.headers) auth::wipe(header);
        if (got) return session::SignedInReply{got->status, std::move(got->body), std::move(token)};
        if (got.error().kind == network::HttpErrorKind::kStatus) {
            return session::SignedInReply{got.error().status, "", std::move(token)};
        }
        return fail(network::DescribeHttpError(got.error()));
    };
}
#endif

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
      list_(new RecordList({"placeId", "jobId", "name", "publicServer", "played", "status", "players", "rejoinable",
                            "thumbnail", "thumbnailLoading", "region", "playTime"},
                           this)),
      recent_(new RecordList({"placeId", "jobId", "name", "publicServer", "played", "status", "players", "rejoinable",
                              "thumbnail", "thumbnailLoading", "region", "playTime", "row"},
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
            loaded.play = session::ReadPlayTime(session::PlayTimeFile(history.parent_path()));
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
            count_play_ = loaded.launcher.play_time && keep_ > 0;
            play_ = std::move(loaded.play);
            loaded_once_ = true;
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
                fetch_ = MakeFetch(http);
                for (session::FetchText& lane : icon_fetch_)
                    lane = MakeFetch(std::make_shared<network::HttpClient>(options));
                lookup_ = [http](std::int64_t place, const std::atomic<bool>& cancel) {
                    return session::discord::LookupPlace(*http, place, cancel);
                };
                if (!sign_in_file_.empty()) share_post_ = MakeSignedInPost(options, sign_in_file_);
            }
#endif
            // The game keeps the limit it started with, so a lower one is applied to the file here.
            if (loaded.servers.size() > keep_ || (keep_ == 0 && !play_.empty())) {
                if (keep_ == 0) play_.clear();
                Change([keep = keep_,
                        play_time = session::PlayTimeFile(history_file_.parent_path())](session::ServerList& list) {
                    list.resize(std::min(list.size(), keep));
                    // Keeping no servers keeps no play time either.
                    if (keep == 0) (void)session::ClearPlayTime(play_time);
                });
            }
            Show(std::move(loaded.servers));
            if (pending_share_) {
                std::string code = std::move(*pending_share_);
                pending_share_.reset();
                StartShare(std::move(code));
            }
            emit changed();
            refresh();
        },
        OnQuit::kCancel);
}

bool ServersController::WantsIcon(std::int64_t place, const std::string& url) const {
    if (!icon_fetch_[0] || thumbnails_.empty() || loading_.contains(place) || tried_.contains(place)) return false;
    const auto pictured = pictured_.find(place);
    return (pictured == pictured_.end() || !Fresh(pictured->second)) && CdnImage(url);
}

void ServersController::refresh() {
    if (!watching_ || servers_.empty()) return;
    std::map<std::int64_t, std::string> pictures;
    for (const session::PastServer& server : servers_) {
        if (WantsIcon(server.place_id, server.icon_url)) pictures.emplace(server.place_id, server.icon_url);
    }
    FetchIcons(pictures);
    if (checking_) return;
    const auto now = std::chrono::steady_clock::now();
    if (checked_once_ && now - last_check_ < interval_) return;
    std::set<std::int64_t> unnamed;
    std::map<std::int64_t, std::set<std::string>> public_jobs;
    for (const session::PastServer& server : servers_) {
        if (server.place_name.empty()) unnamed.insert(server.place_id);
        // Turning checks off stops the open/closed check only; names are still looked up.
        if (check_ && server.public_server && !server.job_id.empty()) {
            public_jobs[server.place_id].insert(server.job_id);
        }
    }
    if ((!fetch_ || public_jobs.empty()) && (!lookup_ || unnamed.empty())) return;
    // The icon URL of an unnamed place comes with its name.
    std::set<std::int64_t> waiting;
    if (lookup_ && icon_fetch_[0] && !thumbnails_.empty()) {
        for (const std::int64_t place : unnamed) {
            if (!pictured_.contains(place) && loading_.insert(place).second) waiting.insert(place);
        }
    }
    checked_once_ = true;
    last_check_ = now;
    checking_ = true;
    error_.clear();
    emit changed();
    check_id_ = worker_.Run(
        this,
        [unnamed, public_jobs, fetch = fetch_, lookup = lookup_](std::stop_token stop) {
            std::atomic<bool> cancel{false};
            const std::stop_callback on_stop(stop, [&cancel] { cancel = true; });
            Checked checked;
            if (lookup) {
                for (const std::int64_t place : unnamed) {
                    if (cancel) break;
                    session::discord::Place found = lookup(place, cancel);
                    if (!found.name.empty()) checked.places[place] = std::move(found);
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
        [this, waiting](Checked checked) {
            checking_ = false;
            for (auto& [job, status] : checked.states) states_[job] = status;
            for (const std::int64_t place : waiting) loading_.erase(place);
            std::map<std::int64_t, std::string> named;
            for (const auto& [place, found] : checked.places) {
                if (WantsIcon(place, found.icon_url)) named.emplace(place, found.icon_url);
            }
            FetchIcons(named);
            std::set<std::string> closed;
            if (remove_closed_) {
                for (const auto& [job, status] : checked.states) {
                    if (status.state == ServerState::kClosed) closed.insert(job);
                }
            }
            if (!checked.places.empty() || !closed.empty()) {
                Change([places = std::move(checked.places), closed](session::ServerList& list) {
                    std::erase_if(list,
                                  [&](const session::PastServer& server) { return closed.contains(server.job_id); });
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

void ServersController::FetchIcons(const std::map<std::int64_t, std::string>& pictures) {
    if (pictures.empty()) return;
    for (const auto& [place, url] : pictures) {
        if (!loading_.insert(place).second) continue;
        const std::size_t lane = next_lane_++ % icons_.size();
        icons_[lane].Run(
            this,
            [place, url, file = ThumbnailFile(thumbnails_, place), fetch = icon_fetch_[lane]](std::stop_token stop) {
                std::atomic<bool> cancel{false};
                const std::stop_callback on_stop(stop, [&cancel] { cancel = true; });
                // A stale icon still beats none when the refetch fails.
                Icon icon{.place = place, .written = Written(file)};
                const Result<std::string> body = fetch(url, cancel);
                if (cancel) return icon;
                icon.done = true;
                if (body && SaveThumbnail(*body, file)) icon.written = Written(file);
                return icon;
            },
            [this](Icon icon) {
                loading_.erase(icon.place);
                if (icon.done) tried_.insert(icon.place);
                if (icon.written) pictured_[icon.place] = *icon.written;
                Show(servers_);
            },
            OnQuit::kCancel);
    }
    Show(servers_);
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
        const QString players =
            known && status->second.state == ServerState::kOpen && status->second.max_players > 0
                ? QStringLiteral("%1/%2").arg(status->second.playing).arg(status->second.max_players)
                : QString();
        const QString name =
            server.place_name.empty() ? tr("Place %1").arg(server.place_id) : ToQString(server.place_name);
        const bool rejoinable = session::CanRejoin(server);
        QString thumbnail;
        if (const auto pictured = pictured_.find(server.place_id); pictured != pictured_.end()) {
            // The write time in the URL makes QML's image cache drop a replaced icon.
            QUrl url =
                QUrl::fromLocalFile(QString::fromStdString(ThumbnailFile(thumbnails_, server.place_id).string()));
            url.setQuery(QStringLiteral("v=%1").arg(pictured->second));
            thumbnail = url.toString();
        }
        const auto time = play_.find(server.place_id);
        const QString play_time = count_play_ && time != play_.end() ? PlayedFor(time->second.seconds) : QString();
        rows.append(
            {QString::number(server.place_id), ToQString(server.job_id), name, server.public_server,
             Ago(server.last_played, now), state, players, rejoinable, thumbnail, loading_.contains(server.place_id),
             ToQString(server.region), play_time});
        if (rejoinable && state != QLatin1String("closed") && recent.size() < kRecent) {
            recent.append(rows.back() + QVariantList{rows.size() - 1});
        }
    }
    // In place when the rows are the same servers, so an icon arriving doesn't reload every row.
    list_->Sync(std::move(rows), "jobId");
    recent_->Sync(std::move(recent), "jobId");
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
    if (const std::optional<std::string> code = session::ServerShareCode(typed.toStdString())) {
        if (joining_) return true;
        // The clients that resolve it are built with the loaded proxy setting.
        if (!loaded_once_) {
            pending_share_ = *code;
            joining_ = true;
            error_.clear();
            emit changed();
            return true;
        }
        StartShare(*code);
        return true;
    }
    const std::optional<std::string> link = session::JoinLink(typed.toStdString());
    if (!link) return false;
    if (!error_.isEmpty()) {
        error_.clear();
        emit changed();
    }
    launch_->open(ToQString(*link));
    return true;
}

void ServersController::StartShare(std::string code) {
    if (!share_post_ || !fetch_) {
        joining_ = false;
        error_ = tr("Joining from a share link needs Nightcap to reach Roblox");
        emit changed();
        return;
    }
    joining_ = true;
    error_.clear();
    emit changed();
    share_.Run(
        this,
        [code = std::move(code), post = share_post_, fetch = fetch_](std::stop_token stop) {
            std::atomic<bool> cancel{false};
            const std::stop_callback on_stop(stop, [&cancel] { cancel = true; });
            return session::ResolveServerShare(code, post, fetch, cancel);
        },
        [this](Result<std::string> link) {
            joining_ = false;
            if (!link) {
                error_ = ToQString(link.error().message);
            } else if (can_join_ && !can_join_()) {
                error_ = tr("The game can't start right now, so the private server wasn't joined");
            } else {
                launch_->open(ToQString(*link));
            }
            emit changed();
        },
        OnQuit::kCancel);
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
    play_.clear();
    cleared_.reset();
    worker_.Run(
        this,
        [file = history_file_](std::stop_token) {
            const std::filesystem::path play_time = session::PlayTimeFile(file.parent_path());
            Cleared before{session::ReadServerHistory(file), session::ReadPlayTime(play_time)};
            Result<void> saved = session::UpdateServerHistory(file, [](session::ServerList& list) { list.clear(); });
            if (saved) saved = session::ClearPlayTime(play_time);
            return std::make_pair(saved ? std::string() : saved.error().message, std::move(before));
        },
        [this](std::pair<std::string, Cleared> result) {
            error_ = ToQString(result.first);
            if (result.first.empty() && !result.second.servers.empty()) cleared_ = std::move(result.second);
            Show({});
            emit changed();
        });
}

void ServersController::undoClear() {
    if (!cleared_) return;
    StopCheck();
    Cleared before = *std::exchange(cleared_, std::nullopt);
    worker_.Run(
        this,
        [file = history_file_, keep = keep_, before = std::move(before)](std::stop_token) {
            const std::filesystem::path play_time = session::PlayTimeFile(file.parent_path());
            Result<void> saved = session::UpdateServerHistory(file, [&](session::ServerList& list) {
                for (const session::PastServer& old : before.servers) {
                    const bool again = std::ranges::any_of(list, [&](const session::PastServer& server) {
                        return server.place_id == old.place_id && server.job_id == old.job_id;
                    });
                    if (!again) list.push_back(old);
                }
                if (list.size() > keep) list.resize(keep);
            });
            for (const auto& [place, time] : before.play) {
                if (!saved) break;
                saved = session::AddPlayTime(play_time, place, time.seconds, time.last_played);
            }
            return std::make_tuple(saved ? std::string() : saved.error().message, session::ReadServerHistory(file),
                                   session::ReadPlayTime(play_time));
        },
        [this](std::tuple<std::string, session::ServerList, session::PlayTimes> result) {
            error_ = ToQString(std::get<0>(result));
            play_ = std::move(std::get<2>(result));
            Show(std::move(std::get<1>(result)));
            emit changed();
        });
}

void ServersController::dismissClear() {
    if (!cleared_) return;
    cleared_.reset();
    emit changed();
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

QString ServersController::PlayedFor(std::int64_t seconds) {
    const auto minutes = static_cast<int>(seconds / 60);
    if (minutes < 1) return {};
    if (minutes < 60) return tr("%n min", nullptr, minutes);
    const int hours = minutes / 60;
    // Past 10 hours the minutes are noise.
    if (hours >= 10 || minutes % 60 == 0) return tr("%n h", nullptr, hours);
    return tr("%1 h %2 min").arg(hours).arg(minutes % 60);
}

}
