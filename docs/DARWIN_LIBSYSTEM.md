# Darwin libSystem and libc++

## libSystem (`src/darwin`, `Nightcap::Darwin`)

`make_libsystem()` returns a `HostLibrary` named `/usr/lib/libSystem.B.dylib`.
Each entry is a host function. Where Darwin and glibc share an ABI, the entry
is the glibc function itself. Where they differ, a translating function stands
in its place.

- **errno.** Mach-O code reads errno through `__error()`, which returns a
  thread-local Darwin errno. `ErrnoCall<f>` clears host errno, calls `f`, and
  maps any error to Darwin numbering. On success it leaves Darwin's errno
  unchanged. Functions that return an error number (`posix_memalign`,
  `strerror_r`, `memset_s`) return it in Darwin numbering. The numbers differ
  from 35 up, and 11 and 35 are swapped (EDEADLK/EAGAIN).
- **ctype.** Darwin's `<ctype.h>` macros compile to inline reads of
  `_DefaultRuneLocale` at offset 0x3c, so the client depends on the table's
  layout. Nightcap provides a C-locale `_RuneLocale` with Darwin's class bits.
- **xlocale.** A Darwin `locale_t` points to an object holding a glibc
  locale; null is the C locale and `LC_GLOBAL_LOCALE` (-1) the global one.
  The `_l` functions run their glibc counterparts under `uselocale`.
  `__maskrune_l` answers Darwin's class and width bits from the host's wide
  classifiers. `localeconv` copies into Darwin's `struct lconv`, whose
  `int_n_cs_precedes` and `int_p_sep_by_space` are in the opposite order from
  glibc's.
- **Threads.** Darwin code reaches its thread-specific data through `%gs`
  (libmimalloc reads `%gs:0`). `attach_thread()` points GS at a per-thread
  block whose slot 0 is `pthread_self()` and slot 1 is the errno location. Call
  it on each thread before it runs Mach-O code; threads from Darwin
  `pthread_create` attach themselves.
- **pthread objects.** Mutexes, condition variables, once and attributes keep
  Darwin's sizes and static-initializer signatures, so statically initialized
  objects work. They are built on futexes. The rwlock embeds glibc's, whose
  all-zero state is its initializer. `__ulock_wait`/`__ulock_wake` map to
  futexes.
- **stdio.** A Darwin `FILE` (152 bytes) wraps a glibc stream held in
  `_cookie`, and glibc does the buffering. `_r` and `_w` stay 0, so Darwin's
  inline `getc`/`putc` call `__srget`/`__swbuf` on every character. The
  standard streams wrap glibc's own, so forwarded `printf` and `puts` share
  their buffer.
- **Sockets.** Darwin's `sockaddr` starts with a length byte and a one-byte
  family; addresses are converted both ways at every call. `msghdr`,
  control messages (4-byte padding, 12-byte header), `addrinfo` and `ifaddrs`
  are rebuilt in Darwin layout. Linux's `AF_PACKET` interface entries become
  `AF_LINK` ones, and `ifa_data` is null. Socket options map by level; the
  timeouts convert `timeval`, and `SO_ERROR` and `SO_TYPE` values are
  translated. `SO_NOSIGPIPE` is kept per socket, by its `SO_COOKIE`, so
  duplicates share it. Sends, `write` and `writev` to such a socket use
  `MSG_NOSIGNAL`, at one extra `getsockopt` per call while any socket has it.
- **Signals.** Signal numbers and the 32-bit `sigset_t` are translated;
  `SIG_SETMASK` leaves signals Darwin can't name as they were. A Darwin
  handler runs behind a host trampoline that builds Darwin's `siginfo` and
  `ucontext` (with an `mcontext64`) and copies register, FPU and mask changes
  back, as Darwin's `sigreturn` does. The trampoline attaches the thread
  first, since a signal can land on a host thread. A host handler that
  Darwin code replaces reads as `SIG_DFL`, and setting `SIG_DFL` puts it
  back. `signal` has BSD semantics (`SA_RESTART`, handler stays).
