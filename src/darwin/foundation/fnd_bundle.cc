// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

// NSURL, NSBundle and the XML property list reader behind Info.plist.

#include <sys/statvfs.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>

#include "fnd_string.h"

namespace nightcap::darwin::fnd {

namespace {

// ---- Property lists (XML only).

struct PlistReader {
  std::string_view text;
  std::size_t at = 0;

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
      if (entity == "amp") out.push_back('&');
      else if (entity == "lt") out.push_back('<');
      else if (entity == "gt") out.push_back('>');
      else if (entity == "quot") out.push_back('"');
      else if (entity == "apos") out.push_back('\'');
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
      Id out = msg(cmsg(g_classes.data, "alloc"), "initWithBase64EncodedString:options:", string_utf8(content()), std::uint64_t{0});
      close_tag();
      return out != nullptr ? keep(out) : nullptr;
    }
    return nullptr;
  }
};

// ---- NSURL.

struct UrlState {
  std::string text;  // a path for file URLs, the whole string otherwise
  bool file = false;
};

UrlState& url_of(Id self) { return *state<UrlState>(self); }

Id url_make(Class cls, std::string text, bool file) {
  Id self = make_instance(cls);
  state_slot(self) = new UrlState{std::move(text), file};
  return self;
}

std::string absolute_path(std::string path) {
  if (!path.empty() && path[0] == '~') {
    const char* home = std::getenv("HOME");
    path = std::string(home != nullptr ? home : "") + path.substr(1);
  }
  if (path.empty() || path[0] != '/') {
    char buffer[4096];
    if (getcwd(buffer, sizeof buffer) != nullptr) path = std::string(buffer) + "/" + path;
  }
  return path;
}

std::string encode_path(const std::string& path) {
  std::string out;
  for (const char ch : path) {
    const auto c = static_cast<unsigned char>(ch);
    if (std::isalnum(c) || std::strchr("/-._~", c) != nullptr) out.push_back(ch);
    else {
      char hex[4];
      std::snprintf(hex, sizeof hex, "%%%02X", c);
      out += hex;
    }
  }
  return out;
}

std::string decode_path(std::string_view text) {
  std::string out;
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '%' && i + 2 < text.size() + 0 && std::isxdigit(static_cast<unsigned char>(text[i + 1])) &&
        std::isxdigit(static_cast<unsigned char>(text[i + 2]))) {
      out.push_back(static_cast<char>(std::strtol(std::string(text.substr(i + 1, 2)).c_str(), nullptr, 16)));
      i += 2;
    } else {
      out.push_back(text[i]);
    }
  }
  return out;
}

