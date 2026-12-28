// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// NSURL, NSBundle and the XML property list reader behind Info.plist.

#include <sys/statvfs.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>

#include "fnd_string.h"
#include "nightcap/darwin/libsystem.h"

namespace nightcap::darwin::fnd {

namespace {

// ---- Property lists (XML only).

struct PlistReader {
    std::string_view text;
    std::size_t at = 0;
    bool dates = false;  // <date> as NSDate rather than its text

    void skip_space() {
        while (at < text.size() && std::isspace(static_cast<unsigned char>(text[at]))) ++at;
    }
    // The next tag's name, with '/' prefixed for a closing tag and '$' suffixed when self-closing.
    std::string tag() {
        for (;;) {
            skip_space();
            const std::size_t open = text.find('<', at);
            if (open == std::string_view::npos) return "";
            const std::size_t close = text.find('>', open);
            if (close == std::string_view::npos) return "";
            std::string_view body = text.substr(open + 1, close - open - 1);
            at = close + 1;
            if (body.starts_with('?') || body.starts_with('!')) continue;
            const bool self = body.ends_with('/');
            if (self) body.remove_suffix(1);
            const std::size_t space = body.find_first_of(" \t\r\n");
            std::string name(body.substr(0, space));
            return self ? name + "$" : name;
        }
    }
    std::string content() {
        const std::size_t close = text.find('<', at);
        const std::string_view raw = text.substr(at, close == std::string_view::npos ? text.size() - at : close - at);
        at = close == std::string_view::npos ? text.size() : close;
        std::string out;
        for (std::size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] != '&') {
                out.push_back(raw[i]);
                continue;
            }
            const std::size_t semi = raw.find(';', i);
            const std::string_view entity = semi == std::string_view::npos ? "" : raw.substr(i + 1, semi - i - 1);
            if (entity == "amp")
                out.push_back('&');
            else if (entity == "lt")
                out.push_back('<');
            else if (entity == "gt")
                out.push_back('>');
            else if (entity == "quot")
                out.push_back('"');
            else if (entity == "apos")
                out.push_back('\'');
            else {
                out.push_back('&');
                continue;
            }
            i = semi;
        }
        return out;
    }
    void close_tag() { tag(); }

    Id value(const std::string& name) {
        if (name == "true$") return number_bool(true);
        if (name == "false$") return number_bool(false);
        if (name == "dict$") return dictionary_from({});
        if (name == "array$") return array_from({});
        if (name == "dict") {
            std::vector<std::pair<Id, Id>> entries;
            for (;;) {
                const std::string next = tag();
                if (next.empty() || next == "/dict") break;
                if (next != "key") continue;
                Id key = string_utf8(content());
                close_tag();
                Id item = value(tag());
                if (item != nullptr) entries.emplace_back(key, item);
            }
            return dictionary_from(entries);
        }
        if (name == "array") {
            std::vector<Id> items;
            for (;;) {
                const std::string next = tag();
                if (next.empty() || next == "/array") break;
                if (Id item = value(next)) items.push_back(item);
            }
            return array_from(items);
        }
        if (name == "date" && dates) {
            const std::string stamp = content();
            close_tag();
            std::tm tm{};
            if (::strptime(stamp.c_str(), "%Y-%m-%dT%H:%M:%SZ", &tm) == nullptr) return nullptr;
            const double since_2001 = static_cast<double>(::timegm(&tm)) - 978307200.0;
            return cmsg(g_classes.date, "dateWithTimeIntervalSinceReferenceDate:", since_2001);
        }
        if (name == "string" || name == "date") {
            Id out = string_utf8(content());
            close_tag();
            return out;
        }
        if (name == "integer") {
            const std::string digits = content();
            close_tag();
            return number_integer(std::strtoll(digits.c_str(), nullptr, 10));
        }
        if (name == "real") {
            const std::string digits = content();
            close_tag();
            return number_double(std::strtod(digits.c_str(), nullptr));
        }
        if (name == "data") {
            Id out = msg(cmsg(g_classes.data, "alloc"), "initWithBase64EncodedString:options:", string_utf8(content()),
                         std::uint64_t{0});
            close_tag();
            return out != nullptr ? keep(out) : nullptr;
        }
        return nullptr;
    }
};

