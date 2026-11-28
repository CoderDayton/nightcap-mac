# Performance

What the upscalers cost and gain on a GPU-bound frame, and how to measure them.

**SGSR 2 pays off at every render scale: at 50% it gives 38% more frames than
drawing the 3D world at full size, at 67% (the default) 15%. FSR 3.1 costs about
twice as much GPU time per frame, so it only gains at 50% and loses frames at
67% and 80%. Pick FSR 3.1 for its steadier thin detail and moving edges, not
for speed.**

- [Upscalers](#upscalers)
- [How the numbers were taken](#how-the-numbers-were-taken)
- [Measuring on your machine](#measuring-on-your-machine)
- [Limits](#limits)

## Upscalers

![Frame rate and GPU time per frame for SGSR 2 and FSR 3.1 at 50, 67 and 80% render scale](images/upscaler-performance.png)

| Run | fps | vs off | GPU busy per frame | Upscaler per frame |
|---|---:|---:|---:|---:|
| Off (100%) | 186 | | 4.76 ms | |
| SGSR 2 50% | 257 | +38% | 3.45 ms | 0.61 ms |
| SGSR 2 67% | 214 | +15% | 4.37 ms | 1.01 ms |
| SGSR 2 80% | 204 | +10% | 4.52 ms | 0.98 ms |
| FSR 3.1 50% | 205 | +10% | 4.45 ms | 1.77 ms |
| FSR 3.1 67% | 169 | −9% | 5.47 ms | 1.90 ms |
| FSR 3.1 80% | 142 | −24% | 6.58 ms | 2.32 ms |

The 3D scene shrinks with the render scale, from 2.64 ms at full size to
1.13 ms at 50%; shadow maps stay at about 0.5 ms because they don't follow the
render scale. The upscaler runs at the end of the frame, in the pass that draws
to the window, so its cost lands in the screen pass: 0.11 ms with no upscaler,
0.7 to 1.2 ms with SGSR 2 and 2.0 to 2.3 ms with FSR 3.1. That fixed cost is
why the gain falls off quickly as the render scale rises.

SGSR 2 is two passes, convert at render size and upscale at window size, plus
the SA-RCAS sharpen. FSR 3.1 is eight passes. On the synthetic frame of the
upscaler benchmark at 67%, SGSR 2's steps take 0.05 ms (depth copy), 0.22 ms
(convert), 0.29 ms (upscale) and 0.13 ms (sharpen).

## How the numbers were taken

- RTX 4090 with its core clock locked at 600 MHz (`nvidia-smi -lgc 600,600`),
  so the GPU, not the CPU, limits the frame rate. Driver 620.73.04, i9-13900K.
- A 3440×1360 window, MSAA off (`FIntDebugForceMSAASamples` = 1), no frame
  rate limit, immediate present.
- One busy public place, 60 s per run. fps and GPU busy time are the mean of
  the 5-second `[gpu]` reports after the first; the band in the chart is ±1
  standard deviation across them.
- The split into scene, shadows, post and screen comes from
  `NIGHTCAP_METAL_PASS_TRACE=1`, which times every pass of a frame on the GPU,
  averaged over 12 to 23 traced frames per run.
- Nightcap 0.1.0 with Roblox 0.748.

## Measuring on your machine

`NIGHTCAP_GPU_REPORT=5` prints the GPU time per frame every 5 seconds, and
what the upscaler costs when it runs. Lift the frame rate limit so the GPU, not
the limiter, sets the pace:

```sh
NIGHTCAP_GPU_REPORT=5 NIGHTCAP_FRAME_RATE_LIMIT=unlimited NIGHTCAP_PRESENT_MODE=immediate \
NIGHTCAP_UPSCALER=sgsr2 NIGHTCAP_RENDER_SCALE=67 nightcap
```

Compare runs in the same place, from the same spot, with the same settings.
If the frame rate doesn't move between render scales, the CPU is the limit and
an upscaler won't help.

The upscaler benchmark times each upscaler step on a fixed synthetic frame,
without the game; [Contributing](../CONTRIBUTING.md#performance-tools) covers it.

## Limits

- One GPU at one clock. A slower card spends a larger share of the frame in
  the 3D scene, so it gains more from a lower render scale, but the upscaler's
  own cost also grows. Numbers from other hardware are welcome.
- Runs vary by a few percent with what is on screen and who is in the server;
  SGSR 2 at 80% varied by ±29 fps in these runs. Differences under about 5%
  are noise.
- When the CPU limits the frame rate, an upscaler adds GPU work without adding
  frames.
- FSR 3.1's accumulate pass takes either about 0.7 or about 1.0 ms from one
  launch to the next, without any change to the shader.
