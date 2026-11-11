# Foundation

Nightcap's Foundation is C++ written on its own Objective-C runtime
(`docs/DARWIN_LIBOBJC.md`). `make_foundation()` returns the host library at
`/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation`;
`make_corefoundation()` returns CoreFoundation (see below). Add libobjc first.

## What exists

- **Strings.** `NSString` stores UTF-16, as Foundation does, and answers the
  compiler's constant strings in place (`NSConstantString` reads the literal's
  flags, pointer and length; its instances are static, so reference counting
  skips them). `stringWithFormat:` runs a format engine with `%@`, the length
  modifiers and `*` widths. Paths, percent encoding, `NSMutableString` and
  `NSCharacterSet` are included.
- **Numbers.** Integers up to 56 bits and booleans are tagged pointers (tag 3);
  doubles and wider integers are heap objects.
- **Collections.** `NSArray`, `NSDictionary`, `NSSet` and their mutable forms,
  `NSEnumerator`, fast enumeration for `for ... in`, literals and subscripts,
  block enumeration and comparator sorts. Dictionaries hash by `-hash` and
  compare with `-isEqual:`.
- **Data and values.** `NSData` (base64, files), `NSDate`, `NSUUID`, `NSNull`,
  `NSError`, `NSJSONSerialization`.
- **Runtime support.** `NSMethodSignature`, `NSInvocation`, `NSException`,
  `NSAutoreleasePool`, `NSLock`, `NSRecursiveLock`, `NSCondition`.
- **System.** `NSProcessInfo`, `NSThread`, `NSNotificationCenter`,
  `NSFileManager`, and an `NSInputStream` that guest classes can subclass.
- **Bundles and URLs.** `NSBundle` reads the XML `Info.plist`
  (`set_main_bundle_path` points it at RobloxPlayer.app). `NSURL` is an
  RFC 3986 parser that resolves relative references against a base and edits
  paths; parts stay percent-encoded.
- **URL loading.** `NSURLRequest`/`NSMutableURLRequest`, `NSHTTPURLResponse`,
  `NSURLSession` data tasks (completion handlers run on a worker thread) and
  `NSURLConnection` synchronous requests, over libcurl. Redirects are
  followed, `Set-Cookie` fills the in-memory `NSHTTPCookieStorage`, and
  matching cookies are sent. `-DNIGHTCAP_CURL=AUTO|ON|OFF` picks libcurl
  (AUTO uses it when found); without it every request fails with
  `NSURLErrorDomain` -1009. No delegates, uploads or downloads to files.
- **Files and processes.** `NSFileHandle`, `NSFileManager` URL methods, and
  `NSTask` over `spawn_process()`, which runs Mach-O programs through the
  runner set by `set_spawn_runner`.
- **Other.** `NSOperationQueue` (`+mainQueue` runs blocks on the main dispatch
  queue), `NSPredicate` (`predicateWithBlock:` only), keyed archives of
  property-list graphs, and no-op `NSAppleEventManager`,
  `NSBackgroundActivityScheduler`. `NSDistributedNotificationCenter` delivers
  inside the process only.
- **Misc.** `NSLocale` (from `LC_ALL`/`LANG`), `NSTimeZone` (`TZ` or
  `/etc/localtime`), an in-memory `NSUserDefaults`, `NSOrderedSet`.
- **Run loops.** `NSRunLoop` per thread with an eventfd wake, `NSTimer`, and
  version-0 `CFRunLoopSource`s. Every mode behaves as the common mode. The main
  loop drains the main dispatch queue each turn.
- **GameController.** `GCController` with an extended gamepad (buttons, triggers,
  thumbsticks, d-pad), value and pressed handlers, the paused handler, player
  index and the connect/disconnect notifications. SDL's gamepad owner
  (`src/platform`, from Nightcap 0.x) feeds it from the SDL event pump. Motion,
  battery, haptics and lights are not implemented.
- **Camera and web preferences.** `AVCaptureDevice` lists no cameras (there is
  no capture pipeline), and `WebPreferences` takes and drops its flags until the
  web view lands.
