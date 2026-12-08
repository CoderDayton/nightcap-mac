// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QPointer>

#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <stop_token>
#include <thread>
#include <type_traits>
#include <utility>

namespace nightcap::ui {

enum class OnQuit { kFinish, kCancel };

class Worker : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
    using Id = quint64;

    explicit Worker(QObject* parent = nullptr);
    ~Worker() override;

    bool busy() const;

    template <typename Work, typename Done>
    Id Run(QObject* context, Work work, Done done, OnQuit on_quit = OnQuit::kFinish) {
        using T = std::invoke_result_t<Work&, std::stop_token>;
        auto shared = std::make_shared<std::decay_t<Done>>(std::move(done));
        return Enqueue(
            [this, context = QPointer<QObject>(context), work = std::move(work), shared](std::stop_token stop) mutable {
                auto result = std::make_shared<T>(work(stop));
                Post(context, [shared, result] { (*shared)(std::move(*result)); });
            },
            on_quit);
    }

    static void Post(const QPointer<QObject>& context, std::function<void()> call);

    void Cancel(Id id);
    void Drain();

signals:
    void busyChanged();

private:
    struct Job {
        Id id = 0;
        std::function<void(std::stop_token)> run;
        std::stop_source stop;
        OnQuit on_quit = OnQuit::kFinish;
    };

    Id Enqueue(std::function<void(std::stop_token)> run, OnQuit on_quit);
    void Loop();
    void NotifyBusy();

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::condition_variable idle_;
    std::deque<Job> queue_;
    Job* running_ = nullptr;
    Id next_ = 1;
    bool quitting_ = false;
    std::thread thread_;
};

}
