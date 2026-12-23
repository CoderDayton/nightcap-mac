// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// NSProcessInfo, NSThread, NSNotificationCenter, NSBundle, NSFileManager
// and NSInputStream.

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "fnd_string.h"
#include "nightcap/darwin/core_pinning.h"
#include "nightcap/darwin/dispatch.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libsystem.h"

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
std::uint64_t process_cores(Id, Sel) {
    return static_cast<std::uint64_t>(ReportedCpus(static_cast<int>(sysconf(_SC_NPROCESSORS_ONLN))));
}
std::int64_t process_thermal(Id, Sel) { return 0; }
bool process_low_power(Id, Sel) { return false; }
struct OSVersion {
    std::int64_t major, minor, patch;
};
OSVersion process_version(Id, Sel) { return {13, 6, 0}; }
Id process_version_string(Id, Sel) { return string_utf8("Version 13.6 (Build 22G120)"); }
bool process_at_least(Id, Sel, OSVersion v) { return v.major < 13 || (v.major == 13 && v.minor <= 6); }

// NSThread.

struct ThreadState {
    Id target = nullptr;
    Id argument = nullptr;
    Sel selector = nullptr;
    std::string name;
    std::atomic<bool> cancelled{false};
    std::atomic<bool> started{false};
    std::atomic<bool> finished{false};
    double priority = 0.5;
    std::uint64_t stack_size = 0;
};

ThreadState& thread_of(Id self) {
    if (state_slot(self) == nullptr) state_slot(self) = new ThreadState;
    return *state<ThreadState>(self);
}

Id& current_thread_slot() {
    thread_local Id current = nullptr;
    return current;
}