- **Key-value observing.** `NSObject` keeps observers per key and notifies them
  from `willChangeValueForKey:`/`didChangeValueForKey:`, with the new, old,
  initial and prior options. Setters are not swizzled: a key notifies only
  where our classes announce it (today, `NSView`'s `window`). Key paths are
  single keys.
- **Functions and constants.** `NSLog`, `NSStringFromClass`, `NSClassFromString`,
  selector conversions, `NSSearchPathForDirectoriesInDomains`, two rectangle
  helpers, and the string constants the client imports.

## Not yet

Session delegates, `NSURLSession` upload and download tasks, persistent cookies,
`NSPredicate` format strings, archiving of arbitrary classes (`NSCoding`),
persistent `NSUserDefaults`, date formatting.

## CoreFoundation

`src/darwin/corefoundation.cc` is toll-free bridged: a `CFTypeRef` is a
Foundation object, `CFRetain`/`CFRelease` are `retain`/`release`, and most
functions send one message. Create/Copy functions return owned references, Get
functions borrowed ones. It exports all 111 imports RobloxPlayer takes: strings
(UTF-8, ASCII, Latin-1, MacRoman, UTF-16), arrays, dictionaries, sets, data,
numbers, booleans, UUIDs, URLs, bundles, preferences (backed by
`NSUserDefaults`), locale, time zone, run loops and sources, the type-callback
structs and the system-version keys. Type IDs are Nightcap's own values.
Distributed notifications are no-ops, and run loop sources support version 0
only.

## Security and CoreText

`make_security()` serves generic-password keychain items (`SecItemAdd`,
`SecItemCopyMatching`, `SecItemDelete`, keyed by account) with the macOS status
codes. By default they live in `$XDG_DATA_HOME/nightcap/keychain`, a private
file (mode 0600, replaced atomically, hex-encoded, not encrypted). With
`NIGHTCAP_USE_LIBSECRET=1` and a build that found libsecret
(`-DNIGHTCAP_LIBSECRET=AUTO|ON|OFF`) they live in the desktop keyring
(GNOME Keyring, KWallet) instead, as carryover's sign-in storage did; that path
is exercised by `NIGHTCAP_KEYRING_TEST=1 darwin_test --gtest_filter='*Keyring*'`.
Other item classes are refused. `make_coretext()` only supplies type IDs for
`CTFont` and `CTRun`, which no object here has.

## CoreAudio and AudioToolbox

`make_coreaudio()` is the HAL over SDL audio (`src/audio/`, from carryover).
`start_audio()` runs on the main thread before the client loads; without SDL,
or if it fails, there are no devices. Devices are SDL's: object 2 and 3 are
the default output and input, physical devices start at 16 and keep their ID
for the process (UID `nightcap-output:<name>`). Every device runs Float32
interleaved at SDL's rate and channel count; `bsiz` sets the IOProc buffer,
`volm`/`mute` become sink gain. Listeners run on a thread of their own; SDL's
device events (from the SDL AppKit backend) rescan and fire `dev#`, and a
removed device fires `livn`. An IOProc or output unit may stop itself from
inside its callback; a stop from elsewhere waits for the callback to return.

`make_audiotoolbox()` has one component, the HAL output unit (`auou`/`ahal`):
render to an output device or capture from an input device with
`AudioUnitRender` inside the input callback, in any interleaved PCM format SDL
converts. CoreAudio's 5.0 and 7.1 layouts are reordered into SDL's (5.0 gets
a silent LFE). `AudioConverter` converts PCM through SDL audio streams and AAC
through libavcodec (`-DNIGHTCAP_FFMPEG=AUTO|ON|OFF`; without it AAC returns
`fmt?`); the encoder's `cmgc` cookie is an ES descriptor, which
`AudioFormatGetProperty('fmti')` reads back. Tests run on SDL's dummy driver
(`tests/darwin/coreaudio_test.cc`).

## CoreVideo, CoreMedia and VideoToolbox

The objects are Objective-C objects, so `CFRetain` and `CFRelease` work on
them. `make_corevideo()` holds pixel buffers in host memory, 64-byte aligned
rows: `420v`/`420f` (two planes), `y420`/`f420` (three), `BGRA`, `RGBA` and ARGB
(one).
Planar buffers answer the per-plane getters and packed ones the whole-buffer
getters. No buffer has an IOSurface, and `CVMetalTextureCacheCreate` fails
until there is a Metal device (`docs/DARWIN_METAL.md`). `make_iosurface()` has
`IOSurfaceGetAllocSize` only.

`make_coremedia()` has `CMTime`, block buffers (own memory, client memory freed
by the default allocator or kept with `kCFAllocatorNull`, memory made and freed
by a `CFAllocatorCreate` allocator, custom block sources, views onto another
buffer), sample buffers with per-sample attachments, and
H.264/HEVC format descriptions made from parameter sets or from an `avcC`/`hvcC`
atom; the picture size is read from the SPS, cropping included.

`make_videotoolbox()` decodes and encodes H.264 and HEVC through libavcodec
(`-DNIGHTCAP_FFMPEG`; encoding needs libx264/libx265), in software: a 1080p
stream costs CPU that VideoToolbox's hardware path would not, and each session
logs its codec and size. Work runs on the caller's thread, so a frame's
callback has run when `DecodeFrame`/`EncodeFrame` returns, and a failed frame
reports through both the callback and the return value. Every decode call gets
exactly one callback: the client's Video2 decoder counts them, so a
`DoNotOutputFrame` packet and a packet with no picture in it answer with a NULL
image and `FrameDropped`. Decoded frames are converted to the pixel format the
session asked for (`y420` or `BGRA` from the client). Sessions that require a
hardware codec are served in software all the same, because every encoder
session and the preferred decoder entries ask for one;
`UsingHardwareAccelerated…` reads false, which the client only logs. Every
encoded sample has an attachments dictionary, with `NotSync` on all but key
frames. A changed stream needs a new session (`CanAcceptFormatDescription` is true only
for the same parameter sets). `tests/darwin/video_test.cc` encodes a moving
picture and decodes it back for both codecs.

## Limits

- Collections are not thread-safe against concurrent mutation, as on macOS.
- An `NSException` raised by Foundation unwinds to the guest's `@catch` without
  running host destructors; see `docs/DARWIN_LIBOBJC.md`. Mutating an array,
  dictionary or set while it is fast-enumerated raises `NSGenericException`.
- `UTF8String` on a string that is not Foundation's own returns bytes owned by an
  autoreleased copy, so they live until the pool drains.
- `free`, `realloc` and `malloc_size` hand blocks that belong to the client's
  libmimalloc back to it, since libc++ frees what its `operator new` took.
- `NSData` copies on creation, so `initWithBytesNoCopy:` frees at once when
  asked to take ownership.

## Tests

`tests/darwin/foundation_test.cc` loads `fixtures/foundation_probe.m`, built
with `clang` and no SDK against generated stubs (`nightcap-darwin-tbd
foundation`, `corefoundation`). It covers formatting, literals, subscripts,
fast enumeration, tagged numbers, JSON, character sets, locks, pools and
`forwardInvocation:` for integer, floating-point and struct-returning calls.
