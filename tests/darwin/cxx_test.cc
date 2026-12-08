// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#if defined(NIGHTCAP_DARWIN_FIXTURE_DIR) && defined(NIGHTCAP_DARWIN_ROOT)

#include <algorithm>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::load_probe;
using testing::probe;

class DarwinCxx : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        loader::LoadOptions options;
        options.system_root = NIGHTCAP_DARWIN_ROOT;
        linker_ = load_probe("cxx_probe", options);
    }

    template <typename F>
    static F fn(const char* name) {
        return probe<F>(linker_, name);
    }

    static loader::Linker* linker_;
};

loader::Linker* DarwinCxx::linker_ = nullptr;

TEST_F(DarwinCxx, ExceptionsUnwindMachOFrames) {
    char what[64] = {};
    const auto throw_from = fn<int (*)(int, char*, std::size_t)>("_probe_throw");
    EXPECT_EQ(throw_from(0, what, sizeof what), 1);
    EXPECT_STREQ(what, "from depth 0");
    EXPECT_EQ(throw_from(5, what, sizeof what), 6) << "every frame's destructor ran";
    EXPECT_EQ(fn<int (*)()>("_probe_catch_all")(), 1);
}

TEST_F(DarwinCxx, ExceptionsCrossHostFramesWithoutPersonality) {
    EXPECT_EQ(fn<int (*)()>("_probe_qsort_throw")(), 1);
    EXPECT_EQ(fn<int (*)()>("_probe_bsearch_throw")(), 1);
}

TEST_F(DarwinCxx, QsortAndBsearch) {
    const auto sort = fn<void (*)(int*, std::size_t)>("_probe_qsort");
    const auto search = fn<const int* (*)(int, const int*, std::size_t)>("_probe_bsearch");
    std::mt19937 random(7);
    for (const std::size_t n : {0u, 1u, 2u, 15u, 17u, 1000u, 5000u}) {
        for (const int range : {3, 1 << 20}) {
            std::vector<int> values(n);
            for (int& v : values) v = static_cast<int>(random() % static_cast<unsigned>(range));
            std::vector<int> expected = values;
            std::sort(expected.begin(), expected.end());
            sort(values.data(), n);
            EXPECT_EQ(values, expected) << n << " values below " << range;
            if (n > 0) {
                const int* found = search(values[n / 2], values.data(), n);
                ASSERT_NE(found, nullptr);
                EXPECT_EQ(*found, values[n / 2]);
            }
            EXPECT_EQ(search(-1, values.data(), n), nullptr);
        }
    }
    std::vector<int> descending(3000);
    for (std::size_t i = 0; i < descending.size(); ++i) descending[i] = static_cast<int>(descending.size() - i);
    sort(descending.data(), descending.size());
    EXPECT_TRUE(std::is_sorted(descending.begin(), descending.end()));
}

TEST_F(DarwinCxx, LibSystemUnwinderIsLibcxxs) {
    const auto in_libcxx = [&](const char* name) {
        return linker_->find_symbol_in("/usr/lib/libc++.1.dylib", name).value_or(0);
    };
    const auto address = [&](const char* name) { return reinterpret_cast<std::uintptr_t>(fn<void* (*)()>(name)()); };
    EXPECT_NE(in_libcxx("__Unwind_Resume"), 0u);
    EXPECT_EQ(address("_probe_unwind_resume"), in_libcxx("__Unwind_Resume"));
    EXPECT_EQ(address("_probe_register_frame"), in_libcxx("___register_frame"));
}

TEST_F(DarwinCxx, WideConversionsReportOverflow) { EXPECT_EQ(fn<int (*)()>("_probe_wide_overflow")(), 1); }

TEST_F(DarwinCxx, StreamsFormat) {
    char out[64] = {};
    fn<void (*)(char*, std::size_t)>("_probe_format")(out, sizeof out);
    EXPECT_STREQ(out, "42 2.5 ff");
}

TEST_F(DarwinCxx, NamedLocalesClassifyWideCharacters) {
    const auto classify = fn<int (*)(const char*, wchar_t)>("_probe_wide_class");
    EXPECT_EQ(classify("C", L'A'), 1 | 2);
    EXPECT_EQ(classify("C", L'a'), 1 | 4);
    EXPECT_EQ(classify("C.UTF-8", L'é'), 1 | 4) << "é is a lowercase letter";
    EXPECT_EQ(classify("no_SUCH.locale", L'a'), -1) << "std::locale throws for an unknown name";
}

TEST_F(DarwinCxx, ThreadsRun) { EXPECT_EQ(fn<int (*)(int)>("_probe_thread")(21), 42); }

}  // namespace
}  // namespace nightcap::darwin

#endif
