# X5 native runtime (DSi)

Runtime ARM9 para Mega Man X5 nativo, integrado ao frontend X4 Beta 10 em
`native/build_x4x5.py` ou usado standalone por `native/x5/build_x5_runtime.py`.

Arquivos principais:
- `x5_main.c`, `x5_entry_asm.S`: entrypoint, loader NitroFS (`nitrorom`),
  cache de overlays, zeragem de BSS/arenas, patch de thunks, hooks de PAD/FS e
  `x5_launch_from_x4()` no modo integrado.
- `x5_cd.c`: CD virtual (setores raw MODE2/2352, TOC do ROCK_X5.BIN, DAT/BIN,
  preload de overlays, comandos PSY-Q Cd*).
- `x5_tasks.c/h`, `x5_tasks_asm.S`: scheduler cooperativo PSY-Q.
- `x5_frame.c`, `x5_frame_asm.S`, `x5_psx.h`: VSync, callbacks CD na pilha
  `0x02F80000`, atualização de PAD.
- `x5_services.c/h`: PAD, stream/MDEC fake, SPU/SS no-op, eventos/cartão,
  libc/math (`x5svc_*`) e hooks fracos.
- `x5_gpu.h`: contrato com `native/x5/render/`.
- `memory_map.h`: gerado por `native/x5/build_x5_runtime.py` a partir de
  `build/native/x5-link-dsi/layout.json`.

Notas:
- O jogo roda em Thumb/SVC com IRQ/FIQ mascaradas; não use
  `swiWaitForVBlank()` no entrypoint (VBlank é aguardado por polling de
  `REG_VCOUNT`).
- O frame buffer DS BMP16 precisa do bit 15 (alpha) = 1; caso contrário o
  bitmap fica transparente e a tela fica preta.
- `native/x5/render/` contém o rasterizador PS1 software e a apresentação
  Mode 5 256×192; `x5_gpu_present()` só apresenta em `VSync(0)`.
