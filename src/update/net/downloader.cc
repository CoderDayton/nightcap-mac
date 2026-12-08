// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "update/net/downloader.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <curl/curl.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <thread>

#include "nightcap/network/http_client.h"
#include "nightcap/runtime/text_file.h"
#include "update/io/atomic_file.h"
#include "update/io/file_lock.h"

namespace nightcap::update {
namespace {

constexpr int kMaximumRedirects = 5;
constexpr std::uint64_t kUnknownSizeReserve = 512 * kMiB;
constexpr std::uint64_t kDiskMargin = 64 * kMiB;
constexpr std::size_t kMaximumHeaderBytes = 16 * 1024;

const char kDnsHint[] =
    "; your DNS could not find this server, see \"The update says it could not resolve a host\" in the FAQ";
const char kNotHttpsHint[] =
    "; the server that answered is not HTTPS, which usually means your DNS sent this host to the wrong server, see "
    "\"The update says it could not resolve a host\" in the FAQ";
const char kBlockedHint[] =
    "; your internet provider or network may be blocking the Roblox download, see \"The update cannot reach the "
    "download server\" in the FAQ";

std::string NormalizeHost(std::string_view host) {
    std::string normalized = ToLower(host);
    while (!normalized.empty() && normalized.back() == '.') normalized.pop_back();
    return normalized;
}

struct Outcome {
    bool ok = false;
    bool retryable = false;
    bool restart = false;
    int retry_after_seconds = 0;
    std::string error;
};

Outcome Failure(std::string message, bool retryable) {
    Outcome outcome;
    outcome.error = std::move(message);
    outcome.retryable = retryable;
    return outcome;
}

bool RetryableStatus(long status) {
    return status == 408 || status == 425 || status == 429 || (status >= 500 && status <= 599);
}

struct ParsedUrl {
    std::string url;
    std::string host;
};

Result<ParsedUrl> ParseUrl(const std::string& base, const std::string& reference,
                           const std::vector<std::string>& allowed) {
    CURLU* handle = curl_url();
    if (handle == nullptr) return fail("cannot allocate a URL parser");
    struct Free {
        CURLU* handle;
        ~Free() { curl_url_cleanup(handle); }
    } guard{handle};
    const auto take = [&](CURLUPart part, unsigned flags) -> std::optional<std::string> {
        char* value = nullptr;
        if (curl_url_get(handle, part, &value, flags) != CURLUE_OK || value == nullptr) return std::nullopt;
        std::string text(value);
        curl_free(value);
        return text;
    };
    if (!base.empty() && curl_url_set(handle, CURLUPART_URL, base.c_str(), 0) != CURLUE_OK) {
        return fail("the URL is not valid: " + base);
    }
    if (curl_url_set(handle, CURLUPART_URL, reference.c_str(), 0) != CURLUE_OK) {
        return fail("the URL is not valid: " + reference);
    }
    const auto scheme = take(CURLUPART_SCHEME, 0);
    if (!scheme || ToLower(*scheme) != "https") return fail("only https downloads are allowed: " + reference);
    if (take(CURLUPART_USER, 0) || take(CURLUPART_PASSWORD, 0)) return fail("URLs with credentials are not allowed");
    const auto port = take(CURLUPART_PORT, CURLU_DEFAULT_PORT);
    if (!port || *port != "443") return fail("only port 443 is allowed: " + reference);
    const auto host = take(CURLUPART_HOST, 0);
    if (!host || !HostAllowed(*host, allowed)) {
        return fail("host is not allowed: " + (host ? *host : std::string("(none)")));
    }
    const auto full = take(CURLUPART_URL, 0);
    if (!full) return fail("the URL is not valid: " + reference);
    return ParsedUrl{*full, NormalizeHost(*host)};
}

std::string CurlFailure(const std::string& host, CURLcode code, const char* detail, bool stalled) {
    std::string text = host + ": " + (detail != nullptr && *detail != '\0' ? detail : curl_easy_strerror(code));
    const std::string lowered = ToLower(text);
    if (code == CURLE_COULDNT_RESOLVE_HOST || code == CURLE_COULDNT_RESOLVE_PROXY) return text + kDnsHint;
    if (lowered.find("wrong version number") != std::string::npos) return text + kNotHttpsHint;
    switch (code) {
    case CURLE_COULDNT_CONNECT:
    case CURLE_RECV_ERROR:
    case CURLE_GOT_NOTHING:
    case CURLE_SSL_CONNECT_ERROR:
    case CURLE_PEER_FAILED_VERIFICATION:
    case CURLE_SSL_CACERT_BADFILE: return text + kBlockedHint;
    case CURLE_OPERATION_TIMEDOUT: return stalled ? text : text + kBlockedHint;
    default: return text;
    }
}

bool RetryableCurl(CURLcode code) {
    switch (code) {
    case CURLE_COULDNT_CONNECT:
    case CURLE_COULDNT_RESOLVE_HOST:
    case CURLE_COULDNT_RESOLVE_PROXY:
    case CURLE_OPERATION_TIMEDOUT:
    case CURLE_PARTIAL_FILE:
    case CURLE_SEND_ERROR:
    case CURLE_RECV_ERROR:
    case CURLE_GOT_NOTHING:
    case CURLE_SSL_CONNECT_ERROR: return true;
    default: return false;
    }
}

class Fd {
public:
    Fd() = default;
    ~Fd() { Close(); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    void Reset(int fd) {
        Close();
        fd_ = fd;
    }
    int get() const { return fd_; }
    void Close() {
        if (fd_ >= 0) close(fd_);
        fd_ = -1;
    }

private:
    int fd_ = -1;
};

struct Headers {
    long status = 0;
    std::optional<std::string> etag;
    std::optional<std::string> content_range;
    std::optional<std::string> content_encoding;
    std::optional<std::string> location;
    std::optional<std::uint64_t> content_length;
    int retry_after = 0;
};

struct Transfer {
    const DownloadRequest* request = nullptr;
    std::string host;
    bool to_file = false;
    Path part;
    Path sidecar;
    std::string url;
    std::uint64_t resume_offset = 0;
    std::optional<std::string> saved_etag;

