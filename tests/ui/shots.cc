// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QDir>
#include <QGuiApplication>
#include <QImage>
#include <QPalette>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QStyleHints>
#include <QTest>

#include <cstdio>
#include <memory>

#include "app/arguments.h"
#include "app/dialog_session.h"
#include "app/identity.h"
#include "app/settings_app.h"
#include "nightcap/desktop/dialog.h"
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
  if (backend != nullptr && !QTest::qWaitFor([backend] { return !backend->worker()->busy(); }, 5000)) {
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
      {"unsaved", "fflags", "discardGuard", {}, nullptr, {}},
      {"preset-name", "fflags", "nameSheet", QStringLiteral("new"), nullptr, {}},
      {"text-error", "fflags", "textSheet", {}, "problem", QStringLiteral("Line 3: a value must follow the colon")},
      {"sky-rename", "visuals", "skyNameSheet", QStringLiteral("Aurora"), nullptr, {}},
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
    if (std::string_view(popup.name) == "search") backend.search()->setQuery(QStringLiteral("frame"));
    Settle(&backend);
    if (popup.property != nullptr) sheet->setProperty(popup.property, popup.value);
    Settle(&backend);
    ok = opened && Save(window, QStringLiteral("%1/%2-popup-%3.png").arg(out, theme, QString::fromLatin1(popup.name))) && ok;
    QMetaObject::invokeMethod(sheet, "close");
    Settle(&backend);
  }
  return ok;
}

bool ShootSettings(const QString& out, const QString& theme) {
  test_support::ScratchDir scratch;
  SeedSettings(scratch.path());
  Backend backend(ScratchOptions(scratch.path(), std::make_shared<FakeAudio>()));
  backend.desktop()->set_opener([](const QUrl&) { return true; });
  SettingsApp settings(&backend);
  if (!settings.Load()) return false;
  QQuickWindow* window = settings.window();
  bool ok = true;
  for (const Size& size : kSizes) {
    window->resize(size.width, size.height);
    for (int page = 0; page < backend.pages()->count(); ++page) {
      window->setProperty("page", page);
      Settle(&backend);
      const QString name = backend.pages()->value(page, QStringLiteral("pageId")).toString();
      ok = Save(window, QStringLiteral("%1/%2-%3x%4-%5.png").arg(out, theme).arg(size.width).arg(size.height).arg(name)) && ok;
    }
  }
  window->setProperty("page", 0);
  backend.say(QStringLiteral("Font set to Inter"));
  Settle(&backend);
  ok = Save(window, QStringLiteral("%1/%2-status.png").arg(out, theme)) && ok;
  backend.clearStatus();
  return ShootPopups(backend, window, out, theme) && ok;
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

int Run(const QString& out, bool dark) {
  QDir().mkpath(out);
  QGuiApplication::styleHints()->setColorScheme(dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
  // Breeze with no accent picked, as most desktops start out.
  QPalette palette = BreezePalette(dark);
  palette.setColor(QPalette::Highlight, AccentFor(palette));
  palette.setColor(QPalette::Accent, AccentFor(palette));
  QGuiApplication::setPalette(palette);
  const QString theme = dark ? QStringLiteral("dark") : QStringLiteral("light");
  bool ok = ShootSettings(out, theme);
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
  const QByteArray theme = argc == 3 ? QByteArray(argv[2]) : QByteArray();
  if (theme != "light" && theme != "dark") {
    std::fprintf(stderr, "usage: ui_shots <output folder> light|dark\n");
    return 2;
  }
  if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
  QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
  nightcap::ui::ChooseControlsStyle();
  QGuiApplication application(argc, argv);
  return nightcap::ui::testing::Run(QString::fromLocal8Bit(argv[1]), theme == "dark");
}
