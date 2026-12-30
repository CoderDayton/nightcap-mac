// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ui/quick/harness.h"

#include <QAccessible>
#include <QCoreApplication>
#include <QFile>
#include <QImage>
#include <QKeyEvent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlIncubationController>
#include <QQuickWindow>
#include <QTest>

#include "nightcap/session/server_history.h"
#include "ui/scratch_backend.h"
#include "ui/shot_seed.h"

namespace nightcap::ui::testing {
namespace {

template <typename Accept>
SettingItem* FirstItem(Backend& backend, Accept accept) {
    SettingsList* list = backend.config()->settings();
    for (int row = 0; row < list->rowCount(); ++row) {
        auto* item = qobject_cast<SettingItem*>(list->data(list->index(row), SettingsList::ItemRole).value<QObject*>());
        if (item != nullptr && accept(*item)) return item;
    }
    return nullptr;
}

void Walk(QQuickItem* item, QStringList& unnamed) {
    if (item == nullptr || !item->isVisible()) return;
    if (item->activeFocusOnTab() && item->isEnabled()) {
        QAccessibleInterface* interface = QAccessible::queryAccessibleInterface(item);
        if (interface == nullptr || interface->text(QAccessible::Name).trimmed().isEmpty()) {
            unnamed.append(QString::fromLatin1(item->metaObject()->className()));
        }
    }
    for (QQuickItem* child : item->childItems()) Walk(child, unnamed);
}

}

Harness::Harness(QQmlEngine* engine) : QObject(engine) {
    SeedSettings(scratch_.path());
    // More servers than one page of Servers holds, under the default limit of 20, each in its own city.
    (void)session::UpdateServerHistory(scratch_.path() / "state" / "servers.json", [](session::ServerList& list) {
        for (int place = 1; place <= 15; ++place) {
            AddServer(list,
                      {.place_id = place,
                       .job_id = "0000-" + std::to_string(place),
                       .public_server = true,
                       .last_played = place,
                       .region = "City " + std::to_string(place)},
                      100);
        }
    });
    SeedStudioFiles(scratch_.path(), 1);
    BackendOptions options = ScratchOptions(scratch_.path(), std::make_shared<FakeAudio>());
    options.cache.studio_lock = scratch_.path() / "studio.lock";
    backend_ = std::make_unique<Backend>(std::move(options));
    backend_->desktop()->set_opener([](const QUrl&) { return true; });
    QQmlEngine::setObjectOwnership(backend_.get(), QQmlEngine::CppOwnership);
    backend_->servers()->load();
    SeedExperiences(*backend_->experiences(), 2);
    connect(engine, &QQmlEngine::warnings, this, &Harness::Note);
}

Harness::~Harness() = default;

void Harness::Note(const QList<QQmlError>& errors) {
    for (const QQmlError& error : errors) warnings_.append(error.toString());
    emit warningsChanged();
}

SettingItem* Harness::item(const QString& key) const { return backend_->config()->Find(key.toStdString()); }

SettingItem* Harness::first(int kind) const {
    return FirstItem(*backend_, [kind](const SettingItem& item) {
        return item.kind() == kind && item.active() && item.conflict().isEmpty();
    });
}

SettingItem* Harness::inactive() const {
    return FirstItem(*backend_,
                     [](const SettingItem& item) { return !item.active() && !item.inactiveReason().isEmpty(); });
}

QStringList Harness::unnamed(QQuickItem* root) const {
    QStringList unnamed;
    Walk(root, unnamed);
    return unnamed;
}

QString Harness::nameOf(QQuickItem* item) const {
    QAccessibleInterface* interface = QAccessible::queryAccessibleInterface(item);
    return interface == nullptr ? QString() : interface->text(QAccessible::Name);
}

void Harness::settle() const {
    (void)QTest::qWaitFor([this] { return backend_->fflags()->ready(); }, 10000);
    QTest::qWait(50);
    // A list builds rows past its edge over several frames, attached before their bindings run.
    QQmlIncubationController* incubation = qobject_cast<QQmlEngine*>(parent())->incubationController();
    if (incubation != nullptr)
        (void)QTest::qWaitFor([incubation] { return incubation->incubatingObjectCount() == 0; }, 5000);
}

void Harness::press(QQuickItem* item, int key, quint32 native_scan_code) const {
    for (const QEvent::Type type : {QEvent::KeyPress, QEvent::KeyRelease}) {
        QKeyEvent event(type, key, Qt::NoModifier, native_scan_code, 0, 0);
        QCoreApplication::sendEvent(item->window(), &event);
    }
}

void Harness::allowDesktopBlur(bool allowed) {
    backend_->set_blur_check([allowed] { return allowed; });
    backend_->activate();
}

QString Harness::picture() const {
    const QString path = QString::fromStdString((scratch_.path() / "backdrop.png").string());
    QImage orange(64, 36, QImage::Format_RGB32);
    orange.fill(QColor(255, 140, 0));
    return orange.save(path) ? path : QString();
}

void Harness::offerNightcap(const QString& latest, bool newer) {
    const std::filesystem::path updater = scratch_.path() / "nightcap-updater";
    test_support::WriteFile(updater, std::string("#!/bin/sh\necho '{\"latest\":\"") + latest.toStdString() +
                                         "\",\"kind\":\"rpm\",\"newer\":" + (newer ? "true" : "false") + "}'\n");
    std::filesystem::permissions(updater, std::filesystem::perms::owner_all);
    backend_->nightcapUpdates()->set_updater(updater);
    backend_->nightcapUpdates()->check();
}

void Harness::failNightcapCheck() {
    const std::filesystem::path updater = scratch_.path() / "nightcap-updater";
    test_support::WriteFile(updater, "#!/bin/sh\nexit 1\n");
    std::filesystem::permissions(updater, std::filesystem::perms::owner_all);
    backend_->nightcapUpdates()->set_updater(updater);
    backend_->nightcapUpdates()->check();
}

void Harness::offerRoblox(const QString& answer) {
    const std::filesystem::path current = scratch_.path() / "data" / "current.json";
    const std::filesystem::path updater = scratch_.path() / "roblox-updater";
    if (answer.isEmpty()) {
        std::filesystem::remove(current);
    } else {
        test_support::WriteFile(current, R"({"version_name":"0.748.0.1","client_version":"version-aa"})");
    }
    test_support::WriteFile(
        updater,
        "#!/bin/sh\necho '" + (answer.isEmpty() ? std::string("missing - 0.750.0.1") : answer.toStdString()) + "'\n");
    std::filesystem::permissions(updater, std::filesystem::perms::owner_all);
    backend_->updates()->set_updater(updater);
    backend_->updates()->load();
    backend_->updates()->Assess(false);
}

void Harness::installStudio() {
    const std::filesystem::path updater = scratch_.path() / "studio-updater";
    const std::filesystem::path busy = scratch_.path() / "studio-installing";
    test_support::WriteFile(busy, "");
    test_support::WriteFile(updater, "#!/bin/sh\nwhile [ -e '" + busy.string() + "' ]; do sleep 0.05; done\n");
    std::filesystem::permissions(updater, std::filesystem::perms::owner_all);
    backend_->studio()->updates()->set_updater(updater);
    backend_->studio()->updates()->download();
}

void Harness::finishStudio() { std::filesystem::remove(scratch_.path() / "studio-installing"); }

void Harness::offerStudio(const QString& answer) {
    test_support::WriteFile(scratch_.path() / "data" / "studio" / "current.json",
                            R"({"version_name":"0.751.0.1","client_version":"version-bb"})");
    const std::filesystem::path updater = scratch_.path() / "studio-updater";
    test_support::WriteFile(updater, "#!/bin/sh\necho '" + answer.toStdString() + "'\n");
    std::filesystem::permissions(updater, std::filesystem::perms::owner_all);
    UpdatesController* updates = backend_->studio()->updates();
    updates->set_updater(updater);
    updates->load();
    updates->Assess(false);
}

void Harness::openStudio() {
    test_support::WriteFile(scratch_.path() / "data" / "studio" / "current.json",
                            R"({"version_name":"0.751.0.1","client_version":"version-bb"})");
    auto lock = instance::InstanceLock::acquire(scratch_.path() / "studio.lock");
    if (lock && lock->owned()) studio_lock_.emplace(std::move(*lock));
    backend_->studio()->updates()->load();
    backend_->activate();
}

void Harness::closeStudio() { studio_lock_.reset(); }

void Harness::removeStudio() {
    std::filesystem::remove(scratch_.path() / "data" / "studio" / "current.json");
    backend_->studio()->updates()->load();
}

void Harness::recordLaunches(bool on) {
    const std::filesystem::path program = scratch_.path() / "bin" / "nightcap";
    const std::filesystem::path record = scratch_.path() / "launched";
    std::filesystem::remove(program);
    std::filesystem::remove(record);
    if (!on) return;
    test_support::WriteFile(program, "#!/bin/sh\necho \"$*\" > '" + record.string() + "'\n");
    std::filesystem::permissions(program, std::filesystem::perms::owner_all);
}

QString Harness::launched() const {
    QFile record(QString::fromStdString((scratch_.path() / "launched").string()));
    return record.open(QIODevice::ReadOnly) ? QString::fromUtf8(record.readAll()).trimmed() : QString();
}

void Setup::qmlEngineAvailable(QQmlEngine* engine) {
    engine->rootContext()->setContextProperty(QStringLiteral("harness"), new Harness(engine));
}

}
