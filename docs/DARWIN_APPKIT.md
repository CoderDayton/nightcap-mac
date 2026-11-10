# AppKit

Nightcap's AppKit is C++ on its own Objective-C runtime and Foundation.
`make_appkit()` returns the host library at
`/System/Library/Frameworks/AppKit.framework/Versions/C/AppKit`. It exports all
53 AppKit imports RobloxPlayer has. Windows come from a backend (SDL3 in a
normal build); AppKit itself draws nothing.

## What exists

- **Application.** `NSApplication` (`NSApp`, `run`, `terminate:`, delegate
  callbacks, `sendEvent:`, `nextEventMatchingMask:...`), `NSApplicationMain`
  and a nib loader. The loader reads the compiled `MainMenu.nib` keyed
  archive: custom objects, windows, custom views and outlet connections.
  Menus and actions are skipped.
- **Event pump.** `app_pump` polls the backend, turns raw events into
  `NSEvent`s (mouse, scroll, key with macOS virtual key codes, modifier
  flags), routes them through the window to the hit-tested view or the first
  responder, then runs one pass of the main run loop. The run loop's wake hook
  interrupts the backend wait, so timers and the main dispatch queue still fire.
- **Windows and views.** `NSResponder` chain, `NSView` (frames, subviews,
  conversions, hit testing), `NSWindow`/`NSPanel` (content rect vs. frame with a
  28 pt title bar, key/main state, miniaturize, fullscreen, delegate
  notifications), `NSScreen`.
- **Value classes and panels.** `NSColor`, `NSFont`, `NSImage`,
  `NSBitmapImageRep`, `NSCursor`, `NSPasteboard` (the backend clipboard),
  `NSWorkspace`, `NSRunningApplication`, `NSTrackingArea`, `NSAlert`,
  `NSOpenPanel`/`NSSavePanel`, `NSAnimationContext`, `NSAppearance`,
  `NSLayoutConstraint`.
- **Controls.** `NSControl`, `NSButton`, `NSTextField`, `NSSearchField`,
  `NSBox`, `NSStackView`, `NSProgressIndicator`, `NSTextView`. They store what
  the client sets and draw nothing.
- **OpenGL.** `NSOpenGLPixelFormat` and `NSOpenGLContext` over backend GL
  contexts (core profile 3.2, swap interval, `flushBuffer`).
- **Backends.** `appkit::Backend` is the window-system interface.
  `HeadlessBackend` keeps windows as bookkeeping and takes injected events (the
  tests use it). The SDL3 backend maps SDL scancodes to macOS key codes and is
  built when `find_package(SDL3)` succeeds. `nightcap-run --headless` skips it.

Unknown selectors sent to an AppKit object log once to stderr and return nil
instead of raising, so a run lists what the client needs next.

## Missing classes

Classes from frameworks Nightcap does not implement (`CALayer` and so on) bind
to a stand-in whose every message logs once and returns nil
(`missing_class_address`, wired in through `LoadOptions::unbound_data`).
`nightcap-run` uses it.

## Not yet

Drawing (`drawRect:`, `NSImage` rendering, layers), menus and nib actions,
tracking-area enter/exit events, real file panels and alerts, `NSWorkspace`
opening URLs, input methods, and every framework below AppKit in
`docs/MAC_LAYER_MAP.md`.

## Where the client stops

With `--headless --continue`, RobloxPlayer loads its nib, builds
`RobloxOgreView` and the window, and runs the delegate's launch code. It then
spawns `RobloxCrashHandler`, a Mach-O executable the host cannot exec, so Crashpad
reports "Failed to initialize crash reporter" and the client throws. The next
step is running Mach-O children through the Darwin layer, or answering
Crashpad's handshake.

## Tests

`tests/darwin/appkit_test.cc` loads `fixtures/appkit_probe.m` (built with no
SDK against `nightcap-darwin-tbd appkit`) on a headless backend. It covers
window geometry, key/first-responder state, point conversion, mouse, key and
scroll delivery, and resize notifications.