std::string absolute_path(std::string path) {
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

// ---- NSBundle.

struct BundleState {
    std::string path;
    Id info = nullptr;
    bool loaded = false;
};

BundleState& bundle_of(Id self) { return *state<BundleState>(self); }

Id bundle_make(Class cls, std::string path) {
    Id self = make_instance(cls);
    state_slot(self) = new BundleState{std::move(path)};
    return self;
}

// An app keeps its parts under Contents; a framework keeps them at its top.
std::string contents_dir(const BundleState& b) {
    const std::string contents = b.path + "/Contents";
    return access(contents.c_str(), F_OK) == 0 ? contents : b.path;
}
std::string resources_dir(const BundleState& b) { return contents_dir(b) + "/Resources"; }

std::string info_path(const BundleState& b) {
    for (const std::string& path : {contents_dir(b) + "/Info.plist", resources_dir(b) + "/Info.plist"}) {
        if (access(path.c_str(), F_OK) == 0) return path;
    }
    return b.path + "/Info.plist";
}

// A Mac volume ignores case, so Contents/PlugIns also names a Plugins folder.
std::string plugins_dir(const BundleState& b) {
    const std::string contents = contents_dir(b);
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(contents, ec)) {
        std::string name = entry.path().filename().string();
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return std::tolower(c); });
        if (name == "plugins") return entry.path().string();
    }
    return contents + "/PlugIns";
}

Id bundle_info(Id self, Sel) {
    BundleState& b = bundle_of(self);
    if (!b.loaded) {
        b.loaded = true;
        std::ifstream file(info_path(b));
        std::stringstream buffer;
        buffer << file.rdbuf();
        const std::string xml = buffer.str();
        PlistReader reader{xml};
        std::string name = reader.tag();
        while (!name.empty() && name != "dict" && name != "dict$") name = reader.tag();
        Id parsed = name.empty() ? nullptr : reader.value(name);
        b.info = parsed != nullptr ? objc::retain(parsed) : objc::retain(dictionary_from({}));
    }
    return b.info;
}
Id bundle_info_object(Id self, Sel, Id key) { return msg(bundle_info(self, nullptr), "objectForKey:", key); }
Id bundle_identifier(Id self, Sel) { return bundle_info_object(self, nullptr, constant_string("CFBundleIdentifier")); }
Id bundle_path(Id self, Sel) { return string_utf8(bundle_of(self).path); }
Id bundle_resource_path(Id self, Sel) { return string_utf8(resources_dir(bundle_of(self))); }
Id bundle_plugins_path(Id self, Sel) { return string_utf8(plugins_dir(bundle_of(self))); }
Id bundle_frameworks_path(Id self, Sel) { return string_utf8(contents_dir(bundle_of(self)) + "/Frameworks"); }
Id bundle_executable_path(Id self, Sel) {
    const BundleState& b = bundle_of(self);
    Id name = bundle_info_object(self, nullptr, constant_string("CFBundleExecutable"));
    if (name != nullptr) {
        const std::string contents = contents_dir(b);
        return string_utf8((contents == b.path ? b.path : contents + "/MacOS") + "/" + utf8_of(name));
    }
    // Only the main bundle is the running program; another without CFBundleExecutable has none.
    std::string main = main_bundle_root();
    while (main.size() > 1 && main.back() == '/') main.pop_back();
    if (b.path != main) return nullptr;
    std::error_code ec;
    const auto exe = std::filesystem::read_symlink("/proc/self/exe", ec);
    return ec ? nullptr : string_utf8(exe.string());
}
Id file_url(Id, Id path) { return path == nullptr ? nullptr : url_from_path(utf8_of(path)); }
Id bundle_url(Id self, Sel) { return file_url(self, bundle_path(self, nullptr)); }
Id bundle_resource_url(Id self, Sel) { return file_url(self, bundle_resource_path(self, nullptr)); }
Id bundle_frameworks_url(Id self, Sel) { return file_url(self, bundle_frameworks_path(self, nullptr)); }
Id bundle_executable_url(Id self, Sel) { return file_url(self, bundle_executable_path(self, nullptr)); }
Id bundle_plugins_url(Id self, Sel) { return file_url(self, bundle_plugins_path(self, nullptr)); }
Id bundle_path_in(Id self, Sel, Id name, Id type, Id directory) {
    if (name == nullptr) return nullptr;
    std::string path = resources_dir(bundle_of(self)) + "/";
    if (directory != nullptr && utf8_of(directory).size() > 0) path += utf8_of(directory) + "/";
    path += utf8_of(name);
    if (type != nullptr && utf8_of(type).size() > 0) path += "." + utf8_of(type);
    return access(path.c_str(), F_OK) == 0 ? string_utf8(path) : nullptr;
}
Id bundle_path_for(Id self, Sel, Id name, Id type) { return bundle_path_in(self, nullptr, name, type, nullptr); }
Id bundle_url_for(Id self, Sel, Id name, Id type) {
    Id path = bundle_path_for(self, nullptr, name, type);
    return path == nullptr ? nullptr : url_from_path(utf8_of(path));
}
Id bundle_localized(Id, Sel, Id key, Id value, Id) {
    return value != nullptr && utf8_of(value).size() > 0 ? value : key;
}
// One bundle per folder for the life of the process, as on a Mac: every way of asking gives the same object.
Id bundle_shared(Class cls, std::string path) {
    while (path.size() > 1 && path.back() == '/') path.pop_back();
    if (cls != g_classes.bundle) return keep(bundle_make(cls, std::move(path)));
    static std::mutex lock;
    static std::map<std::string, Id> bundles;
    const std::lock_guard guard(lock);
    Id& slot = bundles[path];
    if (slot == nullptr) slot = bundle_make(cls, std::move(path));
    return slot;
}
Id bundle_main(Class cls, Sel) { return bundle_shared(cls, main_bundle_root()); }
// Every class is in the running executable or in no bundle; macOS answers mainBundle for both.
Id bundle_for_class(Class cls, Sel, Id) { return bundle_main(cls, nullptr); }
Id bundle_with_path(Class cls, Sel, Id path) {
    if (path == nullptr) return nullptr;
    const std::string text = absolute_path(utf8_of(path));
    std::error_code ec;
    return std::filesystem::is_directory(text, ec) ? bundle_shared(cls, text) : nullptr;
}
Id bundle_with_url(Class cls, Sel, Id url) {
    return url == nullptr ? nullptr : bundle_with_path(cls, nullptr, msg(url, "path"));
}
// alloc/init hands back the folder's one bundle, and the fresh one goes away.
Id bundle_init_path(Id self, Sel, Id path) {
    const std::string text = path == nullptr ? std::string() : absolute_path(utf8_of(path));
    std::error_code ec;
    if (path == nullptr || !std::filesystem::is_directory(text, ec)) {
        objc::release(self);
        return nullptr;
    }
    if (objc::class_of(self) != g_classes.bundle) {
        state_slot(self) = new BundleState{text};
        return self;
    }
    Id shared = objc::retain(bundle_shared(g_classes.bundle, text));
    objc::release(self);
    return shared;
}
void bundle_dealloc(Id self, Sel) {
    if (auto* b = state<BundleState>(self)) {
        if (b->info != nullptr) objc::release(b->info);
        delete b;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

}  // namespace

Id known_bundles() {
    static std::mutex lock;
    static std::string root;
    static Id list = nullptr;
    const std::lock_guard guard(lock);
    Id main = bundle_main(g_classes.bundle, nullptr);
    if (list != nullptr && root == bundle_of(main).path) return list;
    root = bundle_of(main).path;
    std::vector<Id> found{main};
    std::vector<std::string> frameworks;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(contents_dir(bundle_of(main)) + "/Frameworks", ec)) {
        if (entry.path().extension() == ".framework") frameworks.push_back(entry.path().string());
    }
    std::sort(frameworks.begin(), frameworks.end());
    for (std::string& path : frameworks) found.push_back(bundle_shared(g_classes.bundle, std::move(path)));
    list = new_array(found);
    return list;
}

