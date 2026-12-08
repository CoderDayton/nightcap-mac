// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

#include "nightcap/diagnostics/session_log.h"
#include "nightcap/diagnostics/support_bundle.h"

extern char** environ;

int main(int argc, char** argv) {
    using namespace nightcap::diagnostics;
    if (argc >= 2 && std::string_view(argv[1]) == kSessionLogWriterFlag) return RunSessionLogWriter(argc, argv);
    const std::string watch(kSupportWatchVariable);
    const std::string log(kSupportLogVariable);
    if (std::getenv(watch.c_str()) == nullptr) return 2;
    if (const char* dump = std::getenv("NIGHTCAP_TEST_ENVIRONMENT_DUMP"); dump != nullptr) {
        if (FILE* out = std::fopen(dump, "w"); out != nullptr) {
            for (char** entry = environ; *entry != nullptr; ++entry) std::fprintf(out, "%s\n", *entry);
            std::fclose(out);
        }
    }
    const char* source = std::getenv(log.c_str());
    const std::string source_log = source != nullptr ? source : "";
    ::unsetenv(watch.c_str());
    ::unsetenv(log.c_str());
    return RunSupportBundleWatcher(nightcap::runtime::ProcessEnvironment(), kSupportWatchFd, source_log);
}
