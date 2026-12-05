# SMAA

SMAA 1x from [SMAA-ACE](https://github.com/xHybred/SMAA-ACE), commit
`2bf67628e8bac52de8c41f26c9d8348c71a51506`, unmodified.

- `SMAA.hlsl`: edge detection and blend weights in compute, resolve as a
  fullscreen draw.
- `AreaTex.rg8` (160x560, RG8) and `SearchTex.r8` (64x16, R8): the original
  SMAA lookup tables.
- `LICENSE-SMAA-ACE.txt`: MIT. It holds the notices for SMAA-ACE and for the
  original SMAA authors. `SMAA.hlsl` refers to a `LICENSE-SMAA.txt` that
  upstream does not ship; this file is its notice.
