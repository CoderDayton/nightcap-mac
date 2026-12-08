// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdio>
#include <cstdlib>
#include <string>

#include "update/net/downloader.h"

namespace {

long EnvNumber(const char* name, long fallback) {
    const char* value = std::getenv(name);
    return value != nullptr && *value != '\0' ? std::strtol(value, nullptr, 10) : fallback;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 5) {
        std::fputs("usage: http_download_fixture URL DEST CA_BUNDLE ATTEMPTS\n", stderr);
        return 2;
    }
    nightcap::update::DownloadRequest request;
    request.url = argv[1];
    request.allowed_hosts = {nightcap::update::DownloadHost(request.url)};
    request.max_bytes = 64ULL * 1024 * 1024;
    request.ca_bundle = argv[3];
    request.attempts = std::atoi(argv[4]);
    request.connect_timeout = std::chrono::seconds(5);
    request.backoff_unit = std::chrono::milliseconds(EnvNumber("NIGHTCAP_TEST_BACKOFF_MS", 50));
    request.stall_time = std::chrono::seconds(EnvNumber("NIGHTCAP_TEST_STALL_SECONDS", 60));
    if (const char* expected = std::getenv("NIGHTCAP_TEST_EXPECTED_SHA256"); expected != nullptr && *expected != '\0') {
        request.expected_sha256 = expected;
    }
    if (EnvNumber("NIGHTCAP_TEST_SIZE_ONLY", 0) != 0) {
        auto size = nightcap::update::DownloadSize(request);
        if (!size) {
            std::fprintf(stderr, "size failed: %s\n", size.error().message.c_str());
            return 1;
        }
        std::printf("%llu\n", static_cast<unsigned long long>(*size));
        return 0;
    }
    auto downloaded = nightcap::update::DownloadToFile(request, argv[2]);
    if (!downloaded) {
        std::fprintf(stderr, "download failed: %s\n", downloaded.error().message.c_str());
        return 1;
    }
    auto digest = nightcap::update::Sha256File(argv[2]);
    if (!digest) {
        std::fprintf(stderr, "cannot hash: %s\n", digest.error().message.c_str());
        return 1;
    }
    std::printf("%s\n", digest->c_str());
    return 0;
}
