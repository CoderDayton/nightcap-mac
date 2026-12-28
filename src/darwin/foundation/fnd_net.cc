// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// URL loading: NSURLRequest, NSHTTPURLResponse, NSURLSession and NSURLConnection
// over libcurl, plus NSHTTPCookie, NSHTTPCookieStorage and NSOperationQueue.

#include <atomic>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#ifdef NIGHTCAP_HAVE_CURL
#include <curl/curl.h>
#endif

#include "fnd.h"
#include "fnd_url.h"
#include "nightcap/darwin/dispatch.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libsystem.h"

namespace nightcap::darwin::fnd {
namespace {

Class g_request, g_mutable_request, g_response, g_session, g_task, g_connection, g_cookie, g_cookie_storage, g_queue;

std::string lower(std::string text) {
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

using Headers = std::vector<std::pair<std::string, std::string>>;

void set_header(Headers& headers, const std::string& name, const std::string& value, bool append) {
    for (auto& [key, existing] : headers) {
        if (lower(key) == lower(name)) {
            // Set-Cookie values hold commas in their dates, so repeats are kept one a line.
            existing = append ? existing + (lower(name) == "set-cookie" ? "\n" : ",") + value : value;
            return;
        }
    }
    headers.emplace_back(name, value);
}

Id headers_dictionary(const Headers& headers) {
    std::vector<std::pair<Id, Id>> entries;
    for (const auto& [key, value] : headers) entries.emplace_back(string_utf8(key), string_utf8(value));
    return dictionary_from(entries);
}

struct RequestState {
    Id url = nullptr;
    std::string method = "GET";
    Headers headers;
    Id body = nullptr;
    // Mutually exclusive with `body`, as on macOS: setting one clears the other.
    Id body_stream = nullptr;
    double timeout = 60;
    std::uint64_t policy = 0;
};

RequestState& req(Id self) { return *state<RequestState>(self); }

Id request_new(Class cls, Id url, double timeout = 60, std::uint64_t policy = 0) {
    Id self = make_instance(cls);
    auto* s = new RequestState;
    s->url = url != nullptr ? objc::retain(url) : nullptr;
    s->timeout = timeout;
    s->policy = policy;
    state_slot(self) = s;
    return self;
}

Id request_with_url(Class cls, Sel, Id url) { return keep(request_new(cls, url)); }
Id request_with_url_policy(Class cls, Sel, Id url, std::uint64_t policy, double timeout) {
    return keep(request_new(cls, url, timeout, policy));
}
Id request_init_url(Id self, Sel, Id url) {
    auto* s = new RequestState;
    s->url = url != nullptr ? objc::retain(url) : nullptr;
    state_slot(self) = s;
    return self;
}
// [[NSMutableURLRequest alloc] init] then setURL: is how the client builds a join request.
Id request_init(Id self, Sel) { return request_init_url(self, nullptr, nullptr); }
Id request_init_url_policy(Id self, Sel, Id url, std::uint64_t policy, double timeout) {
    request_init_url(self, nullptr, url);
    req(self).policy = policy;
    req(self).timeout = timeout;
    return self;
}
Id request_url(Id self, Sel) { return req(self).url; }
void request_set_url(Id self, Sel, Id url) {
    RequestState& s = req(self);
    if (url != nullptr) objc::retain(url);
    if (s.url != nullptr) objc::release(s.url);
    s.url = url;
}
Id request_method(Id self, Sel) { return string_utf8(req(self).method); }
void request_set_method(Id self, Sel, Id method) { req(self).method = method != nullptr ? utf8_of(method) : "GET"; }
Id request_headers(Id self, Sel) { return headers_dictionary(req(self).headers); }
void request_set_headers(Id self, Sel, Id dictionary) {
    RequestState& s = req(self);
    s.headers.clear();
    Id keys = dictionary != nullptr ? msg(dictionary, "allKeys") : nullptr;
    if (const auto* list = array_items(keys)) {
        for (Id key : *list) s.headers.emplace_back(utf8_of(key), utf8_of(msg(dictionary, "objectForKey:", key)));
    }
}
void request_set_value(Id self, Sel, Id value, Id field) {
    if (field == nullptr) return;
    Headers& h = req(self).headers;
    if (value == nullptr) {
        std::erase_if(h, [&](const auto& e) { return lower(e.first) == lower(utf8_of(field)); });
        return;
    }
    set_header(h, utf8_of(field), utf8_of(value), false);
}
void request_add_value(Id self, Sel, Id value, Id field) {
    if (field != nullptr && value != nullptr) set_header(req(self).headers, utf8_of(field), utf8_of(value), true);
}
Id request_value(Id self, Sel, Id field) {
    const std::string name = lower(utf8_of(field));
    for (const auto& [key, value] : req(self).headers) {
        if (lower(key) == name) return string_utf8(value);
    }
    return nullptr;
}
Id request_body(Id self, Sel) { return req(self).body; }
void replace(Id& slot, Id value) {
    if (value != nullptr) objc::retain(value);
    if (slot != nullptr) objc::release(slot);
    slot = value;
}
void request_set_body(Id self, Sel, Id data) {
    RequestState& s = req(self);
    replace(s.body, data);
    replace(s.body_stream, nullptr);
}
Id request_body_stream(Id self, Sel) { return req(self).body_stream; }
void request_set_body_stream(Id self, Sel, Id stream) {
    RequestState& s = req(self);
    replace(s.body_stream, stream);
    replace(s.body, nullptr);
}
// Reads a body stream through its own read:maxLength:, so guest subclasses work. Nothing on a read
// error or past 64 MiB, so a cut-short body is never sent.
std::optional<std::string> drain_stream(Id stream) {
    constexpr std::size_t kLimit = 64u << 20;
    std::string bytes;
    msg<void>(stream, "open");
    char chunk[16384];
    bool ok = true;
    for (;;) {
        const auto got = msg<std::int64_t>(stream, "read:maxLength:", static_cast<void*>(chunk),
                                           static_cast<std::uint64_t>(sizeof chunk));
        if (got == 0) break;
        if (got < 0 || bytes.size() + static_cast<std::size_t>(got) > kLimit) {
            ok = false;
            break;
        }
        bytes.append(chunk, static_cast<std::size_t>(got));
    }
    msg<void>(stream, "close");
    if (!ok) return std::nullopt;
    return bytes;
}
double request_timeout(Id self, Sel) { return req(self).timeout; }
void request_set_timeout(Id self, Sel, double seconds) { req(self).timeout = seconds; }
std::uint64_t request_policy(Id self, Sel) { return req(self).policy; }
void request_set_policy(Id self, Sel, std::uint64_t policy) { req(self).policy = policy; }
Id request_copy_as(Id self, Class cls) {
    Id copy = request_new(cls, req(self).url, req(self).timeout, req(self).policy);
    req(copy).method = req(self).method;
    req(copy).headers = req(self).headers;
    request_set_body(copy, nullptr, req(self).body);
    if (req(self).body_stream != nullptr) request_set_body_stream(copy, nullptr, req(self).body_stream);
    return copy;
}
Id request_copy(Id self, Sel, void*) { return request_copy_as(self, g_request); }
Id request_mutable_copy(Id self, Sel, void*) { return request_copy_as(self, g_mutable_request); }
void request_dealloc(Id self, Sel) {
    if (auto* s = state<RequestState>(self)) {
        if (s->url != nullptr) objc::release(s->url);
        if (s->body != nullptr) objc::release(s->body);
        if (s->body_stream != nullptr) objc::release(s->body_stream);
        delete s;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

struct ResponseState {
    Id url = nullptr;
    std::int64_t status = 0;
    Headers headers;
    std::int64_t length = -1;
};

ResponseState& res(Id self) { return *state<ResponseState>(self); }

Id response_make(Id url, std::int64_t status, Headers headers, std::int64_t length) {
    Id self = make_instance(g_response);
    state_slot(self) =
        new ResponseState{url != nullptr ? objc::retain(url) : nullptr, status, std::move(headers), length};
    return self;
}
Id response_init(Id self, Sel, Id url, std::int64_t status, Id, Id fields) {
    auto* s = new ResponseState;
    s->url = url != nullptr ? objc::retain(url) : nullptr;
    s->status = status;
    state_slot(self) = s;
    Id keys = fields != nullptr ? msg(fields, "allKeys") : nullptr;
    if (const auto* list = array_items(keys)) {
        for (Id key : *list) s->headers.emplace_back(utf8_of(key), utf8_of(msg(fields, "objectForKey:", key)));
    }
    return self;
}
std::int64_t response_status(Id self, Sel) { return res(self).status; }
Id response_fields(Id self, Sel) { return headers_dictionary(res(self).headers); }
Id response_url(Id self, Sel) { return res(self).url; }
std::int64_t response_length(Id self, Sel) { return res(self).length; }
Id response_mime(Id self, Sel) {
    for (const auto& [key, value] : res(self).headers) {
        if (lower(key) == "content-type") return string_utf8(value.substr(0, value.find(';')));
    }
    return nullptr;
}
Id response_text_encoding(Id, Sel) { return nullptr; }
Id response_localized(Class, Sel, std::int64_t status) {
    switch (status) {
    case 200: return string_utf8("no error");
    case 204: return string_utf8("no content");
    case 301: return string_utf8("moved permanently");
    case 302: return string_utf8("found");
    case 304: return string_utf8("not modified");
    case 400: return string_utf8("bad request");
    case 401: return string_utf8("unauthorized");
    case 403: return string_utf8("forbidden");
    case 404: return string_utf8("not found");
    case 429: return string_utf8("too many requests");
    case 500: return string_utf8("internal server error");
    case 503: return string_utf8("service unavailable");
    default: return string_utf8("server error");
    }
}
void response_dealloc(Id self, Sel) {
    if (auto* s = state<ResponseState>(self)) {
        if (s->url != nullptr) objc::release(s->url);
        delete s;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

struct CookieState {
    std::string name, value, domain, path = "/";
    bool secure = false;
    double expires = 0;  // unix seconds, 0 for a session cookie
};

CookieState& cookie_of(Id self) { return *state<CookieState>(self); }

double parse_http_date(const std::string& text);

Id cookie_with_properties(Class cls, Sel, Id properties) {
    if (properties == nullptr) return nullptr;
    auto text = [&](const char* key) {
        Id v = msg(properties, "objectForKey:", constant_string(key));
        // Numbers are accepted too (Version, Max-Age, Secure), by their string form.
        if (v != nullptr && is_kind(v, g_classes.number)) v = msg(v, "stringValue");
        return v != nullptr && is_kind(v, g_classes.string) ? utf8_of(v) : std::string();
    };
    auto* s = new CookieState;
    s->name = text("Name");
    s->value = text("Value");
    s->domain = text("Domain");
    // Without a Domain, the OriginURL's host is the domain (Studio's saved sign-in gives only that).
    if (Id origin = msg(properties, "objectForKey:", constant_string("OriginURL")); s->domain.empty() && origin) {
        if (is_kind(origin, g_classes.string)) origin = cmsg(g_classes.url, "URLWithString:", origin);
        if (Id host = origin != nullptr ? msg(origin, "host") : nullptr) s->domain = utf8_of(host);
    }
    if (const std::string path = text("Path"); !path.empty()) s->path = path;
    s->secure = !text("Secure").empty() && text("Secure") != "FALSE" && text("Secure") != "0";
    if (Id expires = msg(properties, "objectForKey:", constant_string("Expires"))) {
        s->expires = is_kind(expires, g_classes.date) ? msg<double>(expires, "timeIntervalSince1970")
                                                      : parse_http_date(utf8_of(expires));
    }
    if (const std::string age = text("Max-Age"); !age.empty()) {
        s->expires = static_cast<double>(std::time(nullptr)) + std::atof(age.c_str());
    }
    if (text("Discard") == "TRUE") s->expires = 0;
    if (s->name.empty() || s->domain.empty()) {
        delete s;
        return nullptr;
    }
    Id self = make_instance(cls);
    state_slot(self) = s;
    return keep(self);
}

std::vector<std::string> split(const std::string& text, char sep) {
    std::vector<std::string> out;
    std::size_t begin = 0;
    while (begin <= text.size()) {
        std::size_t end = text.find(sep, begin);
        if (end == std::string::npos) end = text.size();
        out.push_back(text.substr(begin, end - begin));
        begin = end + 1;
    }
    return out;
}

std::string trim(std::string text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.erase(0, 1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.pop_back();
    return text;
}

double parse_http_date(const std::string& text) {
    struct tm tm{};
    if (strptime(text.c_str(), "%a, %d %b %Y %H:%M:%S", &tm) == nullptr &&
        strptime(text.c_str(), "%a, %d-%b-%Y %H:%M:%S", &tm) == nullptr) {
        return 0;
    }
    return static_cast<double>(timegm(&tm));
}

Id cookie_from_set_cookie(const std::string& header, const UrlParts& origin) {
    const auto parts = split(header, ';');
    const auto eq = parts[0].find('=');
    if (eq == std::string::npos) return nullptr;
    auto* s = new CookieState;
    s->name = trim(parts[0].substr(0, eq));
    s->value = trim(parts[0].substr(eq + 1));
    s->domain = origin.host;
    const auto slash = origin.path.rfind('/');
    s->path = slash == std::string::npos || slash == 0 ? "/" : origin.path.substr(0, slash);
    for (std::size_t i = 1; i < parts.size(); ++i) {
        const std::string attr = trim(parts[i]);
        const auto e = attr.find('=');
        const std::string key = lower(attr.substr(0, e));
        const std::string val = e == std::string::npos ? "" : trim(attr.substr(e + 1));
        if (key == "domain")
            s->domain = val;
        else if (key == "path" && !val.empty())
            s->path = val;
        else if (key == "secure")
            s->secure = true;
        else if (key == "max-age")
            s->expires = static_cast<double>(std::time(nullptr)) + std::atof(val.c_str());
        else if (key == "expires" && s->expires == 0)
            s->expires = parse_http_date(val);
    }
    if (s->name.empty()) {
        delete s;
        return nullptr;
    }
    Id self = make_instance(g_cookie);
    state_slot(self) = s;
    return self;
}

Id cookies_with_fields(Class, Sel, Id fields, Id url) {
    std::vector<Id> out;
    Id keys = fields != nullptr ? msg(fields, "allKeys") : nullptr;
    const UrlParts origin = url != nullptr ? url_parts(url) : UrlParts{};
    if (const auto* list = array_items(keys)) {
        for (Id key : *list) {
            if (lower(utf8_of(key)) != "set-cookie") continue;
            for (const std::string& line : split(utf8_of(msg(fields, "objectForKey:", key)), '\n')) {
                if (Id cookie = cookie_from_set_cookie(line, origin)) out.push_back(cookie);
            }
        }
    }
    return array_from(out);
}

Id cookie_request_headers(Class, Sel, Id cookies) {
    std::string header;
    if (const auto* list = array_items(cookies)) {
        for (Id c : *list) header += (header.empty() ? "" : "; ") + cookie_of(c).name + "=" + cookie_of(c).value;
    }
    if (header.empty()) return dictionary_from({});
    return dictionary_from({{string_utf8("Cookie"), string_utf8(header)}});
}

Id cookie_name(Id self, Sel) { return string_utf8(cookie_of(self).name); }
Id cookie_value(Id self, Sel) { return string_utf8(cookie_of(self).value); }
Id cookie_domain(Id self, Sel) { return string_utf8(cookie_of(self).domain); }
Id cookie_path(Id self, Sel) { return string_utf8(cookie_of(self).path); }
bool cookie_secure(Id self, Sel) { return cookie_of(self).secure; }
bool cookie_session_only(Id self, Sel) { return cookie_of(self).expires == 0; }
Id cookie_expires(Id self, Sel) {
    const double e = cookie_of(self).expires;
    return e == 0 ? nullptr : cmsg(g_classes.date, "dateWithTimeIntervalSince1970:", e);
}
void cookie_dealloc(Id self, Sel) {
    delete state<CookieState>(self);
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

bool domain_matches(const std::string& cookie_domain_text, const std::string& host) {
    std::string domain = lower(cookie_domain_text);
    const std::string h = lower(host);
    if (!domain.empty() && domain[0] == '.') domain.erase(0, 1);
    return h == domain || (h.size() > domain.size() && h.ends_with("." + domain));
}

// roblox.com and .roblox.com name one cookie, as domain_matches already treats them.
bool same_cookie(const CookieState& a, const CookieState& b) {
    std::string_view da = a.domain, db = b.domain;
    if (da.starts_with('.')) da.remove_prefix(1);
    if (db.starts_with('.')) db.remove_prefix(1);
    return a.name == b.name && a.path == b.path && lower(std::string(da)) == lower(std::string(db));
}

struct Jar {
    std::mutex mutex;
    std::vector<Id> cookies;
    CookieStore store;
    bool restored = false;
    std::vector<HttpCookie> saved;
};
Jar& jar() {
    static Jar instance;
    return instance;
}

void restore_cookies(Jar& j) {
    if (j.restored || j.store.load == nullptr) return;
    j.restored = true;
    const double now = static_cast<double>(std::time(nullptr));
    for (HttpCookie& stored : j.store.load()) {
        if (stored.expires <= now || stored.name.empty()) continue;
        Id cookie = make_instance(g_cookie);
        state_slot(cookie) =
            new CookieState{stored.name, stored.value, stored.domain, stored.path, stored.secure, stored.expires};
        // Older builds saved both spellings of one cookie; the later one is newer. `saved` keeps the file as read,
        // so the next save writes it merged.
        const auto copy =
            std::ranges::find_if(j.cookies, [&](Id e) { return same_cookie(cookie_of(e), cookie_of(cookie)); });
        if (copy != j.cookies.end()) {
            objc::release(*copy);
            *copy = cookie;
        } else {
            j.cookies.push_back(cookie);
        }
        j.saved.push_back(std::move(stored));
    }
}

std::optional<std::vector<HttpCookie>> persistent_change(Jar& j) {
    if (j.store.save == nullptr) return std::nullopt;
    const double now = static_cast<double>(std::time(nullptr));
    std::vector<HttpCookie> persistent;
    for (Id c : j.cookies) {
        const CookieState& s = cookie_of(c);
        if (s.expires > now) persistent.push_back({s.name, s.value, s.domain, s.path, s.secure, s.expires});
    }
    if (persistent == j.saved) return std::nullopt;
    j.saved = persistent;
    return persistent;
}

void save_cookies(CookieStore::Save save, const std::optional<std::vector<HttpCookie>>& cookies) {
    if (save != nullptr && cookies.has_value()) save(*cookies);
}

void jar_set(Id cookie) {
    Jar& j = jar();
    std::optional<std::vector<HttpCookie>> changed;
    CookieStore::Save save = nullptr;
    {
        std::lock_guard lock(j.mutex);
        restore_cookies(j);
        const CookieState& c = cookie_of(cookie);
        bool replaced = false;
        for (Id& existing : j.cookies) {
            if (same_cookie(cookie_of(existing), c)) {
                objc::release(existing);
                existing = objc::retain(cookie);
                replaced = true;
                break;
            }
        }
        if (!replaced) j.cookies.push_back(objc::retain(cookie));
        changed = persistent_change(j);
        save = j.store.save;
    }
    save_cookies(save, changed);
}

std::vector<Id> jar_matching(const UrlParts& url) {
    Jar& j = jar();
    std::lock_guard lock(j.mutex);
    restore_cookies(j);
    const double now = static_cast<double>(std::time(nullptr));
    std::erase_if(j.cookies, [&](Id c) {
        if (cookie_of(c).expires != 0 && cookie_of(c).expires < now) {
            objc::release(c);
            return true;
        }
        return false;
    });
    std::vector<Id> out;
    const std::string path = percent_decode(url.path.empty() ? "/" : url.path);
    for (Id c : j.cookies) {
        const CookieState& s = cookie_of(c);
        if (s.secure && url.scheme != "https") continue;
        if (domain_matches(s.domain, url.host) && path.starts_with(s.path)) out.push_back(c);
    }
    return out;
}

Id storage_shared(Class cls, Sel) {
    static Id instance = nullptr;
    if (instance == nullptr) instance = make_instance(cls);
    return instance;
}
// Apple's NSHTTPCookieAcceptPolicy values; the default, 0, accepts every cookie.
constexpr std::uint64_t kAcceptNever = 1, kAcceptMainDocumentDomain = 2;
std::atomic<std::uint64_t> g_accept_policy{0};

std::uint64_t storage_policy(Id, Sel) { return g_accept_policy.load(std::memory_order_relaxed); }
void storage_set_policy(Id, Sel, std::uint64_t policy) { g_accept_policy.store(policy, std::memory_order_relaxed); }
void storage_set(Id, Sel, Id cookie) {
    if (cookie != nullptr && g_accept_policy.load(std::memory_order_relaxed) != kAcceptNever) jar_set(cookie);
}
void storage_set_for_url(Id, Sel, Id cookies, Id url, Id main_document) {
    const std::uint64_t policy = g_accept_policy.load(std::memory_order_relaxed);
    if (policy == kAcceptNever) return;
    const UrlParts origin = url != nullptr ? url_parts(url) : UrlParts{};
    const std::string main_host =
        policy == kAcceptMainDocumentDomain && main_document != nullptr ? url_parts(main_document).host : "";
    if (const auto* list = array_items(cookies)) {
        for (Id c : *list) {
            const std::string& domain = cookie_of(c).domain;
            if (!origin.host.empty() && !domain_matches(domain, origin.host)) continue;
            if (!main_host.empty() && !domain_matches(domain, main_host)) continue;
            jar_set(c);
        }
    }
}
Id storage_for_url(Id, Sel, Id url) { return url == nullptr ? nullptr : array_from(jar_matching(url_parts(url))); }
Id storage_all(Id, Sel) {
    Jar& j = jar();
    std::lock_guard lock(j.mutex);
    restore_cookies(j);
    return array_from(j.cookies);
}
void storage_delete(Id, Sel, Id cookie) {
    if (cookie == nullptr) return;
    Jar& j = jar();
    std::optional<std::vector<HttpCookie>> changed;
    CookieStore::Save save = nullptr;
    {
        std::lock_guard lock(j.mutex);
        restore_cookies(j);
        const CookieState& c = cookie_of(cookie);
        std::erase_if(j.cookies, [&](Id e) {
            if (same_cookie(cookie_of(e), c)) {
                objc::release(e);
                return true;
            }
            return false;
        });
        changed = persistent_change(j);
        save = j.store.save;
    }
    save_cookies(save, changed);
}

struct Outcome {
    bool ok = false;
    std::int64_t error_code = 0;
    std::string error_text;
    std::int64_t status = 0;
    Headers headers;
    std::string body;
    std::string final_url;
};

struct Job {
    std::string url, method;
    Headers headers;
    std::string body;
    bool has_body = false;
    double timeout = 60;
    std::string cookie;
};

#ifdef NIGHTCAP_HAVE_CURL
std::size_t on_body(char* data, std::size_t size, std::size_t count, void* user) {
    static_cast<std::string*>(user)->append(data, size * count);
    return size * count;
}
std::size_t on_header(char* data, std::size_t size, std::size_t count, void* user) {
    auto* out = static_cast<Outcome*>(user);
    const std::string line(data, size * count);
    if (line.starts_with("HTTP/")) {
        out->headers.clear();
        out->status = std::atoi(line.c_str() + line.find(' ') + 1);
    } else if (const auto colon = line.find(':'); colon != std::string::npos) {
        set_header(out->headers, trim(line.substr(0, colon)), trim(line.substr(colon + 1)), true);
    }
    return size * count;
}

std::int64_t url_error_code(CURLcode code) {
    switch (code) {
    case CURLE_UNSUPPORTED_PROTOCOL: return -1002;
    case CURLE_URL_MALFORMAT: return -1000;
    case CURLE_COULDNT_RESOLVE_HOST: return -1003;
    case CURLE_COULDNT_CONNECT: return -1004;
    case CURLE_OPERATION_TIMEDOUT: return -1001;
    case CURLE_SSL_CONNECT_ERROR:
    case CURLE_PEER_FAILED_VERIFICATION: return -1200;
    case CURLE_TOO_MANY_REDIRECTS: return -1007;
    case CURLE_ABORTED_BY_CALLBACK: return -999;
    case CURLE_RECV_ERROR:
    case CURLE_SEND_ERROR: return -1005;
    default: return -1009;
    }
}
#endif

Outcome perform(const Job& job, std::atomic<bool>* cancelled = nullptr) {
    Outcome out;
    if (network_denied()) {
        out.error_code = -1009;
        out.error_text = "this program has no network";
        return out;
    }
#ifdef NIGHTCAP_HAVE_CURL
    static std::once_flag once;
    std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
    CURL* curl = curl_easy_init();
    if (curl == nullptr) {
        out.error_code = -1;
        out.error_text = "could not start the transfer";
        return out;
    }
    curl_slist* list = nullptr;
    for (const auto& [key, value] : job.headers) list = curl_slist_append(list, (key + ": " + value).c_str());
    curl_easy_setopt(curl, CURLOPT_URL, job.url.c_str());
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, job.method.c_str());
    if (job.method == "HEAD") curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
    if (job.has_body) {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, job.body.data());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(job.body.size()));
    }
    if (!job.cookie.empty()) curl_easy_setopt(curl, CURLOPT_COOKIE, job.cookie.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, list);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 20L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(job.timeout * 1000));
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_body);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &out.body);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, on_header);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &out);
    curl_easy_setopt(
        curl, CURLOPT_XFERINFOFUNCTION, +[](void* flag, curl_off_t, curl_off_t, curl_off_t, curl_off_t) -> int {
            return flag != nullptr && static_cast<std::atomic<bool>*>(flag)->load() ? 1 : 0;
        });
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, cancelled);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    char error[CURL_ERROR_SIZE] = {};
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, error);
    const CURLcode code = curl_easy_perform(curl);
    if (code == CURLE_OK) {
        out.ok = true;
        char* effective = nullptr;
        curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &effective);
        if (effective != nullptr) out.final_url = effective;
    } else {
        out.error_code = url_error_code(code);
        out.error_text = error[0] != 0 ? error : curl_easy_strerror(code);
    }
    curl_slist_free_all(list);
    curl_easy_cleanup(curl);
