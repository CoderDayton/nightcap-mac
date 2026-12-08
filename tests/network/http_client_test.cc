// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/network/http_client.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <future>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "network/local_tls_server.h"
#include "support/scratch.h"

namespace nightcap::network {
namespace {

using test_support::LocalConnectProxy;
using test_support::LocalTlsServer;
using test_support::Reply;

Reply Route(const std::string& path) {
    if (path == "/ok") return {200, R"({"city":"Ashburn"})"};
    if (path == "/created") return {201, "{}"};
    if (path == "/missing") return {404, R"({"error":"no"})"};
    if (path == "/big") return {200, std::string(4096, 'x')};
    if (path == "/large") return {200, std::string(kDefaultHttpBodyLimit * 2, 'y')};
    if (path == "/hang") return {200, {}, true};
    if (path == "/token") return {403, "", false, "x-csrf-token: t0ken\r\n"};
    return {500, {}};
}

class ScopedEnv {
public:
    ScopedEnv(const char* name, const char* value) : name_(name) {
        if (const char* old = std::getenv(name)) old_ = old;
        if (value != nullptr) {
            ::setenv(name, value, 1);
        } else {
            ::unsetenv(name);
        }
    }
    ~ScopedEnv() {
        if (old_) {
            ::setenv(name_, old_->c_str(), 1);
        } else {
            ::unsetenv(name_);
        }
    }
    ScopedEnv(const ScopedEnv&) = delete;
    ScopedEnv& operator=(const ScopedEnv&) = delete;

private:
    const char* name_;
    std::optional<std::string> old_;
};

struct Captured {
    std::vector<std::string> headers;
    std::string body;
    int chunks = 0;

    HttpSink Sink() {
        HttpSink sink;
        sink.on_header = [this](std::string_view line) {
            headers.emplace_back(line);
            return true;
        };
        sink.on_body = [this](std::string_view chunk) {
            body.append(chunk);
            ++chunks;
            return true;
        };
        return sink;
    }

    bool Saw(std::string_view text) const {
        for (const std::string& line : headers) {
            if (line.find(text) != std::string::npos) return true;
        }
        return false;
    }
};

class HttpClientTest : public ::testing::Test {
protected:
    HttpOptions Trusting() const {
        HttpOptions options;
        options.ca_bundle = scratch_.path() / "ca.pem";
        return options;
    }

