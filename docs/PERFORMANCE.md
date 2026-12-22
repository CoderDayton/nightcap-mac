# Performance

What each graphics mode gets in game, what the upscalers and anti-aliasing
cost on the GPU, and how to measure them.

**In game on an RTX 4090, SGSR 2 at 67% (the default render scale) gives 38%
more frames than drawing the 3D world at full size standing and 11% more
walking, and lifts the walking 1% low from 175 to 227 fps. FSR 3.1 at 67% gains
47% standing, nothing walking, and has the shortest worst frames. TAA at full
size costs 7% standing and 22% walking. On the GPU alone, FSR 3.1 costs about
1.5 times as much per frame as SGSR 2: pick it for its steadier thin detail and
moving edges, not for speed.**

- [In game](#in-game)
- [What the upscalers cost on the GPU](#what-the-upscalers-cost-on-the-gpu)
- [Anti-aliasing](#anti-aliasing)
- [How the GPU cost numbers were taken](#how-the-gpu-cost-numbers-were-taken)
- [Measuring on your machine](#measuring-on-your-machine)
- [Limits](#limits)

## In game

![Frame rate standing and walking, and how frame times spread, for full size with TAA, full size without anti-aliasing, SGSR 2 and FSR 3.1 at 67%](../assets/graphs/in-game-modes.png)

| At 3440×1360 | Standing avg / 1% / 0.1% low | Walking avg / 1% / 0.1% low | Worst frame, standing / walking |
|---|---:|---:|---:|
| Full size, TAA | 188 / 132 / 117 | 432 / 155 / 123 | 9.2 / 18.4 ms |
| Full size, no anti-aliasing | 202 / 145 / 132 | 556 / 175 / 140 | 8.1 / 20.8 ms |
| SGSR 2, 67% | 279 / 198 / 179 | 615 / 227 / 182 | 6.3 / 10.6 ms |
| FSR 3.1, 67% | 296 / 213 / 193 | 546 / 219 / 175 | 5.8 / 7.9 ms |

The GPU was 90 to 98% busy in every run, so the 3D world's size sets the frame
rate even at full clocks. Both upscalers raise the lows as well as the average:
the 1% low walking goes from 175 fps at full size to 227 with SGSR 2 and 219
with FSR 3.1, and the 99.9th percentile frame from 6.3 ms to 4.8 and 5.0 ms.
SGSR 2 is the faster of the two walking, where the frame rate is highest and
FSR 3.1's eight passes weigh most; FSR 3.1 had the shortest worst frame in both
passes. TAA costs 7% of the average standing and 22% walking.

Standing, the frame rate holds within 2 fps from second to second. Walking, it
follows the view, so the band spans ±110 to ±150 fps; the walking route is the
same in every run. GPU busy and memory under each mode are from the walking
pass; the upscalers' images add 185.5 MiB (SGSR 2) and 249.5 MiB (FSR 3.1) at
this size, and TAA holds 166 MiB.

Each pass is 60 s of MangoHud frame times in
[poolrooms (showcase)](https://www.roblox.com/games/91076787724552) (place
91076787724552, universe 10010807486), standing at one spot, then walking the
same route. RTX 4090 at its own clocks, i9-13900K, no frame rate limit,
sharpness 80 with the upscalers, Nightcap 0.1.0 with Roblox 0.749. One run per
mode, so differences under about 5% are noise.

## What the upscalers cost on the GPU

These runs lock the RTX 4090 at 600 MHz so the GPU is the only limit, which
isolates what each upscaler costs. Their frame rates are far below what the
card gets at its own clocks: read the percentages and milliseconds, and
[In game](#in-game) for the frame rates players get.

![Frame rate and GPU time per frame for SGSR 2 and FSR 3.1 at 50, 67 and 80% render scale](../assets/graphs/upscaler-performance.png)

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
| TAA | 33.82 dB | 0.243 | 27.74 dB | 25.10 dB | 8.45 |
| FSR 3.1 | 35.05 dB | 0.197 | 25.62 dB | 25.63 dB | 8.30 |
| SGSR 2 at 100% | 30.45 dB | 0.818 | 26.65 dB | 24.04 dB | 9.11 |

At 960×540 FSR 3.1 leads TAA still, 33.26 dB to 32.37, and TAA leads in the pan,
27.61 dB to 26.33. Higher PSNR is closer to an 8×8
supersampled reference; flicker and shimmer are on a 0–255 luma scale, lower is
steadier. Neither upscaler is offered at 1:1: SGSR 2 loses to TAA on every
measure, and FSR 3.1's small leads cost 2.7 times the GPU time.

| At 3440×1360, RTX 4090 at its own clocks | GPU time per frame |
|---|---:|
| TAA | 0.27 ms |
| SGSR 2 at 100% | 0.42 ms |
| FSR 3.1 | 0.74 ms |

Each includes the 0.04 ms depth copy and the 0.04 ms SA-RCAS pass. TAA is one
pass that reads 5 colour and depth texels, five bilinear history reads and
last frame's luma around each pixel, and checks each 8×8 group for motion of
its own. With its depth copies and output it holds 76 MiB of
GPU images at 1920×1080 and 166 MiB at 3440×1360, against 178 and 390 MiB for
FSR 3.1 at 1:1.

## How the GPU cost numbers were taken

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
