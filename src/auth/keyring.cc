// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/auth/keyring.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <exception>
#include <functional>
#include <mutex>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>

#ifdef NIGHTCAP_HAVE_LIBSECRET
#include <libsecret/secret.h>
#endif

#include "nightcap/auth/secure_string.h"

namespace nightcap::auth {
namespace {

constexpr std::string_view kNoAnswer = "the keyring did not answer";

void scrub(Result<std::optional<std::string>>& result) {
    if (result && result->has_value()) wipe(**result);
}
void scrub(Result<void>&) {}
void scrub(Result<bool>&) {}

std::shared_ptr<std::string> wiped_copy(const std::string& secret) {
    return std::shared_ptr<std::string>(new std::string(secret), [](std::string* held) {
        wipe(*held);
        delete held;
    });
}

struct Worker {
    std::mutex mutex;
    std::condition_variable wake;
    std::condition_variable finished;
    std::deque<std::function<void(Keyring&)>> jobs;
    bool started = false;
    bool stopping = false;
    bool unavailable = false;
};

template <typename T>
struct Slot {
    bool done = false;
    bool abandoned = false;
    std::optional<Result<T>> result;
};

void run_worker(const std::shared_ptr<Worker>& worker, const std::shared_ptr<Keyring>& backend) {
    std::unique_lock lock(worker->mutex);
    while (true) {
        worker->wake.wait(lock, [&] { return !worker->jobs.empty() || worker->stopping; });
        if (worker->jobs.empty()) return;
        std::function<void(Keyring&)> job = std::move(worker->jobs.front());
        worker->jobs.pop_front();
        lock.unlock();
        job(*backend);
        job = nullptr;
        lock.lock();
    }
}

class TimedKeyring final : public Keyring {
public:
    TimedKeyring(std::shared_ptr<Keyring> backend, std::chrono::milliseconds timeout,
                 std::chrono::milliseconds unlock_timeout)
        : backend_(std::move(backend)),
          timeout_(timeout),
          unlock_timeout_(unlock_timeout),
          worker_(std::make_shared<Worker>()) {}

    ~TimedKeyring() override {
        {
            const std::lock_guard lock(worker_->mutex);
            worker_->stopping = true;
        }
        worker_->wake.notify_all();
    }

    Result<std::optional<std::string>> lookup(const KeyringSchema& schema, const std::string& key) override {
        if (refused_.load()) return fail(std::string(kKeyringLocked));
        const auto read = [schema, key](Keyring& backend) { return backend.lookup(schema, key); };
        const Result<bool> is_locked = locked(schema, key);
        if (!is_locked) return std::unexpected(is_locked.error());
        if (!*is_locked) return call<std::optional<std::string>>(read, timeout_);
        Result<std::optional<std::string>> found =
            call<std::optional<std::string>>(read, schema.waits_for_unlock ? unlock_timeout_ : timeout_);
        // A dismissed or unanswered prompt reads as nothing found.
        if ((found && !found->has_value()) || (!found && found.error().message == kNoAnswer)) {
            refused_.store(true);
            return fail(std::string(kKeyringLocked));
        }
        return found;
    }

    Result<bool> locked(const KeyringSchema& schema, const std::string& key) override {
        if (refused_.load()) return fail(std::string(kKeyringLocked));
        return call<bool>([schema, key](Keyring& backend) { return backend.locked(schema, key); }, timeout_);
    }

    Result<void> store(const KeyringSchema& schema, const std::string& key, const std::string& label,
                       const std::string& secret) override {
        if (refused_.load()) return fail(std::string(kKeyringLocked));
        return call<void>([schema, key, label, secret = wiped_copy(secret)](
                              Keyring& backend) { return backend.store(schema, key, label, *secret); },
                          timeout_);
    }

    Result<bool> clear(const KeyringSchema& schema, const std::string& key) override {
        if (refused_.load()) return fail(std::string(kKeyringLocked));
        return call<bool>([schema, key](Keyring& backend) { return backend.clear(schema, key); }, timeout_);
    }

private:
    template <typename T, typename Operation>
    static Result<T> guarded(Operation& operation, Keyring& backend) {
        try {
            return operation(backend);
        } catch (const std::exception& error) {
            return fail(std::string("keyring call failed: ") + error.what());
        } catch (...) {
            return fail("keyring call failed");
        }
    }

