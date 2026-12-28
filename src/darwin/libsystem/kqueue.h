// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_DARWIN_LIBSYSTEM_KQUEUE_H_
#define NIGHTCAP_DARWIN_LIBSYSTEM_KQUEUE_H_

namespace nightcap::darwin {

// Call after duplicating `fd` as `copy`: if `fd` is a kqueue, `copy` is the same one. Does nothing for a failed copy.
void share_kqueue(int fd, int copy);

}  // namespace nightcap::darwin

#endif
