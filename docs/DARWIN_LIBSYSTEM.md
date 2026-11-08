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
- **Files.** `stat`, `statfs` and `dirent` use the `$INODE64` layouts.
  `open`, `fcntl`, `poll`, `lseek`, `pathconf`, `mmap` and `msync` translate
  their flags and commands. Paths have a 1,024-byte limit. xattr names get a
  `user.` prefix.

## Generator (`tools/darwin-gen`)

`darwin_gen.py` reads Apple's open-source headers (APSL 2.0), pinned in the
script, and writes `src/darwin/generated/`:

- `abi.h`: Darwin constants and struct layouts, with `static_assert`s.
- `translate.h`: Darwin-to-host mappers for each enum and flag group. Host
  constants are matched by name, so a name the host lacks drops out.
- `functions.cc`: forwarders for functions whose signatures use only builtin
  types or layouts identical on both, each with errno translation where the
  spec asks for it. Variadic functions and translated structs stay hand-written.

`spec.toml` lists what to generate. The headers are never committed; only the
numbers and layouts taken from them are.

```sh
python3 -I tools/darwin-gen/darwin_gen.py fetch     # once; ~/.cache/nightcap/apple-oss
python3 -I tools/darwin-gen/darwin_gen.py generate
```

The `darwin_generated_is_current` test fails when the generated files are
stale. It is skipped without clang or the fetched headers.

## Checking coverage

`nightcap-darwin-tbd` prints a TBD stub of the table. Mach-O code linked
against it binds two-level to libSystem, as the client does, and can only
import symbols that Nightcap provides.

Coverage: 288 of RobloxPlayer's 574 libSystem imports (errno, string, stdlib,
ctype, math, pthread, file I/O, mmap). Check it with
`nightcap-loader-probe --list`. Still missing: mach, dispatch, stdio, sockets,
signals, time, processes, `dl*`, Blocks, os_log, malloc zones.

## libc++ (planned)

libc++, libc++abi and libunwind will be built from pinned LLVM source as x86-64
Mach-O dylibs, using clang and ld64.lld. They will compile against Nightcap's
own Darwin C headers and link against the generated `libSystem.tbd`. They
can't map onto the host's libstdc++, for three reasons:

- C++ exceptions unwind through Mach-O compact unwind (`__unwind_info`).
- libc++'s inline code embeds macOS pthread layouts.
- The client calls the `std::__1` ABI.
