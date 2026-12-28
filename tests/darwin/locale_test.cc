// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <clocale>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <optional>
#include <string>

#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/foundation.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::probe;

// Holds an environment variable at a value for one test.
class EnvGuard {
public:
    EnvGuard(const char* name, const char* value) : name_(name) {
        if (const char* old = std::getenv(name)) old_ = old;
        setenv(name, value, 1);
    }
    ~EnvGuard() {
        if (old_)
            setenv(name_, old_->c_str(), 1);
        else
            unsetenv(name_);
    }
    EnvGuard(const EnvGuard&) = delete;
    EnvGuard& operator=(const EnvGuard&) = delete;

private:
    const char* name_;
    std::optional<std::string> old_;
};

// A Mac app opened from Finder has no LANG, so its numbers always use a full stop.
TEST(DarwinSetlocale, StudioTakesOnlyTheCharactersFromTheDesktop) {
    const EnvGuard all("LC_ALL", "C.UTF-8");
    const loader::HostLibrary library = make_libsystem();
    const auto address = library.find("_setlocale");
    ASSERT_TRUE(address);
    const auto set = reinterpret_cast<char* (*)(int, const char*)>(*address);
    use_host_displays(true);
    EXPECT_NE(set(0, ""), nullptr);
    EXPECT_STREQ(std::setlocale(LC_NUMERIC, nullptr), "C");
    EXPECT_STREQ(std::setlocale(LC_CTYPE, nullptr), "C.UTF-8");
    EXPECT_NE(set(4, ""), nullptr);
    EXPECT_STREQ(std::setlocale(LC_NUMERIC, nullptr), "C");
    use_host_displays(false);
    EXPECT_NE(set(4, ""), nullptr);
    EXPECT_STREQ(std::setlocale(LC_NUMERIC, nullptr), "C.UTF-8") << "the Player takes all of it";
    std::setlocale(LC_ALL, "C");
}

class DarwinCfLocale : public ::testing::Test {
protected:
    void SetUp() override {
        attach_thread();
        linker_ = new loader::Linker({});
        linker_->add_host_library(make_libsystem());
        linker_->add_host_library(make_libobjc());
        linker_->add_host_library(make_foundation());
        linker_->add_host_library(make_corefoundation());
        attach_objc(*linker_);
        const Result<void> loaded =
            linker_->load_executable(std::filesystem::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / "locale_probe");
        ASSERT_TRUE(loaded) << loaded.error().message;
        set_loaded_images(linker_->images());
        set_linker(linker_);
        char* argv[] = {const_cast<char*>("locale_probe"), nullptr};
        char* envp[] = {nullptr};
        const Result<void> initialized = linker_->run_initializers(1, argv, envp);
        ASSERT_TRUE(initialized) << initialized.error().message;
    }

    template <typename Fn>
    Fn fn(const char* name) {
        const Fn found = probe<Fn>(linker_, name);
        EXPECT_NE(found, nullptr) << name;
        return found;
    }
    std::string value(int which) {
        out_[0] = '\0';
        EXPECT_EQ(fn<int (*)(int, char*, long)>("_probe_locale_value")(which, out_, sizeof out_), 1) << which;
        return out_;
    }
    std::string number(long style, double amount, const char* symbol = nullptr) {
        out_[0] = '\0';
        EXPECT_EQ(fn<int (*)(long, double, const char*, char*, long)>("_probe_number")(style, amount, symbol, out_,
                                                                                       sizeof out_),
                  1);
        return out_;
    }

    // US English, the one locale every build machine has or falls back to.
    EnvGuard locale_{"LC_ALL", "en_US.UTF-8"};
    loader::Linker* linker_ = nullptr;
    char out_[256] = {};
};

TEST_F(DarwinCfLocale, AnswersTheValuesQtAsksFor) {
    EXPECT_EQ(value(0), ".");
    EXPECT_EQ(value(1), ",");
    EXPECT_EQ(value(2), "$");
    EXPECT_EQ(value(3), "USD");
    EXPECT_EQ(value(4), "U.S.");
    EXPECT_EQ(value(5), "“");
    EXPECT_EQ(value(6), "en_US");
}

