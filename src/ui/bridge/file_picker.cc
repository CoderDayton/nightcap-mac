// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/file_picker.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDir>
#include <QFileDialog>
#include <QList>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QtGlobal>

#include <atomic>
#include <cstdio>

namespace nightcap::ui {
namespace {

// The portal's filter list, a(sa(us)): a name and its (0 = glob, pattern) pairs.
struct PortalPattern {
    uint kind = 0;
    QString pattern;
};
struct PortalFilter {
    QString name;
    QList<PortalPattern> patterns;
};

}  // namespace
}  // namespace nightcap::ui

Q_DECLARE_METATYPE(nightcap::ui::PortalPattern)
Q_DECLARE_METATYPE(nightcap::ui::PortalFilter)

namespace nightcap::ui {
namespace {

QDBusArgument& operator<<(QDBusArgument& out, const PortalPattern& pattern) {
    out.beginStructure();
    out << pattern.kind << pattern.pattern;
    out.endStructure();
    return out;
}
const QDBusArgument& operator>>(const QDBusArgument& in, PortalPattern& pattern) {
    in.beginStructure();
    in >> pattern.kind >> pattern.pattern;
    in.endStructure();
    return in;
}
QDBusArgument& operator<<(QDBusArgument& out, const PortalFilter& filter) {
    out.beginStructure();
    out << filter.name << filter.patterns;
    out.endStructure();
    return out;
}
const QDBusArgument& operator>>(const QDBusArgument& in, PortalFilter& filter) {
    in.beginStructure();
    in >> filter.name >> filter.patterns;
    in.endStructure();
    return in;
}

constexpr auto kPortalService = "org.freedesktop.portal.Desktop";
constexpr auto kPortalPath = "/org/freedesktop/portal/desktop";
constexpr auto kFileChooser = "org.freedesktop.portal.FileChooser";
constexpr auto kRequest = "org.freedesktop.portal.Request";
constexpr int kProbeTimeoutMs = 1000;

void RegisterPortalTypes() {
    static const bool registered = [] {
        qDBusRegisterMetaType<PortalPattern>();
        qDBusRegisterMetaType<QList<PortalPattern>>();
        qDBusRegisterMetaType<PortalFilter>();
        qDBusRegisterMetaType<QList<PortalFilter>>();
        return true;
    }();
    (void)registered;
}

// The chooser's interface version, or 0 when the portal offers no file chooser.
uint FileChooserVersion(const QDBusConnection& bus) {
    QDBusMessage get =
        QDBusMessage::createMethodCall(QString::fromLatin1(kPortalService), QString::fromLatin1(kPortalPath),
                                       QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"));
    get << QString::fromLatin1(kFileChooser) << QStringLiteral("version");
    const QDBusMessage reply = bus.call(get, QDBus::Block, kProbeTimeoutMs);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) return 0;
    return reply.arguments().constFirst().value<QDBusVariant>().variant().toUInt();
}

QString NextToken() {
    static std::atomic<unsigned> counter{0};
    return QStringLiteral("nightcap%1").arg(counter.fetch_add(1) + 1);
}

}  // namespace

NameFilter ParseNameFilter(const QString& filter) {
    static const QRegularExpression named(QStringLiteral(R"(^(.*?)\s*\(([^)]*)\)\s*$)"));
    const QRegularExpressionMatch match = named.match(filter);
    if (match.hasMatch() && !match.captured(1).isEmpty()) {
        return {match.captured(1), match.captured(2).split(QLatin1Char(' '), Qt::SkipEmptyParts)};
    }
    return {filter.trimmed(), filter.split(QLatin1Char(' '), Qt::SkipEmptyParts)};
}

QStringList KdialogArguments(const PickRequest& request, const QString& start_folder) {
    QStringList arguments{QStringLiteral("--title"), request.title};
    if (request.folder) return arguments << QStringLiteral("--getexistingdirectory") << start_folder;
    arguments << QStringLiteral("--getopenfilename") << start_folder;
    QStringList filters;
    for (const QString& filter : request.name_filters) {
        const NameFilter parsed = ParseNameFilter(filter);
        filters << parsed.patterns.join(QLatin1Char(' ')) + QLatin1Char('|') + parsed.name;
    }
    if (!filters.isEmpty()) arguments << filters.join(QLatin1Char('\n'));
    return arguments;
}

QStringList ZenityArguments(const PickRequest& request) {
    QStringList arguments{QStringLiteral("--file-selection"), QStringLiteral("--title=") + request.title};
    if (request.folder) return arguments << QStringLiteral("--directory");
    for (const QString& filter : request.name_filters) {
        const NameFilter parsed = ParseNameFilter(filter);
        arguments << QStringLiteral("--file-filter=%1 | %2").arg(parsed.name, parsed.patterns.join(QLatin1Char(' ')));
    }
    return arguments;
}

FallbackPicker FallbackFor(const QString& desktop, bool has_kdialog, bool has_zenity) {
    if (has_kdialog && desktop.contains(QStringLiteral("KDE"), Qt::CaseInsensitive)) return FallbackPicker::kKdialog;
    if (has_zenity) return FallbackPicker::kZenity;
    if (has_kdialog) return FallbackPicker::kKdialog;
    return FallbackPicker::kQt;
}

SystemFileDialog::SystemFileDialog(QObject* parent) : QObject(parent) {}

SystemFileDialog::~SystemFileDialog() {
    if (!request_path_.isEmpty()) {
        QDBusConnection::sessionBus().disconnect(QString::fromLatin1(kPortalService), request_path_,
                                                 QString::fromLatin1(kRequest), QStringLiteral("Response"), this,
                                                 SLOT(portalResponse(uint, QVariantMap)));
    }
    if (process_ != nullptr) process_->kill();
}

PickRequest SystemFileDialog::Request() const { return {title_, name_filters_, select_folder_}; }

void SystemFileDialog::open() {
    if (open_) return;
    open_ = true;
    selected_.clear();
    if (!OpenPortal()) OpenFallback();
}

bool SystemFileDialog::OpenPortal() {
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) return false;
    const uint version = FileChooserVersion(bus);
    if (version == 0) return false;
    // A folder chooser came with version 3.
    if (select_folder_ && version < 3) return false;
    RegisterPortalTypes();