    template <typename T, typename Operation>
    Result<T> call(Operation operation, std::chrono::milliseconds wait) {
        auto slot = std::make_shared<Slot<T>>();
        std::unique_lock lock(worker_->mutex);
        if (worker_->unavailable) return fail(std::string(kNoAnswer));
        if (!worker_->started) {
            try {
                std::thread([worker = worker_, backend = backend_] { run_worker(worker, backend); }).detach();
            } catch (const std::system_error& error) {
                return fail(std::string("cannot start the keyring thread: ") + error.what());
            }
            worker_->started = true;
        }
        worker_->jobs.push_back([worker = worker_, slot, operation = std::move(operation)](Keyring& backend) mutable {
            {
                const std::lock_guard guard(worker->mutex);
                if (slot->abandoned) return;
            }
            Result<T> result = guarded<T>(operation, backend);
            const std::lock_guard guard(worker->mutex);
            if (slot->abandoned) {
                worker->unavailable = false;
            } else {
                slot->result.emplace(result);
                slot->done = true;
            }
            scrub(result);
            worker->finished.notify_all();
        });
        worker_->wake.notify_one();
        const bool answered =
            worker_->finished.wait_for(lock, wait, [&] { return slot->done || worker_->unavailable; });
        if (!answered || !slot->done) {
            slot->abandoned = true;
            worker_->unavailable = true;
            worker_->finished.notify_all();
            return fail(std::string(kNoAnswer));
        }
        Result<T> out = *slot->result;
        scrub(*slot->result);
        return out;
    }

    std::shared_ptr<Keyring> backend_;
    std::chrono::milliseconds timeout_;
    std::chrono::milliseconds unlock_timeout_;
    std::shared_ptr<Worker> worker_;
    std::atomic<bool> refused_{false};
};

#ifdef NIGHTCAP_HAVE_LIBSECRET
class SecretServiceKeyring final : public Keyring {
public:
    Result<std::optional<std::string>> lookup(const KeyringSchema& schema, const std::string& key) override {
        const SecretSchema native = make_schema(schema);
        GError* error = nullptr;
        gchar* password = secret_password_lookup_sync(&native, nullptr, &error, schema.attribute.c_str(), key.c_str(),
                                                      static_cast<char*>(nullptr));
        if (error != nullptr) {
            if (password != nullptr) secret_password_free(password);
            return fail_with(error);
        }
        if (password == nullptr) return std::optional<std::string>();
        std::optional<std::string> found(std::in_place, password);
        secret_password_free(password);
        return found;
    }

    Result<bool> locked(const KeyringSchema& schema, const std::string& key) override {
        const SecretSchema native = make_schema(schema);
        GError* error = nullptr;
        // Without SECRET_SEARCH_UNLOCK the search never prompts. Items in the portal's file keyring never lock.
        GList* items = secret_password_search_sync(&native, SECRET_SEARCH_ALL, nullptr, &error,
                                                   schema.attribute.c_str(), key.c_str(), static_cast<char*>(nullptr));
        if (error != nullptr) return fail_with(error);
        bool any_locked = false;
        bool any_unlocked = false;
        for (GList* entry = items; entry != nullptr; entry = entry->next) {
            const bool item_locked = SECRET_IS_ITEM(entry->data) && secret_item_get_locked(SECRET_ITEM(entry->data));
            (item_locked ? any_locked : any_unlocked) = true;
        }
        g_list_free_full(items, g_object_unref);
        return any_locked && !any_unlocked;
    }

    Result<void> store(const KeyringSchema& schema, const std::string& key, const std::string& label,
                       const std::string& secret) override {
        const SecretSchema native = make_schema(schema);
        GError* error = nullptr;
        const gboolean stored =
            secret_password_store_sync(&native, SECRET_COLLECTION_DEFAULT, label.c_str(), secret.c_str(), nullptr,
                                       &error, schema.attribute.c_str(), key.c_str(), static_cast<char*>(nullptr));
        if (error != nullptr) return fail_with(error);
        if (!stored) return fail("the keyring refused to store the secret");
        return {};
    }

    Result<bool> clear(const KeyringSchema& schema, const std::string& key) override {
        const SecretSchema native = make_schema(schema);
        GError* error = nullptr;
        const gboolean removed = secret_password_clear_sync(&native, nullptr, &error, schema.attribute.c_str(),
                                                            key.c_str(), static_cast<char*>(nullptr));
        if (error != nullptr) return fail_with(error);
        return removed != FALSE;
    }

private:
    static SecretSchema make_schema(const KeyringSchema& schema) {
        SecretSchema native{};
        native.name = schema.name.c_str();
        native.flags = SECRET_SCHEMA_NONE;
        native.attributes[0].name = schema.attribute.c_str();
        native.attributes[0].type = SECRET_SCHEMA_ATTRIBUTE_STRING;
        return native;
    }

