// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>

#include "nightcap/darwin/appkit.h"

namespace nightcap::darwin::testing {

class TestBackends {
public:
    using Make = std::function<std::unique_ptr<appkit::Backend>()>;

    static appkit::Backend* Use(const std::string& name, const Make& make) {
        TestBackends& self = Get();
        if (self.active_ == name) return &appkit_backend();
        std::unique_ptr<appkit::Backend> next;
        if (const auto parked = self.parked_.find(name); parked != self.parked_.end()) {
            next = std::move(parked->second);
            self.parked_.erase(parked);
        } else {
            next = make();
        }
        if (next == nullptr) return nullptr;
        std::unique_ptr<appkit::Backend> previous = set_appkit_backend(std::move(next));
        if (!self.active_.empty()) self.parked_.emplace(self.active_, std::move(previous));
        self.active_ = name;
        return &appkit_backend();
    }

private:
    static TestBackends& Get() {
        static auto* const backends = new TestBackends();
        return *backends;
    }

    std::string active_;
    std::map<std::string, std::unique_ptr<appkit::Backend>> parked_;
};

inline appkit::Backend* SdlTestBackend() {
    return TestBackends::Use("sdl", [] { return appkit::make_sdl_backend(); });
}

}