#else
    (void)job;
    (void)cancelled;
    out.error_code = -1009;
    out.error_text = "URL loading needs a build with libcurl";
#endif
    return out;
}

bool job_from_request(Id request, Job& job, std::string& problem) {
    if (request == nullptr || !is_kind(request, g_request)) {
        problem = "bad request";
        return false;
    }
    const RequestState& r = req(request);
    if (r.url == nullptr) {
        problem = "unsupported URL";
        return false;
    }
    const UrlParts parts = url_parts(r.url);
    if (parts.scheme != "http" && parts.scheme != "https") {
        problem = "unsupported URL";
        return false;
    }
    UrlParts bare = parts;
    bare.has_fragment = false;
    job.url = bare.string();
    job.method = r.method;
    job.headers = r.headers;
    job.timeout = r.timeout;
    if (r.body != nullptr) {
        job.body = std::string(data_view(r.body));
        job.has_body = true;
    } else if (r.body_stream != nullptr) {
        std::optional<std::string> body = drain_stream(r.body_stream);
        if (!body) {
            problem = "the request body stream could not be read";
            return false;
        }
        job.body = std::move(*body);
        job.has_body = true;
    }
    bool has_cookie = false;
    for (const auto& h : job.headers) has_cookie = has_cookie || lower(h.first) == "cookie";
    if (!has_cookie) {
        std::string header;
        for (Id c : jar_matching(parts))
            header += (header.empty() ? "" : "; ") + cookie_of(c).name + "=" + cookie_of(c).value;
        job.cookie = header;
    }
    return true;
}

