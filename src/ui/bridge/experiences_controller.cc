// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/experiences_controller.h"

#include <QDateTime>
#include <QLocale>
#include <QUrl>
#include <QVariantMap>

#include <algorithm>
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
#include "nightcap/auth/cookie_jar.h"
#include "nightcap/auth/secure_string.h"
#include "nightcap/network/http_client.h"
#endif

namespace nightcap::ui {

struct ExperiencesController::Files {
    std::vector<session::StudioFile> recent;
    std::vector<session::StudioGame> games;
    std::optional<network::Proxy> proxy;
};

struct ExperiencesController::Listing {
    bool signed_out = false;
    // An owner's list is missing.
    bool partial = false;
    std::string error;
    std::optional<std::vector<session::StudioGroup>> groups;
    std::optional<std::vector<session::Experience>> experiences;
    std::optional<std::vector<session::Experience>> opened;
    std::map<std::int64_t, std::int64_t> pictured;
};

namespace {

// Twice the widest card, for 2x screens, and the card's corner radius at that size.
constexpr QSize kPicture{480, 270};
constexpr double kPictureCorner = 16.0;
// Rows in Home's "Jump back in".
constexpr std::size_t kRecentRows = 3;

std::filesystem::path PictureIn(const std::filesystem::path& dir, std::int64_t universe) {
    return dir / ("experience-" + std::to_string(universe) + ".png");
}

// Roblox sends up to seven digits of a fraction; to the second is enough.
QDateTime Time(const std::string& iso) {
    return QDateTime::fromString(ToQString(iso.substr(0, 19)) + QLatin1Char('Z'), Qt::ISODate);
}

QString Short(std::int64_t number) {
    constexpr std::pair<std::int64_t, char> kSteps[] = {{1'000'000'000, 'B'}, {1'000'000, 'M'}, {1'000, 'K'}};
    for (const auto& [step, letter] : kSteps) {
        if (number < step) continue;
        // Cut, not rounded, so 999,999 never reads as 1000.0K.
        QString tenths = QLocale().toString(static_cast<double>(number * 10 / step) / 10.0, 'f', 1);
        if (tenths.endsWith(QLocale().decimalPoint() + QStringLiteral("0"))) tenths.chop(2);
        return tenths + QLatin1Char(letter);
    }
    return QString::number(number);
}

// The share of votes that are likes, or -1 before anyone has voted.
int Liked(const session::ExperienceStats& stats) {
    const std::int64_t votes = stats.up_votes + stats.down_votes;
    return votes > 0 ? static_cast<int>(stats.up_votes * 100 / votes) : -1;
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
                                                     std::filesystem::path cookie_jar) {
    auto http = std::make_shared<network::HttpClient>(options);
    return [http, cookie_jar](const std::string& url,
                              const std::atomic<bool>& cancel) -> Result<std::optional<std::string>> {
        if (!url.starts_with("https://develop.roblox.com/")) return fail("the sign-in goes only to develop.roblox.com");
        Result<std::optional<std::string>> stored = auth::read_studio_sign_in(cookie_jar);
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
      games_(new RecordList(
          {"key", "name", "detail", "badge", "stats", "note", "thumbnail", "thumbnailLoading", "openable"}, this)),
      files_(new RecordList(
          {"key", "name", "detail", "badge", "stats", "note", "thumbnail", "thumbnailLoading", "openable"}, this)),
      last_(new RecordList({"key", "name", "detail", "note", "thumbnail", "thumbnailLoading", "openable", "published"},
                           this)) {}

QVariantList ExperiencesController::owners() const {
    if (!experiences_) return {};
    const auto option = [](const QString& label, std::int64_t id) {
        return QVariantMap{{QStringLiteral("label"), label}, {QStringLiteral("value"), QString::number(id)}};
    };
    QVariantList owners{option(tr("All experiences"), kAll), option(tr("My experiences"), 0)};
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
            files.games = session::ReadStudioGames(places.preferences);
            if (!places.config_file.empty()) {
                const config::LoadResult config = config::Load(runtime::ProcessEnvironment(), places.config_file);
                files.proxy = config::EffectiveProxy(config.settings);
            }
            return files;
        },
        [this](Files files) {
            reading_ = false;
            recent_ = std::move(files.recent);
            recent_games_ = std::move(files.games);
#ifdef NIGHTCAP_HAS_ONLINE_LOOKUPS
            // Rebuilt when the proxy changes, so nothing leaves by a proxy the user replaced.
            if (online_ && !replaced_ && (!built_ || proxy_ != files.proxy)) {
                built_ = true;
                proxy_ = files.proxy;
                network::HttpOptions options;
                options.proxy = files.proxy;
                fetch_ = MakeFetch(std::make_shared<network::HttpClient>(options));
                read_ = MakeSignedInRead(options, places_.cookie_jar);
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
    Show();
    emit changed();
}

std::filesystem::path ExperiencesController::KeptFile() const {
    return places_.thumbnails.empty() ? places_.thumbnails : places_.thumbnails / "experiences.json";
}

ExperiencesController::Listing ExperiencesController::Gather(const std::vector<std::int64_t>& opened,
                                                             const ReadSignedIn& read, const session::FetchText& fetch,
                                                             const std::filesystem::path& pictures,
                                                             const std::atomic<bool>& cancel) {
    Listing listing;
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
    std::vector<std::int64_t> owners{0};
    if (listing.groups) {
        for (const session::StudioGroup& group : *listing.groups) owners.push_back(group.id);
    }
    // One that fails costs only its own list.
    for (const std::int64_t owner : owners) {
        if (cancel || listing.signed_out) return listing;
        std::optional<std::vector<session::Experience>> list;
        if (get(session::StudioExperiencesUrl(owner), body)) {
            list = session::ParseStudioExperiences(body);
            if (!list) listing.error = "Roblox sent something else";
        }
        if (!list) {
            listing.partial = true;
            continue;
        }
        if (!listing.experiences) listing.experiences.emplace();
        for (session::Experience& experience : *list) {
            experience.group = owner;
            listing.experiences->push_back(std::move(experience));
        }
    }
    if (listing.signed_out || !listing.experiences) return listing;
    std::ranges::stable_sort(*listing.experiences, std::ranges::greater{}, &session::Experience::updated);
    if (!opened.empty() && get(session::StudioUniversesUrl(opened), body))
        listing.opened = session::ParseStudioExperiences(body);

    const std::vector<std::vector<session::Experience>*> lists{
        &*listing.experiences, listing.opened ? &*listing.opened : nullptr};
    // Pictures are looked up once each, and only for those without a fresh one.
    std::vector<session::Experience> wanted;
    for (std::vector<session::Experience>* list : lists) {
        if (list == nullptr) continue;
        session::LookUpStats(*list, fetch, cancel);
        for (const session::Experience& experience : *list) {
            const auto written = pictures.empty() ? std::nullopt : Written(PictureIn(pictures, experience.universe));
            if (written) listing.pictured[experience.universe] = *written;
            if (!pictures.empty() && (!written || !Fresh(*written)) &&
                !std::ranges::contains(wanted, experience.universe, &session::Experience::universe))
                wanted.push_back(experience);
        }
    }
    session::LookUpPictures(wanted, fetch, cancel);
    for (std::vector<session::Experience>* list : lists) {
        if (list == nullptr) continue;
        for (session::Experience& experience : *list) {
            const auto found = std::ranges::find(wanted, experience.universe, &session::Experience::universe);
            if (found != wanted.end()) experience.picture_url = found->picture_url;
        }
    }
    return listing;
}

void ExperiencesController::List() {
    if (listing_ || !read_ || !fetch_) {
        emit changed();
        return;
    }
    listing_ = true;
    emit changed();
    std::vector<std::int64_t> opened;
    for (const session::StudioGame& game : recent_games_) {
        if (opened.size() == kRecentRows) break;
        opened.push_back(game.universe);
    }
    // The same address for the same three, whichever Studio opened last.
    std::ranges::sort(opened);
    // What Roblox said last time goes on screen while it is asked again: the worker runs these in order.
    if (!experiences_ && !KeptFile().empty()) {
        worker_.Run(
            this,
            [opened, file = KeptFile(), dir = places_.thumbnails](std::stop_token) {
                const session::ListingAnswers kept = session::ReadListingAnswers(file);
                const auto answer = [&kept](const std::string& url, const std::atomic<bool>&) -> Result<std::string> {
                    const auto found = kept.find(url);
                    if (found == kept.end()) return fail("not kept");
                    return found->second;
                };
                const auto read = [&answer](const std::string& url,
                                            const std::atomic<bool>& cancel) -> Result<std::optional<std::string>> {
                    Result<std::string> body = answer(url, cancel);
                    if (!body) return fail(body.error().message);
                    return std::optional<std::string>(std::move(*body));
                };
                const std::atomic<bool> cancel{false};
                return Gather(opened, read, answer, dir, cancel);
            },
            [this](Listing listing) {
                Take(listing);
                Show();
                emit changed();
            },
            OnQuit::kCancel);
    }
    worker_.Run(
        this,
        [opened, read = read_, fetch = fetch_, file = KeptFile(), dir = places_.thumbnails](std::stop_token stop) {
            std::atomic<bool> cancel{false};
            const std::stop_callback on_stop(stop, [&cancel] { cancel = true; });
            session::ListingAnswers answers;
            const auto read_and_note = [&](const std::string& url, const std::atomic<bool>& stopped) {
                Result<std::optional<std::string>> got = read(url, stopped);
                if (got && got->has_value()) answers[url] = **got;
                return got;
            };
            const auto fetch_and_note = [&](const std::string& url, const std::atomic<bool>& stopped) {
                Result<std::string> got = fetch(url, stopped);
                if (got) answers[url] = *got;
                return got;
            };
            Listing listing = Gather(opened, read_and_note, fetch_and_note, dir, cancel);
            if (file.empty()) return listing;
            std::error_code ignored;
            if (listing.signed_out) {
                std::filesystem::remove(file, ignored);
            } else if (listing.experiences && !listing.partial && !cancel) {
                // Kept for next time only; a failed write costs an empty page at launch.
                (void)session::KeepListingAnswers(file, answers);
            }
            return listing;
        },
        [this](Listing listing) { Apply(std::move(listing)); }, OnQuit::kCancel);
}

void ExperiencesController::Take(Listing& listing) {
    if (listing.groups) groups_ = std::move(*listing.groups);
    // A list short of an owner's replaces nothing that is already there.
    if (listing.experiences && (!listing.partial || !experiences_)) experiences_ = std::move(*listing.experiences);
    if (listing.opened) opened_ = std::move(*listing.opened);
    pictured_.merge(listing.pictured);
}

void ExperiencesController::Apply(Listing listing) {
    listing_ = false;
    signed_out_ = listing.signed_out;
    error_ = ToQString(listing.error);
    if (listing.signed_out) {
        groups_.clear();
        experiences_.reset();
        opened_.clear();
        owner_ = kAll;
    } else {
        Take(listing);
    }
    // A group the user has left can't stay picked.
    if (owner_ > 0 && !std::ranges::contains(groups_, owner_, &session::StudioGroup::id)) owner_ = kAll;
    FetchPictures();
    Show();
    emit changed();
}

void ExperiencesController::FetchPictures() {
    if (places_.thumbnails.empty()) return;
    std::vector<session::Experience> shown = opened_;
    if (experiences_) shown.insert(shown.end(), experiences_->begin(), experiences_->end());
    for (const session::Experience& experience : shown) {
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

const session::Experience* ExperiencesController::Find(std::int64_t universe) const {
    const auto in = [universe](const std::vector<session::Experience>& list) -> const session::Experience* {
        const auto found = std::ranges::find(list, universe, &session::Experience::universe);
        return found == list.end() ? nullptr : &*found;
    };
    if (experiences_) {
        if (const session::Experience* found = in(*experiences_)) return found;
    }
    return in(opened_);
}

QString ExperiencesController::Picture(std::int64_t universe) const {
    const auto pictured = pictured_.find(universe);
    if (pictured == pictured_.end()) return {};
    QUrl url = QUrl::fromLocalFile(ToQString(PictureFile(universe).string()));
    url.setQuery(QStringLiteral("v=%1").arg(pictured->second));
    return url.toString();
}

void ExperiencesController::Show() {
    const std::int64_t now = QDateTime::currentSecsSinceEpoch();
    QList<QVariantList> games;
    if (experiences_) {
        for (const session::Experience& experience : *experiences_) {
            if (owner_ != kAll && experience.group != owner_) continue;
            const QDateTime updated = Time(experience.updated);
            const QString ago = updated.isValid() ? ServersController::Ago(updated.toSecsSinceEpoch(), now) : QString();
            QStringList stats;
            if (experience.stats) {
                stats << tr("%1 playing").arg(Short(experience.stats->playing))
                      << tr("%1 visits").arg(Short(experience.stats->visits));
                if (const int liked = Liked(*experience.stats); liked >= 0) stats << tr("%1% liked").arg(liked);
            }
            // In the mixed list a group's card says whose it is, first, so a narrow card cuts the date instead.
            QStringList detail;
            if (owner_ == kAll) {
                const auto group = std::ranges::find(groups_, experience.group, &session::StudioGroup::id);
                if (group != groups_.end()) detail << ToQString(group->name);
            }
            if (!ago.isEmpty()) detail << tr("Updated %1").arg(ago);
            games.push_back(
                {QString::number(experience.universe), ToQString(experience.name), detail.join(QStringLiteral(" · ")),
                 experience.is_public ? tr("Public") : tr("Private"), stats.join(QStringLiteral(" · ")), QString(),
                 Picture(experience.universe), fetching_.contains(experience.universe), experience.root_place > 0});
        }
    }
    games_->Sync(std::move(games), "key");

    QList<QVariantList> files;
    for (const session::StudioFile& file : recent_) {
        const std::filesystem::path path = file.path;
        const QString ago = ServersController::Ago(file.opened, now);
        files.push_back(
            {ToQString(file.path), ToQString(path.filename().string()),
             ago.isEmpty() ? QString() : tr("Last opened: %1").arg(ago), QString(), QString(),
             Folder(path, places_.home), QString(), false, true});
    }
    files_->Sync(std::move(files), "key");
    ShowRecent(now);
}

void ExperiencesController::ShowRecent(std::int64_t now) {
    const auto opened = [now](std::int64_t then) {
        const QString ago = ServersController::Ago(then, now);
        return ago.isEmpty() ? QString() : tr("Opened %1").arg(ago);
    };
    std::vector<std::pair<std::int64_t, QVariantList>> rows;
    for (const session::StudioGame& game : recent_games_) {
        const session::Experience* experience = Find(game.universe);
        if (experience == nullptr) continue;
        rows.push_back(
            {game.opened,
             {QString::number(game.universe), ToQString(experience->name), opened(game.opened),
              experience->is_public ? tr("Public") : tr("Private"), Picture(game.universe),
              fetching_.contains(game.universe), experience->root_place > 0, true}});
    }
    for (const session::StudioFile& file : recent_) {
        const std::filesystem::path path = file.path;
        rows.push_back(
            {file.opened,
             {ToQString(file.path), ToQString(path.filename().string()), opened(file.opened),
              Folder(path, places_.home), QString(), false, true, false}});
    }
    std::ranges::stable_sort(rows, std::ranges::greater{}, &std::pair<std::int64_t, QVariantList>::first);
    QList<QVariantList> last;
    for (std::size_t i = 0; i < std::min(rows.size(), kRecentRows); ++i) last.push_back(std::move(rows[i].second));
    last_->Sync(std::move(last), "key");
}

QVariantMap ExperiencesController::details(const QString& key) const {
    const session::Experience* experience = Find(key.toLongLong());
    if (experience == nullptr) return {};
    const auto entry = [](const QString& label, const QString& value) {
        return QVariantMap{{QStringLiteral("label"), label}, {QStringLiteral("value"), value}};
    };
    QVariantList stats;
    if (experience->stats) {
        const session::ExperienceStats& numbers = *experience->stats;
        const QLocale locale;
        stats << entry(tr("Playing now"), locale.toString(static_cast<qlonglong>(numbers.playing)))
              << entry(tr("Visits"), Short(numbers.visits)) << entry(tr("Favorites"), Short(numbers.favorites));
        const int liked = Liked(numbers);
        stats << entry(tr("Liked"), liked < 0 ? QStringLiteral("–") : tr("%1%").arg(liked))
              << entry(tr("Server size"), QString::number(numbers.server_size))
              << entry(tr("Genre"), numbers.genre.empty() ? QStringLiteral("–") : ToQString(numbers.genre));
    }
    QVariantList facts;
    for (const auto& [label, iso] :
         {std::pair{tr("Created"), experience->created}, std::pair{tr("Updated"), experience->updated}}) {
        const QDateTime time = Time(iso);
        if (time.isValid()) facts << entry(label, QLocale().toString(time.toLocalTime().date(), QLocale::ShortFormat));
    }
    QVariantList ids{entry(tr("Universe ID"), QString::number(experience->universe))};
    if (experience->root_place > 0) ids << entry(tr("Place ID"), QString::number(experience->root_place));
    return {
        {QStringLiteral("key"), key},
        {QStringLiteral("name"), ToQString(experience->name)},
        {QStringLiteral("description"), ToQString(experience->description).trimmed()},
        {QStringLiteral("badge"), experience->is_public ? tr("Public") : tr("Private")},
        {QStringLiteral("thumbnail"), Picture(experience->universe)},
        {QStringLiteral("openable"), experience->root_place > 0},
        {QStringLiteral("stats"), stats},
        {QStringLiteral("facts"), facts},
        {QStringLiteral("ids"), ids},
        {QStringLiteral("page"), experience->root_place > 0
                                     ? QStringLiteral("https://www.roblox.com/games/%1").arg(experience->root_place)
                                     : QString()},
    };
}

void ExperiencesController::open(const QString& key) {
    const std::string path = key.toStdString();
    if (std::ranges::contains(recent_, path, &session::StudioFile::path)) {
        studio_->openFile(path);
        return;
    }
    const session::Experience* experience = Find(key.toLongLong());
    if (experience != nullptr && experience->root_place > 0)
        studio_->openPlace(experience->root_place, experience->universe);
}

}
