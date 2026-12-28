// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// NSURL: RFC 3986 parsing and resolution. A URL keeps its parts percent-encoded
// as written, plus an optional base URL it is relative to.

#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>

#include "fnd.h"
#include "fnd_url.h"
#include "nightcap/darwin/libsystem.h"

namespace nightcap::darwin::fnd {
namespace {

bool is_unreserved(unsigned char c) { return std::isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~'; }

bool is_valid_url_char(unsigned char c) { return is_unreserved(c) || std::strchr(":/?#[]@!$&'()*+,;=%", c) != nullptr; }

int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string remove_dot_segments(std::string path) {
    std::string out;
    while (!path.empty()) {
        if (path.starts_with("../")) {
            path.erase(0, 3);
        } else if (path.starts_with("./")) {
            path.erase(0, 2);
        } else if (path.starts_with("/./")) {
            path.erase(0, 2);
        } else if (path == "/.") {
            path = "/";
        } else if (path.starts_with("/../") || path == "/..") {
            path = path == "/.." ? "/" : path.substr(3);
            const auto slash = out.rfind('/');
            out.erase(slash == std::string::npos ? 0 : slash);
        } else if (path == "." || path == "..") {
            path.clear();
        } else {
            const auto next = path.find('/', path[0] == '/' ? 1 : 0);
            out += path.substr(0, next);
            path.erase(0, next);
        }
    }
    return out;
}

std::string merge_paths(const UrlParts& base, const std::string& relative) {
    if (base.has_authority && base.path.empty()) return "/" + relative;
    const auto slash = base.path.rfind('/');
    return (slash == std::string::npos ? std::string() : base.path.substr(0, slash + 1)) + relative;
}

UrlParts resolve_parts(const UrlParts& rel, const UrlParts& base) {
    if (rel.has_scheme) {
        UrlParts out = rel;
        out.path = remove_dot_segments(rel.path);
        return out;
    }
    UrlParts out;
    out.scheme = base.scheme;
    out.has_scheme = base.has_scheme;
    out.fragment = rel.fragment;
    out.has_fragment = rel.has_fragment;
    if (rel.has_authority) {
        out.userinfo = rel.userinfo;
        out.host = rel.host;
        out.port = rel.port;
        out.has_authority = true;
        out.path = remove_dot_segments(rel.path);
        out.query = rel.query;
        out.has_query = rel.has_query;
        return out;
    }
    out.userinfo = base.userinfo;
    out.host = base.host;
    out.port = base.port;
    out.has_authority = base.has_authority;
    if (rel.path.empty()) {
        out.path = base.path;
        out.query = rel.has_query ? rel.query : base.query;
        out.has_query = rel.has_query || base.has_query;
    } else {
        out.path =
            rel.path[0] == '/' ? remove_dot_segments(rel.path) : remove_dot_segments(merge_paths(base, rel.path));
        out.query = rel.query;
        out.has_query = rel.has_query;
    }
    return out;
}

struct UrlState {
    UrlParts parts;
    Id base = nullptr;
    bool directory = false;
    // Made once: CFURLGetString hands it out for as long as the URL lives.
    std::atomic<Id> relative_string{nullptr};
};

UrlState& url_of(Id self) { return *state<UrlState>(self); }

Id url_new(Class cls, UrlParts parts, Id base, bool directory = false) {
    Id self = make_instance(cls);
    state_slot(self) = new UrlState{std::move(parts), base != nullptr ? objc::retain(base) : nullptr, directory};
    return self;
}

UrlParts absolute_parts(Id self) {
    const UrlState& u = url_of(self);
    if (u.base == nullptr) return u.parts;
    return resolve_parts(u.parts, absolute_parts(u.base));
}

std::string trimmed_path(const std::string& decoded) {
    if (decoded.size() > 1 && decoded.back() == '/') return decoded.substr(0, decoded.size() - 1);
    return decoded;
}

std::string normalize_file_path(std::string path) {
    if (!path.empty() && path[0] == '~') {
        const char* home = home_directory();
        path = std::string(home != nullptr ? home : "") + path.substr(1);
    }
    if (path.empty() || path[0] != '/') {
        char buffer[4096];
        if (getcwd(buffer, sizeof buffer) != nullptr) path = std::string(buffer) + "/" + path;
    }
    return path;
}

bool is_directory_path(const std::string& path) {
    struct stat info{};
    return stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}

UrlParts file_parts(const std::string& decoded_path, bool directory) {
    UrlParts parts;
    parts.scheme = "file";
    parts.has_scheme = true;
    parts.has_authority = true;
    parts.path = percent_encode(decoded_path, PercentSet::kPath);
    if (directory && parts.path.back() != '/') parts.path += '/';
    return parts;
}

std::optional<UrlParts> parse_url(std::string_view text) {
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto c = static_cast<unsigned char>(text[i]);
        if (!is_valid_url_char(c)) return std::nullopt;
        if (c == '%' && (i + 2 >= text.size() || hex_value(text[i + 1]) < 0 || hex_value(text[i + 2]) < 0))
            return std::nullopt;
    }
    UrlParts parts;
    std::string_view rest = text;
    if (const auto hash = rest.find('#'); hash != std::string_view::npos) {
        parts.fragment = std::string(rest.substr(hash + 1));
        parts.has_fragment = true;
        rest = rest.substr(0, hash);
    }
    if (const auto question = rest.find('?'); question != std::string_view::npos) {
        parts.query = std::string(rest.substr(question + 1));
        parts.has_query = true;
        rest = rest.substr(0, question);
    }
    const auto colon = rest.find(':');
    const auto first_slash = rest.find('/');
    if (colon != std::string_view::npos && colon > 0 &&
        (first_slash == std::string_view::npos || colon < first_slash) &&
        std::isalpha(static_cast<unsigned char>(rest[0]))) {
        bool scheme_ok = true;
        for (std::size_t i = 0; i < colon; ++i) {
            const auto c = static_cast<unsigned char>(rest[i]);
            if (!std::isalnum(c) && c != '+' && c != '-' && c != '.') scheme_ok = false;
        }
        if (scheme_ok) {
            parts.scheme = std::string(rest.substr(0, colon));
            for (char& c : parts.scheme) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            parts.has_scheme = true;
            rest = rest.substr(colon + 1);
        }
    }
    if (rest.starts_with("//")) {
        rest = rest.substr(2);
        const auto end = rest.find('/');
        std::string_view authority = rest.substr(0, end);
        rest = end == std::string_view::npos ? std::string_view() : rest.substr(end);
        parts.has_authority = true;
        if (const auto at = authority.rfind('@'); at != std::string_view::npos) {
            parts.userinfo = std::string(authority.substr(0, at));
            authority = authority.substr(at + 1);
        }
        std::string_view host = authority;
        if (!authority.empty() && authority[0] == '[') {
            const auto close = authority.find(']');
            if (close == std::string_view::npos) return std::nullopt;
            host = authority.substr(0, close + 1);
            if (close + 1 < authority.size()) {
                if (authority[close + 1] != ':') return std::nullopt;
                authority = authority.substr(close + 2);
            } else {
                authority = std::string_view();
            }
        } else if (const auto port_colon = authority.rfind(':'); port_colon != std::string_view::npos) {
            host = authority.substr(0, port_colon);
            authority = authority.substr(port_colon + 1);
        } else {
            authority = std::string_view();
        }
        parts.host = std::string(host);
        if (!authority.empty()) {
            for (const char c : authority) {
                if (!std::isdigit(static_cast<unsigned char>(c))) return std::nullopt;
            }
            parts.port = std::atoi(std::string(authority).c_str());
        }
    }
    parts.path = std::string(rest);
    return parts;
}

}  // namespace

std::string percent_encode(std::string_view text, PercentSet set) {
    const char* keep_chars = "";
    switch (set) {
    case PercentSet::kPath: keep_chars = "/:@!$&'()*+,;="; break;
    case PercentSet::kQuery: keep_chars = "/?:@!$&'()*+,;="; break;
    case PercentSet::kFragment: keep_chars = "/?:@!$&'()*+,;="; break;
    case PercentSet::kHost: keep_chars = "!$&'()*+,;=[]:"; break;
    case PercentSet::kUser: keep_chars = "!$&'()*+,;="; break;
    case PercentSet::kUnreservedOnly: break;
    }
    std::string out;
    for (const char ch : text) {
        const auto c = static_cast<unsigned char>(ch);
        if (is_unreserved(c) || (c != 0 && std::strchr(keep_chars, c) != nullptr)) {
            out.push_back(ch);
        } else {
            char hex[4];
            std::snprintf(hex, sizeof hex, "%%%02X", c);
            out += hex;
        }
    }
    return out;
}

std::string percent_decode(std::string_view text) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size() + 0 && hex_value(text[i + 1]) >= 0 && hex_value(text[i + 2]) >= 0) {
            out.push_back(static_cast<char>(hex_value(text[i + 1]) * 16 + hex_value(text[i + 2])));
            i += 2;
        } else {
            out.push_back(text[i]);
        }
    }
    return out;
}

