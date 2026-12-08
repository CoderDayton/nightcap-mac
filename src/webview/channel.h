// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

namespace nightcap::webview {

enum class SendStatus { kSent, kWouldBlock, kFailed };
SendStatus send_record(int fd, std::string_view record);

class Receiver {
public:
    enum class Status { kRecord, kTruncated, kEmpty, kClosed, kFailed };
    struct Received {
        Status status = Status::kEmpty;
        std::string_view bytes;
    };

    Receiver();
    Received receive(int fd);

private:
    std::vector<char> buffer_;
};

class SendQueue {
public:
    enum class Flush { kDrained, kBlocked, kFailed };

    SendQueue(std::size_t max_records, std::size_t max_bytes) : max_records_(max_records), max_bytes_(max_bytes) {}
    SendQueue(const SendQueue&) = delete;
    SendQueue& operator=(const SendQueue&) = delete;
    ~SendQueue();

    bool push(std::string record);
    Flush flush(int fd);
    bool empty() const { return records_.empty(); }
    std::size_t size() const { return records_.size(); }
    void clear();

private:
    std::size_t max_records_;
    std::size_t max_bytes_;
    std::size_t bytes_ = 0;
    std::deque<std::string> records_;
};

}
