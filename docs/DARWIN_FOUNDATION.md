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
  followed, `Set-Cookie` fills `NSHTTPCookieStorage`, and matching cookies
  are sent. `-DNIGHTCAP_CURL=AUTO|ON|OFF` picks libcurl (AUTO uses it when
  found); without it every request fails with `NSURLErrorDomain` -1009. No
  delegates, uploads or downloads to files.
- **Cookie storage.** As on macOS, `NSHTTPCookieStorage` keeps every cookie
  with an expiry date across launches and drops session-only ones; expiry
  comes from `Expires`, `Max-Age` or the `NSHTTPCookieExpires` property. The
  runner saves them through `set_cookie_store` off the client's thread and
  waits for the last save when the client exits. `.ROBLOSECURITY` goes to the
  sign-in store from Nightcap 0.x (`<data>/nightcap/auth/roblox.cookie`, or
  the desktop keyring with `auth.use_libsecret`); the other cookies go to
  `auth/roblox.cookies.json`, mode 0600.
- **Files and processes.** `NSFileHandle`, `NSFileManager` URL methods, and
  `NSTask` over `spawn_process()`, which runs Mach-O programs through the
  runner set by `set_spawn_runner`. A task for the executable given to
  `set_relaunch_handler` (the client relaunching itself for a join link) goes
  to that handler and finishes with status 0.
- **Other.** `NSOperationQueue` (`+mainQueue` runs blocks on the main dispatch
  queue), `NSPredicate` (`predicateWithBlock:` only), keyed archives of
  property-list graphs, and no-op `NSAppleEventManager`,
  `NSBackgroundActivityScheduler`. `NSDistributedNotificationCenter` delivers
  inside the process only.
- **Misc.** `NSLocale` (from `LC_ALL`/`LANG`), an in-memory `NSUserDefaults`,
  `NSOrderedSet`.
- **Time zones.** `NSTimeZone` is the local zone (`TZ` or `/etc/localtime`,
  through `localtime_r`), a tz database zone (`timeZoneWithName:`, links
  included) or a fixed offset (`timeZoneForSecondsFromGMT:`), each answering
  offset and abbreviation per date. Abbreviations are tzdata's (`CST`, `CET`);
  a zone without one reads `GMT+5:30`, Apple's form.
- **Date formatting.** `NSDateFormatter` formats and parses Unicode (TR35)
  date patterns in the proleptic Gregorian calendar, to the nearest
  millisecond as Apple's does. Month, day and AM/PM names come from the C
  library's locale for the formatter's locale (English when that locale is not
  installed); eras, quarters, long zone names (written `GMT-05:00`) and the
  date and time styles are English. Week fields count weeks from Sunday with
  week 1 holding January 1, the en_US rule. Parsing is strict: the whole
  string must match and out-of-range fields give nil; missing fields come from
  2000-01-01 00:00:00, as on macOS, and two-digit years fall within 80 years
  before and 20 after now.
- **Writing strings.** `writeToFile:atomically:encoding:error:` and
  `writeToURL:…` encode, then write; atomically means a new file beside the
  target renamed over it. Failures carry Apple's `NSCocoaErrorDomain` codes
  (517 for an encoding that cannot hold the text, 4, 513, 640, 642) with the
  POSIX error as `NSUnderlyingError`.
- **Run loops.** `NSRunLoop` per thread with an eventfd wake, `NSTimer`, and
  version-0 `CFRunLoopSource`s. Every mode behaves as the common mode. The main
  loop drains the main dispatch queue each turn.
