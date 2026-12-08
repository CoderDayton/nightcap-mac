// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/dialog_session.h"

#include <QStringDecoder>
#include <QTimer>

#include <chrono>
#include <cstdio>
#include <utility>

#include "nightcap/desktop/dialog_packets.h"

namespace nightcap::ui {
namespace {

constexpr std::chrono::minutes kClipboardHold{15};

QString Decode(const std::string& bytes) {
    QStringDecoder decoder(QStringDecoder::Utf8);
    const QString text = decoder.decode(QByteArrayView(bytes.data(), static_cast<qsizetype>(bytes.size())));
    return decoder.hasError() ? QString() : text.trimmed();
}

}

DialogSession::DialogSession(const Arguments& arguments, QObject* parent) : QObject(parent), state_(arguments) {
    connect(&desktop_, &Desktop::failed, this,
            [](const QString& reason) { std::fprintf(stderr, "[dialog] %s\n", qUtf8Printable(reason)); });
}

QString DialogSession::Paragraph(bool first) const {
    const QString text = Decode(state_.message());
    const qsizetype gap = text.indexOf(QStringLiteral("\n\n"));
    if (gap < 0) return first ? text : QString();
    return first ? text.left(gap).trimmed() : text.mid(gap + 2).trimmed();
}

QString DialogSession::heading() const {
    switch (state_.mode()) {
    case Mode::kAlert: {
        const QString heading = Decode(state_.heading());
        return heading.isEmpty() ? tr("Nightcap") : heading;
    }
    case Mode::kWarning: return details().isEmpty() ? tr("You were signed out") : Paragraph(true);
    case Mode::kProgress: return tr("Updating Roblox");
    default: return tr("Nightcap");
    }
}

QString DialogSession::body() const {
    if (state_.mode() == Mode::kAlert) return Decode(state_.message());
    const QString text = state_.mode() == Mode::kWarning && !details().isEmpty() ? details() : Paragraph(true);
    if (!text.isEmpty()) return text;
    switch (state_.mode()) {
    case Mode::kWarning: return tr("Roblox ended this sign-in. Sign in again to keep playing.");
    case Mode::kProgress: return tr("Installing Roblox...");
    default: return tr("Nightcap closed unexpectedly because of an internal error.");
    }
}

QString DialogSession::details() const { return state_.mode() == Mode::kAlert ? QString() : Paragraph(false); }

QStringList DialogSession::buttons() const {
    QStringList buttons;
    for (const std::string& button : state_.buttons()) {
        const QString text = Decode(button);
        buttons.append(text.isEmpty() ? tr("OK") : text);
    }
    if (buttons.isEmpty()) buttons.append(tr("OK"));
    return buttons;
}

bool DialogSession::hasLogFolder() const {
    const QString folder = Decode(state_.log_folder());
    return folder.startsWith(QLatin1Char('/'));
}

void DialogSession::Start() { Apply(state_.Start()); }

void DialogSession::OnPacket(char kind, const QByteArray& payload) {
    Apply(state_.OnPacket(kind, std::string_view(payload.constData(), static_cast<std::size_t>(payload.size()))));
}

void DialogSession::OnClosed() { Apply(state_.OnClosed()); }

void DialogSession::Apply(DialogEffect effect) {
    switch (effect) {
    case DialogEffect::kNone: return;
    case DialogEffect::kShow:
        emit changed();
        emit show();
        return;
    case DialogEffect::kUpdate: emit changed(); return;
    case DialogEffect::kQuit: emit finished(kExitOk); return;
    }
}

void DialogSession::copyDetails() {
    const QString extra = details();
    desktop_.copy(extra.isEmpty() ? body() : body() + QStringLiteral("\n\n") + extra);
    copied_ = true;
    emit copiedChanged();
}

void DialogSession::openLogFolder() {
    if (hasLogFolder()) desktop_.openFolder(Decode(state_.log_folder()));
}

void DialogSession::close() {
    if (state_.mode() == Mode::kAlert) {
        const qsizetype cancel = buttons().indexOf(QStringLiteral("Cancel"), 0, Qt::CaseInsensitive);
        return choose(cancel >= 0 ? static_cast<int>(cancel) : 0);
    }
    if (closing_) return;
    closing_ = true;
    if (!copied_ || !desktop_.ownsClipboard()) return Finish();
    emit hide();
    connect(&desktop_, &Desktop::clipboardChanged, this, [this] {
        if (!desktop_.ownsClipboard()) Finish();
    });
    QTimer::singleShot(kClipboardHold, this, [this] { Finish(); });
}

void DialogSession::choose(int button) {
    if (state_.mode() != Mode::kAlert || button < 0 || button >= buttons().size()) return;
    Finish(desktop::kAlertExitFirstButton + button);
}

void DialogSession::Finish(int code) {
    if (std::exchange(finished_, true)) return;
    emit finished(code);
}

}