- **Jumps and contexts.** `setjmp`/`longjmp` (which save the mask),
  `_setjmp`/`_longjmp`, and `getcontext`/`makecontext`/`setcontext` are
  assembly over Darwin's `jmp_buf` and 768-byte `_XOPEN_SOURCE` `ucontext_t`.
  The client's fibers start with `setcontext` and then switch with
  `_setjmp`/`_longjmp`. `setcontext` restores every general register except
  `r11`, plus the FPU control words, and jumps without touching the target
  stack. Like Darwin's, it is for contexts made at a call boundary, so it
  skips vector registers and `rflags`; a context a signal handler received is
  resumed by returning from the handler, not by `setcontext`. None of this
  keeps a CET shadow stack, so `signal.cc` is built without the shadow-stack
  marking and binaries that link it never turn shadow stacks on.
- **Files.** `stat`, `statfs` and `dirent` use the `$INODE64` layouts.
  `open`, `fcntl`, `poll`, `lseek`, `pathconf`, `mmap` and `msync` translate
  their flags and commands. Paths have a 1,024-byte limit. xattr names get a
  `user.` prefix.
- **System information.** `sysctl` and `sysctlbyname` answer the names the
  client reads (`hw.*`, `hw.optional.*`, `machdep.cpu.*`, `kern.*`) from
  CPUID, sysfs and `sysconf`; everything is read-only. `kern.proc` and
  `kern.procargs2` come from `/proc`, and `p_flag` never has `P_TRACED`; the
  process's own entries name the Mach-O executable, not the host loader.
  Route dumps (`NET_RT_DUMP`, `NET_RT_FLAGS`) come from `/proc/net/route`
  and `/proc/net/ipv6_route`, with a link address as the gateway of a route
  that has none.
  Unknown names, `sysctl.proc_translated` and Arm features give `ENOENT`, as
  on an Intel Mac. Short buffers follow xnu: `ENOMEM` with nothing copied,
  except process and route tables, which get the whole records that fit.
  `proc_pidinfo` supports `PROC_PIDLISTFDS`. `src/darwin/identity.h` names
  the macOS release (14.6.1, 23G93, with that build's kernel version) and
  model (`MacBookPro16,1`) reported here and by `uname`. `getrusage`
  reports `ru_maxrss` in bytes. `mach_absolute_time` counts nanoseconds of
  `CLOCK_MONOTONIC_RAW` (timebase 1/1). `uuid_generate` makes random UUIDs.
  `gethostuuid` gives a version 4 UUID derived with HMAC-SHA256 from a fresh
  random launch nonce, keyed by the application-specific machine identity
  (itself HMAC-SHA256 of Nightcap's application ID, keyed by the machine-id).
  The raw machine-id is never exposed. The UUID is cached within the process
  and changes each launch. Without a machine-id or secure randomness it fails
  with `EWOULDBLOCK`. IOKit's platform expert (`IOPlatformExpertDevice`, or
  `IOService:/`) reports the same UUID as `IOPlatformUUID` and a 12-character
  `IOPlatformSerialNumber` derived from it, starting with `C02` and using the
  no-vowel serial alphabet. The serial also changes each launch. `model` and
  `manufacturer` remain NUL-terminated data containing `MacBookPro16,1` and
  `Apple Inc.`. When the UUID is unavailable, both identity properties are absent.
  `CGDisplayIOServicePort` gives the main display its own entry, whose only
  property is `IOFBMemorySize`, the bytes the host sets with
  `set_video_memory_size` (absent at 0).
- **dyld.** The host calls `set_loaded_images(linker.images())` after
  loading. `_dyld_image_count` and `_dyld_get_image_name` list the Mach-O
  images, main executable first; `_NSGetExecutablePath` gives its path, or
  the size it needs when the buffer is short.
- **Mach.** Port names cover the task, host, clocks, threads and
  semaphores; rights to those aren't counted, so `mach_port_deallocate` on a
  known name only succeeds, and names are never reused. A thread's name dies
  with the thread. `task_info` (`TASK_BASIC_INFO_64`, `MACH_TASK_BASIC_INFO`,
  `TASK_THREAD_TIMES_INFO`, `TASK_VM_INFO`), `thread_info` (basic and
  identifier), `host_statistics(64)` (`HOST_VM_INFO`, `HOST_VM_INFO64`,
  `HOST_CPU_LOAD_INFO`) and `host_processor_info` read `/proc` and
  `getrusage`. A flavor that grew fills the largest revision the caller's
  count allows, as xnu does. `phys_footprint` is anonymous and shared memory,
  resident or swapped. Basic-info times are those of exited threads on Darwin;
  here they are 0 and `TASK_THREAD_TIMES_INFO` holds all of it.
  `semaphore_*` hand a signal straight to a waiter, `signal_all` wakes only
  current waiters, and destroying one ends its waits with `KERN_TERMINATED`.
  `vm_allocate` maps zeroed pages (`VM_FLAGS_FIXED` never replaces a
  mapping).
- **Mach IPC.** Message ports live in one in-process space
  (`ipc_*.cc`): a name holds a port's receive and send rights together, each
  send-once right has its own name, and send rights are counted, with
  no-senders, dead-name, send-once, port-deleted and port-destroyed
  notifications. `mach_msg` copies messages into per-port queues (limit 5,
  send-once exempt), carries port and out-of-line descriptors, honours send
  and receive timeouts in milliseconds, `MACH_RCV_LARGE` and trailer requests,
  and receives from port sets (a port is in at most one set). Kernel-object
  ports and the bootstrap port aren't queues, so a send to one fails with
  `MACH_SEND_INVALID_DEST`. The process is its own launchd:
  `bootstrap_check_in` creates a service that `bootstrap_look_up` then finds;
  anything else is `BOOTSTRAP_UNKNOWN_SERVICE`. Exception ports keep xnu's 14
  slots per task, host and thread; nothing raises exceptions into them. The
  client's Crashpad registers its handler only after a handshake with
  `RobloxCrashHandler`, which can't reach an in-process port, so it starts
  without one. `thread_get_state` reads the calling thread only (the one
  caller is `SimulateCrash`); for another thread it returns `KERN_FAILURE`.
- **Blocks and dispatch.** Blocks follow Darwin's layout: refcounts live in
  the flags word, and a `__block` variable moves to the heap on its first
  copy and stays shared through `forwarding`. Captured objects go through
  hooks (`set_block_object_hooks`); until libobjc installs its own, only
  dispatch objects are retained. Dispatch objects start with an isa word and
  a refcount; the main and global queues are static. One worker pool runs
  all five global queues in FIFO order, ignoring QoS. A serial queue runs on
  its target by queuing its drain there, so pending items and `dispatch_after`
  timers keep it alive; created queues are always serial. Workers start on
  demand up to the core count, not counting workers blocked in dispatch
  waits; past that a manager thread adds one every 20 ms while work waits and
  fewer than the core count are running, up to 64. Workers have 1 MiB stacks
  and exit after 10 s idle. `dispatch_time` uses `mach_absolute_time`'s
  clock. Finalizers run asynchronously on the target queue. `dispatch_data`
  is contiguous (`data_bytes()`). Only the host runs the main queue, through
  `drain_main_queue()` in `nightcap/darwin/dispatch.h`;
  `set_main_queue_wakeup()` tells a run loop when it becomes non-empty. A
  `dispatch_sync` onto a queue the caller already runs aborts, as it crashes
  on Darwin.
- **Malloc zones.** The default zone (`DefaultMallocZone`) is a version-10
  `malloc_zone_t` over the host malloc family, the allocator `_malloc` uses.
  Zones Mach-O code registers (libmimalloc's) are called through their own
  function pointers, and members past a zone's version are never read.
  `malloc_zone_from_ptr` asks Mach-O zones in registration order
  (`claimed_address`, then `size`); glibc can't size a foreign pointer, so the
  host zones answer last, for any 16-byte-aligned pointer nobody else claims.
  Destroying a created zone keeps its memory valid. libmimalloc interposes
  this whole API on Darwin; the loader has no interposition, so Mach-O code
  gets this implementation.
- **Processes and events.** `posix_spawn` attribute and file-action objects
  are heap objects behind Darwin's pointer types, translated to host ones at
  each spawn; `POSIX_SPAWN_CLOEXEC_DEFAULT` closes every descriptor the
  actions don't name, and SETEXEC and START_SUSPENDED give `ENOTSUP`.
  Children are host executables. A Mach-O file (thin or fat magic) is
  re-executed through the command given to `set_spawn_runner`, normally
  `nightcap-run` with the parent's flags; with none set it fails with
  `ENOEXEC`. There is no cross-process Mach IPC, so a child cannot hand
  ports back to its parent. `malloc` and `calloc` go to the client's
  libmimalloc once it is loaded, because the client checks its allocations
  come from it. A kqueue
  is an epoll descriptor: READ and WRITE register the descriptor, TIMER,
  SIGNAL and PROC knotes own a timerfd, signalfd or pidfd, VNODE knotes share
  one inotify descriptor, and an eventfd wakes waiters for EVFILT_USER.
  `close` drops a descriptor's knotes, visiting only the kqueues that hold
  some. EVFILT_SIGNAL sees only signals
  blocked in the receiving thread and consumes them. Named semaphores are the
  host's, with Darwin's `SEM_FAILED` and 31-byte name limit. `termios` is
  translated both ways (72-byte layout, own `c_cc` indexes). `sendfile` sends
  headers, file and trailers with Darwin's `len` accounting and never raises
  SIGPIPE. `connectx` binds and connects; `CONNECT_RESUME_ON_READ_WRITE` is
  `TCP_FASTOPEN_CONNECT`.
- **dl.** The host calls `set_linker(&linker)`. `dlopen` finds host libraries
  by install name (framework shorthand, bare names and `libSystem.dylib`
  resolve as dyld's defaults do) and already loaded images by path or
  install name; it never loads a new image, and a miss sets `dlerror`.
  `dlsym` handles `RTLD_DEFAULT`, `RTLD_SELF`, `RTLD_MAIN_ONLY`, `dlopen(NULL)`
  and `RTLD_NEXT`, which searches the libraries loaded after the caller's
  image, found from the return address. `dladdr` names the image and nearest export, without the
  Mach-O underscore; host libraries match exact symbol addresses only.
- **Small entries.** os_log is a sink: `os_log_type_enabled` says yes to
  default, error and fault, and messages are dropped. `backtrace` walks frame
  pointers within the thread's stack; `backtrace_symbols` writes Darwin's line
  format, naming Mach-O frames by image and nearest export and host frames
  by the host's `dladdr`. `__tlv_atexit` destructors run at thread
  exit and `exit()`, before the loader frees the thread's TLV blocks. `__res`
  stays zeroed until a libresolv `res_9_init` fills it.
- **Unwinding.** libSystem re-exports libunwind on macOS. Here the Linker
  binds libSystem's `_Unwind_*`, `__unw_*` and `__register_frame` imports to
  the libunwind inside the Mach-O libc++, so one unwinder serves every
  image. `_dyld_find_unwind_sections` hands it each image's `__unwind_info`
  and `__eh_frame`. With `__unw_add_dynamic_fde` bound, the client registers
  its generated code one FDE at a time, as on macOS. For a host address it
  hands over the host object's `.eh_frame` (found with `_dl_find_object`), so
  an exception can cross a host function that calls back into Mach-O code.
  The exception is a host frame whose CIE names a personality routine:
  libgcc's and libstdc++'s can't read libunwind's context, so the lookup
  refuses it and the throw ends in `std::terminate`. glibc's `qsort` has such
  frames, so `qsort` and `bsearch` are Nightcap's own (`sort.cc`), whose frames
  need no cleanup.

## Generator (`tools/darwin-gen`)

`darwin_gen.py` reads Apple's open-source headers (APSL 2.0), pinned in the
script, and writes `src/darwin/generated/`:

- `abi.h`: Darwin constants and struct layouts, with `static_assert`s.
- `translate.h`: Darwin-to-host mappers for each enum and flag group. Host
  constants are matched by name, so a name the host lacks drops out.
- `functions.cc`: a forwarder for each libSystem import that the hand-written
  code doesn't define and whose Darwin and glibc declarations have the same
  ABI. The imports are the client's (`imports.txt`) and those of the Mach-O
  libc++ (`runtime-imports.txt`). `derive.py` compares scalar kinds and the
  layout of every record reached through a pointer, field names included. A
  variadic function forwards to its `v` variant.
- `coverage.txt`: every import, how it is provided, and why the rest need
  code.

Types can't show which integer parameters carry constants. `[derive.params]`
maps those to constant groups. When both sides give every constant in a group
the same value, the forwarder passes it through; otherwise it calls the
group's mapper. An unmapped parameter whose name looks like a constant
(`flags`, `sig`, `which`) is refused. `deny` lists functions that match in ABI
but not in meaning, such as `dlopen`. Imports the Linker takes from libunwind
are read from `is_unwinder_symbol` in `src/loader/linker.cc`.

A `NAME=VALUE` entry in a header list is a `#define` (`<ucontext.h>` needs
`_XOPEN_SOURCE`). Records with bit-fields, and members of an unnamed record
type (`extern_proc`'s `p_un`), become opaque storage of the same size and
alignment. Packed records (`#pragma pack(4)` in the mach info headers) are
emitted under the same packing.

The headers are never committed; only the numbers and layouts taken from them
are. `tools/darwin-gen/sysroot/` holds Nightcap's own versions of the few
headers Apple doesn't publish (Libm's `<math.h>` and `<fenv.h>`,
`<nl_types.h>`).

```sh
python3 -I tools/darwin-gen/darwin_gen.py fetch     # once; ~/.cache/nightcap/apple-oss
python3 -I tools/darwin-gen/darwin_gen.py generate
python3 -I tools/darwin-gen/darwin_gen.py imports RobloxPlayer libmimalloc.3.dylib   # new client build
# After an LLVM bump: link libc++ with -undefined dynamic_lookup, then
python3 -I tools/darwin-gen/darwin_gen.py imports --runtime libc++.1.dylib
```

The `darwin_generated_is_current` test fails when the generated files are
stale. It is skipped without clang or the fetched headers.

## Checking coverage

`nightcap-darwin-tbd` prints a TBD stub of the table. Mach-O code linked
against it binds two-level to libSystem, as the client does, and can only
import symbols that Nightcap provides.

Coverage: `nightcap-loader-probe --list` shows no libSystem import of the
client unbound. `coverage.txt` still lists 6 entries as needing code; the
loader supplies two of them (`dyld_stub_binder`, `__tlv_bootstrap`, which the
TBD stub lists too) and the client binds the others weakly or not at all.

`generate` refuses to drop a forwarder that `coverage.txt` already lists, for
example on a host whose glibc lacks `strlcpy`; `--accept-loss` overrides that.
`[derive] darwin_only` names the headers that have no host counterpart. Any
other header that doesn't compile is an error.

## libc++ (`cmake/NightcapLibcxx.cmake`)

The client's `/usr/lib/libc++.1.dylib` is LLVM's libc++ with libc++abi and
libunwind linked in, built as x86-64 Mach-O with clang and ld64.lld. It
exports all 380 symbols the client imports from it. The host's libstdc++
can't stand in, for three reasons:

- C++ exceptions unwind through Mach-O compact unwind (`__unwind_info`).
- libc++'s inline code embeds macOS pthread layouts.
- The client calls the `std::__1` ABI.

Configure fetches llvm-project at `llvmorg-23.1.4` into
`~/.cache/nightcap-llvm/src` (`NIGHTCAP_LLVM_SOURCE_DIR`): a shallow, sparse
clone checked against its pinned commit. It also runs `darwin_gen.py fetch`.
The build writes a sysroot with `darwin_gen.py sysroot` (Apple's headers, one
directory per include path so `#include_next` chains work, plus
`flags.txt`) and the generated `libSystem.tbd`. It then builds the runtimes
with `cmake/NightcapDarwinToolchain.cmake` and copies the dylib to
`build/darwin-root/usr/lib/`, a system root for the Linker. Filesystem and
the time-zone database are off; the client imports neither.
`-DNIGHTCAP_BUILD_LIBCXX=OFF` skips all of it.

The build is about 90 compiles, 16 seconds on 32 cores.

```sh
nightcap-loader-probe --system-root build/darwin-root RobloxPlayer
```
