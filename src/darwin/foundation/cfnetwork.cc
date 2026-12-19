// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "fnd.h"
#include "registry.h"

// CFNetwork's proxy auto-configuration, which fails: no PAC file is ever configured.

namespace nightcap::darwin {
namespace {

using fnd::Id;

constexpr std::int64_t kPacFileError = 308;

using PacCallback = void (*)(void* client, Id proxies, Id error);

struct StreamClientContext {
    long version;
    void* info;
};

struct SourceContext {
    long version;
    void* info;
    const void* (*retain)(const void*);
    void (*release)(const void*);
    void* describe;
    void* equal;
    void* hash;
    void (*schedule)(void*, Id, Id);
    void (*cancel)(void*, Id, Id);
    void (*perform)(void*);
};

struct Pending {
    PacCallback callback;
    void* client;
    bool done = false;
};

const void* pending_retain(const void* info) { return info; }
void pending_release(const void* info) { delete static_cast<const Pending*>(info); }

// The caller runs its loop until this source fires, so it fires as soon as the loop runs.
void pending_perform(void* info) {
    auto* pending = static_cast<Pending*>(info);
    if (pending->done || pending->callback == nullptr) return;
    pending->done = true;
    Id error = fnd::cmsg(objc::class_named("NSError"),
                         "errorWithDomain:code:userInfo:", fnd::constant_string("kCFErrorDomainCFNetwork"),
                         kPacFileError, Id{nullptr});
    pending->callback(pending->client, nullptr, error);
}

Id execute_pac_url(Id, Id, PacCallback callback, const StreamClientContext* context) {
    auto* pending = new Pending{callback, context != nullptr ? context->info : nullptr};
    const SourceContext source_context{0,       pending, &pending_retain, &pending_release, nullptr,
                                       nullptr, nullptr, nullptr,         nullptr,          &pending_perform};
    Id source = fnd::runloop_source_create(0, &source_context);
    fnd::runloop_signal_source(source);
    return source;
}

}  // namespace

void register_proxy_autoconfig(loader::HostLibrary& library) {
    define(library, "_CFNetworkExecuteProxyAutoConfigurationURL", &execute_pac_url);
}

}  // namespace nightcap::darwin
