// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/app_icon_controller.h"

#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QSaveFile>
#include <QVariantMap>

#include <array>
#include <chrono>
#include <string>
#include <system_error>

#include "nightcap/platform/application.h"

namespace nightcap::ui {
namespace {

struct Choice {
  const char* id;
  const char* name;
};

constexpr const char* kDefault = "midnight";
constexpr std::array<Choice, 15> kChoices{{{"midnight", "Paper"},
                                           {"deep-violet", "Paper Deep Violet"},
                                           {"amethyst", "Paper Amethyst"},
                                           {"orchid", "Paper Black"},
                                           {"lavender", "Paper Lavender"},
                                           {"facet", "Facet"},
                                           {"facet-deep-violet", "Facet Deep Violet"},
                                           {"facet-amethyst", "Facet Amethyst"},
                                           {"facet-black", "Facet Black"},
                                           {"facet-lavender", "Facet Lavender"},
                                           {"capped-n", "Capped N"},
                                           {"capped-n-violet", "Capped N Violet"},
                                           {"capped-n-black", "Capped N Black"},
                                           {"capped-n-indigo", "Capped N Indigo"},
                                           {"capped-n-pale", "Capped N Pale"}}};
// The sizes the packages install, so no system size outranks the choice.
constexpr std::array<int, 13> kSizes{16, 22, 24, 32, 36, 48, 64, 72, 96, 128, 192, 256, 512};

bool Known(const QString& id) {
  for (const Choice& choice : kChoices) {
    if (id == QLatin1String(choice.id)) return true;
  }
  return false;
}

QString Source(const QString& id) { return QStringLiteral(":/qt/qml/Nightcap/app_icons/%1.svg").arg(id); }

std::string FileName(const char* extension) { return std::string(platform::kApplicationId) + extension; }

bool Save(const std::filesystem::path& path, const QByteArray& bytes) {
  std::error_code ignored;
  std::filesystem::create_directories(path.parent_path(), ignored);
  QSaveFile file(QString::fromStdString(path.string()));
  return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

bool SavePng(const std::filesystem::path& path, const QImage& image) {
  std::error_code ignored;
  std::filesystem::create_directories(path.parent_path(), ignored);
  QSaveFile file(QString::fromStdString(path.string()));
  return file.open(QIODevice::WriteOnly) && image.save(&file, "PNG") && file.commit();
}

std::filesystem::path SizeDir(const std::filesystem::path& root, int size) {
  return root / (std::to_string(size) + "x" + std::to_string(size)) / "apps";
}

}

AppIconController::AppIconController(std::filesystem::path theme_root, std::filesystem::path choice_file,
                                     QObject* parent)
    : QObject(parent), theme_root_(std::move(theme_root)), choice_file_(std::move(choice_file)) {
  current_ = QLatin1String(kDefault);
  QFile saved(QString::fromStdString(choice_file_.string()));
  if (!saved.open(QIODevice::ReadOnly)) return;
  const QString id = QString::fromUtf8(saved.readAll()).trimmed();
  std::error_code missing;
  if (Known(id) && std::filesystem::exists(theme_root_ / "scalable/apps" / FileName(".svg"), missing)) current_ = id;
}

QString AppIconController::source() const { return QStringLiteral("qrc") + Source(current_); }

QVariantList AppIconController::choices() const {
  QVariantList list;
  for (const Choice& choice : kChoices) {
    const QString id = QLatin1String(choice.id);
    list.append(QVariantMap{{QStringLiteral("id"), id},
                            {QStringLiteral("name"), QLatin1String(choice.name)},
                            {QStringLiteral("source"), QStringLiteral("qrc") + Source(id)}});
  }
  return list;
}

void AppIconController::KeepDefaultFor(std::filesystem::path entry, std::filesystem::path icon) {
  default_entry_ = std::move(entry);
  default_icon_ = std::move(icon);
}

bool AppIconController::choose(const QString& id) {
  if (!Known(id) || theme_root_.empty()) return false;
  if (id == current_ && error_.isEmpty()) return true;
  error_.clear();
  bool done = true;
  if (id == QLatin1String(kDefault)) {
    Remove();
    std::error_code ignored;
    std::filesystem::remove(choice_file_, ignored);
    if (!default_icon_.empty() && std::filesystem::exists(default_entry_, ignored)) {
      QFile icon(QString::fromStdString(default_icon_.string()));
      done = icon.open(QIODevice::ReadOnly) && Save(theme_root_ / "scalable/apps" / FileName(".svg"), icon.readAll());
    }
  } else {
    done = Install(Source(id)) && Save(choice_file_, id.toUtf8());
    if (!done) Remove();
  }
  // GTK trusts an icon cache only while it is newer than its folder.
  std::error_code ignored;
  if (std::filesystem::exists(theme_root_, ignored)) {
    std::filesystem::last_write_time(theme_root_, std::filesystem::file_time_type::clock::now(), ignored);
  }
  if (done) {
    current_ = id;
  } else {
    current_ = QLatin1String(kDefault);
    error_ = tr("Couldn't save the icon in %1.").arg(QString::fromStdString(theme_root_.string()));
  }
  emit changed();
  if (done) emit applied(tr("Icon changed. Some desktops show it after you sign out and back in."));
  return done;
}

void AppIconController::dismiss() {
  if (error_.isEmpty()) return;
  error_.clear();
  emit changed();
}

bool AppIconController::Install(const QString& source) {
  QFile svg(source);
  if (!svg.open(QIODevice::ReadOnly)) return false;
  if (!Save(theme_root_ / "scalable/apps" / FileName(".svg"), svg.readAll())) return false;
  for (const int size : kSizes) {
    QImageReader reader(source);
    reader.setScaledSize(QSize(size, size));
    const QImage image = reader.read();
    if (image.isNull() || !SavePng(SizeDir(theme_root_, size) / FileName(".png"), image)) return false;
  }
  return true;
}

void AppIconController::Remove() {
  std::error_code ignored;
  std::filesystem::remove(theme_root_ / "scalable/apps" / FileName(".svg"), ignored);
  for (const int size : kSizes) std::filesystem::remove(SizeDir(theme_root_, size) / FileName(".png"), ignored);
}

}
