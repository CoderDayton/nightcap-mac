// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// NSTask, NSPredicate, NSDistributedNotificationCenter, NSKeyedArchiver and
// NSKeyedUnarchiver (property-list graphs), NSAppleEventManager and
// NSBackgroundActivityScheduler.

#include <sys/wait.h>

#include <atomic>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "fnd.h"
#include "fnd_url.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/dispatch.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libsystem.h"

namespace nightcap::darwin::fnd {
namespace {

Class g_task, g_predicate, g_dnc, g_archiver, g_unarchiver, g_apple_event, g_apple_events, g_scheduler;

std::mutex g_relaunch_lock;
std::string g_relaunch_executable;
RelaunchHandler g_relaunch_handler = nullptr;

bool same_file(const std::string& a, const std::string& b) {
    std::error_code error;
    return std::filesystem::weakly_canonical(a, error) == std::filesystem::weakly_canonical(b, error);
}

bool relaunch_taken(const std::string& path, const std::vector<std::string>& arguments) {
    RelaunchHandler handler = nullptr;
    {
        const std::lock_guard guard(g_relaunch_lock);
        if (g_relaunch_handler == nullptr || !same_file(path, g_relaunch_executable)) return false;
        handler = g_relaunch_handler;
    }
    return handler(arguments);
}

// The Mac's `open <file>` and `open -R <file>`, which this desktop has no program for.
std::optional<bool> opened_by_desktop(const std::string& path, const std::vector<std::string>& arguments) {
    const FileHandler handler = file_handler();
    if (handler == nullptr || path != "/usr/bin/open") return std::nullopt;
    const bool show = arguments.size() == 2 && arguments[0] == "-R";
    if ((!show && arguments.size() != 1) || !arguments.back().starts_with('/')) return std::nullopt;
    return handler(show ? FileRequest::kShowInFolder : FileRequest::kOpen, arguments.back());
}

Id retained(Id object) { return object != nullptr ? objc::retain(object) : nullptr; }
void replace(Id& slot, Id value) {
    Id old = slot;
    slot = retained(value);
    if (old != nullptr) objc::release(old);
}

struct TaskState {
    std::string path;
    Id arguments = nullptr, environment = nullptr, directory = nullptr;
    Id input = nullptr, output = nullptr, error = nullptr;
    void* handler = nullptr;
    std::atomic<pid_t> pid{0};
    std::atomic<bool> running{false};
    std::atomic<int> status{0};
    std::atomic<int> reason{1};
    std::mutex mutex;
    std::thread waiter;
};

TaskState& task_of(Id self) { return *state<TaskState>(self); }

Id task_init(Id self, Sel) {
    state_slot(self) = new TaskState;
    return self;
}
void task_set_path(Id self, Sel, Id path) { task_of(self).path = path != nullptr ? utf8_of(path) : std::string(); }
void task_set_url(Id self, Sel, Id url) {
    task_of(self).path = url != nullptr ? utf8_of(msg(url, "path")) : std::string();
}
Id task_path(Id self, Sel) { return string_utf8(task_of(self).path); }
void task_set_arguments(Id self, Sel, Id arguments) { replace(task_of(self).arguments, arguments); }
Id task_arguments(Id self, Sel) { return task_of(self).arguments; }
void task_set_environment(Id self, Sel, Id environment) { replace(task_of(self).environment, environment); }
Id task_environment(Id self, Sel) { return task_of(self).environment; }
void task_set_directory(Id self, Sel, Id directory) { replace(task_of(self).directory, directory); }
void task_set_directory_url(Id self, Sel, Id url) {
    replace(task_of(self).directory, url != nullptr ? msg(url, "path") : nullptr);
}
void task_set_input(Id self, Sel, Id handle) { replace(task_of(self).input, handle); }
void task_set_output(Id self, Sel, Id handle) { replace(task_of(self).output, handle); }
void task_set_error(Id self, Sel, Id handle) { replace(task_of(self).error, handle); }
void task_set_handler(Id self, Sel, const void* block) {
    TaskState& t = task_of(self);
    if (t.handler != nullptr) block_release(t.handler);
    t.handler = block != nullptr ? block_copy(block) : nullptr;
}

int fd_of(Id handle) {
    if (handle == nullptr || objc::class_of(handle) != objc::class_named("NSFileHandle")) return -1;
    return msg<int>(handle, "fileDescriptor");
}

bool task_start(Id self, std::string& problem) {
    TaskState& t = task_of(self);
    if (t.running) {
        problem = "task already launched";
        return false;
    }
    SpawnRequest request;
    request.program = t.path;
    request.arguments.push_back(t.path);
    if (const auto* args = array_items(t.arguments)) {
        for (Id a : *args) request.arguments.push_back(utf8_of(a));
    }
    const std::vector<std::string> arguments(request.arguments.begin() + 1, request.arguments.end());
    std::optional<bool> done = opened_by_desktop(t.path, arguments);
    if (!done && relaunch_taken(t.path, arguments)) done = true;
    if (done) {
        t.status = *done ? 0 : 1;
        t.reason = 1;
        if (t.handler != nullptr) call_block<void, Id>(t.handler, self);
        return true;
    }
    if (t.environment != nullptr) {
        if (const auto* keys = array_items(msg(t.environment, "allKeys"))) {
            for (Id k : *keys)
                request.environment.push_back(utf8_of(k) + "=" + utf8_of(msg(t.environment, "objectForKey:", k)));
        }
    }
    if (t.directory != nullptr) request.directory = utf8_of(t.directory);
    request.input_fd = fd_of(t.input);
    request.output_fd = fd_of(t.output);
    request.error_fd = fd_of(t.error);
    pid_t pid = 0;
    if (const int error = spawn_process(request, &pid)) {
        problem = std::string("could not start ") + t.path + ": " + std::strerror(error);
        return false;
    }
    t.pid = pid;
    t.running = true;
    objc::retain(self);
    t.waiter = std::thread([self, pid] {
        attach_thread();
        TaskState& state = task_of(self);
        int status = 0;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        state.reason = WIFSIGNALED(status) ? 2 : 1;
        state.status = WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status);
        state.running = false;
        if (state.handler != nullptr) call_block<void, Id>(state.handler, self);
        objc::release(self);
    });
    return true;
}

void task_launch(Id self, Sel) {
    std::string problem;
    if (!task_start(self, problem)) raise("NSInvalidArgumentException", "%s", problem.c_str());
}
bool task_launch_error(Id self, Sel, Id* error) {
    std::string problem;
    if (task_start(self, problem)) return true;
    if (error != nullptr) {
        Id info = dictionary_from({{constant_string("NSLocalizedDescription"), string_utf8(problem)}});
        *error = msg(as_id(objc::class_named("NSError")),
                     "errorWithDomain:code:userInfo:", string_utf8("NSCocoaErrorDomain"), 4, info);
    }
    return false;
}
Id task_launched(Class cls, Sel, Id path, Id arguments) {
    Id task = task_init(make_instance(cls), nullptr);
    task_set_path(task, nullptr, path);
    task_set_arguments(task, nullptr, arguments);
    std::string problem;
    // Studio takes any task for a started one, its installer included.
    if (!task_start(task, problem) && host_displays()) {
        objc::release(task);
        return nullptr;
    }
    return keep(task);
}
void task_wait(Id self, Sel) {
    TaskState& t = task_of(self);
    if (t.waiter.joinable()) {
        std::lock_guard lock(t.mutex);
        if (t.waiter.joinable()) t.waiter.join();
    }
}
void task_terminate(Id self, Sel) {
    if (task_of(self).running) kill(task_of(self).pid, SIGTERM);
}
bool task_is_running(Id self, Sel) { return task_of(self).running; }
std::int32_t task_status(Id self, Sel) { return task_of(self).status; }
std::int64_t task_reason(Id self, Sel) { return task_of(self).reason; }
std::int32_t task_pid(Id self, Sel) { return task_of(self).pid; }
void task_dealloc(Id self, Sel) {
    if (auto* t = state<TaskState>(self)) {
        if (t->waiter.joinable()) t->waiter.detach();
        for (Id* slot : {&t->arguments, &t->environment, &t->directory, &t->input, &t->output, &t->error}) {
            if (*slot != nullptr) objc::release(*slot);
        }
        if (t->handler != nullptr) block_release(t->handler);
        delete t;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

struct PredicateState {
    void* block = nullptr;
};

PredicateState& predicate_of(Id self) { return *state<PredicateState>(self); }

Id predicate_with_block(Class cls, Sel, const void* block) {
    Id self = make_instance(cls);
    state_slot(self) = new PredicateState{block_copy(block)};
    return keep(self);
}
bool predicate_evaluate_with(Id self, Sel, Id object, Id variables) {
    return call_block<bool, Id, Id>(predicate_of(self).block, object, variables);
}
bool predicate_evaluate(Id self, Sel, Id object) { return predicate_evaluate_with(self, nullptr, object, nullptr); }
Id predicate_copy(Id self, Sel, void*) { return objc::retain(self); }
void predicate_dealloc(Id self, Sel) {
    if (auto* p = state<PredicateState>(self)) {
        block_release(p->block);
        delete p;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

Id array_filtered(Id self, Sel, Id predicate) {
    std::vector<Id> out;
    if (const auto* items = array_items(self)) {
        for (Id item : *items) {
            if (predicate_evaluate_with(predicate, nullptr, item, nullptr)) out.push_back(item);
        }
    }
    return array_from(out);
}
Id set_filtered(Id self, Sel, Id predicate) {
    Id all = msg(self, "allObjects");
    Id kept = array_filtered(all, nullptr, predicate);
    return cmsg(g_classes.set, "setWithArray:", kept);
}

Id dnc_default(Class cls, Sel) {
    static Id instance = msg(make_instance(cls), "init");
    return instance;
}
void dnc_post_immediate(Id self, Sel, Id name, Id object, Id info, bool) {
    msg<void>(self, "postNotificationName:object:userInfo:", name, object, info);
}
void dnc_add(Id self, Sel, Id observer, Sel selector, Id name, Id object, std::uint64_t) {
    msg<void>(self, "addObserver:selector:name:object:", observer, selector, name, object);
}

// A keyed archive is an XML property list holding $archiver, $version, $top and
// $objects. Only property-list classes are archived, each as a class record.

void append_escaped(std::string& out, const std::string& text) {
    for (const char c : text) {
        if (c == '<')
            out += "&lt;";
        else if (c == '>')
            out += "&gt;";
        else if (c == '&')
            out += "&amp;";
        else
            out += c;
    }
}

struct Archive {
    std::vector<std::string> objects;
    std::map<std::string, int> classes;
    bool ok = true;

    int add(std::string xml) {
        objects.push_back(std::move(xml));
        return static_cast<int>(objects.size()) - 1;
    }
    static std::string uid(int n) {
        return "<dict><key>CF$UID</key><integer>" + std::to_string(n) + "</integer></dict>";
    }
    int class_record(const std::string& name, const std::string& chain) {
        auto it = classes.find(name);
        if (it != classes.end()) return it->second;
        const int index = add("<dict><key>$classname</key><string>" + name + "</string><key>$classes</key><array>" +
                              chain + "</array></dict>");
        classes[name] = index;
        return index;
    }
    int encode(Id object) {
        if (object == nullptr) return 0;
        std::string xml;
        if (is_kind(object, g_classes.string)) {
            xml = "<string>";
            append_escaped(xml, utf8_of(object));
            return add(xml + "</string>");
        }
        if (is_kind(object, g_classes.number)) {
            const char* type = msg<const char*>(object, "objCType");
            if (type != nullptr && (type[0] == 'd' || type[0] == 'f'))
                return add("<real>" + std::to_string(msg<double>(object, "doubleValue")) + "</real>");
            if (type != nullptr && type[0] == 'c') return add(msg<bool>(object, "boolValue") ? "<true/>" : "<false/>");
            return add("<integer>" + std::to_string(msg<std::int64_t>(object, "longLongValue")) + "</integer>");
        }
        if (is_kind(object, g_classes.array)) {
            std::string refs;
            const int cls = class_record("NSArray", "<string>NSArray</string><string>NSObject</string>");
            if (const auto* items = array_items(object)) {
                for (Id item : *items) refs += uid(encode(item));
            }
            return add("<dict><key>NS.objects</key><array>" + refs + "</array><key>$class</key>" + uid(cls) +
                       "</dict>");
        }
        if (is_kind(object, g_classes.dictionary)) {
            std::string keys, values;
            const int cls = class_record("NSDictionary", "<string>NSDictionary</string><string>NSObject</string>");
            if (const auto* list = array_items(msg(object, "allKeys"))) {
                for (Id key : *list) {
                    keys += uid(encode(key));
                    values += uid(encode(msg(object, "objectForKey:", key)));
                }
            }
            return add("<dict><key>NS.keys</key><array>" + keys + "</array><key>NS.objects</key><array>" + values +
                       "</array><key>$class</key>" + uid(cls) + "</dict>");
        }
        if (is_kind(object, g_classes.data)) {
            const std::string_view bytes = data_view(object);
            static const char* table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            std::string encoded;
            for (std::size_t i = 0; i < bytes.size(); i += 3) {
                const std::uint32_t chunk = (static_cast<unsigned char>(bytes[i]) << 16) |
                                            (i + 1 < bytes.size() ? static_cast<unsigned char>(bytes[i + 1]) << 8 : 0) |
                                            (i + 2 < bytes.size() ? static_cast<unsigned char>(bytes[i + 2]) : 0);
                encoded += table[(chunk >> 18) & 63];
                encoded += table[(chunk >> 12) & 63];
                encoded += i + 1 < bytes.size() ? table[(chunk >> 6) & 63] : '=';
                encoded += i + 2 < bytes.size() ? table[chunk & 63] : '=';
            }
            return add("<data>" + encoded + "</data>");
        }
        ok = false;
        return 0;
    }
};

Id archiver_archived(Class, Sel, Id root, bool, Id* error) {
    Archive archive;
    archive.add("<string>$null</string>");
    const int top = archive.encode(root);
    if (!archive.ok) {
        if (error != nullptr) {
            Id info = dictionary_from(
                {{constant_string("NSLocalizedDescription"), string_utf8("object cannot be archived")}});
            *error = msg(as_id(objc::class_named("NSError")),
                         "errorWithDomain:code:userInfo:", string_utf8("NSCocoaErrorDomain"), 4866, info);
        }
        return nullptr;
    }
    std::string xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist "
        "version=\"1.0\"><dict><key>$archiver</key><string>NSKeyedArchiver</string>"
        "<key>$version</key><integer>100000</integer><key>$top</key><dict><key>root</key>" +
        Archive::uid(top) + "</dict><key>$objects</key><array>";
    for (const std::string& object : archive.objects) xml += object;
    xml += "</array></dict></plist>";
    return data_from(xml.data(), xml.size());
}

Id unarchive_object(Id objects, Id reference, int depth) {
    if (depth > 64 || reference == nullptr) return nullptr;
    Id uid = msg(reference, "objectForKey:", constant_string("CF$UID"));
    if (uid == nullptr) return reference;
    const auto index = static_cast<std::uint64_t>(msg<std::int64_t>(uid, "longLongValue"));
    const auto* list = array_items(objects);
    if (list == nullptr || index >= list->size() || index == 0) return nullptr;
    Id object = (*list)[index];
    if (!is_kind(object, g_classes.dictionary)) return object;
    Id cls = msg(object, "objectForKey:", constant_string("$class"));
    if (cls == nullptr) return object;
    Id record = unarchive_object(objects, cls, depth + 1);
    const std::string name = utf8_of(msg(record, "objectForKey:", constant_string("$classname")));
    Id items = msg(object, "objectForKey:", constant_string("NS.objects"));
    std::vector<Id> values;
    if (const auto* refs = array_items(items)) {
        for (Id ref : *refs) values.push_back(unarchive_object(objects, ref, depth + 1));
    }
    if (name == "NSArray" || name == "NSMutableArray") return array_from(values);
    if (name == "NSDictionary" || name == "NSMutableDictionary") {
        std::vector<std::pair<Id, Id>> entries;
        if (const auto* refs = array_items(msg(object, "objectForKey:", constant_string("NS.keys")))) {
            for (std::size_t i = 0; i < refs->size() && i < values.size(); ++i) {
                entries.emplace_back(unarchive_object(objects, (*refs)[i], depth + 1), values[i]);
            }
        }
        return dictionary_from(entries);
    }
    return nullptr;
}

Id unarchiver_object(Class, Sel, Id, Id data, Id* error) {
    if (error != nullptr) *error = nullptr;
    Id root = nullptr;
    if (data != nullptr) {
        Id plist = parse_plist(data_view(data));
        if (plist != nullptr && is_kind(plist, g_classes.dictionary)) {
            Id top = msg(plist, "objectForKey:", constant_string("$top"));
            root = unarchive_object(msg(plist, "objectForKey:", constant_string("$objects")),
                                    top != nullptr ? msg(top, "objectForKey:", constant_string("root")) : nullptr, 0);
        }
    }
    if (root == nullptr && error != nullptr) {
        Id info =
            dictionary_from({{constant_string("NSLocalizedDescription"), string_utf8("data is not a valid archive")}});
        *error = msg(as_id(objc::class_named("NSError")),
                     "errorWithDomain:code:userInfo:", string_utf8("NSCocoaErrorDomain"), 4864, info);
    }
    return root;
}

Id apple_events_shared(Class cls, Sel) {
    static Id instance = make_instance(cls);
    return instance;
}

constexpr std::uint32_t kGetUrl = 0x4755524c;        // 'GURL', the class and the ID
constexpr std::uint32_t kDirectObject = 0x2d2d2d2d;  // '----'
struct UrlHandler {
    Id target = nullptr;
    Sel action = nullptr;
} g_url_handler;

void apple_events_set_handler(Id, Sel, Id target, Sel action, std::uint32_t event_class, std::uint32_t event) {
    if (event_class == kGetUrl && event == kGetUrl) g_url_handler = {target, action};
}
void apple_events_remove_handler(Id, Sel, std::uint32_t event_class, std::uint32_t event) {
    if (event_class == kGetUrl && event == kGetUrl) g_url_handler = {};
}

// Stands for both the event and its one parameter.
Id url_event(std::string_view url) {
    Id self = make_instance(g_apple_event);
    state_slot(self) = new std::string(url);
    return keep(self);
}
Id apple_event_param(Id self, Sel, std::uint32_t keyword) {
    return keyword == kDirectObject && !state<std::string>(self)->empty() ? self : nullptr;
}
Id apple_event_string(Id self, Sel) { return string_utf8(*state<std::string>(self)); }
void apple_event_dealloc(Id self, Sel) {
    delete state<std::string>(self);
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}
Id apple_events_current(Id, Sel) { return nullptr; }

Id scheduler_init(Id self, Sel, Id) { return self; }
void scheduler_noop(Id, Sel) {}
void scheduler_set_bool(Id, Sel, bool) {}
void scheduler_set_double(Id, Sel, double) {}
void scheduler_schedule(Id, Sel, const void*) {}
std::int64_t scheduler_qos(Id, Sel) { return 0; }
void scheduler_set_int(Id, Sel, std::int64_t) {}

}  // namespace

bool takes_url_events() { return g_url_handler.target != nullptr && g_url_handler.action != nullptr; }

void send_url_event(std::string_view url) {
    if (!takes_url_events()) return;
    objc::send<void>(g_url_handler.target, g_url_handler.action, url_event(url), url_event({}));
}

void define_tasks() {
    Class root = &objc::g_nsobject_class;
    g_task = Builder("NSTask", root)
                 .ivar("_impl")
                 .cmethod("launchedTaskWithLaunchPath:arguments:", task_launched)
                 .method("init", task_init)
                 .method("setLaunchPath:", task_set_path)
                 .method("setExecutableURL:", task_set_url)
                 .method("launchPath", task_path)
                 .method("setArguments:", task_set_arguments)
                 .method("arguments", task_arguments)
                 .method("setEnvironment:", task_set_environment)
                 .method("environment", task_environment)
                 .method("setCurrentDirectoryPath:", task_set_directory)
                 .method("setCurrentDirectoryURL:", task_set_directory_url)
                 .method("setStandardInput:", task_set_input)
                 .method("setStandardOutput:", task_set_output)
                 .method("setStandardError:", task_set_error)
                 .method("setTerminationHandler:", task_set_handler)
                 .method("launch", task_launch)
                 .method("launchAndReturnError:", task_launch_error)
                 .method("waitUntilExit", task_wait)
                 .method("terminate", task_terminate)
                 .method("isRunning", task_is_running)
                 .method("terminationStatus", task_status)
                 .method("terminationReason", task_reason)
                 .method("processIdentifier", task_pid)
                 .method("dealloc", task_dealloc)
                 .finish();
    g_predicate = Builder("NSPredicate", root)
                      .ivar("_impl")
                      .cmethod("predicateWithBlock:", predicate_with_block)
                      .method("evaluateWithObject:", predicate_evaluate)
                      .method("evaluateWithObject:substitutionVariables:", predicate_evaluate_with)
                      .method("copyWithZone:", predicate_copy)
                      .method("dealloc", predicate_dealloc)
                      .finish();
    objc::class_add_method(g_classes.array, objc::sel_register("filteredArrayUsingPredicate:"),
                           reinterpret_cast<Imp>(array_filtered), encode_method<Id, Id>());
    objc::class_add_method(g_classes.set, objc::sel_register("filteredSetUsingPredicate:"),
                           reinterpret_cast<Imp>(set_filtered), encode_method<Id, Id>());
    g_dnc = Builder("NSDistributedNotificationCenter", g_classes.notification_center)
                .cmethod("defaultCenter", dnc_default)
                .method("postNotificationName:object:userInfo:deliverImmediately:", dnc_post_immediate)
                .method("addObserver:selector:name:object:suspensionBehavior:", dnc_add, "v56@0:8@16:24@32@40Q48")
                .finish();
    g_archiver = Builder("NSKeyedArchiver", root)
                     .cmethod("archivedDataWithRootObject:requiringSecureCoding:error:", archiver_archived)
                     .finish();
    g_unarchiver = Builder("NSKeyedUnarchiver", root)
                       .cmethod("unarchivedObjectOfClass:fromData:error:", unarchiver_object)
                       .finish();
    g_apple_events = Builder("NSAppleEventManager", root)
                         .cmethod("sharedAppleEventManager", apple_events_shared)
                         .method("setEventHandler:andSelector:forEventClass:andEventID:", apple_events_set_handler)
                         .method("removeEventHandlerForEventClass:andEventID:", apple_events_remove_handler)
                         .method("currentAppleEvent", apple_events_current)
                         .finish();
    g_apple_event = Builder("NSAppleEventDescriptor", root)
                        .ivar("_impl")
                        .method("paramDescriptorForKeyword:", apple_event_param)
                        .method("stringValue", apple_event_string)
                        .method("dealloc", apple_event_dealloc)
                        .finish();
    g_scheduler = Builder("NSBackgroundActivityScheduler", root)
                      .method("initWithIdentifier:", scheduler_init)
                      .method("scheduleWithBlock:", scheduler_schedule)
                      .method("invalidate", scheduler_noop)
                      .method("setRepeats:", scheduler_set_bool)
                      .method("setInterval:", scheduler_set_double)
                      .method("setTolerance:", scheduler_set_double)
                      .method("setQualityOfService:", scheduler_set_int)
                      .method("qualityOfService", scheduler_qos)
                      .finish();
}

}  // namespace nightcap::darwin::fnd

namespace nightcap::darwin {

void set_relaunch_handler(std::string executable, RelaunchHandler handler) {
    const std::lock_guard guard(fnd::g_relaunch_lock);
    fnd::g_relaunch_executable = std::move(executable);
    fnd::g_relaunch_handler = handler;
}

}
