// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QTest>

#include <gtest/gtest.h>

#include <functional>
#include <memory>
#include <vector>

#include "support/scratch.h"
#include "ui/scratch_backend.h"

namespace nightcap::ui::testing {

class BridgeTest : public ::testing::Test {
protected:
    std::filesystem::path root() const { return scratch_.path(); }
    std::filesystem::path config_root() const { return ScratchConfigRoot(root()); }
    std::filesystem::path config_file() const { return config_root() / "config.yaml"; }

    Backend& Start(const std::function<void(BackendOptions&)>& adjust = {}) {
        BackendOptions options = ScratchOptions(root(), audio_);
        if (adjust) adjust(options);
        backend_ = std::make_unique<Backend>(std::move(options));
        backend_->desktop()->set_opener([this](const QUrl& url) {
            opened_.push_back(url);
            return true;
        });
        return *backend_;
    }

    static bool WaitFor(const std::function<bool()>& done, int timeout_ms = 10000) {
        return QTest::qWaitFor(done, timeout_ms);
    }

    test_support::ScratchDir scratch_;
    std::shared_ptr<FakeAudio> audio_ = std::make_shared<FakeAudio>();
    std::vector<QUrl> opened_;
    std::unique_ptr<Backend> backend_;
};

}
