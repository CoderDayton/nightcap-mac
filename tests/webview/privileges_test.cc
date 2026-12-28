// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "privileges.h"

#include <linux/capability.h>
#include <sched.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include <gtest/gtest.h>

namespace nightcap::webview {
namespace {

constexpr int kNoNamespace = 77;

// A new user namespace gives the child capabilities under a user other than root, as such a session does.
int drop_in_a_session_with_capabilities() {
    if (::unshare(CLONE_NEWUSER) != 0 || ::geteuid() == 0) return kNoNamespace;
    __user_cap_header_struct header{_LINUX_CAPABILITY_VERSION_3, 0};
    __user_cap_data_struct held[_LINUX_CAPABILITY_U32S_3]{};
    if (::syscall(SYS_capget, &header, held) != 0) return 1;
    for (auto& part : held) part.inheritable = part.permitted;
    if (::syscall(SYS_capset, &header, held) != 0) return 2;
    if (::prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_RAISE, CAP_WAKE_ALARM, 0, 0) != 0) return 3;

    if (!drop_inherited_capabilities()) return 4;
    if (::prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_IS_SET, CAP_WAKE_ALARM, 0, 0) != 0) return 5;
    if (::syscall(SYS_capget, &header, held) != 0) return 6;
    for (const auto& part : held) {
        if ((part.permitted | part.effective | part.inheritable) != 0) return 7;
    }
    return 0;
}

TEST(WebViewPrivileges, NothingTheSessionHandedDownReachesTheSandbox) {
    const pid_t child = ::fork();
    ASSERT_GE(child, 0);
    if (child == 0) ::_exit(drop_in_a_session_with_capabilities());
    int status = 0;
    ASSERT_EQ(::waitpid(child, &status, 0), child);
    ASSERT_TRUE(WIFEXITED(status));
    if (WEXITSTATUS(status) == kNoNamespace) GTEST_SKIP() << "needs a user namespace";
    EXPECT_EQ(WEXITSTATUS(status), 0);
}

}
}
