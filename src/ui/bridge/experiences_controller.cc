// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/experiences_controller.h"

#include <QDateTime>
#include <QUrl>
#include <QVariantMap>

#include <atomic>
#include <memory>
#include <stop_token>

#include "bridge/servers_controller.h"
#include "bridge/studio_controller.h"
#include "bridge/thumbnails.h"
#include "bridge/value_convert.h"
#include "nightcap/config/load.h"
#include "nightcap/instance/launch_link.h"
#include "nightcap/runtime/env.h"

#ifdef NIGHTCAP_HAS_ONLINE_LOOKUPS
#include <cstdlib>

#include "nightcap/auth/cookie_jar.h"
#include "nightcap/auth/credential.h"
#include "nightcap/auth/keyring.h"
#include "nightcap/auth/secure_string.h"
#include "nightcap/network/http_client.h"
#endif

namespace nightcap::ui {

struct ExperiencesController::Files {
    std::vector<session::StudioFile> recent;
    std::optional<network::Proxy> proxy;
};

struct ExperiencesController::Listing {
    std::int64_t owner = 0;
    bool signed_out = false;
    std::string error;
    std::optional<std::vector<session::StudioGroup>> groups;
    std::optional<std::vector<session::Experience>> experiences;
    std::map<std::int64_t, std::int64_t> pictured;
};

namespace {

// Twice the widest card, for 2x screens, and the card's corner radius at that size.
constexpr QSize kPicture{480, 270};
constexpr double kPictureCorner = 16.0;

std::filesystem::path PictureIn(const std::filesystem::path& dir, std::int64_t universe) {
    return dir / ("universe-" + std::to_string(universe) + ".png");
}

std::filesystem::path HostPath(const ExperiencesController::Places& places, const std::string& saved) {
    for (const auto& [prefix, directory] : places.paths) {
        if (saved.starts_with(prefix + "/")) return directory / saved.substr(prefix.size() + 1);
    }
    return saved;
}

QString Folder(const std::filesystem::path& file, const std::filesystem::path& home) {
    const std::string folder = file.parent_path().string();
    const std::string root = home.string();
    if (!root.empty() && (folder == root || folder.starts_with(root + "/")))
        return ToQString("~" + folder.substr(root.size()));
    return ToQString(folder);
}

#ifdef NIGHTCAP_HAS_ONLINE_LOOKUPS
// The sign-in is read for each request and wiped after it; only Roblox's develop API gets it, and no redirect is
// followed.
ExperiencesController::ReadSignedIn MakeSignedInRead(const network::HttpOptions& options,
                                                     std::filesystem::path sign_in_file) {
    auto http = std::make_shared<network::HttpClient>(options);
    return [http, sign_in_file](const std::string& url,
                                const std::atomic<bool>& cancel) -> Result<std::optional<std::string>> {
        if (!url.starts_with("https://develop.roblox.com/")) return fail("the sign-in goes only to develop.roblox.com");
        auth::CredentialStore store({sign_in_file, auth::use_keyring(std::getenv("NIGHTCAP_KEYRING")), nullptr});
        Result<std::optional<std::string>> stored = store.load();
        if (!stored) return fail(stored.error().message);
        if (!stored->has_value()) return std::optional<std::string>();
        // An initializer list would copy the sign-in and leave that copy unwiped.
        std::vector<std::string> headers;
        headers.push_back("Cookie: " + std::string(auth::kSignInCookie) + "=" + **stored);
        auth::wipe(**stored);
        network::HttpResult got = http->Get(url, headers, &cancel);
        for (std::string& header : headers) auth::wipe(header);
        if (got) return std::optional<std::string>(std::move(got->body));
        // An expired sign-in is nobody signed in.
        if (got.error().status == 401) return std::optional<std::string>();
        return fail(network::DescribeHttpError(got.error()));
    };
}
#endif

}

ExperiencesController::ExperiencesController(Places places, StudioController* studio, bool online, QObject* parent)
    : QObject(parent),
      places_(std::move(places)),
      studio_(studio),
      online_(online),
      games_(new RecordList({"key", "name", "detail", "note", "thumbnail", "thumbnailLoading", "openable"}, this)),
      files_(new RecordList({"key", "name", "detail", "note", "thumbnail", "thumbnailLoading", "openable"}, this)) {}

QVariantList ExperiencesController::owners() const {
    if (!lists_.contains(0)) return {};
    const auto option = [](const QString& label, std::int64_t id) {
        return QVariantMap{{QStringLiteral("label"), label}, {QStringLiteral("value"), QString::number(id)}};
    };
    QVariantList owners{option(tr("My experiences"), 0)};
    for (const session::StudioGroup& group : groups_) owners.push_back(option(ToQString(group.name), group.id));
    return owners;
}

void ExperiencesController::set_fetch(ReadSignedIn read, session::FetchText fetch) {
    read_ = std::move(read);
    fetch_ = std::move(fetch);
    replaced_ = true;
}

std::filesystem::path ExperiencesController::PictureFile(std::int64_t universe) const {
    return PictureIn(places_.thumbnails, universe);
}

void ExperiencesController::refresh() {
    if (reading_) return;
    reading_ = true;
    emit changed();
    worker_.Run(
        this,
        [places = places_](std::stop_token) {
            Files files;
            for (session::StudioFile& file : session::ReadStudioFiles(places.preferences)) {
                const std::filesystem::path host = HostPath(places, file.path);
                std::error_code error;
                if (!instance::is_roblox_place_path(host.native()) || !std::filesystem::is_regular_file(host, error))
                    continue;
                file.path = host.string();
                files.recent.push_back(std::move(file));
            }
            if (!places.config_file.empty()) {
                const config::LoadResult config = config::Load(runtime::ProcessEnvironment(), places.config_file);
                files.proxy = config::EffectiveProxy(config.settings);
            }
            return files;
        },
        [this](Files files) {
            reading_ = false;
            recent_ = std::move(files.recent);
#ifdef NIGHTCAP_HAS_ONLINE_LOOKUPS
            // Rebuilt when the proxy changes, so nothing leaves by a proxy the user replaced.
            if (online_ && !replaced_ && (!built_ || proxy_ != files.proxy)) {
                built_ = true;
                proxy_ = files.proxy;
                network::HttpOptions options;
                options.proxy = files.proxy;
                fetch_ = MakeFetch(std::make_shared<network::HttpClient>(options));
                read_ = MakeSignedInRead(options, places_.sign_in_file);
            }
#endif
            Show();
            List();
        },
        OnQuit::kCancel);
}

void ExperiencesController::choose(const QString& owner) {
    const std::int64_t wanted = owner.toLongLong();
    if (wanted == owner_) return;
    owner_ = wanted;
    error_.clear();
    Show();
    List();
}

void ExperiencesController::List() {
    if (listing_ || !read_ || !fetch_) {
        emit changed();
        return;
    }
    listing_ = true;
    emit changed();
    worker_.Run(
        this,
        [owner = owner_, read = read_, fetch = fetch_, dir = places_.thumbnails](std::stop_token stop) {
            std::atomic<bool> cancel{false};
            const std::stop_callback on_stop(stop, [&cancel] { cancel = true; });
            Listing listing;
            listing.owner = owner;
            // Returns false, with the reason noted, when there is nothing to parse.
            const auto get = [&](const std::string& url, std::string& body) {
                Result<std::optional<std::string>> got = read(url, cancel);
                if (!got) {
                    listing.error = got.error().message;
                } else if (!got->has_value()) {
                    listing.signed_out = true;
                } else {
                    body = std::move(**got);
                    return true;
                }
                return false;
            };
            std::string body;
            if (!get(std::string(session::kStudioGroupsUrl), body)) return listing;
            listing.groups = session::ParseStudioGroups(body);
            if (!get(session::StudioExperiencesUrl(owner), body)) return listing;
            listing.experiences = session::ParseStudioExperiences(body);
            if (!listing.experiences) {
                listing.error = "Roblox sent something else";
                return listing;
            }
            // Pictures are looked up only for those without a fresh one.
            std::vector<session::Experience> wanted;
            for (const session::Experience& experience : *listing.experiences) {
                const auto written = dir.empty() ? std::nullopt : Written(PictureIn(dir, experience.universe));
                if (written) listing.pictured[experience.universe] = *written;
                if (!dir.empty() && (!written || !Fresh(*written))) wanted.push_back(experience);
            }
            session::LookUpPictures(wanted, fetch, cancel);
            for (const session::Experience& found : wanted) {
                for (session::Experience& experience : *listing.experiences) {
                    if (experience.universe == found.universe) experience.picture_url = found.picture_url;
                }
            }
            return listing;
        },
        [this](Listing listing) { Apply(std::move(listing)); }, OnQuit::kCancel);
}

void ExperiencesController::Apply(Listing listing) {
    listing_ = false;
    signed_out_ = listing.signed_out;
    error_ = ToQString(listing.error);
    if (listing.signed_out) {
        groups_.clear();
        lists_.clear();
        owner_ = 0;
    } else {
        if (listing.groups) groups_ = std::move(*listing.groups);
        if (listing.experiences) lists_[listing.owner] = std::move(*listing.experiences);
        pictured_.merge(listing.pictured);
    }
    const bool gone =
        owner_ != 0 && listing.groups && !std::ranges::contains(groups_, owner_, &session::StudioGroup::id);
    if (gone) owner_ = 0;
    FetchPictures();
    Show();
    // A pick made during the request still needs its own list.
    if (!listing.signed_out && owner_ != listing.owner) {
        List();
    } else {
        emit changed();
    }
}

void ExperiencesController::FetchPictures() {
    const auto list = lists_.find(owner_);
    if (list == lists_.end() || places_.thumbnails.empty()) return;
    for (const session::Experience& experience : list->second) {
        if (!CdnImage(experience.picture_url) || tried_.contains(experience.universe) ||
            !fetching_.insert(experience.universe).second)
            continue;
        worker_.Run(
            this,
            [url = experience.picture_url, file = PictureFile(experience.universe),
             fetch = fetch_](std::stop_token stop) -> std::optional<std::int64_t> {
                std::atomic<bool> cancel{false};
                const std::stop_callback on_stop(stop, [&cancel] { cancel = true; });
                const Result<std::string> body = fetch(url, cancel);
                // A stale picture still beats none when the refetch fails.
                if (body) SaveThumbnail(*body, file, kPicture, kPictureCorner);
                return Written(file);
            },
            [this, universe = experience.universe](std::optional<std::int64_t> written) {
                fetching_.erase(universe);
                tried_.insert(universe);
                if (written) pictured_.insert_or_assign(universe, *written);
                Show();
            },
            OnQuit::kCancel);
    }
}

void ExperiencesController::Show() {
    const std::int64_t now = QDateTime::currentSecsSinceEpoch();
    QList<QVariantList> games;
    if (const auto list = lists_.find(owner_); list != lists_.end()) {
        for (const session::Experience& experience : list->second) {
            QString thumbnail;
            if (const auto pictured = pictured_.find(experience.universe); pictured != pictured_.end()) {
                QUrl url = QUrl::fromLocalFile(ToQString(PictureFile(experience.universe).string()));
                url.setQuery(QStringLiteral("v=%1").arg(pictured->second));
                thumbnail = url.toString();
            }
            // To the second: Roblox sends seven digits of a fraction.
            const QDateTime updated =
                QDateTime::fromString(ToQString(experience.updated.substr(0, 19)) + QLatin1Char('Z'), Qt::ISODate);
            const QString ago = updated.isValid() ? ServersController::Ago(updated.toSecsSinceEpoch(), now) : QString();
            const QString shared = experience.is_public ? tr("Public") : tr("Private");
            games.push_back(
                {QString::number(experience.universe), ToQString(experience.name),
                 ago.isEmpty() ? QString() : tr("Updated %1").arg(ago), shared, thumbnail,
                 fetching_.contains(experience.universe), experience.root_place > 0});
        }
    }
    games_->Sync(std::move(games), "key");

    QList<QVariantList> files;
    for (const session::StudioFile& file : recent_) {
        const std::filesystem::path path = file.path;
        const QString ago = ServersController::Ago(file.opened, now);
        files.push_back(
            {ToQString(file.path), ToQString(path.filename().string()),
             ago.isEmpty() ? QString() : tr("Last opened: %1").arg(ago), Folder(path, places_.home), QString(), false,
             true});
    }
    files_->Sync(std::move(files), "key");
}

void ExperiencesController::openGame(int row) {
    const auto list = lists_.find(owner_);
    if (list == lists_.end() || row < 0 || std::cmp_greater_equal(row, list->second.size())) return;
    const session::Experience& experience = list->second[static_cast<std::size_t>(row)];
    if (experience.root_place > 0) studio_->openPlace(experience.root_place, experience.universe);
}

void ExperiencesController::openFile(int row) {
    if (row < 0 || std::cmp_greater_equal(row, recent_.size())) return;
    studio_->openFile(recent_[static_cast<std::size_t>(row)].path);
}

}
