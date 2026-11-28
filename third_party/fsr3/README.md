# FSR 3.1 upscaler shaders

The GLSL upscaler passes and their headers from AMD's FidelityFX SDK 1.1.4
(`sdk/include/FidelityFX/gpu` and `sdk/src/backends/vk/shaders/fsr3upscaler`),
MIT-licensed; see `LICENSE.txt`. `tools/upscale/compile-shaders.sh` compiles
them into `src/upscale/shaders.inc`.

Two declarations in `gpu/fsr3upscaler/ffx_fsr3upscaler_callbacks_glsl.h`
differ from the SDK, each marked `Nightcap:`:

- `rw_luma_history` is `rgba16f`, the format the image is made in (the SDK
  declares `rgba8`).
- `rw_upscaled_output` is `rgba16f`, so the output needs no format-less
  storage writes.
