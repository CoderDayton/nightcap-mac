// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/foundation.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::probe;

class DarwinFoundation : public ::testing::Test {
protected:
    void SetUp() override {
        attach_thread();
        linker_ = new loader::Linker({});
        linker_->add_host_library(make_libsystem());
        linker_->add_host_library(make_libobjc());
        linker_->add_host_library(make_foundation());
        linker_->add_host_library(make_corefoundation());
        linker_->add_host_library(make_usernotifications());
        attach_objc(*linker_);
        const Result<void> loaded =
            linker_->load_executable(std::filesystem::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / "foundation_probe");
        ASSERT_TRUE(loaded) << loaded.error().message;
        set_loaded_images(linker_->images());
        set_linker(linker_);
        char* argv[] = {const_cast<char*>("foundation_probe"), nullptr};
        char* envp[] = {nullptr};
        const Result<void> initialized = linker_->run_initializers(1, argv, envp);
        ASSERT_TRUE(initialized) << initialized.error().message;
    }

    int call(const char* name) {
        const auto fn = probe<int (*)()>(linker_, name);
        return fn != nullptr ? fn() : -1;
    }

    loader::Linker* linker_ = nullptr;
};

TEST_F(DarwinFoundation, ShortAsciiStringsAreTaggedPointers) {
    EXPECT_EQ(call("_probe_short_strings_are_tagged"), 0xfff);
}

TEST_F(DarwinFoundation, CfPropertyListsRoundTripInBinaryAndXml) {
    EXPECT_EQ(call("_probe_cf_property_list_round_trip"), 0xf);
}

TEST_F(DarwinFoundation, CfRunLoopObserversSeeEveryActivityAndHandlerTimersFire) {
    // Entry, BeforeTimers, BeforeSources, BeforeWaiting, AfterWaiting, Exit.
    EXPECT_EQ(call("_probe_cf_run_loop_observer"), 0x200 | 0x100 | 0xe7);
}

TEST_F(DarwinFoundation, CfCalloutTimersFireWithTheirInfoAndReleaseIt) {
    EXPECT_EQ(call("_probe_cf_callout_timer"), 1 | 2 | 4 | 8);
}

TEST_F(DarwinFoundation, CfSocketDeliversDataOnTheRunLoopAndClosesOnInvalidate) {
    EXPECT_EQ(call("_probe_cf_socket_data"), 7);
}

TEST_F(DarwinFoundation, CfAttributedStringKeepsRunsAndMergesNeighbours) {
    EXPECT_EQ(call("_probe_cf_attributed_string_runs"), 11 + 100 + 1000 + 10000 + 100000);
}

TEST_F(DarwinFoundation, CfCreateFunctionsAutoreleaseNothing) {
    EXPECT_EQ(call("_probe_cf_create_autoreleases_nothing"), 0);
}

TEST_F(DarwinFoundation, FormatsStringsLikeNSString) { EXPECT_EQ(call("_probe_string_format"), 1); }

TEST_F(DarwinFoundation, LiteralsAreUtf16Strings) { EXPECT_EQ(call("_probe_literal_length"), 50 + 7); }

TEST_F(DarwinFoundation, StringOperationsWork) { EXPECT_EQ(call("_probe_string_operations"), 63); }

TEST_F(DarwinFoundation, StringsEncodeToData) { EXPECT_EQ(call("_probe_string_data"), 6195); }

TEST_F(DarwinFoundation, MutableStringsAppend) { EXPECT_EQ(call("_probe_mutable_string"), 1); }

TEST_F(DarwinFoundation, NumbersKeepTheirValues) { EXPECT_EQ(call("_probe_number_values"), 31); }

TEST_F(DarwinFoundation, SmallNumbersAreTaggedPointers) { EXPECT_EQ(call("_probe_number_is_tagged"), 1); }

TEST_F(DarwinFoundation, CollectionLiteralsAndSubscripts) { EXPECT_EQ(call("_probe_literals_and_subscripts"), 3220); }

TEST_F(DarwinFoundation, FastEnumerationWalksArrays) { EXPECT_EQ(call("_probe_fast_enumeration"), 820); }

TEST_F(DarwinFoundation, DictionariesReplaceAndLookUp) { EXPECT_EQ(call("_probe_dictionary"), 100000); }

TEST_F(DarwinFoundation, DataEncodesBase64) { EXPECT_EQ(call("_probe_data_base64"), 3); }

TEST_F(DarwinFoundation, UrlsResolveAgainstABase) { EXPECT_EQ(call("_probe_url_resolve"), 0x1ff); }