- **GameController.** `GCController` with an extended gamepad (buttons, triggers,
  thumbsticks, d-pad), value and pressed handlers, the paused handler, player
  index and the connect/disconnect notifications. SDL's gamepad owner
  (`src/platform`, from Nightcap 0.x) feeds it from the SDL event pump.
  `haptics` exists for a pad SDL can rumble, with trigger localities only
  when it has trigger motors. Its CoreHaptics engines take continuous
  patterns whose intensity control drives `SDL_RumbleGamepad` (left handle
  low, right handle high) and `SDL_RumbleGamepadTriggers`. Each motor runs
  at the strongest playing player on a running engine, clamped to 0–1. A
  level is sent when it changes. A held level is resent every 30 s, inside
  SDL's 65 s hold, and a level the pad refused is retried on that beat. The
  handle and trigger motors are tried separately, so one failing does not
  stop the other.
  Unplugging a pad stops its engines with reason 6 (game controller
  disconnected). Motion, battery and lights are not implemented.
- **Camera, web view and the small frameworks.** See "Camera capture", "WebKit"
  and "Frameworks that answer no" below.
- **Key-value observing.** `NSObject` keeps observers per key and notifies them
  from `willChangeValueForKey:`/`didChangeValueForKey:`, with the new, old,
  initial and prior options. Setters are not swizzled: a key notifies only
  where our classes announce it (today, `NSView`'s `window`). Key paths are
  single keys.
- **Functions and constants.** `NSLog`, `NSStringFromClass`, `NSClassFromString`,
  selector conversions, `NSSearchPathForDirectoriesInDomains`, two rectangle
  helpers, and the string constants the client imports, with Apple's values
  (`NSHTTPCookieName` is `Name`, `NSLocalizedDescriptionKey` is
  `NSLocalizedDescription`).

## Not yet

Session delegates, `NSURLSession` upload and download tasks,
`NSPredicate` format strings, archiving of arbitrary classes (`NSCoding`),
persistent `NSUserDefaults`, calendars other than the Gregorian one.

## CoreFoundation

`src/darwin/foundation/corefoundation.cc` is toll-free bridged: a `CFTypeRef` is a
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

## Camera capture

`src/darwin/foundation/fnd_capture.cc` has `AVCaptureDevice`,
`AVCaptureDeviceFormat`, `AVFrameRateRange`, `AVCaptureDeviceInput`,
`AVCaptureSession` and `AVCaptureVideoDataOutput` on a `platform::CameraSource`
(`include/nightcap/platform/camera.h`; SDL3's camera API in
`src/platform/sdl_camera.cc`).

- **Off by default.** The camera is listed only with `NIGHTCAP_CAMERA=1`.
  Without it video authorization reads denied and no device exists, so nothing
  can open one. `requestAccessForMediaType:` answers with the current state on
  the main queue. Audio authorization reads authorized: the microphone is
  CoreAudio's.
- **Devices.** One object per camera for the life of the process, so `uniqueID`
  is the same `NSString` every time (the client compares pointers). One format
  per frame size, `'420v'`, with one frame-rate range from 1 to the device's
  fastest; frames above `activeVideoMinFrameDuration` are dropped here.
- **Sessions.** `startRunning` opens the camera on its own thread (a desktop
  portal may ask the user, up to 30 s) and posts
  `AVCaptureSessionDidStartRunningNotification`; a camera that does not open
  posts `AVCaptureSessionRuntimeErrorNotification` with an `NSError`. Each frame
  becomes an NV12 `CVPixelBuffer` in a `CMSampleBuffer` and goes to the output's
  delegate on its queue. A queue that is behind drops frames (one pending with
  `alwaysDiscardsLateVideoFrames`, four without).
- Not done: connect and disconnect notifications, `AVCaptureConnection`,
  session presets, output scaling.

## WebKit

`src/darwin/webkit/webkit.cc` has `WKWebView` (an `NSView`), `WKWebViewConfiguration`,
`WKPreferences`, `WKUserContentController`, `WKScriptMessage`,
`WKWebsiteDataStore`, `WKHTTPCookieStore` and the legacy `WebPreferences`.

The page is shown by Nightcap 0.x's WebKitGTK helper,
`nightcap_webview_helper` (`src/webview/`, started through
`src/runtime/webview_helper_launcher.cc`), in its own window; the `WKWebView`
inside the client's panel is the handle to it. The helper is found beside
`nightcap`, under `NIGHTCAP_PROJECT_ROOT/bin`, in the install directories,
or at `NIGHTCAP_WEBVIEW_HELPER`. `-DNIGHTCAP_WEBVIEW=AUTO|ON|OFF` builds it
(gtk4, webkitgtk-6.0, nlohmann_json, libcurl).

- `loadRequest:` starts the helper, or loads in the running one. The helper
  only opens HTTPS on roblox.com. It reports each main-frame load: commit
  (`didCommitNavigation:`), finish (`didFinishNavigation:`, held until the
  window is up) and failure (`didFailNavigation:withError:`, or
  `didFailProvisionalNavigation:withError:` before commit), with the page's
  URL and history. A helper that cannot start sends
  `didFailProvisionalNavigation:withError:`.
- `URL`, `canGoBack` and `canGoForward` follow the page and notify key-value
  observers. The client shows its back button from `canGoBack` in
  `didFinishNavigation:`; `goBack` and `goForward` walk the page's history.
- The `.ROBLOSECURITY` cookie the client puts in the cookie store is handed to
  the helper before its first load, and a sign-in made in the helper comes back
  through `getAllCookies:`. The client's other roblox.com cookies (its theme
  ones, `RBXThemeOverride` and `RBXHideThemeSetting`) are set in the page
  before the first load and kept in step while it is open; cookies for other
  domains stay in the store.
