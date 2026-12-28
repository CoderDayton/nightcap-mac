// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/network/http_client.h"

#include <curl/curl.h>

#include <initializer_list>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace nightcap::network {
namespace {

constexpr int kPollMs = 50;

bool CurlReady() {
    static std::once_flag once;
    static CURLcode status = CURLE_FAILED_INIT;
    std::call_once(once, [] { status = curl_global_init(CURL_GLOBAL_DEFAULT); });
    return status == CURLE_OK;
}

struct Body {
    std::string text;
    std::size_t limit = 0;
    std::size_t received = 0;
    const HttpSink* sink = nullptr;
    bool exceeded = false;
};

std::size_t Collect(char* data, std::size_t size, std::size_t count, void* user) {
    auto* body = static_cast<Body*>(user);
    const std::size_t bytes = size * count;
    if (body->limit != kNoHttpBodyLimit && body->received + bytes > body->limit) {
        body->exceeded = true;
        return 0;
    }
    body->received += bytes;
    try {
        if (body->sink == nullptr || !body->sink->on_body) {
            body->text.append(data, bytes);
        } else if (body->sink->on_body && !body->sink->on_body(std::string_view(data, bytes))) {
            return 0;
        }
    } catch (...) {
        return 0;
    }
    return bytes;
}

std::size_t CollectHeader(char* data, std::size_t size, std::size_t count, void* user) {
    const auto* sink = static_cast<const HttpSink*>(user);
    const std::size_t bytes = size * count;
    try {
        return sink->on_header(std::string_view(data, bytes)) ? bytes : 0;
    } catch (...) {
        return 0;
    }
}

int Progress(void* user, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    const auto* cancel = static_cast<const std::atomic<bool>*>(user);
    return cancel != nullptr && cancel->load(std::memory_order_relaxed) ? 1 : 0;
}

// A post's headers can carry a sign-in, so they are wiped before libcurl frees them.
struct RequestHeaders {
    curl_slist* list = nullptr;
    ~RequestHeaders() {
        for (curl_slist* node = list; node != nullptr; node = node->next) {
            volatile char* text = node->data;
            while (*text != '\0') *text++ = '\0';
        }
        curl_slist_free_all(list);
    }
};

HttpError Failure(HttpErrorKind kind, std::string message, int code = 0, long status = 0) {
    return HttpError{kind, code, status, std::move(message), {}};
}

}

struct HttpClient::Handles {
    CURL* easy = nullptr;
    CURLM* multi = nullptr;
    curl_slist* headers = nullptr;
    char error[CURL_ERROR_SIZE] = {};

    ~Handles() {
        if (headers != nullptr) curl_slist_free_all(headers);
        if (easy != nullptr) curl_easy_cleanup(easy);
        if (multi != nullptr) curl_multi_cleanup(multi);
    }
};

HttpClient::HttpClient(HttpOptions options) : options_(std::move(options)) {}

HttpClient::~HttpClient() = default;

HttpResult HttpClient::Get(std::string_view url, const std::atomic<bool>* cancel) {
    return Perform(url, nullptr, cancel);
}

HttpResult HttpClient::Get(std::string_view url, const HttpSink& sink, const std::atomic<bool>* cancel) {
    return Perform(url, &sink, cancel);
}

HttpResult HttpClient::Get(std::string_view url, const std::vector<std::string>& headers,
                           const std::atomic<bool>* cancel) {
    return Perform(url, nullptr, cancel, nullptr, &headers);
}

HttpResult HttpClient::Post(std::string_view url, const HttpPost& post, const HttpSink* sink,
                            const std::atomic<bool>* cancel) {
    return Perform(url, sink, cancel, &post);
}