TEST_F(DarwinCfLocale, GetResultsOutliveTheirPool) {
    ASSERT_EQ(fn<int (*)(char*, long)>("_probe_get_outlives_pool")(out_, sizeof out_), 1);
    EXPECT_STREQ(out_, "EEEE, MMMM d, y 'at' h:mm:ss a zzzz");
}

TEST_F(DarwinCfLocale, NamesItsLanguageAndCountry) {
    const auto name = fn<int (*)(const char*, char*, long)>("_probe_display_name");
    ASSERT_EQ(name("en", out_, sizeof out_), 1);
    EXPECT_STREQ(out_, "English");
    ASSERT_EQ(name("US", out_, sizeof out_), 1);
    EXPECT_STREQ(out_, "United States");
    EXPECT_EQ(name("fr", out_, sizeof out_), 0);
}

TEST_F(DarwinCfLocale, FormatsNumbersInEachStyle) {
    EXPECT_EQ(number(0, -3.7), "-4");
    EXPECT_EQ(number(1, 1234.5678), "1,234.568");
    EXPECT_EQ(number(1, 1000000), "1,000,000");
    EXPECT_EQ(number(2, 1234.5), "$1,234.50");
    EXPECT_EQ(number(2, -2), "-$2.00");
    EXPECT_EQ(number(2, 5, "EUR"), "EUR5.00");
    EXPECT_EQ(number(3, 0.25), "25%");
    // Whole numbers are stored 64-bit (CFNumberSInt64Type, 4); a double is CFNumberFloat64Type (6).
    EXPECT_EQ(fn<long (*)()>("_probe_number_types")(), 4061);
}

TEST_F(DarwinCfLocale, CountsTimeFromTwoThousandOne) {
    EXPECT_EQ(fn<double (*)()>("_probe_since_1970")(), 978307200.0);
    const double expected = static_cast<double>(std::time(nullptr)) - 978307200.0;
    EXPECT_NEAR(fn<double (*)()>("_probe_now")(), expected, 5.0);
    EXPECT_EQ(fn<double (*)(double)>("_probe_date_round_trip")(123456.25), 123456.25);
    EXPECT_EQ(fn<long (*)()>("_probe_first_weekday")(), 1);
}

TEST_F(DarwinCfLocale, FormatsDatesInTheShortStyle) {
    const EnvGuard zone("TZ", "UTC");
    tzset();
    ASSERT_EQ(fn<int (*)(double, char*, long)>("_probe_date_format")(0, out_, sizeof out_), 1);
    EXPECT_STREQ(out_, "M/d/yy, h:mm a|1/1/01, 12:00 AM");
    EXPECT_EQ(fn<long (*)(char*, long)>("_probe_symbols")(out_, sizeof out_), 12);
    EXPECT_STREQ(out_, "January|PM");
}

TEST_F(DarwinCfLocale, ADefaultsReadOutlivesAnOverwrite) {
    EXPECT_EQ(fn<long (*)()>("_probe_defaults_read_outlives_overwrite")(), 21);
}

TEST_F(DarwinCfLocale, KeepsPreferencesUntilRemoved) {
    const long count = fn<long (*)(const char*, const char*, char*, long)>("_probe_preferences")(
        "NightcapProbeKey", "kept", out_, sizeof out_);
    EXPECT_STREQ(out_, "kept");
    EXPECT_GE(count, 1);
}

// The C locale leaves currency and grouping empty; US English answers for them.
class DarwinCfCLocale : public DarwinCfLocale {
protected:
    EnvGuard c_locale_{"LC_ALL", "C.UTF-8"};
};

TEST_F(DarwinCfCLocale, KeepsUsEnglishValuesTheCLocaleLacks) {
    EXPECT_EQ(value(1), ",");
    EXPECT_EQ(value(2), "$");
    EXPECT_EQ(number(2, 1234.5), "$1,234.50");
}

}  // namespace
}  // namespace nightcap::darwin