- As with the default `WKWebsiteDataStore` on macOS, the helper keeps its
  cookies and site storage across launches (`<data>/nightcap/webview/`,
  cookies in `cookies.sqlite`). The challenge pages (HUMAN, Arkose) see a
  returning browser instead of one whose cookies were just cleared. The
  sign-in cookie is the exception: the helper holds it session-only, so it
  is never written there; the client's cookie store keeps the one saved copy.
- `RobloxWKHybrid` script messages reach the registered handler as a dictionary
  with the `command` string. `evaluateJavaScript:` runs in the page; no result
  comes back.
- Closing the helper window sends the navigation delegate
  `closeButtonAction:`, the client's own close path.
- The helper's user agent ends in `Roblox/Darwin`. `valueForKey:@"userAgent"`
  is nil, so the client keeps its own default for its HTTP stack.
- Taking the view out of its window closes the helper window on the next
  main-queue turn, so a remove-and-re-add restack keeps it.
- A page the helper cannot open (anything off HTTPS roblox.com) opens in the
  desktop browser through the OpenURI portal, and the delegate gets
  `closeButtonAction:` so the client takes focus back.
- Not done: the client's navigation policy delegate is not asked (the helper's
  policy decides), no `didStartProvisionalNavigation:`, no open-panel or alert
  delegate calls, and a view the client only hides still shows its window.

## Frameworks that answer no

- **Contacts.** Authorization is denied without asking; requests and
  enumeration fail with an `NSError`. Linux has no system address book.
- **CoreML.** `MLModel` loading fails with an `NSError` (there is no Core ML
  runtime); `MLMultiArray`, `MLFeatureValue`, `MLModelConfiguration` and
  `MLPredictionOptions` are real value classes.
- **UserNotifications** (`fnd_notifications.cc`). `UNUserNotificationCenter`
  is authorized while the host sets a handler (`set_notification_handler`;
  `nightcap` does in windowed sessions), and each added request's title
  and body go to it. Otherwise authorization is denied and requests are
  dropped. Attachments, actions and categories are accepted and ignored.
- **ForceFeedback.** `FFIsForceFeedback` says no for every service, which is
  all the client's SDL asks; the other twelve calls reject their handles.
- **Metal.** `MTLCreateSystemDefaultDevice` returns nil and `MTLCopyAllDevices`
  an empty array, which keeps the client on OpenGL. The descriptor classes and
  `MTLCaptureManager` come with Metal on Vulkan (`docs/DARWIN_METAL.md`).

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