[[gnu::always_inline]] inline Id outcome_response(const Outcome& out, Id fallback_url) {
    Id url = fallback_url;
    if (!out.final_url.empty()) {
        Id parsed = cmsg(g_classes.url, "URLWithString:", string_utf8(out.final_url));
        if (parsed != nullptr) url = parsed;
    }
    return keep(response_make(url, out.status, out.headers, static_cast<std::int64_t>(out.body.size())));
}

void absorb_cookies(const Outcome& out, Id url) {
    if (g_accept_policy.load(std::memory_order_relaxed) == kAcceptNever) return;
    const UrlParts origin = url_parts(url);
    for (const auto& [key, value] : out.headers) {
        if (lower(key) != "set-cookie") continue;
        for (const std::string& line : split(value, '\n')) {
            if (Id cookie = cookie_from_set_cookie(line, origin)) {
                jar_set(cookie);
                objc::release(cookie);
            }
        }
    }
}

Id connection_send_sync(Class, Sel, Id request, Id* response, Id* error) {
    if (response != nullptr) *response = nullptr;
    if (error != nullptr) *error = nullptr;
    Job job;
    std::string problem;
    if (!job_from_request(request, job, problem)) {
        if (error != nullptr) *error = make_nserror("NSURLErrorDomain", -1002, problem);
        return nullptr;
    }
    const Outcome out = perform(job);
    if (!out.ok) {
        if (error != nullptr) *error = make_nserror("NSURLErrorDomain", out.error_code, out.error_text);
        return nullptr;
    }
    absorb_cookies(out, req(request).url);
    if (response != nullptr) *response = outcome_response(out, req(request).url);
    return data_from(out.body.data(), out.body.size());
}

