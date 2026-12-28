// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "bridge/record_list.h"
#include "bridge/worker.h"
#include "nightcap/network/proxy.h"
#include "nightcap/session/studio_experiences.h"
#include "nightcap/session/studio_recent.h"

namespace nightcap::ui {

class StudioController;

// The signed-in Studio user's experiences and their groups', and what Studio opened lately.
class ExperiencesController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    // The picked experiences: name, detail, badge, stats, note, thumbnail, thumbnailLoading, openable.
    Q_PROPERTY(nightcap::ui::RecordList* games READ games CONSTANT)
    Q_PROPERTY(nightcap::ui::RecordList* files READ files CONSTANT)
    // The last three things Studio opened, published or on disk, with `published` besides.
    Q_PROPERTY(nightcap::ui::RecordList* recent READ recent CONSTANT)
    // The dropdown's {label, value}: the user, then their groups. Empty until listed.
    Q_PROPERTY(QVariantList owners READ owners NOTIFY changed)
    Q_PROPERTY(QString owner READ owner NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(bool signedOut READ signedOut NOTIFY changed)
    // True once a list has arrived.
    Q_PROPERTY(bool listed READ listed NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)

public:
    struct Places {
        std::filesystem::path preferences;
        // Where a path Studio saved really is: the first prefix that matches is replaced.
        std::vector<std::pair<std::string, std::filesystem::path>> paths;
        std::filesystem::path home;
        std::filesystem::path thumbnails;
        std::filesystem::path config_file;
        // Studio's saved cookies, which hold its sign-in.
        std::filesystem::path cookie_jar;
    };
    // A read with Studio's sign-in; nullopt when nobody is signed in.
    using ReadSignedIn =
        std::function<Result<std::optional<std::string>>(const std::string& url, const std::atomic<bool>& cancel)>;

    ExperiencesController(Places places, StudioController* studio, bool online, QObject* parent = nullptr);

    RecordList* games() const { return games_; }
    RecordList* files() const { return files_; }
    RecordList* recent() const { return last_; }
    QVariantList owners() const;
    QString owner() const { return QString::number(owner_); }
    bool loading() const { return reading_ || listing_; }
    bool signedOut() const { return signed_out_; }
    bool listed() const { return experiences_.has_value(); }
    QString error() const { return error_; }
    // Replaces the network, for tests and screenshots.
    void set_fetch(ReadSignedIn read, session::FetchText fetch);

    Q_INVOKABLE void refresh();
    // Narrows what is listed: -1 for everything, 0 for the user's own, or a group.
    Q_INVOKABLE void choose(const QString& owner);
    // A row's `key`: a universe, or a place file's path.
    Q_INVOKABLE void open(const QString& key);
    Q_INVOKABLE QVariantMap details(const QString& key) const;

signals:
    void changed();

private:
    struct Files;
    struct Listing;
    void List();
    // Everything one listing asks, wherever the answers come from.
    static Listing Gather(const std::vector<std::int64_t>& opened, const ReadSignedIn& read,
                          const session::FetchText& fetch, const std::filesystem::path& pictures,
                          const std::atomic<bool>& cancel);
    void Take(Listing& listing);
    void Apply(Listing listing);
    // Where Roblox's last answers are kept; empty keeps none.
    std::filesystem::path KeptFile() const;
    void FetchPictures();
    void Show();
    void ShowRecent(std::int64_t now);
    const session::Experience* Find(std::int64_t universe) const;
    std::filesystem::path PictureFile(std::int64_t universe) const;
    QString Picture(std::int64_t universe) const;

    Places places_;
    StudioController* studio_;
    bool online_;
    RecordList* games_;
    RecordList* files_;
    RecordList* last_;
    std::vector<session::StudioFile> recent_;
    std::vector<session::StudioGame> recent_games_;
    std::vector<session::Experience> opened_;
    std::vector<session::StudioGroup> groups_;
    // The user's and every group's together; nothing until a list has arrived.
    std::optional<std::vector<session::Experience>> experiences_;
    static constexpr std::int64_t kAll = -1;
    std::int64_t owner_ = kAll;
    std::map<std::int64_t, std::int64_t> pictured_;
    std::set<std::int64_t> fetching_;
    std::set<std::int64_t> tried_;
    std::optional<network::Proxy> proxy_;
    ReadSignedIn read_;
    session::FetchText fetch_;
    QString error_;
    bool built_ = false;
    bool replaced_ = false;
    bool reading_ = false;
    bool listing_ = false;
    bool signed_out_ = false;
    // Last: it stops before what its jobs report to.
    Worker worker_;
};

}
