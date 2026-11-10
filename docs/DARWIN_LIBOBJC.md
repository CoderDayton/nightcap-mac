# Objective-C runtime

`make_libobjc()` returns a `HostLibrary` named `/usr/lib/libobjc.A.dylib`.
It is Nightcap's own runtime for the ObjC 2 ABI that Apple's compiler emits:
class, metaclass, method-list, protocol and category layouts are the compiler's;
the state the runtime adds sits beside them.

```cpp
linker.add_host_library(make_libsystem());
linker.add_host_library(make_libobjc());
attach_objc(linker);              // before run_initializers
```

`attach_objc` does what libobjc does with dyld. Before any initializer runs it
maps every image, dependencies first: selector references are uniqued in place,
protocols and classes registered, categories attached. `+load` runs before each
image's own initializers. `nightcap-loader-probe` calls `map_objc_images`
instead, which maps without running anything and reports the result.

## What it covers

- **Messaging.** `objc_msgSend`, `_stret`, `Super2` and `Super2_stret` are
  assembly stubs (`objc_msgsend.cc`). A hit probes the class's cache table using
  only `r10` and `r11`, because `rax` carries the vector-register count of
  variadic methods. A miss saves every argument register and calls the runtime.
  Messages to nil return zero in `rax`, `rdx`, `xmm0` and `xmm1`.
- **Lookup.** Methods are copied into a per-class table on realize, so big and
  relative (small) method lists both load. Categories replace a class's own
  methods. `+initialize` runs superclass-first on the first message to a class.
  An unhandled selector tries `+resolveInstanceMethod:` and then aborts with the
  class and selector named.
- **Instance layout.** A subclass compiled against a smaller superclass than the
  host defines has its ivar offsets moved up (`slide_ivars`), which is how the
  client's `NSView` and `NSWindow` subclasses will sit on our AppKit.
- **NSObject** is defined here, as in libobjc, with the root methods and the
  `+alloc` / `+new` / `-retain` / `-release` family.
- **ARC.** Retain and release use a count in a 16-byte header before each
  instance. Blocks are copied and released through the Blocks runtime, dispatch
  objects through `dispatch.cc`. The `ReturnValue` entry points skip dyld's
  fast-path handshake: autoreleased returns are plain autoreleases, which is
  valid. Weak references, associated objects, atomic and copy property
  accessors, `objc_sync_*` and autorelease pools are implemented.
- **Exceptions.** ObjC exceptions are C++ exceptions of Nightcap's Mach-O
  libc++. `objc_exception_throw`, `objc_begin_catch` and `__objc_personality_v0`
  forward to libc++abi. `@catch(id)` and `@catch(Foo *)` match through a
  `can_catch` in the typeinfo vtable (`_objc_ehtype_vtable`) and take only
  exceptions that `@throw` raised, so a C++ `int` passes an `@catch(id)`.

## Limits

- Tagged pointers: bit 0 set, bits 1-3 select one of seven classes, 7 selects an
  extended class by bits 4-11. The stubs read a shared table filled by
  `tagged_register`; Foundation tags `NSNumber`. There is no Apple-style
  obfuscation, because only Foundation makes them. Retain, release, weak and
  associated-object calls ignore them.
- A class whose superclass is never defined stays unrealized and is listed by
  `map_objc_images`. Seven of RobloxPlayer's 63 classes are in that state until
  AppKit and Foundation exist; so are the two categories on external classes.
- A missed lookup returns `nc_objc_msgForward` (or `_stret`). It tries
  `forwardingTargetForSelector:`, then `methodSignatureForSelector:` and
  `forwardInvocation:` through Foundation's `NSInvocation`, then
  `doesNotRecognizeSelector:`. `objc_call.cc` lays out System V arguments from
  the type encoding, so any argument or return mix forwards.
- ObjC exceptions raised inside host code (Foundation, forwarding) unwind through
  host frames by CFI alone: the runtime and Foundation sources build with
  `-fno-exceptions`, so those frames carry no libstdc++ personality and run no
  destructors on the way out. A lock held by such a frame stays held.
- Classes and categories whose superclass or target is not yet mapped wait in a
  pending list and are retried after every later image.
- The public runtime API is the subset the client and our own frameworks use:
  `objc_getClass`, `sel_registerName`, `objc_allocateClassPair` and its
  relatives, `class_addMethod` and `class_addIvar`, and the ones above.

## Tests

`tests/darwin/objc_*.cc` load fixtures compiled with `clang` and no SDK:
messaging, `super`, categories, protocols, `+load` / `+initialize`, struct,
variadic and floating-point returns, retain counts and pools, ARC-compiled
code (weak, properties, associated objects, blocks), ObjC++ exceptions, and
ivar sliding over a host-defined superclass.
