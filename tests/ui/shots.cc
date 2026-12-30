// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QLinearGradient>
#include <QRadialGradient>
#include <QPainter>
#include <QPalette>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QStyleHints>
#include <QTest>

#include <chrono>
#include <thread>

#include <cstdio>
#include <memory>
#include <vector>

#include "app/arguments.h"
#include "app/dialog_session.h"
#include "app/identity.h"
#include "app/settings_app.h"
#include "nightcap/desktop/dialog.h"
#include "nightcap/runtime/build_info.h"
#include "nightcap/session/server_history.h"
#include "support/scratch.h"
#include "ui/scratch_backend.h"
#include "ui/shot_seed.h"

namespace nightcap::ui::testing {
namespace {

struct Size {
    int width;
    int height;
};

constexpr Size kSizes[] = {{1600, 900}, {1040, 760}, {640, 560}};

void Settle(Backend* backend = nullptr) {
    QTest::qWait(60);
    if (backend != nullptr &&
        !QTest::qWaitFor([backend] { return !backend->worker()->busy() && !backend->network_worker()->busy(); },
                         5000)) {
        std::fprintf(stderr, "[shots] the worker is still busy\n");
    }
    QTest::qWait(260);
}

bool Save(QQuickWindow* window, const QString& file) {
    const QImage image = window->grabWindow();
    if (image.isNull() || !image.save(file)) {
        std::fprintf(stderr, "[shots] cannot save %s\n", qPrintable(file));
        return false;
    }
    std::printf("%s %dx%d\n", qPrintable(file), image.width(), image.height());
    return true;
}

int PageIndex(Backend& backend, const QString& id) {
    for (int page = 0; page < backend.pages()->count(); ++page) {
        if (backend.pages()->value(page, QStringLiteral("pageId")).toString() == id) return page;
    }
    return 0;
}

QObject* FindIn(QQuickItem* item, const QString& name) {
    if (QObject* found = item->findChild<QObject*>(name, Qt::FindDirectChildrenOnly)) return found;
    for (QQuickItem* child : item->childItems()) {
        if (QObject* found = FindIn(child, name)) return found;
    }
    return nullptr;
}

struct Popup {
    const char* name;
    const char* page;
    const char* object;
    QVariant argument;
    const char* property = nullptr;
    QVariant value;
};

bool ShootPopups(Backend& backend, QQuickWindow* window, const QString& out, const QString& theme) {
    const Popup popups[] = {
        {"search", "game", "search", {}, nullptr, {}},
        {"about", "game", "about", {}, nullptr, {}},
        {"tip", "game", "tip", {}, nullptr, {}},
        {"recording", "overlays", "keyRecorder", {}, nullptr, {}},
        {"unsaved", "fflags", "discardGuard", {}, nullptr, {}},
        {"preset-name", "fflags", "nameSheet", QStringLiteral("new"), nullptr, {}},
        {"text-error", "fflags", "textSheet", {}, "problem", QStringLiteral("Line 3: a value must follow the colon")},
        {"gamescope", "game", "gamescopeSheet", {}, nullptr, {}},
        {"variable", "game", "variableSheet", {}, nullptr, {}},
    };
    window->resize(kSizes[0].width, kSizes[0].height);
    bool ok = true;
    for (const Popup& popup : popups) {
        window->setProperty("page", PageIndex(backend, QString::fromLatin1(popup.page)));
        Settle(&backend);
        QObject* sheet = window->findChild<QObject*>(QString::fromLatin1(popup.object));
        if (sheet == nullptr) sheet = FindIn(window->contentItem(), QString::fromLatin1(popup.object));
        if (sheet == nullptr) {
            std::fprintf(stderr, "[shots] no popup named %s\n", popup.object);
            ok = false;
            continue;
        }
        const bool opened = popup.argument.isValid()
                                ? QMetaObject::invokeMethod(sheet, "ask", Q_ARG(QString, popup.argument.toString()))
                                : QMetaObject::invokeMethod(sheet, "open");
        if (!opened) std::fprintf(stderr, "[shots] cannot open %s\n", popup.object);
        if (std::string_view(popup.name) == "search") {
            if (QObject* field = FindIn(window->contentItem(), QStringLiteral("searchField")); field != nullptr) {
                field->setProperty("text", QStringLiteral("frame"));
            } else {
                backend.search()->setQuery(QStringLiteral("frame"));
            }
        }
        Settle(&backend);
        if (popup.property != nullptr) sheet->setProperty(popup.property, popup.value);
        Settle(&backend);
        ok = opened &&
             Save(window, QStringLiteral("%1/%2-popup-%3.png").arg(out, theme, QString::fromLatin1(popup.name))) && ok;
        QMetaObject::invokeMethod(sheet, "close");
        Settle(&backend);
    }
    return ok;
}

// Appearance over a picture, dimmed and then blurred, back to no background after.
bool ShootBackground(Backend& backend, QQuickWindow* window, const std::filesystem::path& root,
                     const std::function<QImage(const QString&)>& shoot) {
    QImage picture(1600, 900, QImage::Format_RGB32);
    QPainter painter(&picture);
    // Soft throughout, so the shots show the background's treatment rather than edges in the picture.
    QLinearGradient sky(0, 0, 1600, 900);
    sky.setColorAt(0, QColor(232, 120, 60));
    sky.setColorAt(1, QColor(30, 110, 130));
    painter.fillRect(picture.rect(), sky);
    QRadialGradient glow(QPointF(1150, 260), 420);
    glow.setColorAt(0, QColor(250, 220, 120, 230));
    glow.setColorAt(1, QColor(250, 220, 120, 0));
    painter.fillRect(picture.rect(), glow);
    painter.end();
    const QString file = QString::fromStdString((root / "backdrop.png").string());
    if (!picture.save(file)) return false;
    int appearance = 0;
    for (int page = 0; page < backend.pages()->count(); ++page) {
        if (backend.pages()->value(page, QStringLiteral("pageId")).toString() == QLatin1String("appearance")) {
            appearance = page;
        }
    }
    window->setProperty("page", appearance);
    ConfigController* config = backend.config();
    const auto set = [config](const char* key, const QVariant& value) {
        SettingItem* item = config->item(QString::fromLatin1(key));
        return item != nullptr && item->set(value);
    };
    bool ok = set("launcher.background_file", file) && set("launcher.background", QStringLiteral("picture"));
    ok = ok && QTest::qWaitFor([&backend] { return backend.background()->shown(); }, 5000);
    if (!ok) std::fprintf(stderr, "[shots] the background picture never showed\n");
    ok = !shoot(QStringLiteral("background")).isNull() && ok;
    QMetaObject::invokeMethod(window, "show", Q_ARG(QString, QStringLiteral("home")));
    ok = !shoot(QStringLiteral("background-home")).isNull() && ok;
    QMetaObject::invokeMethod(window, "show", Q_ARG(QString, QString()));
    ok = set("launcher.background_blur", 16) && ok;
    QTest::qWait(300);
    ok = !shoot(QStringLiteral("background-blur")).isNull() && ok;
    set("launcher.background_blur", 0);
    set("launcher.background", QStringLiteral("none"));
    set("launcher.background_file", QString());
    QTest::qWait(300);
    window->setProperty("page", 0);
    return ok;
}

bool ShootSettings(const QString& out, const QString& theme) {
    test_support::ScratchDir scratch;
    SeedSettings(scratch.path());
    Backend backend(ScratchOptions(scratch.path(), std::make_shared<FakeAudio>()));
    backend.desktop()->set_opener([](const QUrl&) { return true; });
    SettingsApp settings(&backend);
    if (!settings.Load(QStringLiteral("settings"))) return false;
    QQuickWindow* window = settings.window();
    bool ok = true;
    for (const Size& size : kSizes) {
        window->resize(size.width, size.height);
        for (int page = 0; page < backend.pages()->count(); ++page) {
            window->setProperty("page", page);
            Settle(&backend);
            const QString name = backend.pages()->value(page, QStringLiteral("pageId")).toString();
            ok =
                Save(window,
                     QStringLiteral("%1/%2-%3x%4-%5.png").arg(out, theme).arg(size.width).arg(size.height).arg(name)) &&
                ok;
        }
    }
    // Whole pages, top to bottom, for reviewing a page's order and spacing at a glance.
    for (int page = 0; page < backend.pages()->count(); ++page) {
        window->resize(1040, 3000);
        window->setProperty("page", page);
        Settle(&backend);
        const QString name = backend.pages()->value(page, QStringLiteral("pageId")).toString();
        ok = Save(window, QStringLiteral("%1/%2-full-%3.png").arg(out, theme, name)) && ok;
    }
    window->resize(kSizes[0].width, kSizes[0].height);
    window->setProperty("page", 0);
    backend.say(QStringLiteral("Font set to Inter"));
    Settle(&backend);
    ok = Save(window, QStringLiteral("%1/%2-status.png").arg(out, theme)) && ok;
    backend.clearStatus();
    // Desktop colors switched on and off while the window is open. Kirigami keeps one theme for the process,
    // made in the first engine, so this runs here rather than in a later window.
    const QString first = QStringLiteral("%1/%2-%3x%4-%5.png")
                              .arg(out, theme)
                              .arg(kSizes[0].width)
                              .arg(kSizes[0].height)
                              .arg(backend.pages()->value(0, QStringLiteral("pageId")).toString());
    const auto shoot = [&](const QString& name) {
        backend.clearStatus();
        Settle(&backend);
        QTest::qWait(200);
        const QString path = QStringLiteral("%1/%2-%3.png").arg(out, theme, name);
        return Save(window, path) ? QImage(path) : QImage();
    };
    ThemeController* themes = backend.theme();
    SettingItem* colors = backend.config()->item(QStringLiteral("launcher.desktop_colors"));
    if (colors == nullptr || !colors->set(true)) {
        std::fprintf(stderr, "[shots] cannot turn on desktop colors\n");
        ok = false;
    } else {
        const QImage on = shoot(QStringLiteral("desktop-colors"));
        colors->set(false);
        const QImage off = shoot(QStringLiteral("desktop-colors-off"));
        if (on.isNull() || on == QImage(first)) {
            std::fprintf(stderr, "[shots] turning on desktop colors left the window as it was\n");
            ok = false;
        }
        if (off.isNull() || off != QImage(first)) {
            std::fprintf(stderr, "[shots] turning off desktop colors left the window different from its first shot\n");
            ok = false;
        }
    }
    ok = ShootBackground(backend, window, scratch.path(), shoot) && ok;
    // A light accent, which takes dark text on Play, on Appearance and Home.
    if (!themes->chooseAccent(QStringLiteral("#e0a030"))) {
        std::fprintf(stderr, "[shots] cannot choose an accent\n");
        ok = false;
    } else {
        for (int page = 0; page < backend.pages()->count(); ++page) {
            if (backend.pages()->value(page, QStringLiteral("pageId")).toString() == QLatin1String("appearance")) {
                window->setProperty("page", page);
            }
        }
        ok = !shoot(QStringLiteral("accent")).isNull() && ok;
        QMetaObject::invokeMethod(window, "show", Q_ARG(QString, QStringLiteral("home")));
        const QImage home = shoot(QStringLiteral("accent-home"));
        if (home.isNull() || home == QImage(first)) {
            std::fprintf(stderr, "[shots] choosing an accent left Home as it was\n");
            ok = false;
        }
        QMetaObject::invokeMethod(window, "show", Q_ARG(QString, QString()));
        themes->chooseAccent(QString());
        backend.setSide(QStringLiteral("studio"));
        // Here, not with the other Studio shots: only this window follows palette changes.
        ok = !shoot(QStringLiteral("studio-accent")).isNull() && ok;
        backend.setSide(QStringLiteral("player"));
        window->setProperty("page", 0);
    }
    return ShootPopups(backend, window, out, theme) && ok;
}

// Home and Servers with three seeded servers (one open, one closed, one private), then the dock while Roblox
// is missing and while a stand-in updater downloads it.
bool ShootLauncher(const QString& out, const QString& theme) {
    test_support::ScratchDir scratch;
    const std::filesystem::path root = scratch.path();
    SeedSettings(root);
    const std::filesystem::path installed = root / "data" / "current.json";
    test_support::WriteFile(installed, R"({"version_name":"0.748.0.1","client_version":"version-aa"})");
    const std::filesystem::path history = root / "state" / "servers.json";
    const std::int64_t now = QDateTime::currentSecsSinceEpoch();
    (void)session::UpdateServerHistory(history, [now](session::ServerList& list) {
        AddServer(list,
                  {.place_id = 3,
                   .job_id = "cc-33",
                   .public_server = false,
                   .last_played = now - 3 * 86400,
                   .place_name = "Natural Disaster Survival",
                   .icon_url = "https://tr.rbxcdn.com/nds/Png"},
                  20);
        AddServer(list,
                  {.place_id = 2,
                   .job_id = "bb-22",
                   .public_server = true,
                   .last_played = now - 26 * 3600,
                   .place_name = "Work at a Pizza Place",
                   .region = "Ashburn, United States"},
                  20);
        AddServer(list,
                  {.place_id = 1,
                   .job_id = "aa-11",
                   .public_server = true,
                   .last_played = now - 40 * 60,
                   .place_name = "Jailbreak",
                   .region = "Frankfurt, Germany"},
                  20);
    });
    const std::filesystem::path play_time = session::PlayTimeFile(history.parent_path());
    (void)session::AddPlayTime(play_time, 1, 3 * 3600 + 40 * 60, now - 40 * 60);
    (void)session::AddPlayTime(play_time, 2, 25 * 60, now - 26 * 3600);
    const std::filesystem::path updater = root / "bin" / "nightcap-updater";
    // Nightcap's own check answers from nightcap-latest.json beside it: up to date, until a shot says otherwise.
    const std::filesystem::path nightcap_latest = root / "bin" / "nightcap-latest.json";
    // An AppImage installs its own updates; a package doesn't.
    const auto nightcap_answer = [&nightcap_latest](const std::string& latest, bool newer, bool appimage = false) {
        test_support::WriteFile(nightcap_latest, R"({"latest":")" + latest + R"(","kind":")" +
                                                     (appimage ? "appimage" : "package") + R"(","newer":)" +
                                                     (newer ? "true" : "false") + R"(,"can_install":)" +
                                                     (appimage ? "true" : "false") + "}\n");
    };
    nightcap_answer(runtime::CurrentBuildInfo().version, false);
    test_support::WriteFile(
        updater,
        "#!/bin/sh\n"
        "case \"$*\" in *\"--product nightcap\"*) cat \"$(dirname \"$0\")/nightcap-latest.json\"; exit 0;; esac\n"
        // Studio's download runs until its answer says it is current.
        "case \"$*\" in\n"
        "'assess --product studio'*) cat \"$(dirname \"$0\")/studio-assess\"; exit 0;;\n"
        "'update --product studio'*) /usr/bin/python3 -I -c 'import os, socket\n"
        "s = socket.socket(fileno=int(os.environ[\"NIGHTCAP_UPDATE_PROGRESS_FD\"]))\n"
        "s.send(b\"PDownloading RobloxStudioApp.zip... 161 of 384 MiB at 18.4 MiB/s\")\n"
        "s.send(b\"%42\")'\n"
        "while ! grep -q ^current \"$(dirname \"$0\")/studio-assess\"; do sleep 0.1; done; exit 0;;\n"
        "esac\n"
        "[ \"$1\" = assess ] && [ -e \"$(dirname \"$0\")/assess\" ] && "
        "{ cat \"$(dirname \"$0\")/assess\"; exit 0; }\n"
        "[ \"$1\" = assess ] && [ ! -e '" +
            installed.string() +
            "' ] && "
            "{ echo 'missing - 0.749.0.1 size=160396112'; exit 0; }\n"
            "[ \"$1\" = assess ] && { echo 'current 0.748.0.1 0.748.0.1'; exit 0; }\n"
            "/usr/bin/python3 -I -c 'import os, socket\n"
            "s = socket.socket(fileno=int(os.environ[\"NIGHTCAP_UPDATE_PROGRESS_FD\"]))\n"
            "s.send(b\"PDownloading RobloxPlayer.zip... 47 of 112 MiB at 18.4 MiB/s\")\n"
            "s.send(b\"%42\")'\n"
            "sleep 30\n");
    std::filesystem::permissions(updater, std::filesystem::perms::owner_all);
    // Cached icons for two places, corners cut as the controller saves them; the arrow points up, so a flipped
    // render shows. The private one's icon never arrives and shows the spinner.
    std::filesystem::create_directories(root / "thumbnails");
    for (const auto& [place, from, to] :
         {std::tuple{1, 0xff2f6fd6u, 0xff1a2b5au}, std::tuple{2, 0xffe0533au, 0xff7a1f3du}}) {
        QImage icon(128, 128, QImage::Format_ARGB32_Premultiplied);
        icon.fill(Qt::transparent);
        QPainter paint(&icon);
        paint.setRenderHint(QPainter::Antialiasing);
        QLinearGradient fill(0, 0, 128, 128);
        fill.setColorAt(0, QColor::fromRgba(from));
        fill.setColorAt(1, QColor::fromRgba(to));
        paint.setPen(Qt::NoPen);
        paint.setBrush(fill);
        paint.drawRoundedRect(icon.rect(), 128 * 8.0 / 48.0, 128 * 8.0 / 48.0);
        paint.setBrush(QColor(255, 255, 255, 220));
        paint.drawPolygon(QPolygon({QPoint(64, 28), QPoint(98, 92), QPoint(30, 92)}));
        paint.end();
        icon.save(QString::fromStdString((root / "thumbnails" / ("place-" + std::to_string(place) + ".png")).string()));
    }
    BackendOptions options = ScratchOptions(root, std::make_shared<FakeAudio>());
    options.updater = updater;
    options.thumbnails = root / "thumbnails";
    Backend backend(std::move(options));
    backend.desktop()->set_opener([](const QUrl&) { return true; });
    backend.servers()->set_fetch([](const std::string& url, const std::atomic<bool>& cancel) -> Result<std::string> {
        // The third icon never arrives, so its tile shows the spinner.
        while (url.find("rbxcdn") != std::string::npos && !cancel)
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        return std::string();
    });
    SettingsApp app(&backend);
    if (!app.Load(QStringLiteral("home"))) return false;
    QQuickWindow* window = app.window();
    bool ok = true;
    for (const char* view : {"home", "servers"}) {
        window->setProperty("view", QString::fromLatin1(view));
        for (const Size& size : kSizes) {
            window->resize(size.width, size.height);
            Settle(&backend);
            QTest::qWait(200);
            ok =
                Save(window,
                     QStringLiteral("%1/%2-%3x%4-%5.png").arg(out, theme).arg(size.width).arg(size.height).arg(view)) &&
                ok;
        }
    }
    // The Studio side: not installed, its app menu open, then installed.
    {
        QObject* menu = window->findChild<QObject*>(QStringLiteral("appMenu"));
        const auto studio_shot = [&](const char* name) {
            for (const Size& size : {kSizes[0], kSizes[1]}) {
                window->resize(size.width, size.height);
                Settle(&backend);
                QTest::qWait(400);
                ok = Save(window, QStringLiteral("%1/%2-%3x%4-%5.png")
                                      .arg(out, theme)
                                      .arg(size.width)
                                      .arg(size.height)
                                      .arg(QString::fromLatin1(name))) &&
                     ok;
            }
        };
        window->setProperty("view", QStringLiteral("home"));
        backend.setSide(QStringLiteral("studio"));
        studio_shot("studio-missing");
        if (menu == nullptr) {
            std::fprintf(stderr, "[shots] no app menu\n");
            ok = false;
        } else {
            QMetaObject::invokeMethod(menu, "open");
            studio_shot("studio-menu");
            QMetaObject::invokeMethod(menu, "close");
        }
        const std::filesystem::path studio_answer = root / "bin" / "studio-assess";
        test_support::WriteFile(studio_answer, "current 0.751.0.7511598 0.751.0.7511598\n");
        test_support::WriteFile(root / "data" / "studio" / "current.json",
                                R"({"version_name":"0.751.0.7511598","client_version":"version-f8"})");
        backend.studio()->updates()->load();
        studio_shot("studio-ready");
        // Two experiences have a picture; the rest get the launcher's own.
        std::filesystem::create_directories(root / "thumbnails" / "studio");
        const std::uint32_t colours[] = {0xff2f6fd6u, 0xff2f9e6au, 0xff8a4fd0u, 0xffd0803au};
        for (int universe = 1; universe <= 2; ++universe) {
            QImage picture(480, 270, QImage::Format_ARGB32_Premultiplied);
            picture.fill(Qt::transparent);
            QPainter paint(&picture);
            paint.setRenderHint(QPainter::Antialiasing);
            QLinearGradient fill(0, 0, 480, 270);
            fill.setColorAt(0, QColor::fromRgba(colours[universe - 1]));
            fill.setColorAt(1, QColor(20, 20, 40));
            paint.setPen(Qt::NoPen);
            paint.setBrush(fill);
            paint.drawRoundedRect(picture.rect(), 16, 16);
            paint.end();
            picture.save(QString::fromStdString(
                (root / "thumbnails" / "studio" / ("experience-" + std::to_string(universe) + ".png")).string()));
        }
        SeedStudioFiles(root, 2);
        SeedExperiences(*backend.experiences(), 5);
        window->setProperty("view", QStringLiteral("experiences"));
        studio_shot("studio-experiences");
        QObject* sheet = window->findChild<QObject*>(QStringLiteral("experienceSheet"));
        ok = sheet != nullptr &&
             QMetaObject::invokeMethod(
                 sheet, "show", Q_ARG(QVariant, QVariant(backend.experiences()->details(QStringLiteral("2"))))) &&
             ok;
        studio_shot("studio-experience-info");
        if (sheet != nullptr) QMetaObject::invokeMethod(sheet, "close");
        window->setProperty("view", QStringLiteral("home"));
        studio_shot("studio-home-recent");
        test_support::WriteFile(root / "home" / ".claude.json", "{\"mcpServers\": {\"robloxstudio\": {}}}");
        window->setProperty("view", QStringLiteral("aitools"));
        studio_shot("studio-ai-tools");
        QMetaObject::invokeMethod(window, "goTo", Q_ARG(int, PageIndex(backend, QStringLiteral("graphics"))));
        studio_shot("studio-graphics");
        window->setProperty("view", QStringLiteral("home"));
        // Set off by hand, so the shot shows the update before anything installs it.
        SettingItem* automatic = backend.config()->item(QStringLiteral("updates.automatic"));
        ok = automatic != nullptr && automatic->set(false) && ok;
        test_support::WriteFile(studio_answer, "available 0.751.0.7511598 0.752.0.7520321\n");
        backend.studio()->updates()->Assess(false);
        studio_shot("studio-update");
        window->setProperty("view", QStringLiteral("servers"));
        studio_shot("studio-update-dock");
        backend.studio()->updates()->check();
        QMetaObject::invokeMethod(window, "revealCard", Q_ARG(QString, QStringLiteral("updates")));
        studio_shot("studio-updates-card");
        window->setProperty("view", QStringLiteral("servers"));
        backend.studio()->updates()->download();
        studio_shot("studio-downloading");
        window->setProperty("view", QStringLiteral("home"));
        studio_shot("studio-downloading-home");
        test_support::WriteFile(studio_answer, "current 0.752.0.7520321 0.752.0.7520321\n");
        ok = QTest::qWaitFor([&] { return !backend.studio()->updates()->downloading(); }, 5000) && ok;
        ok = automatic != nullptr && automatic->set(true) && ok;
        for (const char* page : {"network", "appearance", "launcher", "system"}) {
            QMetaObject::invokeMethod(window, "goTo", Q_ARG(int, PageIndex(backend, QString::fromLatin1(page))));
            studio_shot((std::string("studio-") + page).c_str());
        }
        QMetaObject::invokeMethod(window, "show", Q_ARG(QString, QStringLiteral("home")));
        backend.setSide(QStringLiteral("player"));
        if (menu != nullptr) {
            QMetaObject::invokeMethod(menu, "open");
            studio_shot("player-menu");
            QMetaObject::invokeMethod(menu, "close");
        }
    }
    SettingItem* title_bar = backend.config()->item(QStringLiteral("launcher.system_title_bar"));
    if (title_bar == nullptr || !title_bar->set(true)) {
        std::fprintf(stderr, "[shots] cannot turn on the system title bar\n");
        ok = false;
    } else {
        for (const char* view : {"home", "servers"}) {
            window->setProperty("view", QString::fromLatin1(view));
            for (const Size& size : {kSizes[1], kSizes[2]}) {
                window->resize(size.width, size.height);
                Settle(&backend);
                QTest::qWait(200);
                ok = Save(window, QStringLiteral("%1/%2-%3x%4-%5-system-title-bar.png")
                                      .arg(out, theme)
                                      .arg(size.width)
                                      .arg(size.height)
                                      .arg(view)) &&
                     ok;
            }
        }
        title_bar->set(false);
    }
    SettingItem* rounding = backend.config()->item(QStringLiteral("launcher.corner_radius"));
    SettingItem* opacity = backend.config()->item(QStringLiteral("launcher.window_opacity"));
    if (rounding == nullptr || opacity == nullptr || !rounding->setNumber(14) || !opacity->setNumber(80)) {
        std::fprintf(stderr, "[shots] cannot shape the launcher window\n");
        ok = false;
    } else {
        for (const char* view : {"home", "servers"}) {
            window->setProperty("view", QString::fromLatin1(view));
            window->resize(kSizes[1].width, kSizes[1].height);
            Settle(&backend);
            QTest::qWait(200);
            ok = Save(window, QStringLiteral("%1/%2-%3x%4-%5-shaped.png")
                                  .arg(out, theme)
                                  .arg(kSizes[1].width)
                                  .arg(kSizes[1].height)
                                  .arg(view)) &&
                 ok;
        }
        rounding->reset();
        opacity->reset();
    }
    // Just after Clear history, with its Undo; undone again for the shots below.
    window->setProperty("view", QStringLiteral("servers"));
    window->resize(kSizes[1].width, kSizes[1].height);
    backend.servers()->clear();
    if (!QTest::qWaitFor([&backend] { return backend.servers()->canUndoClear(); }, 5000)) {
        std::fprintf(stderr, "[shots] clearing the server history offered no undo\n");
        ok = false;
    } else {
        Settle(&backend);
        QTest::qWait(200);
        ok = Save(window, QStringLiteral("%1/%2-%3x%4-servers-cleared.png")
                              .arg(out, theme)
                              .arg(kSizes[1].width)
                              .arg(kSizes[1].height)) &&
             ok;
        backend.servers()->undoClear();
        if (!QTest::qWaitFor([&backend] { return backend.servers()->list()->count() == 3; }, 5000)) {
            std::fprintf(stderr, "[shots] undo did not bring the servers back\n");
            ok = false;
        }
    }
    // A newer Roblox, then one too old to join, with automatic updates off so the banner over Home stays up.
    const std::filesystem::path assess = root / "bin" / "assess";
    SettingItem* automatic = backend.config()->item(QStringLiteral("updates.automatic"));
    if (automatic == nullptr || !automatic->set(false)) {
        std::fprintf(stderr, "[shots] cannot turn off automatic Roblox updates\n");
        ok = false;
    } else {
        window->setProperty("view", QStringLiteral("home"));
        for (const auto& [name, answer] :
             {std::pair{"roblox-update", "available 0.748.0.1 0.749.0.1"},
              std::pair{"roblox-too-old", "required 0.748.0.1 0.749.0.1"},
              std::pair{"", "current 0.748.0.1 0.748.0.1"}}) {
            test_support::WriteFile(assess, std::string(answer) + "\n");
            QSignalSpy answered(backend.updates(), &UpdatesController::assessed);
            backend.updates()->Assess(true);
            if (!answered.wait(5000)) {
                std::fprintf(stderr, "[shots] the stand-in updater did not assess Roblox\n");
                ok = false;
                continue;
            }
            if (*name == '\0') continue;
            for (const Size& size : {kSizes[1], kSizes[2]}) {
                window->resize(size.width, size.height);
                Settle(&backend);
                QTest::qWait(300);
                ok = Save(window, QStringLiteral("%1/%2-%3x%4-%5.png")
                                      .arg(out, theme)
                                      .arg(size.width)
                                      .arg(size.height)
                                      .arg(QString::fromLatin1(name))) &&
                     ok;
            }
        }
        std::filesystem::remove(assess);
        automatic->reset();
    }
    // Nightcap 0.2.0 is out: the banner says so, on Home and over a page that starts below it.
    nightcap_answer("0.2.0", true);
    backend.nightcapUpdates()->set_updater(updater);
    backend.nightcapUpdates()->check();
    if (!QTest::qWaitFor([&backend] { return backend.nightcapUpdates()->newer(); }, 5000)) {
        std::fprintf(stderr, "[shots] the stand-in updater did not report a new Nightcap\n");
        ok = false;
    } else {
        window->setProperty("view", QStringLiteral("home"));
        window->resize(kSizes[1].width, kSizes[1].height);
        Settle(&backend);
        QTest::qWait(300);
        const QString shot =
            QStringLiteral("%1/%2-%3x%4-nightcap-update").arg(out, theme).arg(kSizes[1].width).arg(kSizes[1].height);
        ok = Save(window, shot + QStringLiteral(".png")) && ok;
        window->setProperty("view", QString());
        Settle(&backend);
        QTest::qWait(300);
        ok = Save(window, shot + QStringLiteral("-page.png")) && ok;
    }
    const auto dock_shot = [&](const char* name) {
        window->setProperty("view", QStringLiteral("home"));
        window->resize(kSizes[1].width, kSizes[1].height);
        Settle(&backend);
        QTest::qWait(300);
        ok = Save(window, QStringLiteral("%1/%2-%3x%4-%5.png")
                              .arg(out, theme)
                              .arg(kSizes[1].width)
                              .arg(kSizes[1].height)
                              .arg(QString::fromLatin1(name))) &&
             ok;
    };
    // The check fails: the banner stays as it was.
    std::filesystem::remove(nightcap_latest);
    backend.nightcapUpdates()->check();
    if (!QTest::qWaitFor([&backend] { return !backend.nightcapUpdates()->error().isEmpty(); }, 5000)) {
        std::fprintf(stderr, "[shots] a failed Nightcap check left no error\n");
        ok = false;
    } else {
        dock_shot("nightcap-check-failed");
    }
    // 0.2.0 can install, and automatic updates (on by default) install it: the banner asks for a restart. That lasts
    // until Nightcap restarts, so it comes last.
    nightcap_answer("0.2.0", true, true);
    backend.nightcapUpdates()->check();
    if (!QTest::qWaitFor([&backend] { return backend.nightcapUpdates()->restartNeeded(); }, 5000)) {
        std::fprintf(stderr, "[shots] Nightcap 0.2.0 did not install\n");
        ok = false;
    } else {
        dock_shot("nightcap-restart");
    }
    // A second launch's page reaches the open window through Raise.
    app.Raise({}, QStringLiteral("settings"));
    const bool to_settings = window->property("view").toString().isEmpty();
    app.Raise({}, QStringLiteral("home"));
    if (!to_settings || window->property("view").toString() != QStringLiteral("home")) {
        std::fprintf(stderr, "[shots] Raise did not switch the launcher's page\n");
        ok = false;
    }
    std::filesystem::remove(installed);
    backend.updates()->load();
    QSignalSpy assessed(backend.updates(), &UpdatesController::assessed);
    backend.updates()->Assess(true);
    if (!assessed.wait(5000) || backend.updates()->downloadSize().isEmpty()) {
        std::fprintf(stderr, "[shots] the stand-in updater gave no download size\n");
        ok = false;
    }
    for (const Size& size : {kSizes[1], kSizes[2]}) {
        window->resize(size.width, size.height);
        Settle(&backend);
        ok = Save(window,
                  QStringLiteral("%1/%2-%3x%4-not-installed.png").arg(out, theme).arg(size.width).arg(size.height)) &&
             ok;
    }
    if (!std::filesystem::exists("/usr/bin/python3")) {
        std::fprintf(stderr, "[shots] skipping the downloading shots: the stand-in updater needs /usr/bin/python3\n");
        return ok;
    }
    backend.updates()->download();
    if (!QTest::qWaitFor([&backend] { return backend.updates()->percent() == 42; }, 5000)) {
        std::fprintf(stderr, "[shots] the stand-in updater sent no progress\n");
        ok = false;
    }
    for (const Size& size : {kSizes[1], kSizes[2]}) {
        window->resize(size.width, size.height);
        QTest::qWait(300);
        ok = Save(window,
                  QStringLiteral("%1/%2-%3x%4-downloading.png").arg(out, theme).arg(size.width).arg(size.height)) &&
             ok;
    }
    return ok;
}

