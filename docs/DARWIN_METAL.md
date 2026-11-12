# Metal on Vulkan

Design for `Metal.framework` on top of Vulkan. Only the host side of the
present path is built (see "Built so far"); the client still renders with
OpenGL. Facts come from `docs/MAC_LAYER_MAP.md` (renderer selection, shader pack)
and the client's decompilation.

## Why translate

- RobloxPlayer picks a renderer in `FUN_1011adcb0`: Metal if
  `MTLCreateSystemDefaultDevice()` returns a device, else OpenGL. The Vulkan
  mode name exists but the binary has no Vulkan API symbols, so there is no
  native Vulkan path to select.
- Today the missing device sends it to OpenGL, which works. A stub `MTLDevice`
  would switch it to Metal and break rendering, so the device lands together
  with a working backend, not before.
- Shaders ship only as precompiled metallibs (AIR bitcode) in
  `shaders_metal_osx.pack`: 2,283 blobs, no source. The shader step must
  translate AIR to SPIR-V.

## What the client calls

Device name, limits and capability queries (`supportsFeatureSet:`,
`recommendedMaxWorkingSetSize`, `hasUnifiedMemory`, `isLowPower`,
`currentAllocatedSize`); `newCommandQueue`; `newBufferWithLength:options:`;
`newTextureWithDescriptor:`; render pipeline, depth-stencil, sampler, vertex
and render-pass descriptors; `MTLCaptureManager`; `CAMetalLayer` drawables;
CoreVideo Metal texture caches. Counts are in the layer map.

## The client's Metal start-up

Read from the decompilation (`q000048.c`, about lines 12000 to 12560), not
run:

1. Asks the device `supportsFeatureSet:`, `supportsFamily:`,
   `isDepth24Stencil8PixelFormatSupported`, `supportsTextureSampleCount:`,
   `maxBufferLength`, `isLowPower`, `hasUnifiedMemory`,
   `recommendedMaxWorkingSetSize` and `name`.
2. Makes a 3x3 test texture (type 2, pixel format 0x82, storage mode 2).
3. Checks that its view's `layer` is a `CAMetalLayer` and reads
   `displaySyncEnabled`.
4. `newCommandQueue`.
5. Compiles Metal source at run time: the bundle's `builtins.shaders` through
   `newLibraryWithSource:options:error:`, for three blit functions
   (`blitTexture3D_RGBA8`, `blitTexture2D_R8`, `blitTexture3D_RG8`). A failure
   is logged and the client carries on without them.

So besides the AIR pack, there is one Metal source file. It can fail at first.

## Layers, in build order

1. **Present path.** `CAMetalLayer` drawables on an SDL Vulkan surface and
   our own swapchain. Nightcap 0.x had no swapchain to bring over: the Android
   client drove Vulkan itself and 0.x only gave it the SDL surface. Milestone:
   a cleared frame in the real window.
2. **Device and queue.** `MTLDevice` over `VkPhysicalDevice`/`VkDevice`,
   `MTLCommandQueue`, command buffers, completion handlers on fences.
3. **Resources.** `MTLBuffer` (`VkBuffer` plus memory), `MTLTexture` with the
   pixel-format and storage-mode tables, samplers, heaps if the client uses
   them.
4. **Shaders.** AIR bitcode to SPIR-V: read the metallib container and the LLVM
   bitcode, lower Metal address spaces, argument buffers and builtins, emit
   SPIR-V. The largest piece; gate it behind a corpus test over all 2,283
   blobs from the Mac pack.
5. **Pipelines and encoders.** Render pipeline state, depth-stencil, vertex
   descriptors, render pass load/store actions, render command encoder,
   blit encoder; compute only if `supportsCompute` shaders are used.
6. **Extras.** Capture manager as no-ops, CoreVideo Metal texture cache,
   IOSurface sharing.

## Built so far

`Nightcap::Vulkan` in `src/graphics/` (needs the Vulkan loader, SDL3 and
VulkanMemoryAllocator):

- `VulkanDevice`: one Vulkan 1.3 instance and device with dynamic rendering
  and synchronization2, and one graphics queue. Discrete GPUs come first;
  `NIGHTCAP_VULKAN_DEVICE` picks one by name. Its `allocator()` is the
  Vulkan Memory Allocator (VMA) every buffer and image takes memory from.
- `VulkanSwapchain`: the surface and swapchain of an `SDL_WINDOW_VULKAN`
  window. It takes the present mode from the present-mode policy, rebuilds
  itself when the window resizes or the surface goes out of date, and hands
  out each image with the two semaphores its frame needs.
- `PresentWatch` reports a present that has not returned for 5 s.
- Not wired yet: the window host still makes GL windows, and no `MTLDevice`
  exists, so the client keeps choosing OpenGL.
- `NIGHTCAP_SDL_TEST=1 vulkan_test` opens a window, clears frames, reads the
  centre pixel back and resizes; it passes under the Khronos validation layer.
- Left in `carryover/`, to bring back only if the problem they solved shows
  up: the NVIDIA driver pin and the 0.x present and surface-recovery gates.

## Rules

- Metal is the default renderer once it draws the client's frames;
  `NIGHTCAP_METAL=0` then forces OpenGL. Until it draws, the device is
  offered only with `NIGHTCAP_METAL=1`, so the working client is not broken.
- Rosemary is study material only: read it, write our own (project rule).
- Tests build without a GPU where possible: translate every pack blob and
  validate the SPIR-V with `spirv-val`, and run the Vulkan side against a
  software ICD (lavapipe) in CI-style tests.
- Budget for low-end hardware (GTX 950): log per-frame translation and
  submission cost; compile shaders once and cache SPIR-V.
- Keep OpenGL working as the fallback until the Vulkan path draws the same
  frames.

## Open questions

- Vulkan 1.3 is required (decided; a GTX 950 has it). Still open: timeline
  semaphores and descriptor indexing for argument buffers.
- Whether to translate at load or lazily per pipeline, and where to cache.
- How much of the Metal feature set the client's shaders actually use; the
  corpus pass should report it before layer 4 is designed in detail.
