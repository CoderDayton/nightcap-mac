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
  `gethostuuid` gives the host's machine-id hashed with Nightcap's
  application ID (HMAC-SHA256, as machine-id(5) asks), made a version 4
  UUID; IOKit's `IOPlatformUUID` must use `identity::host_uuid()` too.
  Without a machine-id it fails with `EWOULDBLOCK`.
- **dyld.** The host calls `set_loaded_images(linker.images())` after
  loading. `_dyld_image_count` and `_dyld_get_image_name` list the Mach-O
  images, main executable first; `_NSGetExecutablePath` gives its path, or
  the size it needs when the buffer is short.
- **Mach.** Port names cover the task, host, clocks, threads and
  semaphores; rights aren't counted, so `mach_port_deallocate` on a known
  name only succeeds, and names are never reused. A thread's name dies with
  the thread. `task_info` (`TASK_BASIC_INFO_64`, `MACH_TASK_BASIC_INFO`,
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
  mapping). Message passing, port rights and bootstrap (the crash reporter's
  calls) are not here yet.

## Generator (`tools/darwin-gen`)

`darwin_gen.py` reads Apple's open-source headers (APSL 2.0), pinned in the
script, and writes `src/darwin/generated/`:

- `abi.h`: Darwin constants and struct layouts, with `static_assert`s.
- `translate.h`: Darwin-to-host mappers for each enum and flag group. Host
  constants are matched by name, so a name the host lacks drops out.
- `functions.cc`: a forwarder for each of the client's libSystem imports
  (`imports.txt`) that the hand-written code doesn't define and whose Darwin
  and glibc declarations have the same ABI. `derive.py` compares scalar kinds
  and the layout of every record reached through a pointer. A variadic
  function forwards to its `v` variant.
- `coverage.txt`: every import, how it is provided, and why the rest need
  code.

Types can't show which integer parameters carry constants. `[derive.params]`
maps those to constant groups. When both sides give every constant in a group
the same value, the forwarder passes it through; otherwise it calls the
group's mapper. An unmapped parameter whose name looks like a constant
(`flags`, `sig`, `which`) is refused. `deny` lists functions that match in ABI
but not in meaning, such as `dlopen`.

A `NAME=VALUE` entry in a header list is a `#define` (`<ucontext.h>` needs
`_XOPEN_SOURCE`). Records with bit-fields, and members of an unnamed record
type (`extern_proc`'s `p_un`), become opaque storage of the same size and
alignment. Packed records (`#pragma pack(4)` in the mach info headers) are
emitted under the same packing.

The headers are never committed; only the numbers and layouts taken from them
are.

```sh
python3 -I tools/darwin-gen/darwin_gen.py fetch     # once; ~/.cache/nightcap/apple-oss
python3 -I tools/darwin-gen/darwin_gen.py generate
python3 -I tools/darwin-gen/darwin_gen.py imports RobloxPlayer libmimalloc.3.dylib   # new client build
```

The `darwin_generated_is_current` test fails when the generated files are
stale. It is skipped without clang or the fetched headers.

## Checking coverage

`nightcap-darwin-tbd` prints a TBD stub of the table. Mach-O code linked
against it binds two-level to libSystem, as the client does, and can only
import symbols that Nightcap provides.

Coverage: 453 of the client's 583 libSystem imports; `coverage.txt` lists the
rest by reason. Check it against the client with `nightcap-loader-probe --list`.
What remains is Darwin-only (mach messages and port rights, bootstrap,
dispatch, Blocks, os_log, malloc zones, `dl*`) or has a different layout on
Darwin (`termios`, `posix_spawn` objects, named semaphores).

`generate` refuses to drop a forwarder that `coverage.txt` already lists, for
example on a host whose glibc lacks `strlcpy`; `--accept-loss` overrides that.
`[derive] darwin_only` names the headers that have no host counterpart. Any
other header that doesn't compile is an error.

## libc++ (planned)

libc++, libc++abi and libunwind will be built from pinned LLVM source as x86-64
Mach-O dylibs, using clang and ld64.lld. They will compile against Nightcap's
own Darwin C headers and link against the generated `libSystem.tbd`. They
can't map onto the host's libstdc++, for three reasons:

- C++ exceptions unwind through Mach-O compact unwind (`__unwind_info`).
- libc++'s inline code embeds macOS pthread layouts.
- The client calls the `std::__1` ABI.