bool ShootDialog(const QString& out, const QString& theme, Mode mode, const char* component, const QString& name,
                 const char* percent = nullptr, const char* message = nullptr) {
    DialogSession session(DialogArguments(mode));
    QQmlApplicationEngine engine;
    engine.setInitialProperties({{QStringLiteral("session"), QVariant::fromValue(&session)}});
    engine.loadFromModule("Nightcap", component);
    if (engine.rootObjects().isEmpty()) return false;
    session.Start();
    if (message != nullptr) {
        session.OnPacket(desktop::kPacketMessage, message);
        session.OnPacket(desktop::kPacketLogFolder, "/tmp");
        session.OnPacket(desktop::kPacketFailure, QByteArray());
    } else if (percent == nullptr) {
        FeedDialog(session, mode);
    } else {
        session.OnPacket(desktop::kPacketProgress, "Downloading Roblox… 48 of 112 MiB at 6.2 MiB/s");
        if (*percent != '\0') session.OnPacket(desktop::kPacketPercent, percent);
    }
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
    if (window == nullptr) return false;
    window->show();
    Settle();
    return Save(window, QStringLiteral("%1/%2-dialog-%3.png").arg(out, theme, name));
}

// Design mockups: QML files loaded with a seeded backend. A file may list states in a `mockStates` property;
// each is set as `mock` and shot at every size.
bool ShootMockups(const QString& out, const QString& theme, const QStringList& files) {
    test_support::ScratchDir scratch;
    SeedSettings(scratch.path());
    Backend backend(ScratchOptions(scratch.path(), std::make_shared<FakeAudio>()));
    backend.desktop()->set_opener([](const QUrl&) { return true; });
    bool ok = true;
    for (const QString& file : files) {
        QQmlApplicationEngine engine;
        engine.setInitialProperties({{QStringLiteral("backend"), QVariant::fromValue(&backend)}});
        engine.load(QUrl::fromLocalFile(QFileInfo(file).absoluteFilePath()));
        auto* window =
            engine.rootObjects().isEmpty() ? nullptr : qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        if (window == nullptr) {
            std::fprintf(stderr, "[shots] cannot load %s\n", qPrintable(file));
            ok = false;
            continue;
        }
        window->show();
        QStringList states = window->property("mockStates").toStringList();
        if (states.isEmpty()) states << QString();
        const QString base = QFileInfo(file).baseName();
        const QStringList fixed = window->property("mockSize").toString().split(QLatin1Char('x'));
        std::vector<Size> sizes = {kSizes[1], kSizes[2]};
        if (fixed.size() == 2) sizes = {{fixed[0].toInt(), fixed[1].toInt()}};
        for (const Size& size : sizes) {
            window->resize(size.width, size.height);
            for (const QString& state : states) {
                if (!state.isEmpty()) window->setProperty("mock", state);
                Settle(&backend);
                const QString suffix = state.isEmpty() ? QString() : QStringLiteral("-") + state;
                ok = Save(window, QStringLiteral("%1/%2-%3%4-%5x%6.png")
                                      .arg(out, theme, base, suffix)
                                      .arg(size.width)
                                      .arg(size.height)) &&
                     ok;
            }
        }
    }
    return ok;
}

