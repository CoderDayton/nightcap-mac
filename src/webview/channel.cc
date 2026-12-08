// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "channel.h"

#include <sys/socket.h>

#include <cerrno>

#include "cookie_sync.h"
#include "nightcap/webview/protocol.h"

namespace nightcap::webview {

SendStatus send_record(int fd, std::string_view record) {
    for (;;) {
        const ssize_t sent = ::send(fd, record.data(), record.size(), MSG_EOR | MSG_NOSIGNAL | MSG_DONTWAIT);
        if (sent >= 0) return static_cast<std::size_t>(sent) == record.size() ? SendStatus::kSent : SendStatus::kFailed;
        if (errno == EINTR) continue;
        return errno == EAGAIN || errno == EWOULDBLOCK || errno == ENOBUFS ? SendStatus::kWouldBlock
                                                                           : SendStatus::kFailed;
    }
}

Receiver::Receiver() : buffer_(kMaxRecordBytes) {}

Receiver::Received Receiver::receive(int fd) {
    for (;;) {
        const ssize_t size = ::recv(fd, buffer_.data(), buffer_.size(), MSG_TRUNC | MSG_DONTWAIT);
        if (size > 0) {
            const auto length = static_cast<std::size_t>(size);
            if (length > buffer_.size()) return {Status::kTruncated, {}};
            return {Status::kRecord, std::string_view(buffer_.data(), length)};
        }
        if (size == 0) return {Status::kClosed, {}};
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) return {Status::kEmpty, {}};
        return {errno == ECONNRESET ? Status::kClosed : Status::kFailed, {}};
    }
}

SendQueue::~SendQueue() { clear(); }

bool SendQueue::push(std::string record) {
    if (records_.size() >= max_records_ || bytes_ + record.size() > max_bytes_) {
        wipe(record);
        return false;
    }
    bytes_ += record.size();
    records_.push_back(std::move(record));
    return true;
}

SendQueue::Flush SendQueue::flush(int fd) {
    while (!records_.empty()) {
        switch (send_record(fd, records_.front())) {
        case SendStatus::kSent:
            bytes_ -= records_.front().size();
            wipe(records_.front());
            records_.pop_front();
            break;
        case SendStatus::kWouldBlock: return Flush::kBlocked;
        case SendStatus::kFailed: return Flush::kFailed;
        }
    }
    return Flush::kDrained;
}

void SendQueue::clear() {
    for (std::string& record : records_) wipe(record);
    records_.clear();
    bytes_ = 0;
}

}
