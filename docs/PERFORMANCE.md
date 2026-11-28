# Performance

What the upscalers and anti-aliasing cost and gain on a GPU-bound frame, and
how to measure them.

**SGSR 2 pays off at every render scale: at 50% it gives 38% more frames than
drawing the 3D world at full size, at 67% (the default) 15%. FSR 3.1 costs about
1.5 times as much GPU time per frame: it gains 19% at 50%, breaks even at 67%
and loses frames at 80%. Pick FSR 3.1 for its steadier thin detail and moving
edges, not for speed. Anti-aliasing at full size is TAA: about a third of FSR
3.1's GPU time at 1:1, and as good or better on still and slowly moving scenes.**

- [Upscalers](#upscalers)
- [Anti-aliasing](#anti-aliasing)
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
| FSR 3.1 50% | 222 | +19% | 4.20 ms | 1.26 ms |
| FSR 3.1 67% | 182 | −2% | 4.94 ms | 1.47 ms |
| FSR 3.1 80% | 155 | −17% | 6.06 ms | 2.12 ms |

The 3D scene shrinks with the render scale, from 2.64 ms at full size to
1.13 ms at 50%; shadow maps stay at about 0.5 ms because they don't follow the
render scale. The upscaler runs at the end of the frame, in the pass that draws
to the window, so its cost lands in the screen pass: 0.11 ms with no upscaler,
0.7 to 1.2 ms with SGSR 2 and 1.3 to 2.1 ms with FSR 3.1. That fixed cost is
why the gain falls off quickly as the render scale rises.

SGSR 2 is two passes, convert at render size and upscale at window size, plus
the SA-RCAS sharpen. FSR 3.1 is eight passes; the largest, accumulate, takes
0.46 ms at 67% in game. On the synthetic frame of the upscaler benchmark at
67%, SGSR 2's steps take 0.05 ms (depth copy), 0.22 ms (convert), 0.29 ms
(upscale) and 0.13 ms (sharpen).

## Anti-aliasing

`graphics.anti_aliasing` runs TAA at full size, with no render scale. In game,
in a 3440×1360 window on the RTX 4090 at its own clocks, it takes 0.41 to
0.45 ms per frame, 0.9 ms at worst. The image numbers below come from the
upscaler benchmark's synthetic scene, with the upscalers run at 1:1 for
comparison.

| At 1280×720 | Still PSNR | Flicker | Pan PSNR | Fast pan PSNR | Shimmer |
|---|---:|---:|---:|---:|---:|
| None | 23.49 dB | 0 | 23.47 dB | 23.35 dB | 10.04 |
| TAA | 34.27 dB | 0.178 | 27.87 dB | 25.13 dB | 8.42 |
| FSR 3.1 | 35.00 dB | 0.288 | 26.01 dB | 25.67 dB | 8.25 |
| SGSR 2 at 100% | 30.03 dB | 0.875 | 26.59 dB | 24.08 dB | 9.05 |

At 960×540 TAA leads on all but the fast pan: 32.74 dB still against FSR 3.1's
29.39, and 0.23 flicker against 1.08. Higher PSNR is closer to an 8×8
supersampled reference; flicker and shimmer are on a 0–255 luma scale, lower is
steadier. Neither upscaler is offered at 1:1: SGSR 2 loses to TAA on every
measure, and FSR 3.1's small leads in fast motion cost 2.7 times the GPU time.

| At 3440×1360, RTX 4090 at its own clocks | GPU time per frame |
|---|---:|
| TAA | 0.27 ms |
| SGSR 2 at 100% | 0.41 ms |
| FSR 3.1 | 0.74 ms |

Each includes the 0.04 ms depth copy and the 0.04 ms SA-RCAS pass. TAA is one
pass that reads 5 colour and depth texels, five bilinear history reads and a
last-frame luma per pixel. With its depth copies and output it holds 76 MiB of
GPU images at 1920×1080 and 166 MiB at 3440×1360, against 178 and 390 MiB for
FSR 3.1 at 1:1.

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
  averaged over 13 to 23 traced frames per run.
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

- The anti-aliasing numbers come from a synthetic scene of flat layers with no
  lighting changes, so they do not show how each handles changing lights or
  particles.

- One GPU at one clock. A slower card spends a larger share of the frame in
  the 3D scene, so it gains more from a lower render scale, but the upscaler's
  own cost also grows. Numbers from other hardware are welcome.
- Runs vary by a few percent with what is on screen and who is in the server;
  SGSR 2 at 80% varied by ±29 fps in these runs. Differences under about 5%
  are noise.
- When the CPU limits the frame rate, an upscaler adds GPU work without adding
  frames.