Id url_file_path(Class cls, Sel, Id path) { return keep(url_make(cls, absolute_path(utf8_of(path)), true)); }
Id url_file_path_dir(Class cls, Sel, Id path, bool) { return url_file_path(cls, nullptr, path); }
Id url_with_string(Class cls, Sel, Id string) {
  if (string == nullptr) return nullptr;
  const std::string text = utf8_of(string);
  if (text.starts_with("file://")) return keep(url_make(cls, decode_path(text.substr(7)), true));
  return keep(url_make(cls, text, false));
}
Id url_init_file_path(Id self, Sel, Id path) {
  state_slot(self) = new UrlState{absolute_path(utf8_of(path)), true};
  return self;
}
Id url_init_string(Id self, Sel, Id string) {
  const std::string text = utf8_of(string);
  state_slot(self) = text.starts_with("file://") ? new UrlState{decode_path(text.substr(7)), true} : new UrlState{text, false};
  return self;
}
void url_dealloc(Id self, Sel) {
  delete state<UrlState>(self);
  state_slot(self) = nullptr;
  objc::instance_dispose(self);
}
Id url_path(Id self, Sel) {
  const UrlState& u = url_of(self);
  if (u.file) return string_utf8(u.text);
  const std::size_t scheme = u.text.find("://");
  const std::size_t slash = scheme == std::string::npos ? std::string::npos : u.text.find('/', scheme + 3);
  return string_utf8(slash == std::string::npos ? "" : decode_path(u.text.substr(slash)));
}
Id url_absolute_string(Id self, Sel) {
  const UrlState& u = url_of(self);
  return string_utf8(u.file ? "file://" + encode_path(u.text) : u.text);
}
Id url_last_component(Id self, Sel) { return string_utf8(std::filesystem::path(url_of(self).text).filename().string()); }
Id url_extension(Id self, Sel) {
  std::string ext = std::filesystem::path(url_of(self).text).extension().string();
  return string_utf8(ext.empty() ? ext : ext.substr(1));
}
bool url_is_file(Id self, Sel) { return url_of(self).file; }
Id url_scheme(Id self, Sel) {
  const UrlState& u = url_of(self);
  if (u.file) return string_utf8("file");
  const std::size_t colon = u.text.find(':');
  return colon == std::string::npos ? nullptr : string_utf8(u.text.substr(0, colon));
}
Id url_append(Id self, Sel, Id component) {
  const UrlState& u = url_of(self);
  return keep(url_make(objc::class_of(self), u.text + (u.text.ends_with('/') ? "" : "/") + utf8_of(component), u.file));
}
Id url_delete_last(Id self, Sel) {
  const UrlState& u = url_of(self);
  return keep(url_make(objc::class_of(self), std::filesystem::path(u.text).parent_path().string(), u.file));
}
Id url_description(Id self, Sel) { return url_absolute_string(self, nullptr); }
bool url_is_equal(Id self, Sel, Id other) {
  if (other == nullptr || !is_kind(other, g_classes.url)) return false;
  return url_of(self).text == url_of(other).text && url_of(self).file == url_of(other).file;
}
std::uint64_t url_hash(Id self, Sel) { return std::hash<std::string>{}(url_of(self).text); }
Id url_copy(Id self, Sel, void*) { return objc::retain(self); }

