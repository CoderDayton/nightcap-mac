// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>

struct SDL_Window;

namespace nightcap::window {

struct ImeCaret {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    int cursor = 0;
    bool operator==(const ImeCaret&) const = default;
};

struct ImeIntent {
    std::uint64_t activation = 0;
    std::optional<ImeCaret> caret;
    bool operator==(const ImeIntent&) const = default;
};

enum class ImeVerb : std::uint8_t { kStart, kMove, kStop };

struct ImeStep {
    ImeVerb verb = ImeVerb::kStop;
    ImeCaret caret;
    bool operator==(const ImeStep&) const = default;
};

class ImePlan final {
public:
    void push(const ImeStep& step) { steps_[size_++] = step; }
    const ImeStep* begin() const { return steps_.data(); }
    const ImeStep* end() const { return steps_.data() + size_; }
    std::size_t size() const { return size_; }
    bool empty() const { return size_ == 0; }

private:
    std::array<ImeStep, 2> steps_{};
    std::size_t size_ = 0;
};

ImePlan PlanIme(const ImeIntent& applied, const ImeIntent& wanted, bool remap);

class ImeSink {
public:
    virtual ~ImeSink() = default;
    virtual bool start(const ImeCaret& caret) = 0;
    virtual bool move(const ImeCaret& caret) = 0;
    virtual bool stop() = 0;
};

class ImeBridge final {
public:
    static constexpr ImeCaret kFallbackCaret{0, 0, 1, 1, 0};

    explicit ImeBridge(ImeSink& sink) : sink_(sink) {}
    ~ImeBridge() { Close(); }
    ImeBridge(const ImeBridge&) = delete;
    ImeBridge& operator=(const ImeBridge&) = delete;

    bool Publish(std::optional<ImeCaret> caret);
    bool Reconcile(bool remap = false);
    void Close();

    bool live() const { return applied_.caret.has_value(); }
    const ImeIntent& applied() const { return applied_; }

private:
    ImeSink& sink_;
    mutable std::mutex wanted_guard_;
    ImeIntent wanted_;
    bool closed_ = false;
    ImeIntent applied_;
};

class SdlImeSink final : public ImeSink {
public:
    explicit SdlImeSink(SDL_Window* window) : window_(window) {}
    bool start(const ImeCaret& caret) override;
    bool move(const ImeCaret& caret) override;
    bool stop() override;

private:
    SDL_Window* window_;
};

}