    test_support::ScratchDir scratch_;
    LocalTlsServer server_{scratch_.path() / "ca.pem", &Route};
};

TEST_F(HttpClientTest, GetsABodyOverTls) {
    HttpClient client(Trusting());
    const HttpResult got = client.Get(server_.Url("/ok"));
    ASSERT_TRUE(got) << got.error().message;
    EXPECT_EQ(got->status, 200);
    EXPECT_EQ(got->body, R"({"city":"Ashburn"})");
    EXPECT_EQ(got->content_type, "application/json");
}

TEST_F(HttpClientTest, AcceptsAnySuccessStatus) {
    HttpClient client(Trusting());
    const HttpResult got = client.Get(server_.Url("/created"));
    ASSERT_TRUE(got) << got.error().message;
    EXPECT_EQ(got->status, 201);
}

TEST_F(HttpClientTest, ReportsOtherStatusesAsTypedErrors) {
    HttpClient client(Trusting());
    const HttpResult got = client.Get(server_.Url("/missing"));
    ASSERT_FALSE(got);
    EXPECT_EQ(got.error().kind, HttpErrorKind::kStatus);
    EXPECT_EQ(got.error().status, 404);
    EXPECT_EQ(DescribeHttpError(got.error()), "HTTP 404");
}

TEST_F(HttpClientTest, RefusesABodyOverTheLimit) {
    HttpOptions options = Trusting();
    options.body_limit = 1024;
    HttpClient client(options);
    const HttpResult got = client.Get(server_.Url("/big"));
    ASSERT_FALSE(got);
    EXPECT_EQ(got.error().kind, HttpErrorKind::kTooLarge);
    EXPECT_EQ(DescribeHttpError(got.error()), "body over 1 KiB");
}

TEST_F(HttpClientTest, ReusesOneConnectionForRequestsInARow) {
    HttpClient client(Trusting());
    for (int i = 0; i < 3; ++i) ASSERT_TRUE(client.Get(server_.Url("/ok")));
    EXPECT_EQ(server_.requests(), 3);
    EXPECT_EQ(server_.connections(), 1);
}

TEST_F(HttpClientTest, RefusesAServerOutsideTheTrustedBundle) {
    HttpClient client(HttpOptions{});
    const HttpResult got = client.Get(server_.Url("/ok"));
    ASSERT_FALSE(got);
    EXPECT_EQ(got.error().kind, HttpErrorKind::kTransport);
}

TEST_F(HttpClientTest, RefusesPlainHttp) {
    HttpClient client(Trusting());
    const HttpResult got = client.Get("http://127.0.0.1:" + std::to_string(server_.port()) + "/ok");
    ASSERT_FALSE(got);
    EXPECT_EQ(got.error().kind, HttpErrorKind::kTransport);
}

TEST_F(HttpClientTest, GoesThroughTheGivenProxy) {
    LocalConnectProxy proxy;
    HttpOptions options = Trusting();
    options.proxy = Proxy{ProxyScheme::kHttp, "127.0.0.1", proxy.port(), {}, {}};
    HttpClient client(options);
    const HttpResult got = client.Get(server_.Url("/ok"));
    ASSERT_TRUE(got) << got.error().message;
    EXPECT_EQ(got->body, R"({"city":"Ashburn"})");
    EXPECT_EQ(proxy.tunnels(), 1);
}

TEST_F(HttpClientTest, ACancelledRequestReturnsWithoutWaitingForTimeouts) {
    HttpClient client(Trusting());
    std::atomic<bool> cancel{true};
    const auto started = std::chrono::steady_clock::now();
    const HttpResult got = client.Get(server_.Url("/ok"), &cancel);
    ASSERT_FALSE(got);
    EXPECT_EQ(got.error().kind, HttpErrorKind::kCancelled);
    EXPECT_LT(std::chrono::steady_clock::now() - started, std::chrono::seconds(1));
    EXPECT_EQ(server_.requests(), 0);
}

TEST_F(HttpClientTest, CancellingARequestToASilentServerStopsIt) {
    std::uint16_t port = 0;
    const int blackhole = test_support::ListenLocal(4, &port);
    HttpOptions options = Trusting();
    options.connect_timeout = std::chrono::seconds(10);
    options.total_timeout = std::chrono::seconds(10);
    HttpClient client(options);
    std::atomic<bool> cancel{false};
    const auto started = std::chrono::steady_clock::now();
    auto pending = std::async(std::launch::async,
                              [&] { return client.Get("https://127.0.0.1:" + std::to_string(port) + "/", &cancel); });
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    cancel = true;
    const HttpResult got = pending.get();
    ::close(blackhole);
    ASSERT_FALSE(got);
    EXPECT_EQ(got.error().kind, HttpErrorKind::kCancelled);
    EXPECT_LT(std::chrono::steady_clock::now() - started, std::chrono::seconds(1));
}

TEST_F(HttpClientTest, CancellingWhileTheServerHoldsTheReplyStopsIt) {
    HttpClient client(Trusting());
    std::atomic<bool> cancel{false};
    auto pending = std::async(std::launch::async, [&] { return client.Get(server_.Url("/hang"), &cancel); });
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    const auto cancelled = std::chrono::steady_clock::now();
    cancel = true;
    const HttpResult got = pending.get();
    ASSERT_FALSE(got);
    EXPECT_EQ(got.error().kind, HttpErrorKind::kCancelled);
    EXPECT_LT(std::chrono::steady_clock::now() - cancelled, std::chrono::milliseconds(500));
}

TEST_F(HttpClientTest, GivesUpAfterTheTotalTimeout) {
    HttpOptions options = Trusting();
    options.total_timeout = std::chrono::milliseconds(300);
    HttpClient client(options);
    const auto started = std::chrono::steady_clock::now();
    const HttpResult got = client.Get(server_.Url("/hang"));
    ASSERT_FALSE(got);
    EXPECT_EQ(got.error().kind, HttpErrorKind::kTransport);
    EXPECT_LT(std::chrono::steady_clock::now() - started, std::chrono::seconds(2));
}

TEST_F(HttpClientTest, StreamsHeadersAndBodyToTheSink) {
    HttpClient client(Trusting());
    Captured captured;
    const HttpResult got = client.Get(server_.Url("/big"), captured.Sink());
    ASSERT_TRUE(got) << got.error().message;
    EXPECT_EQ(got->status, 200);
    EXPECT_TRUE(got->body.empty());
    EXPECT_EQ(captured.body, std::string(4096, 'x'));
    EXPECT_GE(captured.chunks, 1);
    ASSERT_FALSE(captured.headers.empty());
    EXPECT_TRUE(captured.headers.front().starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(captured.Saw("Content-Length: 4096"));
    EXPECT_EQ(captured.headers.back(), "\r\n");
}

TEST_F(HttpClientTest, StreamingReportsOtherStatusesAsTypedErrors) {
    HttpClient client(Trusting());
    Captured captured;
    const HttpResult got = client.Get(server_.Url("/missing"), captured.Sink());
    ASSERT_FALSE(got);
    EXPECT_EQ(got.error().kind, HttpErrorKind::kStatus);
    EXPECT_EQ(got.error().status, 404);
    EXPECT_TRUE(captured.Saw("HTTP/1.1 404"));
}

TEST_F(HttpClientTest, ABodySinkThatRefusesStopsTheTransfer) {
    HttpClient client(Trusting());
    HttpSink sink;
    sink.on_body = [](std::string_view) { return false; };
    const HttpResult got = client.Get(server_.Url("/big"), sink);
    ASSERT_FALSE(got);
    EXPECT_EQ(got.error().kind, HttpErrorKind::kTransport);
    EXPECT_EQ(got.error().curl_code, 23);
}

TEST_F(HttpClientTest, AHeaderSinkThatRefusesStopsBeforeTheBody) {
    HttpClient client(Trusting());
    bool body_seen = false;
    HttpSink sink;
    sink.on_header = [](std::string_view line) { return line != "\r\n"; };
    sink.on_body = [&](std::string_view) { return body_seen = true; };
    const HttpResult got = client.Get(server_.Url("/big"), sink);
    ASSERT_FALSE(got);
    EXPECT_EQ(got.error().kind, HttpErrorKind::kTransport);
    EXPECT_EQ(got.error().curl_code, 23);
    EXPECT_FALSE(body_seen);
}

TEST_F(HttpClientTest, APostSendsItsBodyAndHeadersForThatRequestOnly) {
    HttpClient client(Trusting());
    const HttpResult posted =
        client.Post(server_.Url("/ok"), {R"({"linkId":"4f2a"})", {"Content-Type: application/json", "X-Test: yes"}});
    ASSERT_TRUE(posted) << DescribeHttpError(posted.error());
    EXPECT_EQ(posted->body, R"({"city":"Ashburn"})");
    EXPECT_TRUE(server_.last_head().starts_with("POST /ok ")) << server_.last_head();
    EXPECT_NE(server_.last_head().find("X-Test: yes"), std::string::npos);
    EXPECT_NE(server_.last_head().find("Accept: application/json"), std::string::npos)
        << "the client's own headers too";
    EXPECT_EQ(server_.last_body(), R"({"linkId":"4f2a"})");

    ASSERT_TRUE(client.Get(server_.Url("/ok")));
    EXPECT_TRUE(server_.last_head().starts_with("GET /ok ")) << server_.last_head();
    EXPECT_EQ(server_.last_head().find("X-Test"), std::string::npos) << "a post's headers stay with it";
}

TEST_F(HttpClientTest, AHeaderOnlySinkSeesTheHeadersOfARefusal) {
    HttpClient client(Trusting());
    Captured captured;
    HttpSink sink;
    sink.on_header = [&](std::string_view line) {
        captured.headers.emplace_back(line);
        return true;
    };
    const HttpResult posted = client.Post(server_.Url("/token"), {"{}", {}}, &sink);
    ASSERT_FALSE(posted);
    EXPECT_EQ(posted.error().status, 403);
    EXPECT_TRUE(captured.Saw("x-csrf-token: t0ken"));

    const HttpResult got = client.Get(server_.Url("/ok"), sink);
    ASSERT_TRUE(got);
    EXPECT_EQ(got->body, R"({"city":"Ashburn"})") << "without on_body the body is kept";
}

TEST_F(HttpClientTest, StreamingKeepsTheBodyLimit) {
    HttpOptions options = Trusting();
    options.body_limit = 1024;
    HttpClient client(options);
    Captured captured;
    const HttpResult got = client.Get(server_.Url("/big"), captured.Sink());
    ASSERT_FALSE(got);
    EXPECT_EQ(got.error().kind, HttpErrorKind::kTooLarge);
}

TEST_F(HttpClientTest, NoBodyLimitTakesABodyOverTheDefault) {
    HttpOptions options = Trusting();
    options.body_limit = kNoHttpBodyLimit;
    HttpClient client(options);
    const HttpResult got = client.Get(server_.Url("/large"));
    ASSERT_TRUE(got) << got.error().message;
    EXPECT_EQ(got->body.size(), kDefaultHttpBodyLimit * 2);
    Captured captured;
    ASSERT_TRUE(client.Get(server_.Url("/large"), captured.Sink()));
    EXPECT_EQ(captured.body.size(), kDefaultHttpBodyLimit * 2);
}

TEST_F(HttpClientTest, TheLowSpeedLimitAbandonsAStalledReply) {
    HttpOptions options = Trusting();
    options.total_timeout = std::chrono::milliseconds(0);
    options.low_speed_limit = 1024;
    options.low_speed_time = std::chrono::seconds(1);
    HttpClient client(options);
    const auto started = std::chrono::steady_clock::now();
    const HttpResult got = client.Get(server_.Url("/hang"));
    ASSERT_FALSE(got);
    EXPECT_EQ(got.error().kind, HttpErrorKind::kTransport);
    EXPECT_EQ(got.error().curl_code, 28);
    EXPECT_NE(got.error().detail.find("too slow"), std::string::npos) << got.error().detail;
    EXPECT_LT(std::chrono::steady_clock::now() - started, std::chrono::seconds(5));
}

TEST_F(HttpClientTest, AskingForEncodedContentOnlyWhenDecoding) {
    {
        HttpClient client(Trusting());
        ASSERT_TRUE(client.Get(server_.Url("/ok")));
        EXPECT_NE(server_.last_head().find("Accept-Encoding:"), std::string::npos);
    }
    HttpOptions options = Trusting();
    options.decode_content = false;
    options.headers = {"Accept-Encoding: identity", "Range: bytes=10-"};
    HttpClient client(options);
    ASSERT_TRUE(client.Get(server_.Url("/ok")));
    const std::string head = server_.last_head();
    EXPECT_NE(head.find("Accept-Encoding: identity"), std::string::npos) << head;
    EXPECT_EQ(head.find("gzip"), std::string::npos) << head;
    EXPECT_NE(head.find("Range: bytes=10-"), std::string::npos) << head;
}

TEST_F(HttpClientTest, UsesTheEnvironmentProxyOnlyWhenAsked) {
    LocalConnectProxy proxy;
    const std::string address = "http://127.0.0.1:" + std::to_string(proxy.port());
    const ScopedEnv https("https_proxy", address.c_str());
    const ScopedEnv upper("HTTPS_PROXY", nullptr);
    const ScopedEnv all("all_proxy", nullptr);
    const ScopedEnv all_upper("ALL_PROXY", nullptr);
    const ScopedEnv bypass("no_proxy", nullptr);
    const ScopedEnv bypass_upper("NO_PROXY", nullptr);
    {
        HttpClient client(Trusting());
        ASSERT_TRUE(client.Get(server_.Url("/ok")));
        EXPECT_EQ(proxy.tunnels(), 0);
    }
    HttpOptions options = Trusting();
    options.environment_proxy = true;
    HttpClient client(options);
    Captured captured;
    const HttpResult got = client.Get(server_.Url("/ok"), captured.Sink());
    ASSERT_TRUE(got) << got.error().message;
    EXPECT_EQ(proxy.tunnels(), 1);
    EXPECT_EQ(captured.body, R"({"city":"Ashburn"})");
    EXPECT_FALSE(captured.Saw("Connection established"));
}

}
}
