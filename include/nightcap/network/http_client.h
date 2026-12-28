// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/network/proxy.h"

namespace nightcap::network {

inline constexpr std::size_t kDefaultHttpBodyLimit = 512U * 1024U;
inline constexpr std::size_t kNoHttpBodyLimit = std::numeric_limits<std::size_t>::max();

struct HttpOptions {
    std::optional<Proxy> proxy;
    std::optional<std::filesystem::path> ca_bundle;
    std::string user_agent = "Nightcap/0.1";
    std::chrono::milliseconds connect_timeout{2000};
    std::chrono::milliseconds total_timeout{3500};
    std::size_t body_limit = kDefaultHttpBodyLimit;
    std::vector<std::string> headers = {"Accept: application/json"};
    long low_speed_limit = 0;
    std::chrono::seconds low_speed_time{0};
    bool decode_content = true;
    bool environment_proxy = false;
};

enum class HttpErrorKind { kUnavailable, kCancelled, kTransport, kStatus, kTooLarge };

struct HttpError {
    HttpErrorKind kind = HttpErrorKind::kTransport;
    int curl_code = 0;
    long status = 0;
    std::string message;
    std::string detail;
};

struct HttpResponse {
    long status = 0;
    std::string body;
    std::string content_type;
};

using HttpResult = std::expected<HttpResponse, HttpError>;

struct HttpSink {
    std::function<bool(std::string_view line)> on_header;
    std::function<bool(std::string_view chunk)> on_body;
};

struct HttpPost {
    std::string_view body;
    // Sent with this request only, after HttpOptions::headers; wiped from libcurl's copy once it is done.
    std::vector<std::string> headers;
};

class HttpClient final {
public:
    explicit HttpClient(HttpOptions options);
    ~HttpClient();
    HttpClient(const HttpClient&) = delete;
    HttpClient& operator=(const HttpClient&) = delete;

    HttpResult Get(std::string_view url, const std::atomic<bool>* cancel = nullptr);
    HttpResult Get(std::string_view url, const HttpSink& sink, const std::atomic<bool>* cancel = nullptr);
    // Headers for this request only, wiped as a post's are.
    HttpResult Get(std::string_view url, const std::vector<std::string>& headers,
                   const std::atomic<bool>* cancel = nullptr);
    HttpResult Post(std::string_view url, const HttpPost& post, const HttpSink* sink = nullptr,
                    const std::atomic<bool>* cancel = nullptr);

    const HttpOptions& options() const { return options_; }

private:
    struct Handles;

    HttpResult Perform(std::string_view url, const HttpSink* sink, const std::atomic<bool>* cancel,
                       const HttpPost* post = nullptr, const std::vector<std::string>* headers = nullptr);

    HttpOptions options_;
    std::mutex lock_;
    std::unique_ptr<Handles> handles_;
};

std::string DescribeHttpError(const HttpError& error);

}
