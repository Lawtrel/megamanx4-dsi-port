# Native X5 GPU renderer (`native/x5/render/`)

Files:

- `x5_gpu.c`: PS1 VRAM service functions (`x5svc_*`), GP0/ordering-table
  interpreter, software rasterizer (port of psyz `sdl3_software.c`) and the
  ordering-table recorder / state snapshot / software fallback integration for
  the DS 3D compositor path.
- `x5_3d.c`, `x5_3d.h`: optional DS 3D compositor (`X5_GPU_3D`): packed DS
  geometry FIFO display-list builder, PS1 tile/CLUT cache and VRAM mirror,
  VBlank uploads, Mode 0 3D presentation and Mode 5 fallback hand-off.
- `x5_ds_video.c`: DS main-screen Mode 5 BMP16 setup and 256x192 presentation
  of the captured DISPENV area (VBlank polling + DMA, no IRQ dependency); also
  releases the 3D mode when the software path takes over.
- `tests/`: host-only oracle (`ref_soft.c`, literal port of the psyz
  rasterizer/libgpu dispatch), unit tests (`test_gpu.c`), synthetic
  microbenchmark (`bench_gpu.c`, `run_bench.sh`), DS 3D path tests
  (`test_3d.c`, `x5_3d_host.h`, `run_3d_tests.sh`) and runner scripts.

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
15 and does **not** swap red/blue.  Every converted/blanked BMP16 pixel sets
bit 15 (alpha) to 1; otherwise Mode 5 transparency makes the screen black.

## Performance work (60 fps target for standalone X5)

The stage workload measured by `ot_probe4.log` is dominated by raw textured
`0x7D` (16x16) and `0x65` sprites, with `E1/E3/E4/E5` state nodes, `0x2D` raw
textured quads, `0x62` semi-transparent rects, occasional `0x3A` gouraud
quads, `LoadImage` uploads and a `PutDrawEnv` background clear each frame.
The renderer keeps the exact bit-for-bit reference semantics while cutting the
per-pixel work substantially:

### Ordering table / GP0 dispatch

- `DrawOTag` has direct node fast paths for the common single-command nodes:
  `0x7D` (raw 16x16 sprite), `0x65` (raw variable rect), `0x60/0x62`
  (opaque/semi rect), `E1/E2/E5/E6` (also with a trailing `0x00/0x01` word),
  the merged `E3+E4` draw-area node, and 1-word NOPs. Everything else still
  goes through the general `gp0_dispatch` loop unchanged.
- `DrawRawSpriteFast` bypasses `SwVertex` construction for raw sprites and
  calls the tile cache directly. Grid scaling (`grid_source != grid_target`)
  falls back to the generic path.
- `ClearOTagR` is unrolled 4x; `PutDrawEnv` uses the fast background clear.

### 16x16 decoded tile cache (`TileCache*`)

- 512 entries, 8-way set associative (64 sets), keyed by
  `(tpage, clut & 0x7fff, u, v)` (CLUT ignored for 16bpp pages); ~300 KiB BSS.
  Each entry stores 256 RGB555 pixels plus a 16-bit per-row non-zero mask.
- Only used for the dominant fast path: raw textured 16x16 sprite, opaque,
  `!semi`, no mask bits (`set_mask=0`, `preserve_masked=0`) and full texture
  window (`mask_x == mask_y == 0`). Semi/mask/texture-window/grid-scaled cases
  use the exact general paths.
- Blit uses 32-bit stores for pair alignment, 32-bit loads from the cached
  row, trims fully transparent leading/trailing pixels with `CLZ`/`CTZ` per
  row, uses a straight word copy for fully opaque runs, and a branchless
  load/merge/store with a 4-entry mask table for mixed transparency rows.
- Self-overlapping source/destination (destination rect intersects the tile's
  own texture row/column span or CLUT row/columns) falls back to the original
  scalar interleaved `RasterRawOpaque` path so live VRAM read/write ordering
  stays bit-identical. In that path the 4bpp CLUT is snapshotted locally only
  when the destination rows cannot touch the CLUT row.
