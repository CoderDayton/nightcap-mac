# FSR 3.1 upscaler shaders

The GLSL upscaler passes and their headers from AMD's FidelityFX SDK 1.1.4
(`sdk/include/FidelityFX/gpu` and `sdk/src/backends/vk/shaders/fsr3upscaler`),
MIT-licensed; see `LICENSE.txt`. `tools/upscale/compile-shaders.sh` compiles
them into `src/upscale/shaders.inc`.

These differ from the SDK, each marked `Nightcap:`:

- `rw_luma_history` in `gpu/fsr3upscaler/ffx_fsr3upscaler_callbacks_glsl.h` is
  `rgba16f`, the format the image is made in (the SDK declares `rgba8`).
- `rw_upscaled_output` there is `rgba16f`, so the output needs no format-less
  storage writes.
- `gpu/fsr3upscaler/ffx_fsr3upscaler_reproject.h` reads the history with a
  Catmull-Rom filter from five bilinear reads instead of the 16-read Lanczos.
  It costs a third less in the accumulate pass and keeps a similar sharpness.
