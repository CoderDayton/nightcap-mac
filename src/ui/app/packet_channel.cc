// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/packet_channel.h"

#include <sys/socket.h>

#include <array>
#include <cerrno>

#include "nightcap/desktop/dialog.h"

namespace nightcap::ui {

PacketChannel::PacketChannel(int descriptor, QObject* parent)
    : QObject(parent), descriptor_(descriptor), notifier_(descriptor, QSocketNotifier::Read) {
    connect(&notifier_, &QSocketNotifier::activated, this, &PacketChannel::Read);
}

void PacketChannel::Read() {
    std::array<char, desktop::kDialogPacketBytes> buffer{};
    for (;;) {
        const ssize_t count = ::recv(descriptor_, buffer.data(), buffer.size(), MSG_DONTWAIT);
        if (count > 0) {
            emit packet(buffer[0], QByteArray(buffer.data() + 1, count - 1));
            if (!notifier_.isEnabled()) return;
            continue;
        }
        if (count < 0 && errno == EINTR) continue;
        if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return;
        notifier_.setEnabled(false);
        emit closed();
        return;
    }
}

}