struct TaskState {
    Id request = nullptr;
    void* handler = nullptr;
    std::atomic<bool> cancelled{false};
    std::atomic<int> state{1};  // 0 running, 1 suspended, 2 canceling, 3 completed
    std::thread worker;
};

TaskState& task_of(Id self) { return *state<TaskState>(self); }
void task_complete(Id self);

Id task_make(Id request, const void* handler) {
    Id self = make_instance(g_task);
    auto* t = new TaskState;
    t->request = objc::retain(request);
    t->handler = handler != nullptr ? block_copy(handler) : nullptr;
    state_slot(self) = t;
    return self;
}

void task_run(Id self) {
    attach_thread();
    void* pool = objc::pool_push();
    task_complete(self);
    objc::pool_pop(pool);
    objc::release(self);
}

void task_complete(Id self) {
    TaskState& t = task_of(self);
    Job job;
    std::string problem;
    Id response = nullptr;
    Id data = nullptr;
    Id error = nullptr;
    if (!job_from_request(t.request, job, problem)) {
        error = make_nserror("NSURLErrorDomain", -1002, problem);
    } else {
        const Outcome out = perform(job, &t.cancelled);
        if (out.ok) {
            absorb_cookies(out, req(t.request).url);
            response = outcome_response(out, req(t.request).url);
            data = data_from(out.body.data(), out.body.size());
        } else {
            error = make_nserror("NSURLErrorDomain", t.cancelled ? -999 : out.error_code,
                                 t.cancelled ? "cancelled" : out.error_text);
        }
    }
    t.state = 3;
    if (t.handler != nullptr) call_block<void, Id, Id, Id>(t.handler, data, response, error);
}

