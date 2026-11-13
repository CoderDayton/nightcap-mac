# Metal on Vulkan

`Metal.framework` on top of Vulkan. The client renders with it by default:
the 0.747 client draws its landing page through it with no Vulkan
validation errors. `NIGHTCAP_METAL=0` forces OpenGL. Facts come from
`docs/MAC_LAYER_MAP.md` (renderer selection, shader pack) and the client's
decompilation.

## Why translate

- RobloxPlayer picks a renderer in `FUN_1011adcb0`: Metal if
  `MTLCreateSystemDefaultDevice()` returns a device, else OpenGL. The Vulkan
  mode name exists but the binary has no Vulkan API symbols, so there is no
  native Vulkan path to select.
- Without a device (`NIGHTCAP_METAL=0`, a build without Vulkan, or no usable
  Vulkan 1.3 GPU) it falls back to OpenGL.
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

So besides the AIR pack, there is one Metal source file. Nightcap does not
compile Metal source: `newLibraryWithSource:options:error:` gives nil and an
error, and the client carries on.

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

## What is built

`Nightcap::Vulkan` in `src/graphics/` (needs the Vulkan loader, SDL3 and
VulkanMemoryAllocator):

- `VulkanDevice`: one Vulkan 1.3 instance and device with dynamic rendering
  and synchronization2, and one graphics queue. It needs maintenance4 and
  shaderDemoteToHelperInvocation (the translated shaders use both) and turns
  on depth clamp, wireframe, anisotropy, independent blend and BC textures
  where the GPU has them. Discrete GPUs come first;
  `NIGHTCAP_VULKAN_DEVICE` picks one by name. Its `allocator()` is the
  Vulkan Memory Allocator (VMA) every buffer and image takes memory from.
- `VulkanSwapchain`: the surface and swapchain of an `SDL_WINDOW_VULKAN`
  window. It takes the present mode from the present-mode policy, rebuilds
  itself when the window resizes or the surface goes out of date, and hands
  out each image with the two semaphores its frame needs.
- `PresentWatch` reports a present that has not returned for 5 s.
- `NIGHTCAP_SDL_TEST=1 vulkan_test` opens a window, clears frames, reads the
  centre pixel back and resizes; it passes under the Khronos validation layer.
- `Nightcap::Metal` in `src/metal/` is Metal's objects on Vulkan without
  Objective-C; `src/darwin/metal*.cc` binds them to the classes the client
  sees.
  - The `MTLPixelFormat` table (126 formats; PVRTC and the extended-range
    formats have no Vulkan equivalent) and the answers to the device's
    capability queries. The device presents an Intel Mac: the macOS feature
    sets and the Common and Mac GPU families are supported, the Apple
    families are not.
  - Buffers and textures on VMA memory; a texture's layout is tracked per
    whole image as commands are encoded, so command buffers that share a
    texture must be committed in the order they were encoded.
  - Command queues and buffers: render passes, blit copies between
    buffers and textures, mipmap generation, completion handlers run in
    commit order by a worker thread that waits on each buffer's fence.
  - Libraries and functions: a function is translated to SPIR-V the first
    time a pipeline needs it, and the result (or the failure) is kept for
    its lifetime. A translation over 10 ms is logged.
  - Render pipelines: one Vulkan pipeline per primitive class, wireframe
    and depth-clamp setting, made on first use; everything else (viewport,
    scissor, culling, winding, depth and stencil state, depth bias,
    topology) is dynamic state. Compute pipelines are made per
    threads-per-group size, which Metal gives only at dispatch.
  - Bindings: descriptor set 0 holds a stage's buffers, 1 its textures, 2
    its samplers, from a pool that lasts one command buffer. A buffer's
    bind offset is a push constant.
  - A render pass is recorded into a secondary command buffer and begun in
    Vulkan only when the encoder ends, because the textures its draws
    sample have to change layout before the pass begins.
  - Every attachment is stored when its pass ends, whatever the store
    action. On a Mac a "don't care" attachment keeps its contents, and the
    client loads its multisampled scene again after resolving it with
    `MTLStoreActionMultisampleResolve` (graphics quality 9 and 10).
  - Shaders keep Metal's math: position is invariant, so a depth pre-pass
    and the pass after it agree, and `fmin`, `fmax` and `clamp` return the
    non-NaN operand.
  - Metal's conventions are kept: the viewport is flipped so row 0 is the
    top, and clockwise is front-facing by default.
  - `CAMetalLayer` on the window's swapchain. The first command buffer
    committed that uses a drawable waits until its image is acquired, so
    the client may draw a frame in one buffer and present it from another.
    A drawable whose image a
    resize or a closed window destroyed is not presented, and commands that
    drew to it are not submitted (their status is an error).
- The window host makes a Vulkan window when the Metal device exists, a GL
  window otherwise.
- Nightcap's own drawing goes in after the client's: the server-info overlay
  is composited onto each drawable before it is presented
  (`src/graphics/overlay_compositor.cc`), and texture overrides replace
  matching textures as the client uploads them (`docs/CARRYOVER_PORT.md`).
- `Nightcap::Air` in `src/air/` translates the client's compiled shaders:
  - `ReadMetallib` lists a metallib's functions and their bitcode.
  - LLVM (the system's shared library, through its C API) reads the
    bitcode; `Module` reads each entry point's argument and output
    metadata.
  - `Structure` turns LLVM's branches into the nested loops and selections
    SPIR-V requires (Ramsey's dominator-tree method, then our lowering of
    its multi-level exits).
  - `Translate` writes SPIR-V 1.6. Memory is arrays of 32-bit words
    addressed by byte offset; every integer is a 32-bit unsigned word;
    buffers are storage buffers bound whole, with the offset Metal binds
    them at passed as a push constant. A vertex shader that sets no point
    size gets 1, which Vulkan needs to draw points.
  - All 2,283 shaders of the 2fc79d515be6449d client's pack translate and
    pass `spirv-val` for Vulkan 1.3 in about 8 s (`air_test` with
    `-DNIGHTCAP_SHADER_PACK=<shaders_metal_osx.pack>`). What they compute
    has not been checked against Metal yet.
- Not built: Metal source compilation, the CoreVideo Metal texture cache and
  IOSurface sharing. `displayLinkWithTarget:selector:` gives a
  `CADisplayLink` that ticks from a run-loop timer at the screen's refresh
  rate (or its preferred rate), not from presentation.
- Not checked: frames in a game. Only the landing page has been seen; the
  account this is developed with cannot sign in.
- Left in `carryover/`, to bring back only if the problem they solved shows
  up: the NVIDIA driver pin and the 0.x present and surface-recovery gates.

## Rules

- Metal is the default renderer; `NIGHTCAP_METAL=0` forces OpenGL.
- Rosemary is study material only: read it, write our own (project rule).
- Tests build without a GPU where possible: translate every pack blob and
  validate the SPIR-V with `spirv-val`, and run the Vulkan side against a
  software ICD (lavapipe) in CI-style tests.
- Budget for low-end hardware (GTX 950): translate each shader once and
  log the slow ones.
- Keep OpenGL working as the fallback.

## Open questions

- Vulkan 1.3 is required (decided; a GTX 950 has it). The shaders use no
  argument buffers.
- Whether to keep translated SPIR-V and Vulkan pipelines on disk between
  runs; neither is cached today, and a GTX 950 has not been measured.
- `builtins.shaders` is Metal source, which nothing here compiles; the
  client loses its three blit functions.
