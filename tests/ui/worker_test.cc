// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QTest>
#include <QThread>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>
#include <vector>

#include "bridge/worker.h"

namespace nightcap::ui {
namespace {

using namespace std::chrono_literals;

TEST(WorkerTest, JobsRunInOrderOffTheGuiThreadAndAnswerOnIt) {
    Worker worker;
    QObject context;
    std::vector<int> order;
    std::atomic<bool> off_thread{true};
    for (int job = 0; job < 20; ++job) {
        worker.Run(
            &context,
            [job, &off_thread](std::stop_token) {
                if (QThread::currentThread() == qApp->thread()) off_thread = false;
                return job;
            },
            [&order](int answer) {
                EXPECT_EQ(QThread::currentThread(), qApp->thread());
                order.push_back(answer);
            });
    }
    EXPECT_TRUE(worker.busy());
    ASSERT_TRUE(QTest::qWaitFor([&] { return order.size() == 20; }, 10000));
    for (int job = 0; job < 20; ++job) EXPECT_EQ(order[static_cast<std::size_t>(job)], job);
    EXPECT_TRUE(off_thread);
    EXPECT_TRUE(QTest::qWaitFor([&] { return !worker.busy(); }, 10000));
}

TEST(WorkerTest, CancelStopsTheRunningJobAndAQueuedOneStillAnswers) {
    Worker worker;
    QObject context;
    std::atomic<bool> started{false};
    bool stopped = false;
    bool queued_stopped = false;
    bool later = false;
    const Worker::Id running = worker.Run(
        &context,
        [&started](std::stop_token stop) {
            started = true;
            while (!stop.stop_requested()) std::this_thread::sleep_for(1ms);
            return true;
        },
        [&stopped](bool value) { stopped = value; });
    const Worker::Id queued = worker.Run(
        &context, [](std::stop_token stop) { return stop.stop_requested(); },
        [&queued_stopped](bool value) { queued_stopped = value; });
    worker.Run(
        &context, [](std::stop_token stop) { return !stop.stop_requested(); }, [&later](bool value) { later = value; });
    ASSERT_TRUE(QTest::qWaitFor([&] { return started.load(); }, 10000));
    worker.Cancel(queued);
    worker.Cancel(running);
    ASSERT_TRUE(QTest::qWaitFor([&] { return later; }, 10000));
    EXPECT_TRUE(stopped);
    EXPECT_TRUE(queued_stopped);
}

TEST(WorkerTest, AnAnswerForAnObjectThatIsGoneIsDropped) {
    Worker worker;
    auto context = std::make_unique<QObject>();
    QObject other;
    bool answered = false;
    bool done = false;
    worker.Run(context.get(), [](std::stop_token) { return 1; }, [&answered](int) { answered = true; });
    context.reset();
    worker.Run(&other, [](std::stop_token) { return 1; }, [&done](int) { done = true; });
    ASSERT_TRUE(QTest::qWaitFor([&] { return done; }, 10000));
    EXPECT_FALSE(answered);
}

TEST(WorkerTest, ShutdownFinishesKeptJobsAndCancelsTheOthers) {
    std::atomic<int> finished{0};
    std::atomic<bool> cancelled{false};
    std::atomic<bool> started{false};
    QObject context;
    {
        Worker worker;
        worker.Run(
            &context,
            [&](std::stop_token) {
                started = true;
                std::this_thread::sleep_for(20ms);
                return ++finished;
            },
            [](int) {});
        worker.Run(
            &context,
            [&](std::stop_token stop) {
                const auto give_up = std::chrono::steady_clock::now() + 10s;
                while (!stop.stop_requested() && std::chrono::steady_clock::now() < give_up)
                    std::this_thread::sleep_for(1ms);
                cancelled = stop.stop_requested();
                return 0;
            },
            [](int) {}, OnQuit::kCancel);
        worker.Run(&context, [&](std::stop_token) { return ++finished; }, [](int) {});
        while (!started) std::this_thread::sleep_for(1ms);
    }
    EXPECT_EQ(finished, 2);
    EXPECT_TRUE(cancelled);
}

TEST(WorkerTest, DrainWaitsForEveryJob) {
    Worker worker;
    QObject context;
    std::atomic<int> ran{0};
    for (int job = 0; job < 5; ++job) {
        worker.Run(
            &context,
            [&ran](std::stop_token) {
                std::this_thread::sleep_for(2ms);
                return ++ran;
            },
            [](int) {});
    }
    worker.Drain();
    EXPECT_EQ(ran, 5);
}

}
}