- Invalidation: the cache tracks exact texture row/column intervals and CLUT
  row/column intervals for every entry, plus a 32x32-cell reference-counted
  bitmap (`tile_block_mask`) to reject the common framebuffer-writes-vs-
  texture-page case in a few instructions. `TileCacheInvalidateRect` is
  called before **every** VRAM write: `ClearImage`/GP0 `0x02`, `LoadImage`/
  GP0 `0xA0`, `MoveImage`/GP0 `0x80`, sprite/rect draws, triangle bounding
  boxes (fast, slow and line paths), single-pixel lines and `x5_gpu_init`.
  Host tests that poke `x5_test_vram()` directly invalidate the cache there.
- A miss decodes the tile once (depth-specialised 4bpp/8bpp/16bpp loops with
  the 4bpp palette loaded locally and 32-bit row stores). Repeated stage
  tiles across a frame and across frames become memory blits instead of
  texture-word + CLUT lookups per pixel.

### Rects, clears, semi-transparency and image services

- `FillRowOpaque` writes 2 pixels per 32-bit store (8-pixel unrolled loop) and
  is shared by `PutDrawEnv`/`ClearImage` background clears and opaque rects.
- `RasterSprite` non-textured opaque rects and ABR0 semi rects use row
  helpers; ABR0 semi blending is SWAR packed (two RGB555 pixels per 32-bit
  load/store) using the carry-free average identity
  `(a & b) + (((a ^ b) & 0x7BDE7BDE) >> 1)`. Other ABR modes and mask cases
  keep the exact per-pixel `WritePixelFast`/`BlendPixel` path.
- `LoadImage`/`StoreImage`/`MoveImage` use row-wise `memcpy` for the common
  in-bounds case (keeping the clipped per-pixel fallbacks). `MoveImage` still
  copies through `move_row` one row at a time, matching the reference's
  overlapping-row semantics.

### Triangles / polygons

