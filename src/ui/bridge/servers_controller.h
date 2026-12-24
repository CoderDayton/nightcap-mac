// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <array>
#include <chrono>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>

#include "bridge/record_list.h"
#include "bridge/worker.h"
#include "nightcap/network/proxy.h"
#include "nightcap/session/discord_presence.h"
#include "nightcap/session/server_history.h"
#include "nightcap/session/server_status.h"

namespace nightcap::ui {

class LaunchController;

// The past servers on Home and Servers. Game names come from Roblox's public APIs on a worker of their own,
// only while `watching` (one of those pages shows), at most once a minute. Place icons are fetched once per
// place and session, shrunk and kept in the thumbnail folder; `thumbnail` is the cached file's URL. Whether a
// server still runs is asked only when you rejoin it.
class ServersController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(nightcap::ui::RecordList* list READ list CONSTANT)
    // Home's few: servers Rejoin can reach; `row` is the entry in `list`.
    Q_PROPERTY(nightcap::ui::RecordList* recent READ recent CONSTANT)
    Q_PROPERTY(bool watching READ watching WRITE setWatching NOTIFY watchingChanged)
    Q_PROPERTY(bool checking READ checking NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    // Server history is set to keep none.
    Q_PROPERTY(bool historyOff READ historyOff NOTIFY changed)
    // Since the last clear, until undone or dismissed.
    Q_PROPERTY(bool canUndoClear READ canUndoClear NOTIFY changed)
    // Roblox is being asked about a share link or a server before the join starts.
    Q_PROPERTY(bool joining READ joining NOTIFY changed)

public:
    ServersController(std::filesystem::path history_file, std::filesystem::path config_file, LaunchController* launch,
                      bool online = false, QObject* parent = nullptr);
    ~ServersController() override;

    RecordList* list() const { return list_; }
    RecordList* recent() const { return recent_; }
    bool watching() const { return watching_; }
    void setWatching(bool watching);
    bool checking() const { return checking_; }
    QString error() const { return error_; }
    bool historyOff() const { return loaded_once_ && keep_ == 0; }
    void set_check_interval(std::chrono::milliseconds interval) { interval_ = interval; }
    void set_fetch(session::FetchText fetch) {
        icon_fetch_.fill(fetch);
        fetch_ = std::move(fetch);
    }
    void set_lookup(session::discord::PlaceLookup lookup) { lookup_ = std::move(lookup); }
    void set_share_post(session::PostSignedIn post) { share_post_ = std::move(post); }
    void set_join_post(session::PostSignedIn post) {
        join_post_ = [post = std::move(post)](std::int64_t) { return post; };
    }
    void set_sign_in_file(std::filesystem::path file) { sign_in_file_ = std::move(file); }
    bool joining() const { return joining_; }
    // Whether the game may start now; a join that asks Roblox first checks it again with the answer.
    void set_can_join(std::function<bool()> can_join) { can_join_ = std::move(can_join); }
    // Empty keeps icons off.
    void set_thumbnail_dir(std::filesystem::path dir) { thumbnails_ = std::move(dir); }

    Q_INVOKABLE void load();
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void rejoin(int row);
    // The last server's link for friends, read from the history file; empty when it has none, never an older server's.
    QString lastInviteLink() const;
    // A place id or a roblox.com / roblox:// link; false when it is neither. A share link joins once resolved.
    Q_INVOKABLE bool join(const QString& typed);
    Q_INVOKABLE void remove(int row);
    Q_INVOKABLE void clear();
    bool canUndoClear() const { return cleared_.has_value(); }
    // Merged with whatever was played since the clear.
    Q_INVOKABLE void undoClear();
    Q_INVOKABLE void dismissClear();

    static QString Ago(std::int64_t then, std::int64_t now);
    // Empty under a minute.
    static QString PlayedFor(std::int64_t seconds);

signals:
    void changed();
    void watchingChanged();

private:
    struct Loaded;

    void Open(const session::PastServer& server);

    void Show(session::ServerList servers);
    void Change(std::function<void(session::ServerList&)> change);
    void StopCheck();
    void StartShare(std::string code);
    // One job per place on icons_, so each icon shows as soon as it is saved.
    void FetchIcons(const std::map<std::int64_t, std::string>& pictures);
    bool WantsIcon(std::int64_t place, const std::string& url) const;

    std::filesystem::path history_file_;
    std::filesystem::path config_file_;
    std::filesystem::path thumbnails_;
    LaunchController* launch_;
    bool online_;
    RecordList* list_;
    RecordList* recent_;
    Worker worker_;
    // Three at once, so one slow icon holds up no other.
    std::array<Worker, 3> icons_;
    std::size_t next_lane_ = 0;
    session::FetchText fetch_;
    // A client per icon lane, so icons never queue behind each other or a slow name lookup.
    std::array<session::FetchText, 3> icon_fetch_;
    session::discord::PlaceLookup lookup_;
    session::PostSignedIn share_post_;
    std::filesystem::path sign_in_file_;
    // The join service's client names the place it is asked about, so there is one per question.
    std::function<session::PostSignedIn(std::int64_t place)> join_post_;
    // Apart from worker_, so a join never waits behind a name lookup.
    Worker share_;
    bool joining_ = false;
    std::optional<std::string> pending_share_;
    std::function<bool()> can_join_;
#ifdef NIGHTCAP_HAS_ONLINE_LOOKUPS
    // Set once fetch_ and lookup_ are this controller's own, built for proxy_.
    bool built_ = false;
    std::optional<network::Proxy> proxy_;
#endif
    session::ServerList servers_;
    session::PlayTimes play_;
    struct Cleared {
        session::ServerList servers;
        session::PlayTimes play;
    };
    std::optional<Cleared> cleared_;
    bool count_play_ = true;
    bool loaded_once_ = false;
    // Places with an icon on disk and its write time, and places whose icon this session already tried to fetch.
    std::map<std::int64_t, std::int64_t> pictured_;
    std::set<std::int64_t> tried_;
    // Places whose icon is queued, being fetched, or waiting on the name lookup for its URL.
    std::set<std::int64_t> loading_;
    std::size_t keep_ = 20;
    Worker::Id check_id_ = 0;
    bool check_ = true;
    bool watching_ = false;
    bool checking_ = false;
    QString error_;
    std::chrono::milliseconds interval_{std::chrono::minutes(1)};
    std::chrono::steady_clock::time_point last_check_{};
    bool checked_once_ = false;
};

}
