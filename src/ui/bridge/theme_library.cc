// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/theme_library.h"

#include <QFile>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QSaveFile>

#include <algorithm>
#include <system_error>

namespace nightcap::ui {
namespace {

namespace fs = std::filesystem;

// The tile's own shape, so the picture fills it uncropped; the corners match the tile's 6 px at its usual size.
constexpr int kThumbWidth = 320;
constexpr int kThumbHeight = 186;
constexpr qreal kThumbRadius = 14;

fs::path PathOf(const QString& text) { return fs::path(text.toStdString()); }

Result<void> WriteAll(const fs::path& file, const QByteArray& bytes) {
    QSaveFile out(QString::fromStdString(file.string()));
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.commit()) {
        return fail("Can't write " + file.string() + ": " + out.errorString().toStdString());
    }
    return {};
}

Result<ThemeFile> ReadThemeFile(const fs::path& folder) {
    QFile in(QString::fromStdString((folder / "theme.json").string()));
    if (!in.open(QIODevice::ReadOnly)) return fail("theme.json can't be read");
    return ParseThemeFile(in.read(kMaximumThemeJson + 1));
}

Result<void> SavePreview(const QImage& source, const fs::path& file) {
    const QImage filled =
        source.scaled(kThumbWidth, kThumbHeight, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    QImage thumb(kThumbWidth, kThumbHeight, QImage::Format_ARGB32_Premultiplied);
    thumb.fill(Qt::transparent);
    QPainter painter(&thumb);
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath shape;
    shape.addRoundedRect(thumb.rect(), kThumbRadius, kThumbRadius);
    painter.setClipPath(shape);
    painter.drawImage(QPoint((kThumbWidth - filled.width()) / 2, (kThumbHeight - filled.height()) / 2), filled);
    painter.end();
    if (!thumb.save(QString::fromStdString(file.string()), "PNG")) return fail("Can't save the theme's preview");
    return {};
}

bool IsPlainFolder(const fs::path& path) {
    std::error_code error;
    return fs::is_directory(fs::symlink_status(path, error));
}

}

bool ThemeLibrary::IsId(const QString& id) {
    static const QRegularExpression kId(QStringLiteral("^[a-z0-9][a-z0-9-]{0,39}$"));
    return kId.match(id).hasMatch() && id != QLatin1String("nightcap");
}

std::vector<UserTheme> ThemeLibrary::List() const {
    std::vector<UserTheme> themes;
    std::error_code error;
    for (const fs::directory_entry& entry : fs::directory_iterator(root_, error)) {
        const QString id = QString::fromStdString(entry.path().filename().string());
        if (!IsId(id) || !IsPlainFolder(entry.path())) continue;
        Result<ThemeFile> file = ReadThemeFile(entry.path());
        if (file) themes.push_back({id, entry.path(), std::move(*file)});
    }
    std::ranges::sort(themes, [](const UserTheme& a, const UserTheme& b) {
        return QString::localeAwareCompare(a.file.name, b.file.name) < 0;
    });
    return themes;
}

QString ThemeLibrary::FreeId(const QString& name) const {
    QString stem = name.toLower();
    stem.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("-"));
    stem = stem.mid(0, 32);
    while (stem.startsWith(u'-')) stem.remove(0, 1);
    while (stem.endsWith(u'-')) stem.chop(1);
    if (stem.isEmpty()) stem = QStringLiteral("theme");
    QString id = stem;
    std::error_code error;
    for (int n = 2; !IsId(id) || fs::exists(fs::symlink_status(root_ / PathOf(id), error)); ++n) {
        id = stem + u'-' + QString::number(n);
    }
    return id;
}

Result<QString> ThemeLibrary::Add(ThemeFile theme, const QImage& preview) {
    theme.name = CleanThemeName(theme.name);
    if (theme.name.isEmpty()) return fail("A theme needs a name of 1 to 48 characters");
    std::error_code error;
    fs::create_directories(root_, error);
    if (error) return fail("Can't make " + root_.string() + ": " + error.message());

    // Built in a hidden folder and moved into place whole, so a failure leaves no half theme.
    const QString id = FreeId(theme.name);
    const fs::path staging = root_ / PathOf(u'.' + id + QStringLiteral(".new"));
    fs::remove_all(staging, error);
    if (!fs::create_directory(staging, error)) return fail("Can't make " + staging.string() + ": " + error.message());
    Result<void> filled = [&]() -> Result<void> {
        NIGHTCAP_TRY_VOID(WriteAll(staging / "theme.json", WriteThemeFile(theme)));
        return preview.isNull() ? Result<void>{} : SavePreview(preview, staging / "preview.png");
    }();
    if (filled) fs::rename(staging, root_ / PathOf(id), error);
    if (!filled || error) {
        std::error_code ignored;
        fs::remove_all(staging, ignored);
        if (!filled) return fail(filled.error().message);
        return fail("Can't save the theme: " + error.message());
    }
    return id;
}

Result<void> ThemeLibrary::Rename(const QString& id, const QString& name) {
    const fs::path folder = root_ / PathOf(id);
    if (!IsId(id) || !IsPlainFolder(folder)) return fail("That theme is gone");
    NIGHTCAP_TRY(theme, ReadThemeFile(folder));
    theme.name = CleanThemeName(name);
    if (theme.name.isEmpty()) return fail("A theme needs a name of 1 to 48 characters");
    return WriteAll(folder / "theme.json", WriteThemeFile(theme));
}

Result<void> ThemeLibrary::Replace(const QString& id, ThemeFile theme, const QImage& preview) {
    const fs::path folder = root_ / PathOf(id);
    if (!IsId(id) || !IsPlainFolder(folder)) return fail("That theme is gone");
    NIGHTCAP_TRY(saved, ReadThemeFile(folder));
    theme.name = saved.name;

    // The picture is made aside first, so a failure there leaves the theme as it was.
    const fs::path staged = folder / ".preview.new.png";
    if (!preview.isNull()) NIGHTCAP_TRY_VOID(SavePreview(preview, staged));
    Result<void> written = WriteAll(folder / "theme.json", WriteThemeFile(theme));
    std::error_code error;
    if (written && !preview.isNull()) fs::rename(staged, folder / "preview.png", error);
    std::error_code ignored;
    fs::remove(staged, ignored);
    if (!written) return written;
    if (error) return fail("Can't save the theme's preview: " + error.message());
    return {};
}

Result<void> ThemeLibrary::Remove(const QString& id) {
    const fs::path folder = root_ / PathOf(id);
    if (!IsId(id) || !IsPlainFolder(folder)) return fail("That theme is gone");
    std::error_code error;
    fs::remove_all(folder, error);
    if (error) return fail("Can't delete the theme: " + error.message());
    return {};
}

}