- Exact per-row span solver (`TriRowSpan`/`TriEdgeLimit`): for large bounding
  boxes (>512 pixels) each edge inequality `A >= tlA` (equivalent to the
  reference's signed OR test) is solved in x per row, removing bbox overscan
  and per-pixel edge tests while preserving the top-left fill rule. Small
  triangles keep the compact incremental-edge loop (avoids division setup).
- Attribute interpolation still matches `DivArea` bit-for-bit. On large spans
  it uses incremental quotient/remainder stepping (`IncStepConst`/`IncStart`):
  the per-pixel delta is decomposed once per triangle into `dq*area + dr`
  (`0 <= dr < area`), then each pixel is an add/carry instead of a 64-bit
  reciprocal multiply + correction. Flat untextured spans use 32-bit
  `FillRowOpaque`/ABR0 SWAR blending; raw textured spans write directly when
  unmasked/opaque. Gouraud untextured/textured, flat textured and raw
  textured large polygons all use this path; the original 64-bit slow
  fallback for area > `FAST_AREA_LIMIT` or out-of-range coordinates is
  unchanged.
- `Quad`/triangle fuzz tests compare every VRAM pixel against the literal
  reference across randomized coordinates, masks, ABR modes, dither, texture
  window and grid scaling.

### DS presentation (`x5_ds_video.c`)

- Fast path for the actual X5 geometry (`x=0, w=320, h=240, y=0/240`): both
  axes use the same nearest-neighbour pattern `floor(5*i/4)`, so 8 output
  pixels consume 9 of 10 source pixels; the loop reads 5 aligned 32-bit words
  and writes 4 aligned 32-bit words (2 pixels per store) while forcing bit 15
  to 1 (`0x80008000`). Verified formula-equivalent to the generic map path.
- Generic DISPENV geometry still uses the precomputed `x5_xmap`/`x5_ymap`
  tables. `x5_wait_vblank()` still polls `REG_VCOUNT` across the 192 boundary
  (no IRQ dependency) unless `X5_FAST_PRESENT` is defined.
- Blank/display-off state is tracked (`x5_buf_blank`, `x5_hw_blank`): when
  `disp_on` is false or geometry is invalid, the buffer is filled once with
  `0x8000` using 32-bit stores and subsequent blank frames skip the cache
  flush + 96 KiB DMA while still waiting for VBlank.

### Compilation

`RasterTriangle`, `TileBlit16`, `TileCacheTryDraw16`, `TileDecodeEntry`,
`DrawRawSpriteFast`, `RasterRawOpaque`, `x5_present_320x240`, etc. are
emitted in ARM mode with `optimize("O3")` via
`__attribute__((target("arm"), optimize("O3")))`, even though the build
compiles the file with `-mthumb -O2`. Cold miss/insert paths are marked
`noinline` to keep the hot cache-hit/OT loop small and avoid register spills.
Suggested build flags (already used by `build_x5_runtime.py`): `-O2 -mthumb
-mthumb-interwork -march=armv5te -mtune=arm946e-s -mfloat-abi=soft
-ffunction-sections -fdata-sections` (the same file also compiles cleanly at
`-Os`).

### Cost estimate / remaining headroom

Host synthetic microbenchmark (`tests/run_bench.sh`, x86 host — useful for
relative comparisons only):

| workload (per frame) | before | after |
|---|---:|---:|
| 212 raw 0x7D 16x16 sprites (unique keys, after warm-up) | ~62 us | ~42 us |
| 212 raw 0x7D sprites, 16 repeated keys | ~42 us | ~37 us |
| 212 raw 0x7D sprites, repeated fully opaque tiles | ~44 us | ~28 us |
| full-screen 0x62 semi rect (ABR0) | ~244 us | ~7.5 us (~32x) |
| full-screen 0x60 opaque rect | ~55 us | ~3.8 us (~14x) |
| 0x3A semi gouraud 320x4 quad | ~12.0 us | ~5.1 us (~2.3x) |
| PutDrawEnv background clear 320x240 | ~28 us | ~4.6 us (~6x) |

On the 134 MHz ARM9 these changes remove the multi-millisecond hazards
(per-pixel semi blends, per-pixel background clear, per-pixel presentation
conversion and the texture/CLUT sampling loop for hundreds of 16x16 raw
sprites). The presentation conversion loop compiles to ~20 ARM instructions
per 8 pixels (~2.5 instructions/pixel); the tile-cache opaque blit is a
word copy per pair and the mixed-transparency blit is ~7-10 instructions per
pair. A typical stage frame should now fit comfortably inside the 16.67 ms
budget with margin; confirm actual frame times on hardware/melonDS with the
measurement harness.

The hybrid DS 3D compositor (`X5_GPU_3D`, see the next section) is the next
step for scenes that still exceed the CPU budget: it submits the ordering
table as a DS geometry FIFO list and mirrors PS1 textures/palettes into 3D
VRAM, while keeping this software path as the bit-exact reference and
automatic per-frame fallback.

## DS 3D compositor (`x5_3d.c`, `X5_GPU_3D`)

`X5_GPU_3D` adds a hybrid compositor on top of the bit-exact software renderer.
For each frame, `x5svc_DrawOTag` first tries to translate the whole ordering
table into a packed DS 3D geometry FIFO display list; any unsupported
primitive or state aborts the attempt and the *same* frame is replayed by the
software rasterizer from a restored PS1 GPU state snapshot. The software path
is therefore still the reference/fallback and remains bit-exact.

The X5 path follows the X4 renderer model (`native/src/x4_video.c` and
`native/dsi/n06_gpu.c`): unified 8bpp/256-colour tiles, integer 4/5 screen
coordinates, direct 4.12 UVs without an artificial half-texel offset, a
CPU-only prepare phase, and VBlank-safe uploads followed by
`glCallList`/`glFlush(GL_TRANS_MANUALSORT)`.

### Frame flow and fallback

- The GPU path is attempted only when `gpu3d_enabled` (runtime switch,
  always 1 when compiled in), `gpu3d_cooldown == 0`, `gpu3d_disp_ok`,
  `gpu3d_bg_valid` and `disp_on` are true. `gpu3d_disp_ok` requires a
  `PutDispEnv` of `320x240` at `x=0`, `y=0/240`. `gpu3d_bg_valid` requires a
  `PutDrawEnv` full-screen `320x240` fill (`fill=1`, clip at `y=0/240`,
  `draw_offset == clip origin`), which also supplies the clear color; this is
  the layout used by the X5 stage.
- Before recording, `x5_gpu.c` snapshots the PS1 GPU state (texpage, texture
  window, draw area start/end, draw offset, mask bits, dither). Then
  `x5_3d_begin_frame(clear_color)` resets the list builder and
  `gpu3d_record_otag()` walks the OT with the same node layout/state machine
  as the software path. On success `x5_3d_end_frame()` adds the command count
  and **prepares on the CPU**: it builds the packed FIFO list, plans upload
  runs and flushes source snapshots with `DC_FlushRange()`. `x5_gpu_present()`
  then calls `x5_3d_present(disp_on)`, which only waits for the VBlank window,
  performs the planned DMA uploads and submits the prepared list, instead of
  building the list or scanning dirty bitmaps during VBlank.
- On any rejected primitive/state, list overflow (>1500 quads), or in-OT image
  op, the recorder fails: `x5_3d_abort_frame()` discards the list, the PS1
  state snapshot is restored, `gpu3d_cooldown = 2`, the 3D cache is
  invalidated and `draw_otag_software(ot)` replays the entire OT in the same
  call. The next two frames stay on software (hysteresis against mode
  oscillation), then the GPU path is retried.
- `ClearImage`, `StoreImage` and `MoveImage` services always set the 2-frame
  cooldown. `LoadImage` whose destination overlaps the display/offscreen
  framebuffer area (`x < 320 && y < 480`) also sets cooldown; texture/CLUT
  `LoadImage` updates stay on the GPU path and invalidate only the affected
  live cache entries (dirty snapshots of a frame already built are preserved).
- When a frame falls back to software, `x5_gpu_present()` uses the Mode 5
  presenter in `x5_ds_video.c`. Inside the VBlank window and before its DMA,
  that path calls `x5_3d_video_leave()`: it switches from `MODE_0_3D` back to
  `MODE_5_2D`, remaps VRAM bank A as main BG, re-inits bitmap BG3, forces a
  full redraw, and marks the tile cache stale because Mode 5 overwrites the
  first 96 KiB of bank A. `x5_3d_begin_frame()` re-invalidates the cache on
  the next GPU frame.

### Coordinates, projection and UVs

- Every PS1 `320x240` coordinate is converted on the CPU with integer
  arithmetic: `X = 32 + floor(x*4/5)`, `Y = 24 + floor(y*4/5)`. The projection
  is `glOrthof32(32, 288, 216, 24, -4096, 4096)` with
  `glViewport(0, 0, 255, 191)`, so one DS pixel is one unit and adjacent
  primitives share identical integer edges.
- Textured quads use 4.12 UVs (16 units per texel) relative to the 16x16
  tile, with no half-texel offset: `u0..u1`/`v0..v1` are derived from the
  clipped integer screen span so DS nearest sampling matches the software
  oracle pixel centres.
- All supported textures are decoded to 16x16 `GL_RGB256` (256-colour) tiles
  with repeat S/T. `TEXF_COLOR0CLR` is enabled when the palette has
  transparent entries; if PS1 palette index 0 is opaque, the first transparent
  index is swapped with entry 0 (`swap`) and other transparent indices are
  remapped to 0 (`zmask`/`zero` bitmap).
- `GL_TEXTURE_2D | GL_BLEND` are enabled (no AA/outline). Each primitive gets a
  monotonically increasing constant Z; semi-transparent primitives also get a
  unique `POLY_ID` (`semi_id % 62 + 1`), and the list is submitted in OT order
  with `glFlush(GL_TRANS_MANUALSORT)`.

### Supported ordering-table packets

The OT walker accepts `0x00/0x01` NOPs, `E1` texpage, `E2` texture window,
`E3` draw-area start, `E4` draw-area end, `E5` draw offset, `E6` mask and GP0
primitives `0x20..0x7F`. Every primitive requires: full `320x240` draw area,
`set_mask_bit == 0`, `preserve_masked == 0`, default texture window
(`mask_x == mask_y == 0`, offsets 0) and `grid_source == grid_target`. Screen
shift is `sx = draw_offset.x - draw_area_start.x`, `sy = ...` (zero for the
X5 stage).

| PS1 packet | GPU path | Notes |
|---|---|---|
| `0x2D`/`0x2C` raw textured quad | yes | 4 vertices, axis-aligned rectangle, non-gouraud, linear UVs (`u0==u2`, `u1==u3`, `v0==v1`, `v2==v3`), 4bpp/8bpp decoded to RGB256, `w,h <= 256`; split on 16-texel block boundaries so flipped, wrapped and multi-tile quads emit one DS quad per 16x16 block |
| `0x64`/`0x65`/`0x6C/0x6D/0x74/0x75/0x7C/0x7D` raw textured rect/sprite | yes | variable/1x1/8x8/16x16 sizes; 4bpp/8bpp; split into 16x16 tile quads across tile and 256-texel wrap boundaries |
| `0x20..0x3F` untextured triangles/quads | yes | 3/4 vertices, flat or gouraud; opaque, or ABR0 semi -> `POLY_ALPHA(15)` (50/50 blend) |
| `0x60..0x7F` solid rects/sprites (`0x60`/`0x62` etc.) | yes | opaque, ABR0 semi `POLY_ALPHA(15)`, or ABR2 grayscale subtractive fade approximated by a black alpha quad; `rgb = 0` fade is a no-op |
| non-raw textured primitives, textured gouraud, 16bpp textures | no | software fallback |
| `0x40..0x5F` lines | no | software fallback |
| rotated/non-axis-aligned `0x2D`, >20 run blocks per axis or `>256` px | no | software fallback |
| mask bits, non-default texture window, grid scaling, clip != `320x240` | no | software fallback |
| ABR 1/3, textured semi with ABR != 0, non-gray ABR2 fade, ABR2 on polygons | no | software fallback |
| GP0 `0x02`/`0x80`/`0xA0`/`0xC0` inside the OT | no | software fallback |

### Memory layout (arena and 3D VRAM)

Texture/palette source snapshots and all cache metadata live in a fixed arena
inside the unused DSi RAM gap between the end of the X5 main module and overlay
slot A, so ARM9 `.bss` grows by only a few dozen bytes of scalar state:

| Arena offset | Size | Content |
|---|---:|---|
| base `0x02520000` | `0xE0000` | full arena (ends at `0x02600000`) |
| `0x00000` | `0x20000` | FIFO display list: header word + up to 1500 quads x 21 words |
| `0x20000` | `0x80000` | 2048 decoded 8bpp 16x16 tile snapshots (256 B each) |
| `0xA0000` | `0x18000` | 192 decoded 256-colour GPU palette snapshots (512 B each) |
| `0xB8000` | `<= 0x28000` | metadata: single `TileMeta` table (12 B x 2048), `PalMeta` table (44 B x 192), hash chains (4096 + 256 entries), 512 cell refs + cell bitmap, command buffer (1500 x 32 B), upload run plan (2304 x 8 B); `M_END <= 0xE0000` |

DS 3D VRAM mapping:

| Bank | DS mode | Content | Capacity |
|---|---|---|---|
| A | `VRAM_A_TEXTURE_SLOT0` | 256-colour 16x16 tiles 0..511 | 128 KiB |
| B | `VRAM_B_TEXTURE_SLOT1` | 256-colour 16x16 tiles 512..1023 | 128 KiB |
| C | `VRAM_C_TEXTURE_SLOT2` | 256-colour 16x16 tiles 1024..1535 | 128 KiB |
| D | `VRAM_D_TEXTURE_SLOT3` | 256-colour 16x16 tiles 1536..2047 | 128 KiB |
| E | `VRAM_E_TEX_PALETTE` | 256-colour palettes 0..127 | 64 KiB |
| F | `VRAM_F_TEX_PALETTE_SLOT4` | 256-colour palettes 128..159 | 16 KiB |
| G | `VRAM_G_TEX_PALETTE_SLOT5` | 256-colour palettes 160..191 | 16 KiB |
| H | `VRAM_H_SUB_BG` | lower-screen text console (diagnostics / crash) | 2 KiB |

During each VBlank DMA upload the affected bank is temporarily remapped to LCD
inside a critical section, DMA3 copies the contiguous snapshot run, and the
bank is mapped back to its texture/palette mode.

### Tile/palette cache and invalidation

- One unified tile pool of 2048 8bpp/256-colour tiles keyed by
  `(tpage, u4, v4, clut&0x7fff)` and one pool of 192 256-colour palettes keyed
  by `clut`, each with chained hash tables in the arena (4096/256 buckets).
  4bpp and 8bpp PS1 sources are decoded into the same 8bpp tile format.
- Slots are allocated from a linear cursor; a slot used by the current frame
  (`cur_seq`) or the previous submitted frame (`prev_seq`) is never
  overwritten, protecting a display list still in flight. If a pool is full of
  protected slots, the primitive is rejected and the frame falls back to
  software instead of corrupting VRAM.
- A 32x32-pixel cell grid (512 cells) tracks reference counts of live tiles
  (texture data plus CLUT row/column spans) and a cell bitmap; invalidation
  rectangles first test the bitmap, then scan only active slots for exact
  row/column overlap.
- Dirty and live state use per-pool bitmaps (`tile_dirty_bits`,
  `pal_dirty_bits`, `pal_live_bits`), so upload planning walks only dirty
  bits. Invalidation unlinks live mappings but keeps decoded/dirty snapshots
  for frames already built; dirty bits are cleared as each run is uploaded.
- `x5_3d_vram_invalidate()` is called from `Draw_ClearImage`, `Draw_LoadImage`
  and `Draw_MoveImage` in `x5_gpu.c`. Software frames call
  `x5_3d_cache_invalidate_all()`, so switching back to GPU always starts from
  fresh PS1 VRAM contents.

### Uploads and presentation

- `end_frame()` calls `plan_uploads()`, which collapses dirty slots into
  contiguous runs inside the same bank (max 32 tiles / 8 KiB, max 16
  palettes / 8 KiB; up to 2304 runs) and flushes the source snapshots with
  `DC_FlushRange()` before VBlank.
- `x5_3d_present()` waits for the VBlank window (`VCOUNT 192..204`), enters
  `MODE_0_3D` if needed, runs each planned upload in the window
  (`upload_waits`/`upload_late` stats), sets `glClearColor` from the
  `PutDrawEnv` clear color, submits the prepared list with `glCallList()` and
  flushes with `glFlush(GL_TRANS_MANUALSORT)`.
- If `disp_on` is false the 3D presenter clears to black and skips uploads/list
  submission. `x5_3d.h` exposes the shared `X5Gpu3dStats` counters
  (`x5_gpu_stats.h`: frames, fallback frames, quads, upload runs/bytes/waits/
  late, cache hits/misses), consumed by the compile-time `X5_DIAG` panel.

### Build flags and integration

- `X5_GPU_3D` defaults to `1` on `__NDS__` builds (except host test builds) and
  `0` on the host. `-DX5_GPU_3D=0` compiles the pure software renderer: all
  GPU-path branches in `x5_gpu.c`/`x5_ds_video.c` and the body of `x5_3d.c`
  are compiled out. `-DX5_GPU_3D=1` forces it on (needed for the 3D host
  tests).
- `native/x5/build_x5_runtime.py` compiles every `native/x5/render/*.c` as ARM
  `-O3` (including `x5_3d.c`, which uses `nds.h`/libnds headers on target), and
  `native/build_x4x5.py` links the same directory. `x5_3d.c` hot emitters and
  invalidation are emitted in ARM mode via `X5_3D_HOT`, matching `x5_gpu.c`.
- The arena assumes `0x02520000..0x02600000` stays free (main module ends
  around `0x02514050` in the current layout, overlay slot A starts at
  `0x02600000`). If the main layout grows past `0x02520000`, update
  `X5_3D_ARENA_BASE`/`X5_3D_ARENA_SIZE` together with the linker layout.
  Banks A-D are all owned by the 3D texture pool; the lower-screen console uses
  bank H.

### Limitations and known risks

- **ABR2 subtractive fade is approximate.** PS1 ABR2 computes `dst - src`; the
  3D path approximates the grayscale fade with a black alpha-blended quad
  (`alpha = (32*r5 + 15)/31 - 1`, clamped to 1..31), which rounds differently
  from the exact software subtract. Non-gray ABR2 colors fall back.
- **ABR0 semi-transparency** uses DS polygon alpha 15 for a 50/50 blend;
  verify visual parity against the software oracle on hardware/melonDS.
- **Framebuffer readback is not mirrored to PS1 VRAM.** The GPU path renders
  on the DS 3D engine and does not write pixels back into the CPU-visible PS1
  VRAM, so `StoreImage` (or any code reading rendered pixels) may see stale
  content if called while in GPU mode; those services set the 2-frame cooldown
  so subsequent frames are software-rendered, but the call itself still reads
  the software VRAM snapshot.
- **Restricted primitive/state coverage.** 16bpp textures, non-raw textured
  primitives, textured gouraud, lines, rotated raw quads, mask bits, texture
  window, grid scaling, non-`320x240` clips, in-OT image ops and large raw
  quads fall back to software.
- **Frame-shape requirements.** The frame needs a full-screen `PutDrawEnv`
  clear at `y=0/240`, `320x240` display geometry, and `draw_offset ==
  draw_area_start`-style stage layout to stay on the GPU path.
- **Visual grid note (2026-12-25):** an apparent 16-pixel dark grid seen in
  upscaled previews of the 3D gameplay capture was investigated pixel-by-pixel
  in the raw 272x448 screenshot and does not exist in the framebuffer (the
  pattern came from nearest-neighbour preview rescaling; modulo 4/8/16 local
  luminance ratios are flat). No renderer grid bug was found.

## Host tests

```sh
bash native/x5/render/tests/run_host_tests.sh [batches] [seed]
```

`test_gpu.c` compares every pixel of the 1024x512 VRAM against the literal
reference implementation across service bit encodings, PutDrawEnv/ClearImage/
Load/Store/Move, mask/ABR modes, triangle edge cases, raw 4/8/16bpp sprites,
grid-scaled and huge-triangle fallback paths, randomized OT batches, and an
explicit tile-cache suite (repeated hits, LoadImage/ClearImage/MoveImage/GP0
fill invalidation, self-overlap fallbacks, triangle/line overwrite
invalidation, 8bpp/16bpp wrapped UVs, state fallbacks and eviction pressure).

Host synthetic microbenchmark (no reference oracle):

```sh
bash native/x5/render/tests/run_bench.sh [iterations]
```

Host tests for the DS 3D compositor path (`x5_gpu.c` + `x5_3d.c` compiled with
`-DX5_GPU_3D=1 -DX5_GPU_HOST_TEST -DX5_3D_HOST_TEST`, using the mocks in
`x5_3d_host.h`):

```sh
bash native/x5/render/tests/run_3d_tests.sh
```

`test_3d.c` covers 4bpp/8bpp tile decode + packed FIFO commands, `0x2D` raw
quad tiling/flip splitting, `0x65` multi-tile/wrap sprites, `0x62` fade and
`0x3A`/`0x38` polygons, LoadImage snapshot preservation/invalidation, 3-frame
tile-cache protection/capacity (350 4bpp + 117 8bpp tiles per frame), a
stage-like frame (522 4bpp + 117 8bpp sprites + 29 raw quads, ~1400 OT nodes)
and unsupported-primitive software fallback/cooldown.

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
ambiente/sdk/devkitARM/bin/arm-none-eabi-gcc -std=gnu11 -O3 -mcpu=arm946e-s \
  -marm -mthumb-interwork -mfloat-abi=soft -ffunction-sections \
  -fdata-sections -D__NDS__ -DARM9 -I native/x5/runtime -I native/x5/render \
  -I ambiente/sdk/libnds/include -I ambiente/sdk/calico/include -c \
  native/x5/render/x5_3d.c -o /tmp/x5_3d.o
```

All files also compile warning-free with the build script flags (`-O3
-march=armv5te -mtune=arm946e-s -fno-strict-aliasing -Wall -Wextra`).
`-DX5_GPU_3D=0` builds the pure software renderer (no DS 3D engine calls);
`-DX5_GPU_3D=1` forces the hybrid compositor on target too. Full integration
checks: `python3 native/x5/build_x5_runtime.py --no-package` and
`python3 native/build_x4x5.py --elf-only` (both compile every
`native/x5/render/*.c` automatically).
