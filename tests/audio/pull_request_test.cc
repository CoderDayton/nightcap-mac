// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/audio/pull_request.h"

#include <gtest/gtest.h>

#include <climits>
#include <cstddef>
#include <vector>

namespace nightcap::audio {
namespace {

struct Source {
    std::vector<std::size_t> sizes;
    std::size_t next = 0;
    std::size_t endless_size = 0;
    bool hand_out_null = false;
    int calls = 0;
    unsigned char byte = 0;
};

bool pull(void* context, const void** data, std::size_t* size) {
    auto& source = *static_cast<Source*>(context);
    ++source.calls;
    if (source.endless_size != 0) {
        *data = &source.byte;
        *size = source.endless_size;
        return true;
    }
    if (source.next == source.sizes.size()) return false;
    *data = source.hand_out_null ? nullptr : &source.byte;
    *size = source.sizes[source.next++];
    return true;
}

struct Sink {
    std::vector<int> puts;
    bool accept = true;
    bool operator()(const void*, int size) {
        puts.push_back(size);
        return accept;
    }
};

TEST(AudioPullRequest, PullsUntilEnoughBytes) {
    Source source{{100, 100, 100, 100}};
    Sink sink;
    EXPECT_EQ(pull_request(250, &pull, &source, sink), 300u);
    EXPECT_EQ(source.calls, 3);
    EXPECT_EQ(sink.puts, (std::vector<int>{100, 100, 100}));
}

TEST(AudioPullRequest, StopsWhenTheSourceRunsDry) {
    Source source{{64}};
    Sink sink;
    EXPECT_EQ(pull_request(1000, &pull, &source, sink), 64u);
    EXPECT_EQ(source.calls, 2);
}

TEST(AudioPullRequest, EmptyOrNullBufferEndsTheRequest) {
    Source empty{{16, 0, 16}};
    Sink sink;
    EXPECT_EQ(pull_request(1000, &pull, &empty, sink), 16u);
    EXPECT_EQ(empty.calls, 2);

    Source null{{16}, 0, 0, true};
    Sink none;
    EXPECT_EQ(pull_request(1000, &pull, &null, none), 0u);
    EXPECT_TRUE(none.puts.empty());
}

TEST(AudioPullRequest, TakesAtMost32Buffers) {
    Source source;
    source.endless_size = 4;
    Sink sink;
    EXPECT_EQ(pull_request(1 << 20, &pull, &source, sink), 32u * 4u);
    EXPECT_EQ(source.calls, 32);
}

TEST(AudioPullRequest, OversizedBufferEndsTheRequest) {
    Source source{{8, static_cast<std::size_t>(INT_MAX) + 1, 8}};
    Sink sink;
    EXPECT_EQ(pull_request(1000, &pull, &source, sink), 8u);
    EXPECT_EQ(source.calls, 2);
    EXPECT_EQ(sink.puts, (std::vector<int>{8}));
}

TEST(AudioPullRequest, RefusedPutEndsTheRequest) {
    Source source{{8, 8}};
    Sink sink;
    sink.accept = false;
    EXPECT_EQ(pull_request(1000, &pull, &source, sink), 0u);
    EXPECT_EQ(source.calls, 1);
}

TEST(AudioPullRequest, NothingWantedPullsNothing) {
    Source source{{8}};
    Sink sink;
    EXPECT_EQ(pull_request(0, &pull, &source, sink), 0u);
    EXPECT_EQ(source.calls, 0);
}

}
}