TEST_F(DarwinFoundation, FileUrlsEncodeAndJoinPaths) { EXPECT_EQ(call("_probe_url_file"), 0x1f); }
TEST_F(DarwinFoundation, UrlComponentsBuildAndParseUrls) { EXPECT_EQ(call("_probe_url_components"), 0x3f); }
TEST_F(DarwinFoundation, UrlComponentsListTheirQueryItems) { EXPECT_EQ(call("_probe_url_query_items"), 0x7f); }
TEST_F(DarwinFoundation, ValuesBoxGeometryAndPointers) { EXPECT_EQ(call("_probe_values"), 0x3f); }

TEST_F(DarwinFoundation, ClassesBelongToTheMainBundle) { EXPECT_EQ(call("_probe_bundle_for_class"), 1); }

TEST_F(DarwinFoundation, StringsAreReadFromFilesAndFileUrlsOnly) {
    const std::string path = ::testing::TempDir() + "nightcap-string-contents-" + std::to_string(getpid());
    {
        std::ofstream out(path);
        out << "shader source";
    }
    const auto read = probe<int (*)(const char*)>(linker_, "_probe_string_contents");
    ASSERT_NE(read, nullptr);
    EXPECT_EQ(read(path.c_str()), 0x3f);
    unlink(path.c_str());
}

TEST_F(DarwinFoundation, TellsWhetherAFolderHoldsAnItem) {
    const auto relationship = probe<long (*)(const char*, const char*)>(linker_, "_probe_relationship");
    ASSERT_NE(relationship, nullptr);
    namespace fs = std::filesystem;
    const fs::path dir = fs::path(::testing::TempDir()) / ("nightcap-relation-" + std::to_string(getpid()));
    fs::create_directories(dir / "inner/deeper");
    fs::create_directories(dir.string() + "-sibling");
    constexpr long kContains = 0, kSame = 1, kOther = 2, kNoSuchFile = 260;
    EXPECT_EQ(relationship(dir.c_str(), (dir / "inner/deeper").c_str()), kContains);
    EXPECT_EQ(relationship(dir.c_str(), (dir / "inner/not-yet-made").c_str()), kContains);
    EXPECT_EQ(relationship(dir.c_str(), (dir / "inner/..").c_str()), kSame);
    EXPECT_EQ(relationship((dir / "inner").c_str(), dir.c_str()), kOther);
    EXPECT_EQ(relationship(dir.c_str(), (dir.string() + "-sibling").c_str()), kOther) << "a shared prefix isn't inside";
    EXPECT_EQ(relationship((dir / "missing").c_str(), dir.c_str()), -kNoSuchFile);
    fs::remove_all(dir);
    fs::remove_all(dir.string() + "-sibling");
}

TEST_F(DarwinFoundation, HiddenFilesAreReportedMissing) {
    const auto check = probe<int (*)(const char*, const char*)>(linker_, "_probe_hidden_file");
    ASSERT_NE(check, nullptr);
    const std::filesystem::path dir =
        std::filesystem::path(::testing::TempDir()) / ("nightcap-hidden-" + std::to_string(getpid()));
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "hidden") << "x";
    std::ofstream(dir / "shown") << "x";
    set_hidden_files({(dir / "hidden").string()});
    // The client joins its path with extra separators; it is still the hidden file.
    const std::string hidden = dir.string() + "/.//hidden";
    EXPECT_EQ(check(hidden.c_str(), (dir / "shown").c_str()), 0x1f);
    set_hidden_files({});
    EXPECT_EQ(check(hidden.c_str(), (dir / "shown").c_str()), 0x1c);
    std::filesystem::remove_all(dir);
}

TEST_F(DarwinFoundation, RequestsKeepCaseInsensitiveHeaders) { EXPECT_EQ(call("_probe_request"), 7); }

TEST_F(DarwinFoundation, CookiesMatchDomainPathAndScheme) { EXPECT_EQ(call("_probe_cookies"), 0x1f); }
TEST_F(DarwinFoundation, CookieStorageHonoursItsAcceptPolicy) { EXPECT_EQ(call("_probe_cookie_policy"), 7); }

std::vector<std::vector<HttpCookie>>& saved_cookies() {
    static std::vector<std::vector<HttpCookie>> saved;
    return saved;
}