    static std::unexpected<Error> fail_with(GError* error) {
        std::string message = error->message != nullptr ? error->message : "unknown error";
        g_error_free(error);
        return fail("keyring: " + message);
    }
};
#else
class UnbuiltKeyring final : public Keyring {
public:
    Result<std::optional<std::string>> lookup(const KeyringSchema&, const std::string&) override { return unbuilt(); }
    Result<bool> locked(const KeyringSchema&, const std::string&) override { return unbuilt(); }
    Result<void> store(const KeyringSchema&, const std::string&, const std::string&, const std::string&) override {
        return unbuilt();
    }
    Result<bool> clear(const KeyringSchema&, const std::string&) override { return unbuilt(); }

private:
    static std::unexpected<Error> unbuilt() { return fail("built without libsecret"); }
};
#endif

#ifdef NIGHTCAP_HAVE_LIBSECRET
constexpr const char* kSecretsName = "org.freedesktop.secrets";

GVariant* ask_bus(GDBusConnection* bus, const char* method, GVariant* arguments, const GVariantType* reply) {
    GError* error = nullptr;
    GVariant* answer =
        g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                    method, arguments, reply, G_DBUS_CALL_FLAGS_NONE, 2000, nullptr, &error);
    if (error != nullptr) g_error_free(error);
    return answer;
}

bool secrets_owned(GDBusConnection* bus) {
    bool owned = false;
    if (GVariant* owner = ask_bus(bus, "NameHasOwner", g_variant_new("(s)", kSecretsName), G_VARIANT_TYPE("(b)"))) {
        gboolean has_owner = FALSE;
        g_variant_get(owner, "(b)", &has_owner);
        owned = has_owner != FALSE;
        g_variant_unref(owner);
    }
    return owned;
}

GDBusConnection* session_bus() {
    GError* error = nullptr;
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    if (error != nullptr) g_error_free(error);
    return bus;
}

// libsecret's own test for keeping secrets in the app's file keyring through the Secret portal: a
// Flatpak or Snap sandbox and portal version 1 or later. The desktop keyring is then never used.
bool check_secret_portal() {
    if (!g_file_test("/.flatpak-info", G_FILE_TEST_EXISTS) && g_getenv("SNAP_NAME") == nullptr) return false;
    GDBusConnection* bus = session_bus();
    if (bus == nullptr) return false;
    GError* error = nullptr;
    GVariant* answer = g_dbus_connection_call_sync(
        bus, "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.DBus.Properties",
        "Get", g_variant_new("(ss)", "org.freedesktop.portal.Secret", "version"), G_VARIANT_TYPE("(v)"),
        G_DBUS_CALL_FLAGS_NONE, 2000, nullptr, &error);
    g_object_unref(bus);
    if (answer == nullptr) {
        if (error != nullptr) g_error_free(error);
        return false;
    }
    GVariant* version = nullptr;
    g_variant_get(answer, "(v)", &version);
    const bool usable = g_variant_is_of_type(version, G_VARIANT_TYPE_UINT32) && g_variant_get_uint32(version) >= 1;
    g_variant_unref(version);
    g_variant_unref(answer);
    return usable;
}

bool secret_portal_backend() {
    static const bool usable = check_secret_portal();
    return usable;
}

bool probe_secret_service() {
    GDBusConnection* bus = session_bus();
    if (bus == nullptr) return false;
    bool found = secrets_owned(bus);
    if (!found) {
        if (GVariant* names = ask_bus(bus, "ListActivatableNames", nullptr, G_VARIANT_TYPE("(as)"))) {
            GVariantIter* iter = nullptr;
            g_variant_get(names, "(as)", &iter);
            const gchar* name = nullptr;
            while (!found && g_variant_iter_next(iter, "&s", &name)) found = std::string_view(name) == kSecretsName;
            g_variant_iter_free(iter);
            g_variant_unref(names);
        }
    }
    g_object_unref(bus);
    return found;
}
#endif

std::shared_ptr<Keyring> make_desktop_keyring() {
#ifdef NIGHTCAP_HAVE_LIBSECRET
    return make_timed_keyring(std::make_shared<SecretServiceKeyring>(), kKeyringTimeout, kUnlockTimeout);
#else
    return std::make_shared<UnbuiltKeyring>();
#endif
}

}

std::shared_ptr<Keyring> make_timed_keyring(std::shared_ptr<Keyring> backend, std::chrono::milliseconds timeout,
                                            std::chrono::milliseconds unlock_timeout) {
    return std::make_shared<TimedKeyring>(std::move(backend), timeout, unlock_timeout);
}

std::shared_ptr<Keyring> desktop_keyring() {
    static auto* const instance = new std::shared_ptr<Keyring>(make_desktop_keyring());
    return *instance;
}

bool keyring_built() {
#ifdef NIGHTCAP_HAVE_LIBSECRET
    return true;
#else
    return false;
#endif
}

bool secret_service_running() {
#ifdef NIGHTCAP_HAVE_LIBSECRET
    static const bool running = secret_portal_backend() || probe_secret_service();
    return running;
#else
    return false;
#endif
}

bool secret_service_active() {
#ifdef NIGHTCAP_HAVE_LIBSECRET
    if (secret_portal_backend()) return true;
    GDBusConnection* bus = session_bus();
    if (bus == nullptr) return false;
    const bool owned = secrets_owned(bus);
    g_object_unref(bus);
    return owned;
#else
    return false;
#endif
}

bool use_keyring(const char* setting) {
    return setting != nullptr && std::string_view(setting) == "1" && keyring_built() && secret_service_running();
}

}
