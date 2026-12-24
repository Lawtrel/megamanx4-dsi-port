# Native X5 GPU renderer (`native/x5/render/`)

Files:

- `x5_gpu.c`: PS1 VRAM service functions (`x5svc_*`), GP0/ordering-table
  interpreter and software rasterizer (port of psyz `sdl3_software.c`).
- `x5_ds_video.c`: DS main-screen Mode 5 BMP16 setup and 256x192 presentation
  of the captured DISPENV area (VBlank polling + DMA, no IRQ dependency).
- `tests/`: host-only oracle (`ref_soft.c`, literal port of the psyz
  rasterizer/libgpu dispatch), unit tests (`test_gpu.c`) and runner script.

## Ordering table layout

Verified against `native/x5/emulator.py` and `build/emu-logs/ot_probe4.log`:

```
node p:  word0 = tag = (len << 24) | (next_addr & 0xFFFFFF)
         word1..word[len] = GPU packet words
```

`len` counts the words *after* the tag. For primitives, `word1` is the
color/code word (GP0 opcode in bits 24..31, RGB in bits 0..23), followed by
vertices/UVs exactly as libgpu `DispatchPackets`/`Draw_PushPrim` expect. For
`DR_ENV` commands (`E1..E6`) `word1..` are the command words. `DrawOTag`
dispatches a node's packet *before* stopping when its next-address field is
`0xFFFFFF` (the terminal node can itself carry a primitive), matching
`GPU_Enqueue`'s `isendprim` check.

## Pixel format

PS1 VRAM RGB555 (`0bbbbbgggggrrrrr`) and DS BMP16 (`RGB15(r,g,b) =
r | (g<<5) | (b<<10)`) use the same bit layout; `x5_ds_video.c` only masks bit
15 and does **not** swap red/blue.

## Performance notes

- Triangle edges use incremental half-weights (32-bit), top-left fill rule.
  Attribute interpolation (UV/RGB) uses exact 32-bit reciprocal division with
  a one-step correction (`DivArea`), avoiding per-pixel 64-bit divisions while
  staying bit-identical to the psyz reference.
- `RasterTriangle`, `DrawLine` and `RasterSprite` are emitted in ARM mode via
  `__attribute__((target("arm"), optimize("O2")))` even when the file is
  compiled with `-mthumb -mthumb-interwork`; hot pixel helpers are
  `always_inline`.
- Sprites in the dominant X5 raw/unmasked/opaque case use a specialized loop,
  processing 4 pixels per 4bpp word and 2 pixels per 8bpp word. CLUT reads are
  interleaved with writes and rows whose destination equals the texture row
  fall back to scalar access so self-overlapping VRAM updates stay
  bit-identical to the reference.

## Host tests

```sh
bash native/x5/render/tests/run_host_tests.sh [batches] [seed]
```

`test_gpu.c` compares every pixel of the 1024x512 VRAM against the literal
reference implementation across service bit encodings, PutDrawEnv/ClearImage/
Load/Store/Move, mask/ABR modes, triangle edge cases, raw 4/8/16bpp sprites,
grid-scaled and huge-triangle fallback paths, and randomized OT batches.

## ARM compile check

```sh
ambiente/sdk/devkitARM/bin/arm-none-eabi-gcc -std=gnu11 -Os -mcpu=arm946e-s \
  -mthumb -mthumb-interwork -mfloat-abi=soft -ffunction-sections \
  -fdata-sections -I native/x5/runtime -I native/x5/render -c \
  native/x5/render/x5_gpu.c -o /tmp/x5_gpu.o
ambiente/sdk/devkitARM/bin/arm-none-eabi-gcc -std=gnu11 -Os -mcpu=arm946e-s \
  -mthumb -mthumb-interwork -mfloat-abi=soft -ffunction-sections \
  -fdata-sections -D__NDS__ -DARM9 -I native/x5/runtime -I native/x5/render \
  -I ambiente/sdk/libnds/include -I ambiente/sdk/calico/include -c \
  native/x5/render/x5_ds_video.c -o /tmp/x5_ds_video.o
```