Id thread_current(Class cls, Sel) {
    Id& current = current_thread_slot();
    if (current == nullptr) current = make_instance(cls);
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
// The client starts its worker threads before it could ask.
bool thread_is_multithreaded(Class, Sel) { return true; }
void thread_sleep(Class, Sel, double seconds) { std::this_thread::sleep_for(std::chrono::duration<double>(seconds)); }
void thread_sleep_until(Class, Sel, Id date) {
    const double seconds = msg<double>(date, "timeIntervalSinceNow");
    if (seconds > 0) std::this_thread::sleep_for(std::chrono::duration<double>(seconds));
}
Id thread_name(Id self, Sel) { return string_utf8(thread_of(self).name); }
void thread_set_name(Id self, Sel, Id name) { thread_of(self).name = name != nullptr ? utf8_of(name) : std::string(); }

Id thread_init(Id self, Sel, Id target, Sel selector, Id argument) {
    ThreadState& t = thread_of(self);
    t.target = target != nullptr ? objc::retain(target) : nullptr;
    t.argument = argument != nullptr ? objc::retain(argument) : nullptr;
    t.selector = selector;
    return self;
}

void thread_start(Id self, Sel) {
    ThreadState& t = thread_of(self);
    if (t.started.exchange(true)) return;
    objc::retain(self);
    std::thread([self] {
        attach_thread();
        current_thread_slot() = self;
        ThreadState& state = thread_of(self);
        if (state.target != nullptr && state.selector != nullptr) {
            Id pool = cmsg(g_classes.pool, "new");
            objc::send<void>(state.target, state.selector, state.argument);
            msg<void>(pool, "drain");
        }
        state.finished = true;
        current_thread_slot() = nullptr;
        objc::release(self);
    }).detach();
}

void thread_detach(Class cls, Sel, Sel selector, Id target, Id argument) {
    Id thread = make_instance(cls);
    thread_init(thread, nullptr, target, selector, argument);
    thread_start(thread, nullptr);
    objc::release(thread);
}

void thread_cancel(Id self, Sel) { thread_of(self).cancelled = true; }
bool thread_is_cancelled(Id self, Sel) { return thread_of(self).cancelled; }
bool thread_is_executing(Id self, Sel) {
    const ThreadState& t = thread_of(self);
    return t.started && !t.finished;
}
bool thread_is_finished(Id self, Sel) { return thread_of(self).finished; }
double thread_priority(Id self, Sel) { return thread_of(self).priority; }
void thread_set_priority(Id self, Sel, double value) { thread_of(self).priority = value; }
std::uint64_t thread_stack_size(Id self, Sel) { return thread_of(self).stack_size; }
void thread_set_stack_size(Id self, Sel, std::uint64_t value) { thread_of(self).stack_size = value; }
void thread_dealloc(Id self, Sel) {
    if (auto* t = state<ThreadState>(self)) {
        if (t->target != nullptr) objc::release(t->target);
        if (t->argument != nullptr) objc::release(t->argument);
        delete t;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}
Id thread_dictionary(Id self, Sel) {
    static std::mutex lock;
    static Id table = nullptr;
    const std::lock_guard guard(lock);
    if (table == nullptr) table = cmsg(g_classes.mutable_dictionary, "new");
    (void)self;
    return table;
}

// NSNotificationCenter.

// As on macOS, selector observers are held weakly and skipped once freed, and senders are only
// compared, never retained or read: clients pass freed objects and plain pointers.
struct Observer {
    Id key;   // the observer, or the token of a block observer; compared only
    Id weak;  // zeroing weak reference to a selector observer
    Sel selector;
    Id name;
    Id sender;
    const void* block;
    Id queue;
};
struct CenterState {
    std::recursive_mutex lock;
    std::vector<std::unique_ptr<Observer>> observers;
};
struct Delivery {
    Id target;
    Sel selector;
    const void* block;
    Id queue;
};
struct QueuedDelivery {
    const void* block;
    Id notification;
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
Id notification_make_bare(Class cls, Sel, Id name, Id object) {
    return notification_make(cls, nullptr, name, object, nullptr);
}
Id notification_copy(Id self, Sel, void*) { return objc::retain(self); }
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
void observer_free(Observer& o) {
    if (o.block != nullptr) {
        objc::release(o.key);
        block_release(o.block);
    } else {
        objc::weak_store(&o.weak, nullptr);
    }
    objc::release(o.name);
    objc::release(o.queue);
}
template <typename Match>
void center_erase(Id self, Match match) {
    const std::lock_guard guard(center_of(self).lock);
    auto& list = center_of(self).observers;
    std::erase_if(list, [&](const std::unique_ptr<Observer>& o) {
        if (!match(*o)) return false;
        observer_free(*o);
        return true;
    });
}
void center_add(Id self, Sel, Id observer, Sel selector, Id name, Id sender) {
    if (observer == nullptr) return;
    auto entry =
        std::make_unique<Observer>(Observer{observer, nullptr, selector, objc::retain(name), sender, nullptr, nullptr});
    objc::weak_store(&entry->weak, observer);
    const std::lock_guard guard(center_of(self).lock);
    center_of(self).observers.push_back(std::move(entry));
}
Id center_add_block(Id self, Sel, Id name, Id sender, Id queue, const void* block) {
    Id token = make_instance(&objc::g_nsobject_class);
    auto entry = std::make_unique<Observer>(Observer{
        objc::retain(token), nullptr, nullptr, objc::retain(name), sender, block_copy(block), objc::retain(queue)});
    const std::lock_guard guard(center_of(self).lock);
    center_of(self).observers.push_back(std::move(entry));
    return keep(token);
}
void deliver_queued(void* raw) {
    auto* queued = static_cast<QueuedDelivery*>(raw);
    call_block<void>(queued->block, queued->notification);
    block_release(queued->block);
    objc::release(queued->notification);
    delete queued;
}
void center_post(Id self, Sel, Id notification) {
    Id name = msg(notification, "name");
    Id object = msg(notification, "object");
    std::vector<Delivery> targets;
    {
        const std::lock_guard guard(center_of(self).lock);
        auto& list = center_of(self).observers;
        std::erase_if(list, [](const std::unique_ptr<Observer>& o) {
            if (o->block != nullptr || o->weak != nullptr) return false;
            observer_free(*o);
            return true;
        });
        for (const auto& o : list) {
            if (o->name != nullptr && !equal(o->name, name)) continue;
            if (o->sender != nullptr && o->sender != object) continue;
            if (o->block != nullptr) {
                targets.push_back({nullptr, nullptr, block_copy(o->block), objc::retain(o->queue)});
            } else if (Id target = objc::weak_load_retained(&o->weak)) {
                targets.push_back({target, o->selector, nullptr, nullptr});
            }
        }
    }
    // Our operation queues all run on the main queue.
    const bool on_main = thread_is_main(nullptr, nullptr);
    for (const Delivery& d : targets) {
        if (d.block == nullptr) {
            objc::send<void>(d.target, d.selector, notification);
            objc::release(d.target);
        } else if (d.queue != nullptr && !on_main) {
            queue_async_f(main_queue_object(), new QueuedDelivery{d.block, objc::retain(notification)}, deliver_queued);
            objc::release(d.queue);
        } else {
            call_block<void>(d.block, notification);
            block_release(d.block);
            objc::release(d.queue);
        }
    }
}
void center_post_name(Id self, Sel, Id name, Id object) {
    center_post(self, nullptr, notification_make(g_classes.notification, nullptr, name, object, nullptr));
}
void center_post_info(Id self, Sel, Id name, Id object, Id info) {
    center_post(self, nullptr, notification_make(g_classes.notification, nullptr, name, object, info));
}
void center_remove(Id self, Sel, Id observer) {
    if (observer == nullptr) return;
    center_erase(self, [observer](const Observer& o) { return o.key == observer; });
}
void center_remove_named(Id self, Sel, Id observer, Id name, Id sender) {
    if (observer == nullptr) return;
    center_erase(self, [&](const Observer& o) {
        return o.key == observer && (name == nullptr || (o.name != nullptr && equal(o.name, name))) &&
               (sender == nullptr || o.sender == sender);
    });
}

// NSFileManager.

std::mutex g_hidden_lock;
std::vector<std::string> g_hidden_files;  // lexically normal

bool hidden(const char* path) {
    const std::lock_guard guard(g_hidden_lock);
    if (g_hidden_files.empty() || path == nullptr) return false;
    const std::string normal = std::filesystem::path(path).lexically_normal().string();
    return std::find(g_hidden_files.begin(), g_hidden_files.end(), normal) != g_hidden_files.end();
}

Id manager_default(Class cls, Sel) {
    static Id instance = make_instance(cls);
    return instance;
}
bool manager_exists(Id, Sel, Id path) {
    const char* file = utf8_pointer(path);
    return !hidden(file) && access(file, F_OK) == 0;
}
bool manager_exists_dir(Id, Sel, Id path, bool* is_dir) {
    const char* file = utf8_pointer(path);
    struct stat st{};
    if (hidden(file) || stat(file, &st) != 0) return false;
    if (is_dir != nullptr) *is_dir = S_ISDIR(st.st_mode);
    return true;
}
// Symlinks are not followed, as on macOS.
Id manager_attributes(Id, Sel, Id path, Id* error) {
    if (error != nullptr) *error = nullptr;
    const char* file = utf8_pointer(path);
    struct stat st{};
    if (hidden(file) || lstat(file, &st) != 0) {
        // 260 is NSFileReadNoSuchFileError.
        if (error != nullptr) *error = make_nserror("NSCocoaErrorDomain", 260, "The file doesn't exist.");
        return nullptr;
    }
    const char* type = S_ISDIR(st.st_mode)   ? "NSFileTypeDirectory"
                       : S_ISLNK(st.st_mode) ? "NSFileTypeSymbolicLink"
                       : S_ISREG(st.st_mode) ? "NSFileTypeRegular"
                                             : "NSFileTypeUnknown";
    const double modified = static_cast<double>(st.st_mtim.tv_sec) + static_cast<double>(st.st_mtim.tv_nsec) / 1e9;
    return dictionary_from({
        {constant_string("NSFileType"), constant_string(type)},
        {constant_string("NSFileSize"), number_integer(st.st_size)},
        {constant_string("NSFileModificationDate"), cmsg(g_classes.date, "dateWithTimeIntervalSince1970:", modified)},
        {constant_string("NSFilePosixPermissions"), number_integer(st.st_mode & 07777)},
        {constant_string("NSFileReferenceCount"), number_integer(static_cast<std::int64_t>(st.st_nlink))},
        {constant_string("NSFileOwnerAccountID"), number_integer(st.st_uid)},
        {constant_string("NSFileGroupOwnerAccountID"), number_integer(st.st_gid)},
    });
}
bool manager_readable(Id, Sel, Id path) { return access(utf8_pointer(path), R_OK) == 0; }
bool manager_writable(Id, Sel, Id path) { return access(utf8_pointer(path), W_OK) == 0; }
bool manager_executable(Id, Sel, Id path) { return access(utf8_pointer(path), X_OK) == 0; }
bool manager_create_dir(Id, Sel, Id path, bool intermediates, Id, Id* error) {
    if (error != nullptr) *error = nullptr;
    std::error_code ec;
    if (intermediates)
        std::filesystem::create_directories(utf8_pointer(path), ec);
    else
        std::filesystem::create_directory(utf8_pointer(path), ec);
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
    for (const auto& entry : std::filesystem::directory_iterator(utf8_pointer(path), ec))
        names.push_back(string_utf8(entry.path().filename().string()));
    return ec ? nullptr : array_from(names);
}
Id manager_cwd(Id, Sel) {
    char buffer[4096];
    return getcwd(buffer, sizeof buffer) != nullptr ? string_utf8(buffer) : nullptr;
}
Id manager_path_from_bytes(Id, Sel, const char* bytes, std::uint64_t length) {
    return bytes != nullptr ? string_utf8(std::string(bytes, static_cast<std::size_t>(length))) : nullptr;
}

// NSInputStream exists so guest subclasses can sit on it; reads report end of stream.

std::int64_t stream_read(Id, Sel, void*, std::uint64_t) { return 0; }
bool stream_has_bytes(Id, Sel) { return false; }
void stream_noop(Id, Sel) {}
std::int64_t stream_status(Id, Sel) { return 0; }

}  // namespace

std::string main_bundle_root() {
    const std::lock_guard guard(g_bundle_lock);
    if (!g_bundle_path.empty()) return g_bundle_path;
    std::error_code ec;
    const auto exe = std::filesystem::read_symlink("/proc/self/exe", ec);
    return ec ? "/" : exe.parent_path().string();
}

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
    g_classes.process_info =
        Builder("NSProcessInfo", root)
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
                           .ivar("_impl")
                           .cmethod("currentThread", thread_current)
                           .cmethod("detachNewThreadSelector:toTarget:withObject:", thread_detach)
                           .cmethod("mainThread", thread_main)
                           .cmethod("isMainThread", thread_is_main)
                           .cmethod("isMultiThreaded", thread_is_multithreaded)
                           .cmethod("sleepForTimeInterval:", thread_sleep)
                           .cmethod("sleepUntilDate:", thread_sleep_until)
                           .method("isMainThread", thread_instance_is_main)
                           .method("name", thread_name)
                           .method("setName:", thread_set_name)
                           .method("initWithTarget:selector:object:", thread_init)
                           .method("start", thread_start)
                           .method("cancel", thread_cancel)
                           .method("isCancelled", thread_is_cancelled)
                           .method("isExecuting", thread_is_executing)
                           .method("isFinished", thread_is_finished)
                           .method("threadPriority", thread_priority)
                           .method("setThreadPriority:", thread_set_priority)
                           .method("stackSize", thread_stack_size)
                           .method("setStackSize:", thread_set_stack_size)
                           .method("dealloc", thread_dealloc)
                           .method("threadDictionary", thread_dictionary)
                           .finish();
    g_classes.notification = Builder("NSNotification", root)
                                 .ivar("_impl")
                                 .cmethod("notificationWithName:object:", notification_make_bare)
                                 .cmethod("notificationWithName:object:userInfo:", notification_make)
                                 .method("copyWithZone:", notification_copy)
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
    g_classes.file_manager =
        Builder("NSFileManager", root)
            .cmethod("defaultManager", manager_default)
            .method("fileExistsAtPath:", manager_exists)
            .method("fileExistsAtPath:isDirectory:", manager_exists_dir)
            .method("attributesOfItemAtPath:error:", manager_attributes)
            .method("isReadableFileAtPath:", manager_readable)
            .method("isWritableFileAtPath:", manager_writable)
            .method("isExecutableFileAtPath:", manager_executable)
            .method("createDirectoryAtPath:withIntermediateDirectories:attributes:error:", manager_create_dir)
            .method("removeItemAtPath:error:", manager_remove)
            .method("moveItemAtPath:toPath:error:", manager_move)
            .method("copyItemAtPath:toPath:error:", manager_copy)
            .method("contentsOfDirectoryAtPath:error:", manager_contents)
            .method("currentDirectoryPath", manager_cwd)
            .method("stringWithFileSystemRepresentation:length:", manager_path_from_bytes)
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
void set_hidden_files(std::vector<std::string> paths) {
    for (std::string& path : paths) path = std::filesystem::path(path).lexically_normal().string();
    const std::lock_guard guard(fnd::g_hidden_lock);
    fnd::g_hidden_files = std::move(paths);
}
}  // namespace nightcap::darwin