Id url_resource_values(Id self, Sel, Id keys, Id* error) {
  if (error != nullptr) *error = nullptr;
  std::vector<std::pair<Id, Id>> entries;
  struct statvfs fs {};
  const bool ok = statvfs(url_of(self).text.c_str(), &fs) == 0;
  if (const auto* list = array_items(keys); list != nullptr && ok) {
    for (Id key : *list) entries.emplace_back(key, number_integer(static_cast<std::int64_t>(fs.f_bavail) * static_cast<std::int64_t>(fs.f_frsize)));
  }
  return dictionary_from(entries);
}
bool url_get_resource(Id self, Sel, Id* out, Id key, Id* error) {
  Id values = url_resource_values(self, nullptr, array_from({key}), error);
  *out = msg(values, "objectForKey:", key);
  return *out != nullptr;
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

std::string info_path(const BundleState& b) {
  const std::string contents = b.path + "/Contents/Info.plist";
  return access(contents.c_str(), F_OK) == 0 ? contents : b.path + "/Info.plist";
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
Id bundle_resource_path(Id self, Sel) { return string_utf8(bundle_of(self).path + "/Contents/Resources"); }
Id bundle_frameworks_path(Id self, Sel) { return string_utf8(bundle_of(self).path + "/Contents/Frameworks"); }
Id bundle_executable_path(Id self, Sel) {
  const BundleState& b = bundle_of(self);
  Id name = bundle_info_object(self, nullptr, constant_string("CFBundleExecutable"));
  if (name != nullptr) return string_utf8(b.path + "/Contents/MacOS/" + utf8_of(name));
  std::error_code ec;
  const auto exe = std::filesystem::read_symlink("/proc/self/exe", ec);
  return ec ? nullptr : string_utf8(exe.string());
}
Id file_url(Id, Id path) { return path == nullptr ? nullptr : url_file_path(g_classes.url, nullptr, path); }
Id bundle_url(Id self, Sel) { return file_url(self, bundle_path(self, nullptr)); }
Id bundle_resource_url(Id self, Sel) { return file_url(self, bundle_resource_path(self, nullptr)); }
Id bundle_frameworks_url(Id self, Sel) { return file_url(self, bundle_frameworks_path(self, nullptr)); }
Id bundle_executable_url(Id self, Sel) { return file_url(self, bundle_executable_path(self, nullptr)); }
Id bundle_path_for(Id self, Sel, Id name, Id type) {
  std::string path = bundle_of(self).path + "/Contents/Resources/" + utf8_of(name);
  if (type != nullptr) path += "." + utf8_of(type);
  return access(path.c_str(), F_OK) == 0 ? string_utf8(path) : nullptr;
}
Id bundle_url_for(Id self, Sel, Id name, Id type) {
  Id path = bundle_path_for(self, nullptr, name, type);
  return path == nullptr ? nullptr : url_file_path(g_classes.url, nullptr, path);
}
Id bundle_localized(Id, Sel, Id key, Id value, Id) { return value != nullptr && utf8_of(value).size() > 0 ? value : key; }
Id bundle_main(Class cls, Sel) {
  static Id instance = nullptr;
  static std::string path;
  const std::string root = main_bundle_root();
  if (instance == nullptr || path != root) {
    path = root;
    instance = bundle_make(cls, root);
  }
  return instance;
}
Id bundle_with_path(Class cls, Sel, Id path) {
  if (path == nullptr) return nullptr;
  const std::string text = absolute_path(utf8_of(path));
  return access(text.c_str(), F_OK) == 0 ? keep(bundle_make(cls, text)) : nullptr;
}
Id bundle_with_url(Class cls, Sel, Id url) { return url == nullptr ? nullptr : bundle_with_path(cls, nullptr, msg(url, "path")); }
Id bundle_init_path(Id self, Sel, Id path) {
  state_slot(self) = new BundleState{absolute_path(utf8_of(path))};
  return self;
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

Id parse_plist(std::string_view xml) {
  PlistReader reader{xml};
  std::string name = reader.tag();
  while (!name.empty() && name != "plist") name = reader.tag();
  return name.empty() ? nullptr : reader.value(reader.tag());
}

Id url_from_path(const std::string& path) { return keep(url_make(g_classes.url, path, true)); }

void define_bundle() {
  Class root = &objc::g_nsobject_class;
  g_classes.url = Builder("NSURL", root)
                      .ivar("_impl")
                      .cmethod("fileURLWithPath:", url_file_path)
                      .cmethod("fileURLWithPath:isDirectory:", url_file_path_dir)
                      .cmethod("URLWithString:", url_with_string)
                      .method("initFileURLWithPath:", url_init_file_path)
                      .method("initWithString:", url_init_string)
                      .method("path", url_path)
                      .method("relativePath", url_path)
                      .method("absoluteString", url_absolute_string)
                      .method("lastPathComponent", url_last_component)
                      .method("pathExtension", url_extension)
                      .method("isFileURL", url_is_file)
                      .method("scheme", url_scheme)
                      .method("URLByAppendingPathComponent:", url_append)
                      .method("URLByDeletingLastPathComponent", url_delete_last)
                      .method("resourceValuesForKeys:error:", url_resource_values)
                      .method("getResourceValue:forKey:error:", url_get_resource)
                      .method("description", url_description)
                      .method("isEqual:", url_is_equal)
                      .method("hash", url_hash)
                      .method("copyWithZone:", url_copy)
                      .method("dealloc", url_dealloc)
                      .finish();
  g_classes.bundle = Builder("NSBundle", root)
                         .ivar("_impl")
                         .cmethod("mainBundle", bundle_main)
                         .cmethod("bundleWithPath:", bundle_with_path)
                         .cmethod("bundleWithURL:", bundle_with_url)
                         .method("initWithPath:", bundle_init_path)
                         .method("bundlePath", bundle_path)
                         .method("bundleURL", bundle_url)
                         .method("resourcePath", bundle_resource_path)
                         .method("resourceURL", bundle_resource_url)
                         .method("privateFrameworksPath", bundle_frameworks_path)
                         .method("privateFrameworksURL", bundle_frameworks_url)
                         .method("executablePath", bundle_executable_path)
                         .method("executableURL", bundle_executable_url)
                         .method("infoDictionary", bundle_info)
                         .method("bundleIdentifier", bundle_identifier)
                         .method("objectForInfoDictionaryKey:", bundle_info_object)
                         .method("pathForResource:ofType:", bundle_path_for)
                         .method("URLForResource:withExtension:", bundle_url_for)
                         .method("localizedStringForKey:value:table:", bundle_localized)
                         .method("dealloc", bundle_dealloc)
                         .finish();
}

}  // namespace nightcap::darwin::fnd
