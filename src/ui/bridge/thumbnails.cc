// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/thumbnails.h"

#include <QDateTime>
#include <QImage>
#include <QPainter>
#include <QPainterPath>

#include <chrono>
#include <system_error>

namespace nightcap::ui {
namespace {

constexpr std::int64_t kFreshSeconds = 7 * 86400;

}

bool CdnImage(std::string_view url) {
    constexpr std::string_view kScheme = "https://";
    if (!url.starts_with(kScheme)) return false;
    url.remove_prefix(kScheme.size());
    const std::string_view host = url.substr(0, url.find_first_of("/?#\\"));
    return !host.contains('@') && host.ends_with(".rbxcdn.com");
}

std::optional<std::int64_t> Written(const std::filesystem::path& file) {
    std::error_code error;
    const auto written = std::filesystem::last_write_time(file, error);
    if (error) return std::nullopt;
    const auto system = std::chrono::clock_cast<std::chrono::system_clock>(written);
    return std::chrono::duration_cast<std::chrono::seconds>(system.time_since_epoch()).count();
}

bool Fresh(std::int64_t written) { return QDateTime::currentSecsSinceEpoch() - written < kFreshSeconds; }

bool SaveThumbnail(const std::string& body, const std::filesystem::path& file, QSize size, double corner) {
    QImage image;
    if (!image.loadFromData(QByteArray::fromRawData(body.data(), static_cast<qsizetype>(body.size())))) return false;
    image = image.scaled(size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    QImage rounded(size, QImage::Format_ARGB32_Premultiplied);
    rounded.fill(Qt::transparent);
    {
        QPainter paint(&rounded);
        paint.setRenderHint(QPainter::Antialiasing);
        paint.setRenderHint(QPainter::SmoothPixmapTransform);
        QPainterPath corners;
        corners.addRoundedRect(rounded.rect(), corner, corner);
        paint.setClipPath(corners);
        paint.drawImage(QPoint((size.width() - image.width()) / 2, (size.height() - image.height()) / 2), image);
    }
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    std::filesystem::path temp = file;
    temp += ".tmp";
    if (!rounded.save(QString::fromStdString(temp.string()), "PNG")) return false;
    std::filesystem::rename(temp, file, error);
    return !error;
}

#ifdef NIGHTCAP_HAS_ONLINE_LOOKUPS
session::FetchText MakeFetch(std::shared_ptr<network::HttpClient> http) {
    return [http](const std::string& url, const std::atomic<bool>& cancel) -> Result<std::string> {
        network::HttpResult got = http->Get(url, &cancel);
        if (!got) return fail(network::DescribeHttpError(got.error()));
        if (got->status != 200) return fail("HTTP " + std::to_string(got->status));
        return std::move(got->body);
    };
}
#endif

}