    Headers headers;
    bool headers_done = false;
    bool body_wanted = false;
    Outcome early;
    bool early_set = false;
    Fd fd;
    std::string memory;
    std::uint64_t written = 0;
    std::uint64_t total = 0;
    std::string header_line_overflow;
};

std::string Trim(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r' || text.back() == '\n')) {
        text.remove_suffix(1);
    }
    return std::string(text);
}

bool IsStrongEtag(const std::string& etag) { return !etag.empty() && etag.rfind("W/", 0) != 0; }

bool ParseContentRange(const std::string& text, std::uint64_t* start, std::uint64_t* end, std::uint64_t* total) {
    unsigned long long s = 0;
    unsigned long long e = 0;
    unsigned long long t = 0;
    if (std::sscanf(text.c_str(), "bytes %llu-%llu/%llu", &s, &e, &t) != 3) return false;
    *start = s;
    *end = e;
    *total = t;
    return true;
}

void RemovePartFiles(const Path& part, const Path& sidecar) {
    (void)unlink(part.c_str());
    (void)unlink(sidecar.c_str());
}

bool Abort(Transfer& t, Outcome outcome) {
    t.early = std::move(outcome);
    t.early_set = true;
    return false;
}

Outcome RestartOutcome(const std::string& why) {
    Outcome outcome = Failure(why, true);
    outcome.restart = true;
    return outcome;
}

bool OpenPart(Transfer& t, bool append) {
    const int flags = O_WRONLY | O_CREAT | O_CLOEXEC | O_NOFOLLOW | (append ? O_APPEND : O_TRUNC);
    t.fd.Reset(open(t.part.c_str(), flags, 0600));
    if (t.fd.get() < 0) {
        return Abort(t, Failure("cannot open " + t.part.string() + ": " + StrError(errno), false));
    }
    if (append) {
        struct stat info{};
        if (fstat(t.fd.get(), &info) != 0 || static_cast<std::uint64_t>(info.st_size) != t.resume_offset) {
            return Abort(t, RestartOutcome(t.host + ": the partial download changed on disk"));
        }
    }
    return true;
}

bool Decide(Transfer& t) {
    const Headers& h = t.headers;
    const DownloadRequest& r = *t.request;
    if (h.status == 301 || h.status == 302 || h.status == 303 || h.status == 307 || h.status == 308) return true;
    const std::string what = t.to_file ? "download" : "request";
    const bool resuming = t.to_file && t.resume_offset > 0;
    if (resuming && (h.status == 200 || h.status == 416)) {
        return Abort(t, RestartOutcome(t.host + " did not honour the resume request"));
    }
    if (h.status < 200 || h.status > 299) {
        Outcome outcome =
            Failure(t.host + " " + what + " returned status " + std::to_string(h.status), RetryableStatus(h.status));
        outcome.retry_after_seconds = h.retry_after;
        return Abort(t, std::move(outcome));
    }
    if (h.content_encoding && ToLower(*h.content_encoding) != "identity") {
        if (resuming) return Abort(t, RestartOutcome(t.host + " answered with a content encoding"));
        return Abort(t, Failure(t.host + " answered with an unexpected content encoding", false));
    }
    if (resuming) {
        std::uint64_t start = 0;
        std::uint64_t end = 0;
        std::uint64_t total = 0;
        if (h.status != 206 || !h.content_range || !ParseContentRange(*h.content_range, &start, &end, &total) ||
            start != t.resume_offset || total == 0 || end != total - 1 || total > r.max_bytes) {
            return Abort(t, RestartOutcome(t.host + " sent an unusable Content-Range"));
        }
        if (!h.etag || !t.saved_etag || *h.etag != *t.saved_etag) {
            return Abort(t, RestartOutcome(t.host + " changed the file while it was downloading"));
        }
        if (r.expected_size && total != *r.expected_size) {
            return Abort(t, Failure(t.host + " reports a size that differs from the published size", false));
        }
        t.total = total;
        t.body_wanted = true;
        return OpenPart(t, true);
    }
    if (h.status != 200) {
        return Abort(t, Failure(t.host + " " + what + " returned status " + std::to_string(h.status), false));
    }
    if (h.content_length) {
        t.total = *h.content_length;
        if (t.total > r.max_bytes) {
            return Abort(t, Failure(t.host + " " + what + " is larger than the allowed " +
                                        std::to_string(r.max_bytes >> 20) + " MiB",
                                    false));
        }
        if (r.expected_size && t.total != *r.expected_size) {
            return Abort(t, Failure(t.host + " reports a size that differs from the published size", false));
        }
    }
    t.body_wanted = true;
    if (!t.to_file) return true;
    const std::uint64_t needed = (h.content_length ? *h.content_length : kUnknownSizeReserve) + kDiskMargin;
    if (auto space = RequireFreeSpace(t.part.parent_path(), needed); !space) {
        return Abort(t, Failure(space.error().message, false));
    }
    if (!OpenPart(t, false)) return false;
    if (h.etag && IsStrongEtag(*h.etag)) {
        AtomicWriteOptions options;
        options.mode = 0600;
        options.temp_prefix = ".tmp-";
        nlohmann::json side = {{"url", t.url}, {"etag", *h.etag}};
        (void)WriteFileAtomic(t.sidecar, DumpJson(side), options);
    } else {
        (void)unlink(t.sidecar.c_str());
    }
    return true;
}

enum class HeaderKind { kStatus, kEnd, kField };

// One response header line into `h`; a status line starts a new response.
HeaderKind ReadHeader(Headers& h, std::string_view data) {
    const std::string line = Trim(data);
    if (line.rfind("HTTP/", 0) == 0) {
        h = Headers{};
        const std::size_t space = line.find(' ');
        if (space != std::string::npos) h.status = std::strtol(line.c_str() + space + 1, nullptr, 10);
        return HeaderKind::kStatus;
    }
    if (line.empty()) return HeaderKind::kEnd;
    const std::size_t colon = line.find(':');
    if (colon == std::string::npos) return HeaderKind::kField;
    const std::string name = ToLower(Trim(std::string_view(line).substr(0, colon)));
    const std::string value = Trim(std::string_view(line).substr(colon + 1));
    if (name == "etag") {
        h.etag = value;
    } else if (name == "content-range") {
        h.content_range = value;
    } else if (name == "content-encoding") {
        h.content_encoding = value;
    } else if (name == "location") {
        h.location = value;
    } else if (name == "content-length") {
        char* end = nullptr;
        const unsigned long long parsed = std::strtoull(value.c_str(), &end, 10);
        if (end != value.c_str() && *end == '\0') h.content_length = parsed;
    } else if (name == "retry-after") {
        char* end = nullptr;
        const long seconds = std::strtol(value.c_str(), &end, 10);
        if (end != value.c_str() && seconds > 0) h.retry_after = static_cast<int>(std::min<long>(seconds, 60));
    }
    return HeaderKind::kField;
}

bool HeaderLine(Transfer& t, std::string_view data) {
    if (data.size() > kMaximumHeaderBytes) return false;
    switch (ReadHeader(t.headers, data)) {
    case HeaderKind::kStatus: t.headers_done = false; return true;
    case HeaderKind::kEnd:
        if (t.headers.status >= 200 && !t.headers_done) {
            t.headers_done = true;
            return Decide(t);
        }
        return true;
    case HeaderKind::kField: return true;
    }
    return true;
}

bool BodyChunk(Transfer& t, std::string_view data) {
    const std::size_t length = data.size();
    if (!t.body_wanted) return true;
    if (t.resume_offset + t.written + length > t.request->max_bytes) {
        Abort(t, Failure(
                     t.host + " sent more data than the allowed " + std::to_string(t.request->max_bytes >> 20) + " MiB",
                     false));
        return false;
    }
    if (t.to_file) {
        if (!runtime::WriteAll(t.fd.get(), std::string_view(data.data(), length))) {
            Abort(t, Failure("cannot write " + t.part.string() + ": " + StrError(errno), false));
            return false;
        }
    } else {
        t.memory.append(data);
    }
    t.written += length;
    if (t.request->on_progress) t.request->on_progress(t.resume_offset + t.written, t.total);
    return true;
}

network::HttpOptions TransferOptions(const DownloadRequest& request, const Transfer& t) {
    network::HttpOptions options;
    options.user_agent = "Nightcap-updater/1";
    options.connect_timeout = request.connect_timeout;
    options.total_timeout = request.total_timeout;
    options.body_limit = network::kNoHttpBodyLimit;
    options.low_speed_limit = request.stall_bytes_per_second;
    options.low_speed_time = request.stall_time;
    options.decode_content = false;
    options.environment_proxy = true;
    if (!request.ca_bundle.empty()) options.ca_bundle = request.ca_bundle;
    options.headers = {"Accept-Encoding: identity"};
    if (!request.accept.empty()) options.headers.push_back("Accept: " + request.accept);
    if (t.resume_offset > 0) {
        options.headers.push_back("Range: bytes=" + std::to_string(t.resume_offset) + "-");
        options.headers.push_back("If-Range: " + *t.saved_etag);
    }
    return options;
}

Outcome Attempt(const DownloadRequest& request, const Path* destination, std::string* memory_out) {
    Transfer base;
    base.request = &request;
    base.to_file = destination != nullptr;
    base.url = request.url;
    if (base.to_file) {
        base.part = Path(destination->string() + ".part");
        base.sidecar = Path(destination->string() + ".part.json");
        struct stat info{};
        if (lstat(base.part.c_str(), &info) == 0 && S_ISREG(info.st_mode) && info.st_size > 0) {
            auto side = ReadJsonIfExists(base.sidecar, 64 * 1024);
            const bool usable = side && side->has_value() && (**side).value("url", std::string()) == request.url &&
                                (**side).contains("etag") && (**side)["etag"].is_string() &&
                                IsStrongEtag((**side)["etag"].get<std::string>());
            if (usable) {
                base.resume_offset = static_cast<std::uint64_t>(info.st_size);
                base.saved_etag = (**side)["etag"].get<std::string>();
            } else {
                RemovePartFiles(base.part, base.sidecar);
            }
        }
    }

    std::string current = request.url;
    for (int hop = 0; hop <= kMaximumRedirects; ++hop) {
        auto parsed = ParseUrl(std::string(), current, request.allowed_hosts);
        if (!parsed) return Failure(parsed.error().message, false);
        Transfer t;
        t.request = &request;
        t.to_file = base.to_file;
        t.part = base.part;
        t.sidecar = base.sidecar;
        t.url = request.url;
        t.resume_offset = base.resume_offset;
        t.saved_etag = base.saved_etag;
        t.host = parsed->host;

        network::HttpClient client(TransferOptions(request, t));
        network::HttpSink sink;
        sink.on_header = [&t](std::string_view line) { return HeaderLine(t, line); };
        sink.on_body = [&t](std::string_view chunk) { return BodyChunk(t, chunk); };
        const network::HttpResult result = client.Get(parsed->url, sink);
        Outcome outcome;
        if (t.early_set) {
            outcome = t.early;
        } else if (!result && result.error().kind == network::HttpErrorKind::kUnavailable) {
            return Failure("cannot initialise libcurl", false);
        } else if (!result && result.error().kind != network::HttpErrorKind::kStatus) {
            const auto code = static_cast<CURLcode>(result.error().curl_code);
            const std::string& detail = result.error().detail;
            const bool stalled = detail.find("too slow") != std::string::npos;
            outcome = Failure(CurlFailure(t.host, code, detail.c_str(), stalled), RetryableCurl(code));
        } else if (t.headers.status == 301 || t.headers.status == 302 || t.headers.status == 303 ||
                   t.headers.status == 307 || t.headers.status == 308) {
            if (!t.headers.location) return Failure(t.host + " redirected without a location", false);
            auto next = ParseUrl(current, *t.headers.location, request.allowed_hosts);
            if (!next) return Failure(next.error().message, false);
            current = next->url;
            continue;
        } else {
            const std::uint64_t received = t.resume_offset + t.written;
            if (t.total > 0 && received != t.total) {
                outcome = Failure(t.host + ": the download ended early (" + std::to_string(received) + " of " +
                                      std::to_string(t.total) + " bytes)",
                                  true);
            } else if (request.expected_size && received != *request.expected_size) {
                outcome = Failure(t.host + " sent a size that differs from the published size", false);
            } else if (t.to_file) {
                if (fsync(t.fd.get()) != 0) {
                    outcome = Failure("cannot sync " + t.part.string() + ": " + StrError(errno), false);
                } else {
                    t.fd.Close();
                    if (rename(t.part.c_str(), destination->c_str()) != 0) {
                        outcome = Failure("cannot move " + t.part.string() + " into place: " + StrError(errno), false);
                    } else {
                        (void)unlink(t.sidecar.c_str());
                        (void)SyncDirectory(destination->parent_path());
                        outcome.ok = true;
                    }
                }
            } else {
                *memory_out = std::move(t.memory);
                outcome.ok = true;
            }
        }
        outcome.retry_after_seconds = std::max(outcome.retry_after_seconds, t.headers.retry_after);
        if (outcome.restart && base.to_file) RemovePartFiles(base.part, base.sidecar);
        return outcome;
    }
    return Failure(DownloadHost(request.url) + " redirected too many times", false);
}

Result<void> Retry(const DownloadRequest& request, const Path* destination, std::string* memory_out) {
    static std::mt19937 generator{std::random_device{}()};
    const int attempts = std::max(request.attempts, 1);
    std::string last_error;
    for (int attempt = 1; attempt <= attempts; ++attempt) {
        Outcome outcome = Attempt(request, destination, memory_out);
        if (outcome.ok) return {};
        last_error = outcome.error;
        if (!outcome.retryable) {
            if (destination != nullptr) {
                RemovePartFiles(Path(destination->string() + ".part"), Path(destination->string() + ".part.json"));
            }
            return fail(last_error);
        }
        if (attempt == attempts) break;
        if (request.on_retry) request.on_retry();
        if (outcome.restart) continue;
        auto delay = request.backoff_unit * attempt + std::chrono::milliseconds(generator() % 1000);
        if (outcome.retry_after_seconds > 0) {
            delay = std::max<std::chrono::milliseconds>(delay, std::chrono::seconds(outcome.retry_after_seconds));
        }
        std::this_thread::sleep_for(delay);
    }
    return fail(last_error);
}

}  // namespace

bool HostAllowed(std::string_view host, const std::vector<std::string>& allowed) {
    const std::string candidate = NormalizeHost(host);
    if (candidate.empty()) return false;
    for (const std::string& entry : allowed) {
        const std::string name = NormalizeHost(entry);
        if (name.empty()) continue;
        if (candidate == name) return true;
        if (candidate.size() > name.size() &&
            candidate.compare(candidate.size() - name.size(), name.size(), name) == 0 &&
            candidate[candidate.size() - name.size() - 1] == '.') {
            return true;
        }
    }
    return false;
}

Result<void> ValidateDownloadUrl(const std::string& url, const std::vector<std::string>& allowed) {
    NIGHTCAP_TRY(parsed, ParseUrl(std::string(), url, allowed));
    (void)parsed;
    return {};
}

std::string DownloadHost(const std::string& url) {
    const std::size_t scheme = url.find("://");
    const std::size_t start = scheme == std::string::npos ? 0 : scheme + 3;
    const std::size_t end = url.find_first_of("/:?#", start);
    return url.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

Result<std::string> DownloadToMemory(const DownloadRequest& request) {
    NIGHTCAP_TRY_VOID(ValidateDownloadUrl(request.url, request.allowed_hosts));
    std::string body;
    NIGHTCAP_TRY_VOID(Retry(request, nullptr, &body));
    return body;
}

Result<std::uint64_t> DownloadSize(const DownloadRequest& request) {
    NIGHTCAP_TRY(parsed, ParseUrl(std::string(), request.url, request.allowed_hosts));
    Transfer t;
    t.request = &request;
    t.host = parsed.host;
    network::HttpOptions options = TransferOptions(request, t);
    options.headers.push_back("Range: bytes=0-0");
    network::HttpClient client(options);
    Headers headers;
    bool done = false;
    network::HttpSink sink;
    // Not HeaderLine, which acts on the answer as a download.
    sink.on_header = [&](std::string_view data) {
        if (data.size() > kMaximumHeaderBytes) return false;
        const HeaderKind kind = ReadHeader(headers, data);
        if (kind == HeaderKind::kStatus) done = false;
        if (kind == HeaderKind::kEnd) done = headers.status >= 200;
        return true;
    };
    sink.on_body = [](std::string_view) { return false; };
    const network::HttpResult result = client.Get(parsed.url, sink);
    if (!done) {
        if (!result && result.error().kind != network::HttpErrorKind::kStatus) {
            return fail(t.host + " did not answer: " + result.error().message);
        }
        return fail(t.host + " sent no headers");
    }
    std::uint64_t start = 0;
    std::uint64_t end = 0;
    std::uint64_t total = 0;
    if (headers.status == 206 && headers.content_range &&
        ParseContentRange(*headers.content_range, &start, &end, &total)) {
        return total;
    }
    if (headers.status == 200 && headers.content_length) return *headers.content_length;
    return fail(t.host + " returned status " + std::to_string(headers.status) + " without a size");
}

Result<void> DownloadToFile(const DownloadRequest& request, const Path& destination) {
    NIGHTCAP_TRY_VOID(ValidateDownloadUrl(request.url, request.allowed_hosts));
    NIGHTCAP_TRY_VOID(MakeDirectories(destination.parent_path(), 0700));
    NIGHTCAP_TRY(lock, AcquireFileLock(Path(destination.string() + ".lock"), std::chrono::minutes(10)));
    if (!lock) return fail("cannot lock " + destination.string() + ".lock");
    NIGHTCAP_TRY_VOID(Retry(request, &destination, nullptr));
    if (request.expected_sha256) {
        NIGHTCAP_TRY(digest, Sha256File(destination));
        if (digest != *request.expected_sha256) {
            (void)unlink(destination.c_str());
            return fail("downloaded file does not match its published SHA-256");
        }
    }
    return {};
}

}  // namespace nightcap::update
