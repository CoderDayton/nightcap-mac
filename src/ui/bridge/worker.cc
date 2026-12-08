// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/worker.h"

#include <QCoreApplication>

#include <algorithm>

namespace nightcap::ui {

Worker::Worker(QObject* parent) : QObject(parent), thread_([this] { Loop(); }) {}

Worker::~Worker() {
    {
        const std::lock_guard lock(mutex_);
        quitting_ = true;
        for (Job& job : queue_) {
            if (job.on_quit == OnQuit::kCancel) job.stop.request_stop();
        }
        if (running_ != nullptr && running_->on_quit == OnQuit::kCancel) running_->stop.request_stop();
    }
    wake_.notify_all();
    thread_.join();
}

bool Worker::busy() const {
    const std::lock_guard lock(mutex_);
    return running_ != nullptr || !queue_.empty();
}

void Worker::Post(const QPointer<QObject>& context, std::function<void()> call) {
    if (context.isNull()) return;
    QMetaObject::invokeMethod(
        context.data(),
        [context, call = std::move(call)] {
            if (!context.isNull()) call();
        },
        Qt::QueuedConnection);
}

Worker::Id Worker::Enqueue(std::function<void(std::stop_token)> run, OnQuit on_quit) {
    Id id = 0;
    {
        const std::lock_guard lock(mutex_);
        id = next_++;
        queue_.push_back(Job{id, std::move(run), std::stop_source(), on_quit});
    }
    wake_.notify_one();
    emit busyChanged();
    return id;
}

void Worker::Cancel(Id id) {
    const std::lock_guard lock(mutex_);
    if (running_ != nullptr && running_->id == id) running_->stop.request_stop();
    const auto queued = std::ranges::find(queue_, id, &Job::id);
    if (queued != queue_.end()) queued->stop.request_stop();
}

void Worker::Drain() {
    std::unique_lock lock(mutex_);
    idle_.wait(lock, [this] { return running_ == nullptr && queue_.empty(); });
}

void Worker::NotifyBusy() {
    Post(QPointer<QObject>(this), [this] { emit busyChanged(); });
}

void Worker::Loop() {
    std::unique_lock lock(mutex_);
    for (;;) {
        wake_.wait(lock, [this] { return quitting_ || !queue_.empty(); });
        if (queue_.empty()) return;
        Job job = std::move(queue_.front());
        queue_.pop_front();
        running_ = &job;
        lock.unlock();
        job.run(job.stop.get_token());
        lock.lock();
        running_ = nullptr;
        const bool idle = queue_.empty();
        if (idle) idle_.notify_all();
        if (idle && !quitting_) NotifyBusy();
    }
}

}