std::string UrlParts::string() const {
    std::string out;
    if (has_scheme) out += scheme + ":";
    if (has_authority) {
        out += "//";
        if (!userinfo.empty()) out += userinfo + "@";
        out += host;
        if (port >= 0) out += ":" + std::to_string(port);
    }
    out += path;
    if (has_query) out += "?" + query;
    if (has_fragment) out += "#" + fragment;
    return out;
}

namespace {

Id url_with_string(Class cls, Sel, Id string) {
    if (string == nullptr) return nullptr;
    auto parts = parse_url(utf8_of(string));
    return parts ? keep(url_new(cls, std::move(*parts), nullptr)) : nullptr;
}
Id url_with_string_relative(Class cls, Sel, Id string, Id base) {
    if (string == nullptr) return nullptr;
    auto parts = parse_url(utf8_of(string));
    return parts ? keep(url_new(cls, std::move(*parts), base)) : nullptr;
}
Id url_init_string(Id self, Sel, Id string) {
    auto parts = parse_url(string != nullptr ? utf8_of(string) : std::string());
    if (!parts) return nullptr;
    state_slot(self) = new UrlState{std::move(*parts), nullptr, false};
    return self;
}
Id url_init_string_relative(Id self, Sel, Id string, Id base) {
    auto parts = parse_url(string != nullptr ? utf8_of(string) : std::string());
    if (!parts) return nullptr;
    state_slot(self) = new UrlState{std::move(*parts), base != nullptr ? objc::retain(base) : nullptr, false};
    return self;
}

Id make_file_url(Class cls, Id path, std::optional<bool> directory, Id base) {
    if (path == nullptr) return nullptr;
    std::string text = utf8_of(path);
    const bool absolute = !text.empty() && (text[0] == '/' || text[0] == '~');
    if (base != nullptr && !absolute) {
        UrlParts parts;
        parts.path = percent_encode(text, PercentSet::kPath);
        const bool dir = directory.value_or(text.back() == '/');
        if (dir && !parts.path.empty() && parts.path.back() != '/') parts.path += '/';
        return url_new(cls, std::move(parts), base, dir);
    }
    const std::string full = normalize_file_path(std::move(text));
    const bool dir = directory.value_or(is_directory_path(full));
    return url_new(cls, file_parts(full, dir), nullptr, dir);
}

Id url_file_path(Class cls, Sel, Id path) { return keep(make_file_url(cls, path, std::nullopt, nullptr)); }
Id url_file_path_dir(Class cls, Sel, Id path, bool directory) {
    return keep(make_file_url(cls, path, directory, nullptr));
}
Id url_file_path_base(Class cls, Sel, Id path, Id base) { return keep(make_file_url(cls, path, std::nullopt, base)); }
Id url_file_path_dir_base(Class cls, Sel, Id path, bool directory, Id base) {
    return keep(make_file_url(cls, path, directory, base));
}
Id url_file_components(Class cls, Sel, Id components) {
    const auto* list = array_items(components);
    if (list == nullptr || list->empty()) return nullptr;
    std::string path;
    for (Id item : *list) {
        const std::string part = utf8_of(item);
        if (part == "/")
            path = "/";
        else
            path += (path.empty() || path.back() == '/' ? "" : "/") + part;
    }
    return keep(make_file_url(cls, string_utf8(path), std::nullopt, nullptr));
}
Id url_init_file_path(Id self, Sel, Id path) {
    Id made = make_file_url(objc::class_of(self), path, std::nullopt, nullptr);
    if (made == nullptr) return nullptr;
    state_slot(self) = state_slot(made);
    state_slot(made) = nullptr;
    objc::instance_dispose(made);
    return self;
}
Id url_init_file_path_dir(Id self, Sel, Id path, bool directory) {
    Id made = make_file_url(objc::class_of(self), path, directory, nullptr);
    if (made == nullptr) return nullptr;
    state_slot(self) = state_slot(made);
    state_slot(made) = nullptr;
    objc::instance_dispose(made);
    return self;
}
Id url_init_file_path_base(Id self, Sel, Id path, Id base) {
    Id made = make_file_url(objc::class_of(self), path, std::nullopt, base);
    if (made == nullptr) return nullptr;
    state_slot(self) = state_slot(made);
    state_slot(made) = nullptr;
    objc::instance_dispose(made);
    return self;
}

Id url_absolute_string(Id self, Sel) { return string_utf8(absolute_parts(self).string()); }
Id url_relative_string(Id self, Sel) {
    UrlState& u = url_of(self);
    if (Id made = u.relative_string.load(std::memory_order_acquire)) return made;
    Id fresh = new_string_utf8(u.parts.string());
    Id expected = nullptr;
    if (u.relative_string.compare_exchange_strong(expected, fresh, std::memory_order_acq_rel)) return fresh;
    objc::release(fresh);
    return expected;
}
Id url_description(Id self, Sel) {
    const UrlState& u = url_of(self);
    if (u.base == nullptr) return string_utf8(u.parts.string());
    return string_utf8(u.parts.string() + " -- " + absolute_parts(u.base).string());
}
Id url_absolute_url(Id self, Sel) {
    const UrlState& u = url_of(self);
    if (u.base == nullptr) return self;
    return keep(url_new(objc::class_of(self), absolute_parts(self), nullptr, u.directory));
}
Id url_base_url(Id self, Sel) { return url_of(self).base; }

Id url_path(Id self, Sel) {
    const UrlParts parts = absolute_parts(self);
    if (parts.path.empty() && !parts.has_authority && !parts.has_scheme) return string_utf8("");
    return string_utf8(trimmed_path(percent_decode(parts.path)));
}
Id url_relative_path(Id self, Sel) { return string_utf8(trimmed_path(percent_decode(url_of(self).parts.path))); }
Id url_scheme(Id self, Sel) {
    const UrlParts parts = absolute_parts(self);
    return parts.has_scheme ? string_utf8(parts.scheme) : nullptr;
}
Id url_host(Id self, Sel) {
    const UrlParts parts = absolute_parts(self);
    if (!parts.has_authority || parts.host.empty()) return nullptr;
    std::string host = parts.host;
    if (host.size() > 1 && host.front() == '[') host = host.substr(1, host.size() - 2);
    return string_utf8(percent_decode(host));
}
Id url_port(Id self, Sel) {
    const UrlParts parts = absolute_parts(self);
    return parts.port >= 0 ? number_integer(parts.port) : nullptr;
}
Id url_user(Id self, Sel) {
    const UrlParts parts = absolute_parts(self);
    if (parts.userinfo.empty()) return nullptr;
    return string_utf8(percent_decode(parts.userinfo.substr(0, parts.userinfo.find(':'))));
}
Id url_password(Id self, Sel) {
    const UrlParts parts = absolute_parts(self);
    const auto colon = parts.userinfo.find(':');
    return colon == std::string::npos ? nullptr : string_utf8(percent_decode(parts.userinfo.substr(colon + 1)));
}
Id url_query(Id self, Sel) {
    const UrlParts parts = absolute_parts(self);
    return parts.has_query ? string_utf8(parts.query) : nullptr;
}
Id url_fragment(Id self, Sel) {
    const UrlParts parts = absolute_parts(self);
    return parts.has_fragment ? string_utf8(parts.fragment) : nullptr;
}
Id url_resource_specifier(Id self, Sel) {
    const UrlParts parts = absolute_parts(self);
    UrlParts specifier = parts;
    specifier.has_scheme = false;
    specifier.has_fragment = false;
    return string_utf8(specifier.string());
}
bool url_is_file(Id self, Sel) {
    const UrlParts parts = absolute_parts(self);
    return parts.has_scheme && parts.scheme == "file";
}
bool url_has_directory_path(Id self, Sel) {
    const UrlParts parts = absolute_parts(self);
    return !parts.path.empty() && parts.path.back() == '/';
}

std::string last_component(const std::string& decoded) {
    const std::string path = trimmed_path(decoded);
    if (path == "/") return "/";
    const auto slash = path.rfind('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}
Id url_last_component(Id self, Sel) { return string_utf8(last_component(percent_decode(absolute_parts(self).path))); }
Id url_extension(Id self, Sel) {
    const std::string name = last_component(percent_decode(absolute_parts(self).path));
    const auto dot = name.rfind('.');
    return string_utf8(dot == std::string::npos || dot == 0 ? "" : name.substr(dot + 1));
}
Id url_path_components(Id self, Sel) {
    const std::string path = percent_decode(absolute_parts(self).path);
    std::vector<Id> items;
    if (!path.empty() && path[0] == '/') items.push_back(string_utf8("/"));
    std::size_t begin = path.empty() ? 0 : (path[0] == '/' ? 1 : 0);
    while (begin < path.size()) {
        std::size_t end = path.find('/', begin);
        if (end == std::string::npos) end = path.size();
        if (end > begin) items.push_back(string_utf8(path.substr(begin, end - begin)));
        begin = end + 1;
    }
    return array_from(items);
}

[[gnu::always_inline]] inline Id with_path(Id self, std::string encoded_path, bool directory) {
    UrlParts parts = absolute_parts(self);
    parts.path = std::move(encoded_path);
    return keep(url_new(objc::class_of(self), std::move(parts), nullptr, directory));
}
Id url_append(Id self, Sel, Id component) {
    UrlParts parts = absolute_parts(self);
    std::string encoded = percent_encode(utf8_of(component), PercentSet::kPath);
    std::string path = parts.path;
    if (path.empty() || path.back() != '/') path += '/';
    path += encoded;
    const bool file = parts.has_scheme && parts.scheme == "file";
    const bool directory = file && is_directory_path(percent_decode(path));
    if (directory && path.back() != '/') path += '/';
    return with_path(self, path, directory);
}
Id url_append_dir(Id self, Sel, Id component, bool directory) {
    UrlParts parts = absolute_parts(self);
    std::string path = parts.path;
    if (path.empty() || path.back() != '/') path += '/';
    path += percent_encode(utf8_of(component), PercentSet::kPath);
    if (directory && path.back() != '/') path += '/';
    return with_path(self, path, directory);
}
Id url_delete_last(Id self, Sel) {
    UrlParts parts = absolute_parts(self);
    std::string path = parts.path;
    if (path == "/" || path.empty()) return keep(url_new(objc::class_of(self), parts, nullptr));
    if (path.back() == '/') path.pop_back();
    const auto slash = path.rfind('/');
    path = slash == std::string::npos ? std::string() : path.substr(0, slash + 1);
    return with_path(self, path, true);
}
Id url_append_extension(Id self, Sel, Id extension) {
    UrlParts parts = absolute_parts(self);
    std::string path = parts.path;
    const bool slash = !path.empty() && path.back() == '/';
    if (slash) path.pop_back();
    path += "." + percent_encode(utf8_of(extension), PercentSet::kPath);
    if (slash) path += '/';
    return with_path(self, path, slash);
}
Id url_delete_extension(Id self, Sel) {
    UrlParts parts = absolute_parts(self);
    std::string path = parts.path;
    const bool slash = !path.empty() && path.back() == '/';
    if (slash) path.pop_back();
    const auto dot = path.rfind('.');
    const auto sep = path.rfind('/');
    if (dot != std::string::npos && (sep == std::string::npos || dot > sep + 1)) path.erase(dot);
    if (slash) path += '/';
    return with_path(self, path, slash);
}
Id url_standardized(Id self, Sel) {
    UrlParts parts = absolute_parts(self);
    return with_path(self, remove_dot_segments(parts.path), !parts.path.empty() && parts.path.back() == '/');
}
// No URL is ever a file reference here, so the path form is the URL itself.
Id url_file_path_url(Id self, Sel) { return url_is_file(self, nullptr) ? self : nullptr; }
bool url_is_file_reference(Id, Sel) { return false; }
Id url_resolving_symlinks(Id self, Sel) {
    UrlParts parts = absolute_parts(self);
    if (!(parts.has_scheme && parts.scheme == "file")) return self;
    std::error_code ec;
    const auto resolved = std::filesystem::weakly_canonical(percent_decode(parts.path), ec);
    if (ec) return self;
    const bool dir = is_directory_path(resolved.string());
    return with_path(
        self, percent_encode(resolved.string(), PercentSet::kPath) + (dir && resolved.string() != "/" ? "/" : ""), dir);
}
Id url_file_system_representation(Id self, Sel) {
    Id path = url_path(self, nullptr);
    return path;
}
bool url_reachable(Id self, Sel, Id* error) {
    if (error != nullptr) *error = nullptr;
    const UrlParts parts = absolute_parts(self);
    if (!(parts.has_scheme && parts.scheme == "file")) return false;
    return access(percent_decode(parts.path).c_str(), F_OK) == 0;
}
bool url_start_access(Id, Sel) { return true; }
void url_stop_access(Id, Sel) {}

// Folders a Mac shows as one item.
bool is_package_extension(const std::string& extension) {
    for (const char* known : {".app", ".bundle", ".framework", ".plugin", ".kext", ".appex", ".xpc", ".rtfd"}) {
        if (extension == known) return true;
    }
    return false;
}

// The volume's root: the last folder above path still on its device.
std::string mount_point(std::filesystem::path path, dev_t device) {
    struct stat info{};
    while (path.has_parent_path() && path.parent_path() != path) {
        if (stat(path.parent_path().c_str(), &info) != 0 || info.st_dev != device) break;
        path = path.parent_path();
    }
    return path.string();
}

// NSURLContentTypeKey: the UTType for the file's extension, public.folder for directories.
Id content_type_of(const std::string& path) {
    Class type = objc::class_named("UTType");
    if (type == nullptr) return nullptr;
    if (is_directory_path(path)) return cmsg(type, "typeWithIdentifier:", constant_string("public.folder"));
    const std::string extension = std::filesystem::path(path).extension().string();
    if (extension.size() < 2) return cmsg(type, "typeWithIdentifier:", constant_string("public.data"));
    return cmsg(type, "typeWithFilenameExtension:", string_utf8(extension.substr(1)));
}

// One key as a Mac answers it for a file; nullptr for a key it has no answer for.
Id resource_value(const std::string& path, const struct stat& link, const std::string& key) {
    const std::filesystem::path file(path);
    const std::string name = path == "/" ? "/" : file.filename().string();
    if (key == "NSURLContentTypeKey") return content_type_of(path);
    if (key == "NSURLNameKey" || key == "NSURLLocalizedNameKey") return string_utf8(name);
    if (key == "NSURLIsHiddenKey") return boolean_object(name.size() > 1 && name[0] == '.');
    // A Mac reports a symbolic link as an alias file too.
    if (key == "NSURLIsAliasFileKey") return boolean_object(S_ISLNK(link.st_mode));
    if (key == "NSURLIsPackageKey") {
        return boolean_object(S_ISDIR(link.st_mode) && is_package_extension(file.extension().string()));
    }
    struct stat target{};
    if (stat(path.c_str(), &target) != 0) return nullptr;
    // Data, as on a Mac: Studio compares two with isEqualToData:.
    if (key == "NSURLVolumeIdentifierKey") return data_from(&target.st_dev, sizeof target.st_dev);
    if (key == "NSURLVolumeURLKey") {
        // Walk up from where a link leads, not from the link itself.
        std::error_code ec;
        const std::filesystem::path real = std::filesystem::canonical(file, ec);
        return url_from_path(mount_point(ec ? file : real, target.st_dev));
    }
    struct statvfs volume{};
    if (statvfs(path.c_str(), &volume) != 0) return nullptr;
    const auto bytes = [&volume](fsblkcnt_t blocks) {
        return number_integer(static_cast<std::int64_t>(blocks) * static_cast<std::int64_t>(volume.f_frsize));
    };
    if (key == "NSURLVolumeTotalCapacityKey") return bytes(volume.f_blocks);
    if (key == "NSURLVolumeAvailableCapacityKey" || key == "NSURLVolumeAvailableCapacityForImportantUsageKey") {
        return bytes(volume.f_bavail);
    }
    return nullptr;
}

// A file that does not exist answers nothing, as on a Mac.
Id url_resource_values(Id self, Sel, Id keys, Id* error) {
    if (error != nullptr) *error = nullptr;
    const UrlParts parts = absolute_parts(self);
    // NSCocoaErrorDomain's file read codes, as a Mac reports them.
    const auto fail = [error](std::int64_t code, const std::string& text) -> Id {
        if (error != nullptr) *error = make_nserror("NSCocoaErrorDomain", code, text);
        return nullptr;
    };
    if (!(parts.has_scheme && parts.scheme == "file")) return fail(262, "The URL is not a file URL.");
    std::string path = percent_decode(parts.path);
    while (path.size() > 1 && path.back() == '/') path.pop_back();
    struct stat link{};
    if (lstat(path.c_str(), &link) != 0) {
        const int code = errno;
        if (code == ENOENT || code == ENOTDIR) return fail(260, "The file \"" + path + "\" does not exist.");
        if (code == EACCES || code == EPERM) return fail(257, "The file \"" + path + "\" could not be opened.");
        return fail(256, "The file \"" + path + "\" could not be read.");
    }
    std::vector<std::pair<Id, Id>> entries;
    if (const auto* list = array_items(keys); list != nullptr) {
        for (Id key : *list) {
            if (Id value = resource_value(path, link, utf8_of(key)); value != nullptr) entries.emplace_back(key, value);
        }
    }
    return dictionary_from(entries);
}
bool url_get_resource(Id self, Sel, Id* out, Id key, Id* error) {
    Id values = url_resource_values(self, nullptr, array_from({key}), error);
    if (out != nullptr) *out = values == nullptr ? nullptr : msg(values, "objectForKey:", key);
    return values != nullptr;
}

bool url_is_equal(Id self, Sel, Id other) {
    if (other == nullptr || !is_kind(other, g_classes.url)) return false;
    return absolute_parts(self).string() == absolute_parts(other).string();
}
std::uint64_t url_hash(Id self, Sel) { return std::hash<std::string>{}(absolute_parts(self).string()); }
Id url_copy(Id self, Sel, void*) { return objc::retain(self); }
void url_dealloc(Id self, Sel) {
    if (auto* u = state<UrlState>(self)) {
        if (u->base != nullptr) objc::release(u->base);
        if (Id text = u->relative_string.load(std::memory_order_acquire)) objc::release(text);
        delete u;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

// NSURLComponents: the same parts as NSURL, editable. Plain setters percent-encode.
UrlParts& components_of(Id self) { return *state<UrlParts>(self); }
Id components_init(Id self, Sel) {
    state_slot(self) = new UrlParts;
    return self;
}
Id components_init_string(Id self, Sel, Id string) {
    auto parts = string != nullptr ? parse_url(utf8_of(string)) : std::nullopt;
    if (!parts) {
        objc::release(self);
        return nullptr;
    }
    state_slot(self) = new UrlParts(std::move(*parts));
    return self;
}
Id components_init_url(Id self, Sel, Id url, signed char resolve) {
    if (url == nullptr) {
        objc::release(self);
        return nullptr;
    }
    state_slot(self) = new UrlParts(resolve != 0 ? absolute_parts(url) : url_of(url).parts);
    return self;
}
Id components_with_string(Class cls, Sel, Id string) {
    return keep(components_init_string(make_instance(cls), nullptr, string));
}
Id components_with_url(Class cls, Sel, Id url, signed char resolve) {
    return keep(components_init_url(make_instance(cls), nullptr, url, resolve));
}
bool components_valid(const UrlParts& p) { return !p.has_authority || p.path.empty() || p.path[0] == '/'; }
Id components_url(Id self, Sel) {
    const UrlParts& p = components_of(self);
    return components_valid(p) ? keep(url_new(g_classes.url, p, nullptr)) : nullptr;
}
Id components_string(Id self, Sel) {
    const UrlParts& p = components_of(self);
    return components_valid(p) ? string_utf8(p.string()) : nullptr;
}

Id optional_text(bool present, const std::string& text) { return present ? string_utf8(text) : nullptr; }
Id components_scheme(Id self, Sel) { return optional_text(components_of(self).has_scheme, components_of(self).scheme); }
void components_set_scheme(Id self, Sel, Id value) {
    UrlParts& p = components_of(self);
    p.has_scheme = value != nullptr;
    p.scheme = value != nullptr ? utf8_of(value) : std::string();
}
Id components_host(Id self, Sel) {
    const UrlParts& p = components_of(self);
    return optional_text(p.has_authority, percent_decode(p.host));
}
Id components_encoded_host(Id self, Sel) {
    return optional_text(components_of(self).has_authority, components_of(self).host);
}
void components_set_host(Id self, Sel, Id value) {
    UrlParts& p = components_of(self);
    p.host = value != nullptr ? percent_encode(utf8_of(value), PercentSet::kHost) : std::string();
    p.has_authority = value != nullptr || !p.userinfo.empty() || p.port >= 0;
}
Id components_user(Id self, Sel) {
    const UrlParts& p = components_of(self);
    return p.userinfo.empty() ? nullptr : string_utf8(percent_decode(p.userinfo.substr(0, p.userinfo.find(':'))));
}
void components_set_user(Id self, Sel, Id value) {
    UrlParts& p = components_of(self);
    const auto colon = p.userinfo.find(':');
    const std::string password = colon == std::string::npos ? std::string() : p.userinfo.substr(colon);
    p.userinfo = (value != nullptr ? percent_encode(utf8_of(value), PercentSet::kUser) : std::string()) + password;
    if (!p.userinfo.empty()) p.has_authority = true;
}
Id components_port(Id self, Sel) {
    return components_of(self).port >= 0 ? number_integer(components_of(self).port) : nullptr;
}
void components_set_port(Id self, Sel, Id value) {
    UrlParts& p = components_of(self);
    p.port = value != nullptr ? static_cast<int>(msg<std::int64_t>(value, "integerValue")) : -1;
    if (p.port >= 0) p.has_authority = true;
}
Id components_path(Id self, Sel) { return string_utf8(percent_decode(components_of(self).path)); }
Id components_encoded_path(Id self, Sel) { return string_utf8(components_of(self).path); }
void components_set_path(Id self, Sel, Id value) {
    components_of(self).path = value != nullptr ? percent_encode(utf8_of(value), PercentSet::kPath) : std::string();
}
void components_set_encoded_path(Id self, Sel, Id value) {
    components_of(self).path = value != nullptr ? utf8_of(value) : std::string();
}
Id components_query(Id self, Sel) {
    return optional_text(components_of(self).has_query, percent_decode(components_of(self).query));
}
Id components_encoded_query(Id self, Sel) {
    return optional_text(components_of(self).has_query, components_of(self).query);
}
void components_set_query(Id self, Sel, Id value) {
    UrlParts& p = components_of(self);
    p.has_query = value != nullptr;
    p.query = value != nullptr ? percent_encode(utf8_of(value), PercentSet::kQuery) : std::string();
}
void components_set_encoded_query(Id self, Sel, Id value) {
    UrlParts& p = components_of(self);
    p.has_query = value != nullptr;
    p.query = value != nullptr ? utf8_of(value) : std::string();
}
Id components_fragment(Id self, Sel) {
    return optional_text(components_of(self).has_fragment, percent_decode(components_of(self).fragment));
}
void components_set_fragment(Id self, Sel, Id value) {
    UrlParts& p = components_of(self);
    p.has_fragment = value != nullptr;
    p.fragment = value != nullptr ? percent_encode(utf8_of(value), PercentSet::kFragment) : std::string();
}
struct QueryItem {
    Id name = nullptr, value = nullptr;
};
Id query_item_name(Id self, Sel) { return state<QueryItem>(self)->name; }
Id query_item_value(Id self, Sel) { return state<QueryItem>(self)->value; }
void query_item_dealloc(Id self, Sel) {
    if (auto* item = state<QueryItem>(self)) {
        objc::release(item->name);
        if (item->value != nullptr) objc::release(item->value);
        delete item;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}
// One item for each part between ampersands; one without '=' has no value.
Id components_query_items(Id self, Sel) {
    const UrlParts& p = components_of(self);
    if (!p.has_query) return nullptr;
    std::vector<Id> items;
    std::string_view rest = p.query;
    while (!p.query.empty()) {
        const std::size_t end = rest.find('&');
        const std::string_view part = rest.substr(0, end);
        const std::size_t equals = part.find('=');
        Id value = equals == std::string_view::npos ? nullptr : string_utf8(percent_decode(part.substr(equals + 1)));
        Id item = make_instance(objc::class_named("NSURLQueryItem"));
        state_slot(item) = new QueryItem{
            objc::retain(string_utf8(percent_decode(part.substr(0, equals)))),
            value != nullptr ? objc::retain(value) : nullptr};
        items.push_back(keep(item));
        if (end == std::string_view::npos) break;
        rest.remove_prefix(end + 1);
    }
    return array_from(items);
}
Id components_copy(Id self, Sel, void*) {
    Id copy = make_instance(objc::class_of(self));
    state_slot(copy) = new UrlParts(components_of(self));
    return copy;
}
void components_dealloc(Id self, Sel) {
    delete state<UrlParts>(self);
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

}  // namespace

UrlParts url_parts(Id url) { return absolute_parts(url); }

Id new_url_from_path(const std::string& path) {
    return url_new(g_classes.url, file_parts(path, is_directory_path(path)), nullptr);
}

void define_url() {
    g_classes.url = Builder("NSURL", &objc::g_nsobject_class)
                        .ivar("_impl")
                        .cmethod("URLWithString:", url_with_string)
                        .cmethod("URLWithString:relativeToURL:", url_with_string_relative)
                        .cmethod("fileURLWithPath:", url_file_path)
                        .cmethod("fileURLWithPath:isDirectory:", url_file_path_dir)
                        .cmethod("fileURLWithPath:relativeToURL:", url_file_path_base)
                        .cmethod("fileURLWithPath:isDirectory:relativeToURL:", url_file_path_dir_base)
                        .cmethod("fileURLWithPathComponents:", url_file_components)
                        .method("initWithString:", url_init_string)
                        .method("initWithString:relativeToURL:", url_init_string_relative)
                        .method("initFileURLWithPath:", url_init_file_path)
                        .method("initFileURLWithPath:isDirectory:", url_init_file_path_dir)
                        .method("initFileURLWithPath:relativeToURL:", url_init_file_path_base)
                        .method("absoluteString", url_absolute_string)
                        .method("relativeString", url_relative_string)
                        .method("absoluteURL", url_absolute_url)
                        .method("baseURL", url_base_url)
                        .method("path", url_path)
                        .method("relativePath", url_relative_path)
                        .method("scheme", url_scheme)
                        .method("host", url_host)
                        .method("port", url_port)
                        .method("user", url_user)
                        .method("password", url_password)
                        .method("query", url_query)
                        .method("fragment", url_fragment)
                        .method("resourceSpecifier", url_resource_specifier)
                        .method("isFileURL", url_is_file)
                        .method("filePathURL", url_file_path_url)
                        .method("isFileReferenceURL", url_is_file_reference)
                        .method("hasDirectoryPath", url_has_directory_path)
                        .method("lastPathComponent", url_last_component)
                        .method("pathExtension", url_extension)
                        .method("pathComponents", url_path_components)
                        .method("URLByAppendingPathComponent:", url_append)
                        .method("URLByAppendingPathComponent:isDirectory:", url_append_dir)
                        .method("URLByDeletingLastPathComponent", url_delete_last)
                        .method("URLByAppendingPathExtension:", url_append_extension)
                        .method("URLByDeletingPathExtension", url_delete_extension)
                        .method("standardizedURL", url_standardized)
                        .method("URLByStandardizingPath", url_standardized)
                        .method("URLByResolvingSymlinksInPath", url_resolving_symlinks)
                        .method("fileSystemRepresentation", url_file_system_representation)
                        .method("checkResourceIsReachableAndReturnError:", url_reachable)
                        .method("startAccessingSecurityScopedResource", url_start_access)
                        .method("stopAccessingSecurityScopedResource", url_stop_access)
                        .method("resourceValuesForKeys:error:", url_resource_values)
                        .method("getResourceValue:forKey:error:", url_get_resource)
                        .method("description", url_description)
                        .method("isEqual:", url_is_equal)
                        .method("hash", url_hash)
                        .method("copyWithZone:", url_copy)
                        .method("dealloc", url_dealloc)
                        .finish();
    Builder("NSURLComponents", &objc::g_nsobject_class)
        .ivar("_impl")
        .cmethod("componentsWithString:", components_with_string)
        .cmethod("componentsWithURL:resolvingAgainstBaseURL:", components_with_url)
        .method("init", components_init)
        .method("initWithString:", components_init_string)
        .method("initWithURL:resolvingAgainstBaseURL:", components_init_url)
        .method("URL", components_url)
        .method("string", components_string)
        .method("scheme", components_scheme)
        .method("setScheme:", components_set_scheme)
        .method("host", components_host)
        .method("percentEncodedHost", components_encoded_host)
        .method("setHost:", components_set_host)
        .method("user", components_user)
        .method("setUser:", components_set_user)
        .method("port", components_port)
        .method("setPort:", components_set_port)
        .method("path", components_path)
        .method("percentEncodedPath", components_encoded_path)
        .method("setPath:", components_set_path)
        .method("setPercentEncodedPath:", components_set_encoded_path)
        .method("query", components_query)
        .method("queryItems", components_query_items)
        .method("percentEncodedQuery", components_encoded_query)
        .method("setQuery:", components_set_query)
        .method("setPercentEncodedQuery:", components_set_encoded_query)
        .method("fragment", components_fragment)
        .method("setFragment:", components_set_fragment)
        .method("copyWithZone:", components_copy)
        .method("dealloc", components_dealloc)
        .finish();
    Builder("NSURLQueryItem", &objc::g_nsobject_class)
        .ivar("_impl")
        .method("name", query_item_name)
        .method("value", query_item_value)
        .method("dealloc", query_item_dealloc)
        .finish();
}

}  // namespace nightcap::darwin::fnd
