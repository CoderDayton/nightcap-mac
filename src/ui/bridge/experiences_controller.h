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

// The signed-in Studio user's experiences and their groups', and the place files opened lately.
class ExperiencesController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    // The chosen owner's experiences: name, detail, note, thumbnail, thumbnailLoading, openable.
    Q_PROPERTY(nightcap::ui::RecordList* games READ games CONSTANT)
    Q_PROPERTY(nightcap::ui::RecordList* files READ files CONSTANT)
    // The dropdown's {label, value}: the user, then their groups. Empty until listed.
    Q_PROPERTY(QVariantList owners READ owners NOTIFY changed)
    Q_PROPERTY(QString owner READ owner NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(bool signedOut READ signedOut NOTIFY changed)
    // True once the chosen owner's list has arrived.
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
    QVariantList owners() const;
    QString owner() const { return QString::number(owner_); }
    bool loading() const { return reading_ || listing_; }
    bool signedOut() const { return signed_out_; }
    bool listed() const { return lists_.contains(owner_); }
    QString error() const { return error_; }
    // Replaces the network, for tests and screenshots.
    void set_fetch(ReadSignedIn read, session::FetchText fetch);

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void choose(const QString& owner);
    Q_INVOKABLE void openGame(int row);
    Q_INVOKABLE void openFile(int row);

signals:
    void changed();

private:
    struct Files;
    struct Listing;
    void List();
    void Apply(Listing listing);
    void FetchPictures();
    void Show();
    std::filesystem::path PictureFile(std::int64_t universe) const;

    Places places_;
    StudioController* studio_;
    bool online_;
    RecordList* games_;
    RecordList* files_;
    std::vector<session::StudioFile> recent_;
    std::vector<session::StudioGroup> groups_;
    // Experiences by group, the user's own under 0.
    std::map<std::int64_t, std::vector<session::Experience>> lists_;
    std::int64_t owner_ = 0;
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