TEST_F(DarwinFoundation, PersistentCookiesSurviveRelaunch) {
    saved_cookies().clear();
    set_cookie_store(
        {[] {
             return std::vector<HttpCookie>{
                 {".ROBLOSECURITY", "_|restored", ".roblox.com", "/", true, 4102444800},
                 {"old", "gone", ".roblox.com", "/", false, 1}};
         },
         [](const std::vector<HttpCookie>& cookies) { saved_cookies().push_back(cookies); }});
    EXPECT_EQ(call("_probe_auth_cookie"), 7);
    set_cookie_store({});
    const HttpCookie fresh{".ROBLOSECURITY", "_|fresh", ".roblox.com", "/", true, 4102444800};
    EXPECT_EQ(saved_cookies(), (std::vector<std::vector<HttpCookie>>{{fresh}, {}}));
}

TEST_F(DarwinFoundation, ACookieReplacesItsOtherDomainSpelling) {
    saved_cookies().clear();
    set_cookie_store(
        {[] { return std::vector<HttpCookie>{{".ROBLOSECURITY", "_|restored", "roblox.com", "/", true, 4102444800}}; },
         [](const std::vector<HttpCookie>& cookies) { saved_cookies().push_back(cookies); }});
    EXPECT_EQ(call("_probe_auth_cookie_other_spelling"), 7);
    set_cookie_store({});
    const HttpCookie fresh{".ROBLOSECURITY", "_|fresh", ".roblox.com", "/", true, 4102444800};
    EXPECT_EQ(saved_cookies(), (std::vector<std::vector<HttpCookie>>{{fresh}, {}}));
}

TEST_F(DarwinFoundation, RestoredCopiesOfOneCookieMerge) {
    set_cookie_store(
        {[] {
             return std::vector<HttpCookie>{
                 {".ROBLOSECURITY", "_|older", "roblox.com", "/", true, 4102444800},
                 {".ROBLOSECURITY", "_|newer", ".roblox.com", "/", true, 4102444800}};
         },
         nullptr});
    EXPECT_EQ(call("_probe_restored_sign_ins"), 1 + 16);
    set_cookie_store({});
}

TEST_F(DarwinFoundation, CookiePropertiesKeepTheirExpiry) { EXPECT_EQ(call("_probe_cookie_expiry"), 7); }

TEST_F(DarwinFoundation, DatesAddIntervalsWithoutChangingTheOriginal) { EXPECT_EQ(call("_probe_date_adding"), 11234); }

TEST_F(DarwinFoundation, TasksRunHostPrograms) { EXPECT_EQ(call("_probe_task"), 3); }

std::vector<std::string>& relaunch_arguments() {
    static std::vector<std::string> arguments;
    return arguments;
}

bool capture_relaunch(const std::vector<std::string>& arguments) {
    relaunch_arguments() = arguments;
    return true;
}

TEST_F(DarwinFoundation, RelaunchingTheClientGoesToTheHandler) {
    relaunch_arguments().clear();
    set_relaunch_handler("/nonexistent/RobloxPlayer.app/Contents/MacOS/RobloxPlayer", capture_relaunch);
    EXPECT_EQ(call("_probe_relaunch"), 0);
    set_relaunch_handler({}, nullptr);
    EXPECT_EQ(relaunch_arguments(), (std::vector<std::string>{"-protocolString", "roblox-player:1+launchmode:play"}));
}

std::vector<std::pair<FileRequest, std::string>> g_files_asked;

TEST_F(DarwinFoundation, FilesGoToTheDesktopOnlyWithAHandler) {
    EXPECT_EQ(call("_probe_trash"), 512);
    set_file_handler([](FileRequest request, const std::string& path) {
        g_files_asked.emplace_back(request, path);
        return request != FileRequest::kOpen;
    });
    EXPECT_EQ(call("_probe_open_command"), 2) << "a refused file ends the command with an error";
    EXPECT_EQ(call("_probe_trash"), 1);
    set_file_handler(nullptr);
    EXPECT_EQ(g_files_asked, (std::vector<std::pair<FileRequest, std::string>>{
                                 {FileRequest::kShowInFolder, "/a b/c.lua"},
                                 {FileRequest::kOpen, "/a b"},
                                 {FileRequest::kTrash, "/a b/c.lua"}}));
}

std::vector<std::string>& notifications() {
    static std::vector<std::string> posted;
    return posted;
}

void capture_notification(std::string title, std::string body) {
    notifications() = {std::move(title), std::move(body)};
}

TEST_F(DarwinFoundation, NotificationsGoToTheHandler) {
    notifications().clear();
    set_notification_handler(capture_notification);
    EXPECT_EQ(call("_probe_notification"), 31);
    set_notification_handler(nullptr);
    EXPECT_EQ(notifications(), (std::vector<std::string>{"Friend request", "Builderman wants to be friends"}));
    EXPECT_EQ(call("_probe_notification") & 3, 0);
}