    const QString token = NextToken();
    QString sender = bus.baseService().mid(1);
    sender.replace(QLatin1Char('.'), QLatin1Char('_'));
    request_path_ = QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);
    // Listen before asking, so a quick answer cannot arrive unheard.
    if (!bus.connect(QString::fromLatin1(kPortalService), request_path_, QString::fromLatin1(kRequest),
                     QStringLiteral("Response"), this, SLOT(portalResponse(uint, QVariantMap)))) {
        request_path_.clear();
        return false;
    }

    QVariantMap options{{QStringLiteral("handle_token"), token}, {QStringLiteral("modal"), true}};
    if (select_folder_) options.insert(QStringLiteral("directory"), true);
    QList<PortalFilter> filters;
    for (const QString& filter : name_filters_) {
        const NameFilter parsed = ParseNameFilter(filter);
        PortalFilter portal{parsed.name, {}};
        for (const QString& pattern : parsed.patterns) portal.patterns.append(PortalPattern{0, pattern});
        filters.append(portal);
    }
    if (!filters.isEmpty() && !select_folder_) {
        options.insert(QStringLiteral("filters"), QVariant::fromValue(filters));
        options.insert(QStringLiteral("current_filter"), QVariant::fromValue(filters.constFirst()));
    }

    QDBusMessage call =
        QDBusMessage::createMethodCall(QString::fromLatin1(kPortalService), QString::fromLatin1(kPortalPath),
                                       QString::fromLatin1(kFileChooser), QStringLiteral("OpenFile"));
    call << QString() << title_ << options;
    auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher* finished) {
        finished->deleteLater();
        if (!finished->isError()) return;
        std::fprintf(stderr, "[launcher] the portal file chooser failed: %s\n",
                     qPrintable(finished->error().message()));
        QDBusConnection::sessionBus().disconnect(QString::fromLatin1(kPortalService), request_path_,
                                                 QString::fromLatin1(kRequest), QStringLiteral("Response"), this,
                                                 SLOT(portalResponse(uint, QVariantMap)));
        request_path_.clear();
        OpenFallback();
    });
    return true;
}

void SystemFileDialog::portalResponse(uint response, const QVariantMap& results) {
    QDBusConnection::sessionBus().disconnect(QString::fromLatin1(kPortalService), request_path_,
                                             QString::fromLatin1(kRequest), QStringLiteral("Response"), this,
                                             SLOT(portalResponse(uint, QVariantMap)));
    request_path_.clear();
    const QStringList uris = qdbus_cast<QStringList>(results.value(QStringLiteral("uris")));
    Finish(response == 0 && !uris.isEmpty() ? QUrl(uris.constFirst()) : QUrl());
}

void SystemFileDialog::OpenFallback() {
    const PickRequest request = Request();
    const QString kdialog = QStandardPaths::findExecutable(QStringLiteral("kdialog"));
    const QString zenity = QStandardPaths::findExecutable(QStringLiteral("zenity"));
    const FallbackPicker picker =
        FallbackFor(qEnvironmentVariable("XDG_CURRENT_DESKTOP"), !kdialog.isEmpty(), !zenity.isEmpty());

    if (picker != FallbackPicker::kQt) {
        process_ = new QProcess(this);
        // The child keeps the launcher's whole environment.
        process_->setProcessChannelMode(QProcess::SeparateChannels);
        connect(process_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
            const QString path = QString::fromLocal8Bit(process_->readAllStandardOutput()).trimmed();
            process_->deleteLater();
            Finish(status == QProcess::NormalExit && code == 0 && !path.isEmpty() ? QUrl::fromLocalFile(path) : QUrl());
        });
        connect(process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error != QProcess::FailedToStart) return;
            process_->deleteLater();
            process_ = nullptr;
            std::fprintf(stderr, "[launcher] the file picker program did not start\n");
            OpenQtPicker();
        });
        if (picker == FallbackPicker::kKdialog) {
            process_->start(kdialog, KdialogArguments(request, QDir::homePath()));
        } else {
            process_->start(zenity, ZenityArguments(request));
        }
        return;
    }
    OpenQtPicker();
}

void SystemFileDialog::OpenQtPicker() {
    auto* dialog = new QFileDialog(nullptr, title_);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    // Qt's widget dialog takes the launcher's palette; its QML fallback does not.
    dialog->setOption(QFileDialog::DontUseNativeDialog);
    dialog->setFileMode(select_folder_ ? QFileDialog::Directory : QFileDialog::ExistingFile);
    if (!name_filters_.isEmpty()) dialog->setNameFilters(name_filters_);
    connect(dialog, &QFileDialog::urlSelected, this, [this](const QUrl& url) { Finish(url); });
    connect(dialog, &QFileDialog::rejected, this, [this] { Finish(QUrl()); });
    dialog->open();
}

void SystemFileDialog::Finish(const QUrl& selected) {
    if (!open_) return;
    open_ = false;
    selected_ = selected;
    if (selected.isEmpty()) {
        emit rejected();
    } else {
        emit accepted();
    }
}

}  // namespace nightcap::ui
