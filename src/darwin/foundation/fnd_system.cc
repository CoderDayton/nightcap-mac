// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

// NSProcessInfo, NSThread, NSNotificationCenter, NSBundle, NSFileManager
// and NSInputStream.

#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <thread>

#include "fnd_string.h"
#include "nightcap/darwin/dispatch.h"
#include "nightcap/darwin/foundation.h"

extern char** environ;

namespace nightcap::darwin::fnd {
namespace {

std::mutex g_bundle_lock;
std::string g_bundle_path;

// NSProcessInfo.

Id process_shared(Class cls, Sel) {
  static Id instance = make_instance(cls);
  return instance;
}
Id process_arguments(Id, Sel) {
  std::vector<Id> args;
  std::FILE* file = std::fopen("/proc/self/cmdline", "rb");
  if (file != nullptr) {
    std::string text;
    int c;
    while ((c = std::fgetc(file)) != EOF) {
      if (c == 0) {
        args.push_back(string_utf8(text));
        text.clear();
      } else {
        text.push_back(static_cast<char>(c));
      }
    }
    std::fclose(file);
  }
  return array_from(args);
}
Id process_environment(Id, Sel) {
  std::vector<std::pair<Id, Id>> entries;
  for (char** e = environ; e != nullptr && *e != nullptr; ++e) {
    const char* eq = std::strchr(*e, '=');
    if (eq == nullptr) continue;
    entries.emplace_back(string_utf8(std::string(*e, static_cast<std::size_t>(eq - *e))), string_utf8(eq + 1));
  }
  return dictionary_from(entries);
}
Id process_name(Id, Sel) {
  std::error_code ec;
  const auto exe = std::filesystem::read_symlink("/proc/self/exe", ec);
  return string_utf8(ec ? "unknown" : exe.filename().string());
}
std::int32_t process_pid(Id, Sel) { return static_cast<std::int32_t>(getpid()); }
Id process_host(Id, Sel) {
  char name[256] = {};
  gethostname(name, sizeof name - 1);
  return string_utf8(name);
}
Id process_unique(Id, Sel) { return msg(msg(cmsg(g_classes.uuid, "UUID"), "UUIDString"), "copy"); }
double process_uptime(Id, Sel) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
std::uint64_t process_memory(Id, Sel) {
  return static_cast<std::uint64_t>(sysconf(_SC_PHYS_PAGES)) * static_cast<std::uint64_t>(sysconf(_SC_PAGE_SIZE));
}
std::uint64_t process_cores(Id, Sel) { return static_cast<std::uint64_t>(sysconf(_SC_NPROCESSORS_ONLN)); }
std::int64_t process_thermal(Id, Sel) { return 0; }
bool process_low_power(Id, Sel) { return false; }
struct OSVersion {
  std::int64_t major, minor, patch;
};
OSVersion process_version(Id, Sel) { return {13, 6, 0}; }
Id process_version_string(Id, Sel) { return string_utf8("Version 13.6 (Build 22G120)"); }
bool process_at_least(Id, Sel, OSVersion v) { return v.major < 13 || (v.major == 13 && v.minor <= 6); }

// NSThread.

Id thread_current(Class cls, Sel) {
  thread_local Id current = make_instance(cls);
  return current;
}
Id thread_main(Class cls, Sel) {
  static Id main_thread = make_instance(cls);
  return main_thread;
}
bool thread_is_main(Class, Sel) {
  static const auto main_id = std::this_thread::get_id();
  return std::this_thread::get_id() == main_id;
}
bool thread_instance_is_main(Id, Sel) { return thread_is_main(nullptr, nullptr); }
void thread_sleep(Class, Sel, double seconds) { std::this_thread::sleep_for(std::chrono::duration<double>(seconds)); }
void thread_sleep_until(Class, Sel, Id date) {
  const double seconds = msg<double>(date, "timeIntervalSinceNow");
  if (seconds > 0) std::this_thread::sleep_for(std::chrono::duration<double>(seconds));
}
Id thread_name(Id, Sel) { return string_utf8(""); }
void thread_set_name(Id, Sel, Id) {}
Id thread_dictionary(Id self, Sel) {
  static std::mutex lock;
  static Id table = nullptr;
  const std::lock_guard guard(lock);
  if (table == nullptr) table = cmsg(g_classes.mutable_dictionary, "new");
  (void)self;
  return table;
}

// NSNotificationCenter.

struct Observer {
  Id object;
  Sel selector;
  Id name;
  Id sender;
  const void* block;
};
struct CenterState {
  std::recursive_mutex lock;
  std::vector<Observer> observers;
};

Id notification_make(Class cls, Sel, Id name, Id object, Id info) {
  Id self = make_instance(cls);
  state_slot(self) = new std::array<Id, 3>{objc::retain(name), objc::retain(object), objc::retain(info)};
  return keep(self);
}
Id notification_init(Id self, Sel, Id name, Id object, Id info) {
  state_slot(self) = new std::array<Id, 3>{objc::retain(name), objc::retain(object), objc::retain(info)};
  return self;
}
Id notification_name(Id self, Sel) { return (*state<std::array<Id, 3>>(self))[0]; }
Id notification_object(Id self, Sel) { return (*state<std::array<Id, 3>>(self))[1]; }
Id notification_info(Id self, Sel) { return (*state<std::array<Id, 3>>(self))[2]; }
void notification_dealloc(Id self, Sel) {
  if (auto* parts = state<std::array<Id, 3>>(self)) {
    for (Id part : *parts) objc::release(part);
    delete parts;
  }
  objc::instance_dispose(self);
}

CenterState& center_of(Id self) { return *state<CenterState>(self); }
Id center_default(Class cls, Sel) {
  static Id instance = [cls] {
    Id self = make_instance(cls);
    state_slot(self) = new CenterState;
    return self;
  }();
  return instance;
}
Id center_init(Id self, Sel) {
  state_slot(self) = new CenterState;
  return self;
}
void center_add(Id self, Sel, Id observer, Sel selector, Id name, Id sender) {
  const std::lock_guard guard(center_of(self).lock);
  center_of(self).observers.push_back({observer, selector, objc::retain(name), objc::retain(sender), nullptr});
}
Id center_add_block(Id self, Sel, Id name, Id sender, Id, const void* block) {
  const std::lock_guard guard(center_of(self).lock);
  Id token = make_instance(&objc::g_nsobject_class);
  center_of(self).observers.push_back({token, nullptr, objc::retain(name), objc::retain(sender), block_copy(block)});
  return keep(token);
}
void center_post(Id self, Sel, Id notification) {
  Id name = msg(notification, "name");
  Id object = msg(notification, "object");
  std::vector<Observer> targets;
  {
    const std::lock_guard guard(center_of(self).lock);
    for (const Observer& o : center_of(self).observers) {
      if (o.name != nullptr && !equal(o.name, name)) continue;
      if (o.sender != nullptr && o.sender != object) continue;
      targets.push_back(o);
    }
  }
  for (const Observer& o : targets) {
    if (o.block != nullptr) call_block<void>(o.block, notification);
    else objc::send<void>(o.object, o.selector, notification);
  }
}
void center_post_name(Id self, Sel, Id name, Id object) { center_post(self, nullptr, notification_make(g_classes.notification, nullptr, name, object, nullptr)); }
void center_post_info(Id self, Sel, Id name, Id object, Id info) {
  center_post(self, nullptr, notification_make(g_classes.notification, nullptr, name, object, info));
}
void center_remove(Id self, Sel, Id observer) {
  const std::lock_guard guard(center_of(self).lock);
  auto& list = center_of(self).observers;
  for (std::size_t i = list.size(); i-- > 0;) {
    if (list[i].object != observer) continue;
    objc::release(list[i].name);
    objc::release(list[i].sender);
    if (list[i].block != nullptr) block_release(list[i].block);
    list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
  }
}
void center_remove_named(Id self, Sel, Id observer, Id, Id) { center_remove(self, nullptr, observer); }

// NSBundle.

std::string bundle_root() {
  const std::lock_guard guard(g_bundle_lock);
  if (!g_bundle_path.empty()) return g_bundle_path;
  std::error_code ec;
  const auto exe = std::filesystem::read_symlink("/proc/self/exe", ec);
  return ec ? "/" : exe.parent_path().string();
}
Id bundle_main(Class cls, Sel) {
  static Id instance = make_instance(cls);
  return instance;
}
Id bundle_path(Id, Sel) { return string_utf8(bundle_root()); }
Id bundle_resource_path(Id, Sel) { return string_utf8(bundle_root() + "/Contents/Resources"); }
Id bundle_executable_path(Id, Sel) {
  std::error_code ec;
  const auto exe = std::filesystem::read_symlink("/proc/self/exe", ec);
  return string_utf8(ec ? "" : exe.string());
}
Id bundle_info(Id, Sel) { return dictionary_from({}); }
Id bundle_identifier(Id, Sel) { return nullptr; }
Id bundle_info_object(Id, Sel, Id) { return nullptr; }
Id bundle_path_for(Id, Sel, Id name, Id type) {
  std::string path = bundle_root() + "/Contents/Resources/" + utf8_of(name);
  if (type != nullptr) path += "." + utf8_of(type);
  return access(path.c_str(), F_OK) == 0 ? string_utf8(path) : nullptr;
}

// NSFileManager.

Id manager_default(Class cls, Sel) {
  static Id instance = make_instance(cls);
  return instance;
}
bool manager_exists(Id, Sel, Id path) { return access(utf8_pointer(path), F_OK) == 0; }
bool manager_exists_dir(Id, Sel, Id path, bool* is_dir) {
  struct stat st {};
  if (stat(utf8_pointer(path), &st) != 0) return false;
  if (is_dir != nullptr) *is_dir = S_ISDIR(st.st_mode);
  return true;
}
bool manager_readable(Id, Sel, Id path) { return access(utf8_pointer(path), R_OK) == 0; }
bool manager_writable(Id, Sel, Id path) { return access(utf8_pointer(path), W_OK) == 0; }
bool manager_create_dir(Id, Sel, Id path, bool intermediates, Id, Id* error) {
  if (error != nullptr) *error = nullptr;
  std::error_code ec;
  if (intermediates) std::filesystem::create_directories(utf8_pointer(path), ec);
  else std::filesystem::create_directory(utf8_pointer(path), ec);
  return !ec;
}
bool manager_remove(Id, Sel, Id path, Id* error) {
  if (error != nullptr) *error = nullptr;
  std::error_code ec;
  std::filesystem::remove_all(utf8_pointer(path), ec);
  return !ec;
}
bool manager_move(Id, Sel, Id from, Id to, Id* error) {
  if (error != nullptr) *error = nullptr;
  std::error_code ec;
  std::filesystem::rename(utf8_pointer(from), utf8_pointer(to), ec);
  return !ec;
}
bool manager_copy(Id, Sel, Id from, Id to, Id* error) {
  if (error != nullptr) *error = nullptr;
  std::error_code ec;
  std::filesystem::copy(utf8_pointer(from), utf8_pointer(to), std::filesystem::copy_options::recursive, ec);
  return !ec;
}
Id manager_contents(Id, Sel, Id path, Id* error) {
  if (error != nullptr) *error = nullptr;
  std::error_code ec;
  std::vector<Id> names;
  for (const auto& entry : std::filesystem::directory_iterator(utf8_pointer(path), ec)) names.push_back(string_utf8(entry.path().filename().string()));
  return ec ? nullptr : array_from(names);
}
Id manager_cwd(Id, Sel) {
  char buffer[4096];
  return getcwd(buffer, sizeof buffer) != nullptr ? string_utf8(buffer) : nullptr;
}

// NSInputStream exists so guest subclasses can sit on it; reads report end of stream.

std::int64_t stream_read(Id, Sel, void*, std::uint64_t) { return 0; }
bool stream_has_bytes(Id, Sel) { return false; }
void stream_noop(Id, Sel) {}
std::int64_t stream_status(Id, Sel) { return 0; }

}  // namespace

Id search_path(std::int64_t directory) {
  const char* home = std::getenv("HOME");
  const std::string base = home != nullptr ? home : "/tmp";
  switch (directory) {
    case 5: return string_utf8(base + "/Library");
    case 9: return string_utf8(base + "/Documents");
    case 13: return string_utf8(base + "/Library/Caches");
    case 14: return string_utf8(base + "/Library/Application Support");
    default: return string_utf8(base);
  }
}

void define_system() {
  Class root = &objc::g_nsobject_class;
  g_classes.process_info = Builder("NSProcessInfo", root)
                               .cmethod("processInfo", process_shared)
                               .method("arguments", process_arguments)
                               .method("environment", process_environment)
                               .method("processName", process_name)
                               .method("processIdentifier", process_pid)
                               .method("hostName", process_host)
                               .method("globallyUniqueString", process_unique)
                               .method("systemUptime", process_uptime)
                               .method("physicalMemory", process_memory)
                               .method("activeProcessorCount", process_cores)
                               .method("processorCount", process_cores)
                               .method("thermalState", process_thermal)
                               .method("isLowPowerModeEnabled", process_low_power)
                               .method("operatingSystemVersion", process_version, "{_NSOperatingSystemVersion=qqq}16@0:8")
                               .method("operatingSystemVersionString", process_version_string)
                               .method("isOperatingSystemAtLeastVersion:", process_at_least, "c40@0:8{_NSOperatingSystemVersion=qqq}16")
                               .finish();
  g_classes.thread = Builder("NSThread", root)
                         .cmethod("currentThread", thread_current)
                         .cmethod("mainThread", thread_main)
                         .cmethod("isMainThread", thread_is_main)
                         .cmethod("sleepForTimeInterval:", thread_sleep)
                         .cmethod("sleepUntilDate:", thread_sleep_until)
                         .method("isMainThread", thread_instance_is_main)
                         .method("name", thread_name)
                         .method("setName:", thread_set_name)
                         .method("threadDictionary", thread_dictionary)
                         .finish();
  g_classes.notification = Builder("NSNotification", root)
                               .ivar("_impl")
                               .cmethod("notificationWithName:object:userInfo:", notification_make)
                               .method("initWithName:object:userInfo:", notification_init)
                               .method("name", notification_name)
                               .method("object", notification_object)
                               .method("userInfo", notification_info)
                               .method("dealloc", notification_dealloc)
                               .finish();
  g_classes.notification_center = Builder("NSNotificationCenter", root)
                                      .ivar("_impl")
                                      .cmethod("defaultCenter", center_default)
                                      .method("init", center_init)
                                      .method("addObserver:selector:name:object:", center_add, "v48@0:8@16:24@32@40")
                                      .method("addObserverForName:object:queue:usingBlock:", center_add_block)
                                      .method("postNotification:", center_post)
                                      .method("postNotificationName:object:", center_post_name)
                                      .method("postNotificationName:object:userInfo:", center_post_info)
                                      .method("removeObserver:", center_remove)
                                      .method("removeObserver:name:object:", center_remove_named)
                                      .finish();
  g_classes.bundle = Builder("NSBundle", root)
                         .cmethod("mainBundle", bundle_main)
                         .method("bundlePath", bundle_path)
                         .method("resourcePath", bundle_resource_path)
                         .method("executablePath", bundle_executable_path)
                         .method("infoDictionary", bundle_info)
                         .method("bundleIdentifier", bundle_identifier)
                         .method("objectForInfoDictionaryKey:", bundle_info_object)
                         .method("pathForResource:ofType:", bundle_path_for)
                         .finish();
  g_classes.file_manager = Builder("NSFileManager", root)
                               .cmethod("defaultManager", manager_default)
                               .method("fileExistsAtPath:", manager_exists)
                               .method("fileExistsAtPath:isDirectory:", manager_exists_dir)
                               .method("isReadableFileAtPath:", manager_readable)
                               .method("isWritableFileAtPath:", manager_writable)
                               .method("createDirectoryAtPath:withIntermediateDirectories:attributes:error:", manager_create_dir)
                               .method("removeItemAtPath:error:", manager_remove)
                               .method("moveItemAtPath:toPath:error:", manager_move)
                               .method("copyItemAtPath:toPath:error:", manager_copy)
                               .method("contentsOfDirectoryAtPath:error:", manager_contents)
                               .method("currentDirectoryPath", manager_cwd)
                               .finish();
  g_classes.input_stream = Builder("NSInputStream", root)
                               .method("read:maxLength:", stream_read)
                               .method("hasBytesAvailable", stream_has_bytes)
                               .method("open", stream_noop)
                               .method("close", stream_noop)
                               .method("streamStatus", stream_status)
                               .finish();
}

}  // namespace nightcap::darwin::fnd

namespace nightcap::darwin {
void set_main_bundle_path(std::string path) {
  const std::lock_guard guard(fnd::g_bundle_lock);
  fnd::g_bundle_path = std::move(path);
}
}  // namespace nightcap::darwin