TEST_F(DarwinFoundation, NotificationCenterMatchesMacSemantics) { EXPECT_EQ(call("_probe_notification_center"), 31); }

TEST_F(DarwinFoundation, PredicatesFilterArrays) { EXPECT_EQ(call("_probe_predicate"), 12); }

TEST_F(DarwinFoundation, KeyedArchivesRoundTripPlistGraphs) { EXPECT_EQ(call("_probe_archive"), 127); }

TEST_F(DarwinFoundation, SynchronousRequestsReachALoopbackServer) {
    const int listener = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_GE(listener, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ASSERT_EQ(bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof address), 0);
    ASSERT_EQ(listen(listener, 1), 0);
    socklen_t length = sizeof address;
    getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length);
    setenv("NC_HTTP_PORT", std::to_string(ntohs(address.sin_port)).c_str(), 1);

    std::thread server([listener] {
        const int client = accept(listener, nullptr, nullptr);
        std::string request;
        char buffer[1024];
        while (request.find("\r\n\r\n") == std::string::npos || request.size() < request.find("\r\n\r\n") + 4 + 4) {
            const ssize_t n = recv(client, buffer, sizeof buffer, 0);
            if (n <= 0) break;
            request.append(buffer, static_cast<std::size_t>(n));
        }
        const std::string line = request.substr(0, request.find(" HTTP/"));
        const auto header = request.find("X-Probe: ");
        const std::string probe = request.substr(header + 9, request.find("\r\n", header) - header - 9);
        const std::string body = line + "|" + probe + "|" + request.substr(request.find("\r\n\r\n") + 4);
        const std::string reply =
            "HTTP/1.1 201 Created\r\nX-Reply: yes\r\nContent-Length: " + std::to_string(body.size()) +
            "\r\nConnection: close\r\n\r\n" + body;
        send(client, reply.data(), reply.size(), 0);
        close(client);
    });
    const int result = call("_probe_http");
    server.join();
    close(listener);
    if (result == -1) GTEST_SKIP() << "built without libcurl";
    EXPECT_EQ(result, 7);
}

// Roblox's sign-in reply sets several cookies, and the sign-in is not the first.
TEST_F(DarwinFoundation, EveryCookieOfAReplyIsKept) {
    const int listener = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_GE(listener, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ASSERT_EQ(bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof address), 0);
    ASSERT_EQ(listen(listener, 1), 0);
    socklen_t length = sizeof address;
    getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length);
    setenv("NC_HTTP_PORT", std::to_string(ntohs(address.sin_port)).c_str(), 1);

    std::thread server([listener] {
        const int client = accept(listener, nullptr, nullptr);
        std::string request;
        char buffer[1024];
        while (request.find("\r\n\r\n") == std::string::npos) {
            const ssize_t n = recv(client, buffer, sizeof buffer, 0);
            if (n <= 0) break;
            request.append(buffer, static_cast<std::size_t>(n));
        }
        const std::string reply =
            "HTTP/1.1 200 OK\r\n"
            "Set-Cookie: RBXEventTrackerV2=CreateDate=1&browserid=2; Path=/; Expires=Fri, 01 Jan 2100 00:00:00 GMT\r\n"
            "Set-Cookie: .ROBLOSECURITY=_|signed; Path=/; HttpOnly; Expires=Fri, 01 Jan 2100 00:00:00 GMT\r\n"
            "Content-Length: 2\r\nConnection: close\r\n\r\nok";
        send(client, reply.data(), reply.size(), 0);
        close(client);
    });
    saved_cookies().clear();
    set_cookie_store(
        {[] { return std::vector<HttpCookie>{}; },
         [](const std::vector<HttpCookie>& cookies) { saved_cookies().push_back(cookies); }});
    const int result = call("_probe_http_cookies");
    set_cookie_store({});
    server.join();
    close(listener);
    if (result == -1) GTEST_SKIP() << "built without libcurl";
    EXPECT_EQ(result, 7);
    bool sign_in_saved = false;
    for (const HttpCookie& cookie : saved_cookies().empty() ? std::vector<HttpCookie>{} : saved_cookies().back())
        sign_in_saved = sign_in_saved || (cookie.name == ".ROBLOSECURITY" && cookie.value == "_|signed");
    EXPECT_TRUE(sign_in_saved);
}

TEST_F(DarwinFoundation, UuidStringsAreCanonical) { EXPECT_EQ(call("_probe_uuid"), 36); }

TEST_F(DarwinFoundation, LocksExcludeAndRelease) { EXPECT_EQ(call("_probe_lock"), 1); }