Id session_shared(Class cls, Sel) {
    static Id instance = nullptr;
    if (instance == nullptr) instance = make_instance(cls);
    return instance;
}
Id session_with_config(Class cls, Sel, Id, Id, Id) { return session_shared(cls, nullptr); }
Id session_data_task(Id, Sel, Id request, const void* handler) { return keep(task_make(request, handler)); }
Id session_data_task_url(Id, Sel, Id url, const void* handler) {
    Id request = request_new(g_mutable_request, url);
    Id task = task_make(request, handler);
    objc::release(request);
    return keep(task);
}
void session_finish(Id, Sel) {}
void task_resume(Id self, Sel) {
    TaskState& t = task_of(self);
    int expected = 1;
    if (!t.state.compare_exchange_strong(expected, 0)) return;
    objc::retain(self);
    t.worker = std::thread([self] { task_run(self); });
    t.worker.detach();
}
void task_suspend(Id, Sel) {}
void task_cancel(Id self, Sel) { task_of(self).cancelled = true; }
std::int64_t task_state(Id self, Sel) { return task_of(self).state.load(); }
Id task_request(Id self, Sel) { return task_of(self).request; }
void task_dealloc(Id self, Sel) {
    if (auto* t = state<TaskState>(self)) {
        if (t->request != nullptr) objc::release(t->request);
        if (t->handler != nullptr) block_release(t->handler);
        delete t;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

struct QueueState {
    std::string name;
};

Id queue_main(Class cls, Sel) {
    static Id instance = nullptr;
    if (instance == nullptr) {
        instance = make_instance(cls);
        state_slot(instance) = new QueueState{"NSOperationQueue Main Queue"};
    }
    return instance;
}
Id queue_init(Id self, Sel) {
    state_slot(self) = new QueueState;
    return self;
}
void queue_add_block(Id, Sel, const void* block) {
    void* copy = block_copy(block);
    queue_async_f(main_queue_object(), copy, [](void* raw) {
        call_block<void>(raw);
        block_release(raw);
    });
}
Id queue_name(Id self, Sel) { return string_utf8(state<QueueState>(self)->name); }
void queue_set_name(Id self, Sel, Id name) { state<QueueState>(self)->name = utf8_of(name); }
void queue_noop(Id, Sel) {}
void queue_set_int(Id, Sel, std::int64_t) {}
std::int64_t queue_max(Id, Sel) { return 1; }

}  // namespace

void define_net() {
    Class root = &objc::g_nsobject_class;
    g_request = Builder("NSURLRequest", root)
                    .ivar("_impl")
                    .cmethod("requestWithURL:", request_with_url)
                    .cmethod("requestWithURL:cachePolicy:timeoutInterval:", request_with_url_policy)
                    .method("init", request_init)
                    .method("initWithURL:", request_init_url)
                    .method("initWithURL:cachePolicy:timeoutInterval:", request_init_url_policy)
                    .method("URL", request_url)
                    .method("HTTPMethod", request_method)
                    .method("allHTTPHeaderFields", request_headers)
                    .method("valueForHTTPHeaderField:", request_value)
                    .method("HTTPBody", request_body)
                    .method("HTTPBodyStream", request_body_stream)
                    .method("timeoutInterval", request_timeout)
                    .method("cachePolicy", request_policy)
                    .method("copyWithZone:", request_copy)
                    .method("mutableCopyWithZone:", request_mutable_copy)
                    .method("dealloc", request_dealloc)
                    .finish();
    g_mutable_request = Builder("NSMutableURLRequest", g_request)
                            .method("setURL:", request_set_url)
                            .method("setHTTPMethod:", request_set_method)
                            .method("setAllHTTPHeaderFields:", request_set_headers)
                            .method("setValue:forHTTPHeaderField:", request_set_value)
                            .method("addValue:forHTTPHeaderField:", request_add_value)
                            .method("setHTTPBody:", request_set_body)
                            .method("setHTTPBodyStream:", request_set_body_stream)
                            .method("setTimeoutInterval:", request_set_timeout)
                            .method("setCachePolicy:", request_set_policy)
                            .finish();
    g_response = Builder("NSHTTPURLResponse", root)
                     .ivar("_impl")
                     .cmethod("localizedStringForStatusCode:", response_localized)
                     .method("initWithURL:statusCode:HTTPVersion:headerFields:", response_init)
                     .method("statusCode", response_status)
                     .method("allHeaderFields", response_fields)
                     .method("URL", response_url)
                     .method("MIMEType", response_mime)
                     .method("textEncodingName", response_text_encoding)
                     .method("expectedContentLength", response_length)
                     .method("dealloc", response_dealloc)
                     .finish();
    g_cookie = Builder("NSHTTPCookie", root)
                   .ivar("_impl")
                   .cmethod("cookieWithProperties:", cookie_with_properties)
                   .cmethod("cookiesWithResponseHeaderFields:forURL:", cookies_with_fields)
                   .cmethod("requestHeaderFieldsWithCookies:", cookie_request_headers)
                   .method("name", cookie_name)
                   .method("value", cookie_value)
                   .method("domain", cookie_domain)
                   .method("path", cookie_path)
                   .method("isSecure", cookie_secure)
                   .method("isSessionOnly", cookie_session_only)
                   .method("expiresDate", cookie_expires)
                   .method("dealloc", cookie_dealloc)
                   .finish();
    g_cookie_storage = Builder("NSHTTPCookieStorage", root)
                           .cmethod("sharedHTTPCookieStorage", storage_shared)
                           .method("setCookie:", storage_set)
                           .method("setCookies:forURL:mainDocumentURL:", storage_set_for_url)
                           .method("cookiesForURL:", storage_for_url)
                           .method("cookies", storage_all)
                           .method("deleteCookie:", storage_delete)
                           .method("cookieAcceptPolicy", storage_policy)
                           .method("setCookieAcceptPolicy:", storage_set_policy)
                           .finish();
    g_task = Builder("NSURLSessionDataTask", root)
                 .ivar("_impl")
                 .method("resume", task_resume)
                 .method("suspend", task_suspend)
                 .method("cancel", task_cancel)
                 .method("state", task_state)
                 .method("originalRequest", task_request)
                 .method("dealloc", task_dealloc)
                 .finish();
    g_session = Builder("NSURLSession", root)
                    .cmethod("sharedSession", session_shared)
                    .cmethod("sessionWithConfiguration:delegate:delegateQueue:", session_with_config)
                    .method("dataTaskWithRequest:completionHandler:", session_data_task)
                    .method("dataTaskWithURL:completionHandler:", session_data_task_url)
                    .method("finishTasksAndInvalidate", session_finish)
                    .method("invalidateAndCancel", session_finish)
                    .finish();
    g_connection = Builder("NSURLConnection", root)
                       .cmethod("sendSynchronousRequest:returningResponse:error:", connection_send_sync)
                       .finish();
    g_queue = Builder("NSOperationQueue", root)
                  .ivar("_impl")
                  .cmethod("mainQueue", queue_main)
                  .method("init", queue_init)
                  .method("addOperationWithBlock:", queue_add_block)
                  .method("name", queue_name)
                  .method("setName:", queue_set_name)
                  .method("cancelAllOperations", queue_noop)
                  .method("waitUntilAllOperationsAreFinished", queue_noop)
                  .method("setMaxConcurrentOperationCount:", queue_set_int)
                  .method("maxConcurrentOperationCount", queue_max)
                  .finish();
}

}  // namespace nightcap::darwin::fnd

namespace nightcap::darwin {

void set_cookie_store(CookieStore store) {
    fnd::Jar& j = fnd::jar();
    std::lock_guard lock(j.mutex);
    j.store = store;
    j.restored = false;
    j.saved.clear();
}

}
