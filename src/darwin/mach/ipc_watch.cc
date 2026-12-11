// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ipc_watch.h"

#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <utility>

#include "generated/abi.h"
#include "ipc_port.h"

namespace nightcap::darwin::ipc {
namespace {

// Built in place: a temporary's destructor would take space().mutex while watch() holds it.
struct Watch {
    Watch(std::weak_ptr<Port> p, std::weak_ptr<PortSet> s, int f)
        : port(std::move(p)), set(std::move(s)), fd(f), on_set(!set.expired()) {}
    Watch(const Watch&) = delete;
    Watch& operator=(const Watch&) = delete;
    std::weak_ptr<Port> port;
    std::weak_ptr<PortSet> set;
    int fd;
    bool on_set;
    ~Watch() {
        Lock lock(space().mutex);
        if (const std::shared_ptr<Port> p = port.lock()) std::erase(p->wakers, fd);
        if (const std::shared_ptr<PortSet> s = set.lock()) std::erase(s->wakers, fd);
    }
};

}  // namespace

void wake(const std::vector<int>& eventfds) {
    const std::uint64_t one = 1;
    for (const int fd : eventfds) [[maybe_unused]]
        const ssize_t written = ::write(fd, &one, sizeof one);
}

std::shared_ptr<void> watch(mach::Name name, int eventfd, int& error) {
    Lock lock(space().mutex);
    const Entry* entry = find(name);
    if (entry == nullptr) {
        error = abi::DARWIN_ENOENT;
        return nullptr;
    }
    // Reserve first so a throw leaves no fd registered, and the push can't throw once the Watch exists.
    if (entry->set) {
        entry->set->wakers.reserve(entry->set->wakers.size() + 1);
        std::shared_ptr<void> handle = std::make_shared<Watch>(std::weak_ptr<Port>{}, entry->set, eventfd);
        entry->set->wakers.push_back(eventfd);
        return handle;
    }
    if (!entry->receive) {
        error = abi::DARWIN_ENOTSUP;
        return nullptr;
    }
    entry->port->wakers.reserve(entry->port->wakers.size() + 1);
    std::shared_ptr<void> handle = std::make_shared<Watch>(entry->port, std::weak_ptr<PortSet>{}, eventfd);
    entry->port->wakers.push_back(eventfd);
    return handle;
}

bool vanished(const std::shared_ptr<void>& handle) {
    const auto& w = *static_cast<const Watch*>(handle.get());
    Lock lock(space().mutex);
    if (w.on_set) {
        const std::shared_ptr<PortSet> s = w.set.lock();
        return !s || s->dead;
    }
    const std::shared_ptr<Port> p = w.port.lock();
    return !p || p->dead || !p->in_space;
}

mach::Name ready(mach::Name name) {
    Lock lock(space().mutex);
    const Entry* entry = find(name);
    if (entry == nullptr) return 0;
    if (entry->set) {
        const auto& members = entry->set->members;
        const auto it = std::ranges::find_if(members, [](const auto& p) { return !p->queue.empty(); });
        return it == members.end() ? 0 : (*it)->name;
    }
    return entry->receive && !entry->port->queue.empty() ? name : 0;
}

}  // namespace nightcap::darwin::ipc