int Run(const QString& out, bool dark, const QStringList& mockups) {
    QDir().mkpath(out);
    QGuiApplication::styleHints()->setColorScheme(dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
    // Breeze with no accent picked, as most desktops start out.
    QPalette palette = BreezePalette(dark);
    palette.setColor(QPalette::Highlight, AccentFor(palette));
    palette.setColor(QPalette::Accent, AccentFor(palette));
    QGuiApplication::setPalette(palette);
    const QString theme = dark ? QStringLiteral("dark") : QStringLiteral("light");
    if (!mockups.isEmpty()) return ShootMockups(out, theme, mockups) ? 0 : 1;
    bool ok = ShootSettings(out, theme);
    ok = ShootLauncher(out, theme) && ok;
    ok = ShootDialog(out, theme, Mode::kMonitor, "FailureDialog", QStringLiteral("failure")) && ok;
    ok = ShootDialog(out, theme, Mode::kMonitor, "FailureDialog", QStringLiteral("crash"), nullptr,
                     "Roblox crashed: invalid memory access in Roblox.\n"
                     "Nightcap saved a crash report. Attach its files when you report the problem.\n\n"
                     "nightcap: signal 11, fault address 0x5651b77b8548, rip 0x7fddd3608ffc\n"
                     "rip 0x7fddd3608ffc RobloxPlayer+0x2c20ffc\n"
                     "frame 0x7fddd36c1a20 RobloxPlayer+0x2cd9a20\n"
                     "frame 0x7fddd3712f88 RobloxPlayer+0x2d2af88") &&
         ok;
    ok = ShootDialog(out, theme, Mode::kWarning, "WarningDialog", QStringLiteral("warning")) && ok;
    ok = ShootDialog(out, theme, Mode::kAlert, "AlertDialog", QStringLiteral("alert")) && ok;
    ok = ShootDialog(out, theme, Mode::kProgress, "ProgressDialog", QStringLiteral("progress-0"), "0") && ok;
    ok = ShootDialog(out, theme, Mode::kProgress, "ProgressDialog", QStringLiteral("progress-42"), "42") && ok;
    ok = ShootDialog(out, theme, Mode::kProgress, "ProgressDialog", QStringLiteral("progress-unknown"), "") && ok;
    return ok ? 0 : 1;
}

}
}

int main(int argc, char** argv) {
    const QByteArray theme = argc >= 3 ? QByteArray(argv[2]) : QByteArray();
    if (theme != "light" && theme != "dark") {
        std::fprintf(stderr, "usage: ui_shots <output folder> light|dark [mockup.qml ...]\n");
        return 2;
    }
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    QStringList mockups;
    for (int i = 3; i < argc; ++i) mockups << QString::fromLocal8Bit(argv[i]);
    QGuiApplication application(argc, argv);
    // After the application, as the launcher does: a platform theme names its style while the application starts.
    nightcap::ui::ChooseControlsStyle();
    return nightcap::ui::testing::Run(QString::fromLocal8Bit(argv[1]), theme == "dark", mockups);
}