HttpResult HttpClient::Perform(std::string_view url, const HttpSink* sink, const std::atomic<bool>* cancel,
                               const HttpPost* post, const std::vector<std::string>* headers) {
    if (cancel != nullptr && cancel->load()) return std::unexpected(Failure(HttpErrorKind::kCancelled, "cancelled"));
    if (!CurlReady()) return std::unexpected(Failure(HttpErrorKind::kUnavailable, "libcurl did not initialise"));
    const std::lock_guard guard(lock_);
    if (handles_ == nullptr) {
        auto made = std::make_unique<Handles>();
        made->easy = curl_easy_init();
        made->multi = curl_multi_init();
        if (made->easy == nullptr || made->multi == nullptr) {
            return std::unexpected(Failure(HttpErrorKind::kUnavailable, "libcurl handles could not be made"));
        }
        for (const std::string& header : options_.headers) {
            curl_slist* grown = curl_slist_append(made->headers, header.c_str());
            if (grown == nullptr) return std::unexpected(Failure(HttpErrorKind::kUnavailable, "out of memory"));
            made->headers = grown;
        }
        handles_ = std::move(made);
    }
    CURL* const easy = handles_->easy;
    curl_easy_reset(easy);
    Body body;
    body.limit = options_.body_limit;
    body.sink = sink;
    handles_->error[0] = '\0';
    const std::string target(url);
    curl_easy_setopt(easy, CURLOPT_URL, target.c_str());
    RequestHeaders extra;
    if (post != nullptr) headers = &post->headers;
    if (headers != nullptr) {
        for (const std::vector<std::string>* list :
             std::initializer_list<const std::vector<std::string>*>{&options_.headers, headers}) {
            for (const std::string& header : *list) {
                curl_slist* grown = curl_slist_append(extra.list, header.c_str());
                if (grown == nullptr) return std::unexpected(Failure(HttpErrorKind::kUnavailable, "out of memory"));
                extra.list = grown;
            }
        }
    }
    if (post == nullptr) {
        curl_easy_setopt(easy, CURLOPT_HTTPGET, 1L);
    } else {
        curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(post->body.size()));
        // A null body would make libcurl read the post from stdin.
        curl_easy_setopt(easy, CURLOPT_POSTFIELDS, post->body.data() != nullptr ? post->body.data() : "");
    }
    curl_easy_setopt(easy, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(easy, CURLOPT_REDIR_PROTOCOLS_STR, "https");
    curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(options_.connect_timeout.count()));
    curl_easy_setopt(easy, CURLOPT_TIMEOUT_MS, static_cast<long>(options_.total_timeout.count()));
    curl_easy_setopt(easy, CURLOPT_USERAGENT, options_.user_agent.c_str());
    if (options_.decode_content) curl_easy_setopt(easy, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(easy, CURLOPT_HTTPHEADER, headers == nullptr ? handles_->headers : extra.list);
    if (options_.body_limit != kNoHttpBodyLimit) {
        curl_easy_setopt(easy, CURLOPT_MAXFILESIZE_LARGE, static_cast<curl_off_t>(options_.body_limit));
    }
    curl_easy_setopt(easy, CURLOPT_LOW_SPEED_LIMIT, options_.low_speed_limit);
    curl_easy_setopt(easy, CURLOPT_LOW_SPEED_TIME, static_cast<long>(options_.low_speed_time.count()));
    curl_easy_setopt(easy, CURLOPT_ERRORBUFFER, handles_->error);
    if (sink != nullptr && sink->on_header) {
        curl_easy_setopt(easy, CURLOPT_HEADERFUNCTION, &CollectHeader);
        curl_easy_setopt(easy, CURLOPT_HEADERDATA, sink);
        curl_easy_setopt(easy, CURLOPT_SUPPRESS_CONNECT_HEADERS, 1L);
    }
    curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, &Collect);
    curl_easy_setopt(easy, CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(easy, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(easy, CURLOPT_XFERINFOFUNCTION, &Progress);
    curl_easy_setopt(easy, CURLOPT_XFERINFODATA, cancel);
    if (options_.ca_bundle) curl_easy_setopt(easy, CURLOPT_CAINFO, options_.ca_bundle->c_str());
    std::string proxy;
    if (options_.proxy) {
        proxy = proxy_url(*options_.proxy);
        curl_easy_setopt(easy, CURLOPT_PROXY, proxy.c_str());
        curl_easy_setopt(easy, CURLOPT_NOPROXY, "");
        if (!options_.proxy->username.empty()) {
            curl_easy_setopt(easy, CURLOPT_PROXYUSERNAME, options_.proxy->username.c_str());
            curl_easy_setopt(easy, CURLOPT_PROXYPASSWORD, options_.proxy->password.c_str());
        }
    } else if (!options_.environment_proxy) {
        curl_easy_setopt(easy, CURLOPT_PROXY, "");
    }

    CURLM* const multi = handles_->multi;
    if (curl_multi_add_handle(multi, easy) != CURLM_OK) {
        return std::unexpected(Failure(HttpErrorKind::kUnavailable, "libcurl refused the request"));
    }
    CURLcode code = CURLE_ABORTED_BY_CALLBACK;
    bool done = false;
    while (!done) {
        if (cancel != nullptr && cancel->load()) break;
        int running = 0;
        if (curl_multi_perform(multi, &running) != CURLM_OK) {
            code = CURLE_FAILED_INIT;
            break;
        }
        int queued = 0;
        while (CURLMsg* message = curl_multi_info_read(multi, &queued)) {
            if (message->msg == CURLMSG_DONE && message->easy_handle == easy) {
                code = message->data.result;
                done = true;
            }
        }
        if (done || running == 0) break;
        if (curl_multi_poll(multi, nullptr, 0, kPollMs, nullptr) != CURLM_OK) {
            code = CURLE_FAILED_INIT;
            break;
        }
    }
    curl_multi_remove_handle(multi, easy);

    if (cancel != nullptr && cancel->load()) return std::unexpected(Failure(HttpErrorKind::kCancelled, "cancelled"));
    if (body.exceeded || code == CURLE_FILESIZE_EXCEEDED) {
        return std::unexpected(Failure(HttpErrorKind::kTooLarge,
                                       "body over " + std::to_string(options_.body_limit / 1024) + " KiB",
                                       static_cast<int>(code)));
    }
    if (code != CURLE_OK) {
        HttpError error = Failure(HttpErrorKind::kTransport, curl_easy_strerror(code), static_cast<int>(code));
        error.detail = handles_->error;
        return std::unexpected(std::move(error));
    }
    HttpResponse response;
    curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &response.status);
    if (response.status < 200 || response.status > 299) {
        return std::unexpected(
            Failure(HttpErrorKind::kStatus, "HTTP " + std::to_string(response.status), 0, response.status));
    }
    const char* type = nullptr;
    if (curl_easy_getinfo(easy, CURLINFO_CONTENT_TYPE, &type) == CURLE_OK && type != nullptr)
        response.content_type = type;
    response.body = std::move(body.text);
    return response;
}

std::string DescribeHttpError(const HttpError& error) {
    switch (error.kind) {
    case HttpErrorKind::kStatus: return "HTTP " + std::to_string(error.status);
    case HttpErrorKind::kCancelled: return "cancelled";
    default: return error.message;
    }
}

}
