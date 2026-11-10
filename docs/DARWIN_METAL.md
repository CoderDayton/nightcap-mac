# Metal on Vulkan

Design for `Metal.framework` on top of Vulkan. Not started; nothing here is
built. Facts come from `docs/MAC_LAYER_MAP.md` (renderer selection, shader pack)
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

## Layers, in build order

1. **Present path.** `CAMetalLayer` drawables on the SDL Vulkan surface and
   swapchain from carryover (`src/graphics/sdl_vulkan_wsi.cc`, driver pin,
   present-progress and surface-recovery gates). Milestone: a cleared frame in
   the real window.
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

## Rules

- Rosemary is study material only: read it, write our own (project rule).
- Tests build without a GPU where possible: translate every pack blob and
  validate the SPIR-V with `spirv-val`, and run the Vulkan side against a
  software ICD (lavapipe) in CI-style tests.
- Budget for low-end hardware (GTX 950): log per-frame translation and
  submission cost; compile shaders once and cache SPIR-V.
- Keep OpenGL working as the fallback until the Vulkan path draws the same
  frames.

## Open questions

- Which Vulkan version and extensions to require (dynamic rendering, timeline
  semaphores, descriptor indexing for argument buffers).
- Whether to translate at load or lazily per pipeline, and where to cache.
- How much of the Metal feature set the client's shaders actually use; the
  corpus pass should report it before layer 4 is designed in detail.