Id parse_plist(std::string_view xml, bool dates) {
    PlistReader reader{xml, 0, dates};
    std::string name = reader.tag();
    while (!name.empty() && name != "plist") name = reader.tag();
    return name.empty() ? nullptr : reader.value(reader.tag());
}

void define_bundle() {
    Class root = &objc::g_nsobject_class;
    g_classes.bundle = Builder("NSBundle", root)
                           .ivar("_impl")
                           .cmethod("mainBundle", bundle_main)
                           .cmethod("bundleForClass:", bundle_for_class)
                           .cmethod("bundleWithPath:", bundle_with_path)
                           .cmethod("bundleWithURL:", bundle_with_url)
                           .method("initWithPath:", bundle_init_path)
                           .method("bundlePath", bundle_path)
                           .method("bundleURL", bundle_url)
                           .method("resourcePath", bundle_resource_path)
                           .method("resourceURL", bundle_resource_url)
                           .method("builtInPlugInsPath", bundle_plugins_path)
                           .method("builtInPlugInsURL", bundle_plugins_url)
                           .method("privateFrameworksPath", bundle_frameworks_path)
                           .method("privateFrameworksURL", bundle_frameworks_url)
                           .method("executablePath", bundle_executable_path)
                           .method("executableURL", bundle_executable_url)
                           .method("infoDictionary", bundle_info)
                           .method("bundleIdentifier", bundle_identifier)
                           .method("objectForInfoDictionaryKey:", bundle_info_object)
                           .method("pathForResource:ofType:", bundle_path_for)
                           .method("pathForResource:ofType:inDirectory:", bundle_path_in)
                           .method("URLForResource:withExtension:", bundle_url_for)
                           .method("localizedStringForKey:value:table:", bundle_localized)
                           .method("dealloc", bundle_dealloc)
                           .finish();
}

}  // namespace nightcap::darwin::fnd
