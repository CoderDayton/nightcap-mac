// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Protection bits match Linux; mapping, madvise and msync flags do not.

#include <sys/mman.h>

#include <cstddef>

#include "errno.h"
#include "nightcap/darwin/memory_report.h"
#include "generated/abi.h"
#include "generated/translate.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

// Darwin-only bits such as MAP_JIT have no host name and drop out.
void* darwin_mmap(void* address, std::size_t length, int protection, int flags, int fd, off_t offset) {
    // An anonymous Darwin mapping's fd carries a VM tag (VM_MAKE_TAG), not a file.
    const bool anonymous = (flags & abi::DARWIN_MAP_ANON) != 0;
    const int tag = anonymous && fd != -1 ? (fd >> 24) & 0xFF : 0;
    if (anonymous) fd = -1;
    int host_flags = generated::mmap_to_host(flags);
    // Darwin treats a mapping that is not MAP_SHARED as private; Linux needs one of the two.
    if ((host_flags & (MAP_SHARED | MAP_PRIVATE)) == 0) host_flags |= MAP_PRIVATE;
    errno = 0;
    void* result = ::mmap(address, length, protection, host_flags, fd, offset);
    if (result == MAP_FAILED) store_host_errno();
    if (anonymous) LabelClientMapping(result, length, tag);
    return result;
}

// Darwin's MADV_DONTNEED keeps page contents; Linux's discards them, so it
// maps to MADV_COLD. MADV_FREE_REUSABLE may discard, like MADV_FREE.
int darwin_madvise(void* address, std::size_t length, int advice) {
    int host = -1;
    switch (advice) {
    case abi::DARWIN_MADV_NORMAL: host = MADV_NORMAL; break;
    case abi::DARWIN_MADV_RANDOM: host = MADV_RANDOM; break;
    case abi::DARWIN_MADV_SEQUENTIAL: host = MADV_SEQUENTIAL; break;
    case abi::DARWIN_MADV_WILLNEED: host = MADV_WILLNEED; break;
    case abi::DARWIN_MADV_DONTNEED: host = MADV_COLD; break;
    case abi::DARWIN_MADV_FREE: host = MADV_FREE; break;
    case abi::DARWIN_MADV_FREE_REUSABLE: host = MADV_DONTNEED; break;
    default: return 0;
    }
    errno = 0;
    const int result = ::madvise(address, length, host);
    if (result != 0 && errno == EINVAL && (host == MADV_COLD || host == MADV_FREE)) return 0;
    if (result != 0) store_host_errno();
    return result;
}

int darwin_msync(void* address, std::size_t length, int flags) {
    return ErrnoCall<&::msync>::call(address, length, generated::msync_to_host(flags));
}

}

void register_memory(loader::HostLibrary& library) {
    define(library, "_mmap", &darwin_mmap);
    define(library, "_munmap", &ErrnoCall<&::munmap>::call);
    define(library, "_mprotect", &ErrnoCall<&::mprotect>::call);
    define(library, "_madvise", &darwin_madvise);
    // libsyscall's alias of madvise: same advice values, -1 and errno on failure.
    define(library, "_posix_madvise", &darwin_madvise);
    define(library, "_msync", &darwin_msync);
    define(library, "_mlock", &ErrnoCall<&::mlock>::call);
    define(library, "_munlock", &ErrnoCall<&::munlock>::call);
}

}