TEST_F(DarwinFoundation, AutoreleasePoolsDrainTheirObjects) { EXPECT_EQ(call("_probe_pool"), 1); }

TEST_F(DarwinFoundation, JsonParsesIntoFoundationObjects) { EXPECT_EQ(call("_probe_json_parse"), 2114); }

TEST_F(DarwinFoundation, JsonSerializesCompactly) { EXPECT_EQ(call("_probe_json_serialize"), 1); }

TEST_F(DarwinFoundation, CharacterSetsTrimStrings) { EXPECT_EQ(call("_probe_trim"), 1); }

TEST_F(DarwinFoundation, ForwardInvocationRelaysIntegerCalls) {
    EXPECT_EQ(call("_probe_forward_invocation_integer"), 42);
}

TEST_F(DarwinFoundation, ForwardInvocationRelaysFloatingPointCalls) {
    EXPECT_EQ(call("_probe_forward_invocation_double"), 45);
}

TEST_F(DarwinFoundation, ForwardInvocationRelaysStructReturns) {
    EXPECT_EQ(call("_probe_forward_invocation_struct"), 33);
}

TEST_F(DarwinFoundation, CoreFoundationStringsBridge) { EXPECT_EQ(call("_probe_cf_strings"), 11111); }

TEST_F(DarwinFoundation, CoreFoundationCollectionsBridge) { EXPECT_EQ(call("_probe_cf_collections"), 712); }

TEST_F(DarwinFoundation, RunLoopTimesOutWhenIdle) { EXPECT_EQ(call("_probe_cf_run_loop"), 3); }

TEST_F(DarwinFoundation, PrivateModeRunsOnlyItsOwnSources) { EXPECT_EQ(call("_probe_cf_private_mode"), 31); }

TEST_F(DarwinFoundation, StudiosSourceInTwoCommonModesLeavesWithItsLast) {
    use_host_displays(true);
    EXPECT_EQ(call("_probe_cf_source_two_common_modes"), 15);
    use_host_displays(false);
}
TEST_F(DarwinFoundation, ThePlayersSourceLeavesOncePerRemoval) {
    EXPECT_EQ(call("_probe_cf_source_two_common_modes"), 2);
}

TEST_F(DarwinFoundation, PrivateModeRunsItsOwnTimers) { EXPECT_EQ(call("_probe_cf_private_timer"), 7); }

TEST_F(DarwinFoundation, SocketLeavingOneModeStaysInTheOther) { EXPECT_EQ(call("_probe_cf_socket_two_modes"), 1); }

#ifdef NIGHTCAP_DARWIN_ROOT
class DarwinFoundationExceptions : public ::testing::Test {
protected:
    void SetUp() override {
        attach_thread();
        loader::LoadOptions options;
        options.system_root = NIGHTCAP_DARWIN_ROOT;
        linker_ = new loader::Linker(options);
        linker_->add_host_library(make_libsystem());
        linker_->add_host_library(make_libobjc());
        linker_->add_host_library(make_foundation());
        linker_->add_host_library(make_corefoundation());
        attach_objc(*linker_);
        const Result<void> loaded =
            linker_->load_executable(std::filesystem::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / "foundation_exception_probe");
        ASSERT_TRUE(loaded) << loaded.error().message;
        set_loaded_images(linker_->images());
        set_linker(linker_);
        char* argv[] = {const_cast<char*>("foundation_exception_probe"), nullptr};
        char* envp[] = {nullptr};
        const Result<void> initialized = linker_->run_initializers(1, argv, envp);
        ASSERT_TRUE(initialized) << initialized.error().message;
    }

    int call(const char* name) {
        const auto fn = probe<int (*)()>(linker_, name);
        return fn != nullptr ? fn() : -1;
    }

    loader::Linker* linker_ = nullptr;
};

TEST_F(DarwinFoundationExceptions, FoundationRaisesReachGuestCatch) { EXPECT_EQ(call("_probe_range_exception"), 1); }

TEST_F(DarwinFoundationExceptions, MutatingAnArrayWhileEnumeratingRaises) {
    EXPECT_EQ(call("_probe_array_mutation"), 1);
}

TEST_F(DarwinFoundationExceptions, MutatingADictionaryWhileEnumeratingRaises) {
    EXPECT_EQ(call("_probe_dictionary_mutation"), 1);
}

TEST_F(DarwinFoundationExceptions, ThrowsCrossTheForwardingTrampoline) {
    EXPECT_EQ(call("_probe_throw_through_forwarding"), 1);
}
#endif

}  // namespace
}  // namespace nightcap::darwin
