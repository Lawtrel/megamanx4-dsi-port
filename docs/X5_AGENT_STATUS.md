# X5 agent status — integração nativa X4 + X5 DSi

Data: 2026-12-23
Repo: /home/law/megamanx4-dsi-port

## Estado atual: jogável em melonDS DSi HLE

- 60/60 funções `asm_only_func` portadas para C ARM9 em
  `native/x5/asm_port/ports/` (66 portas no total, incluindo as 6 anteriores);
  `unresolved.txt` não tem mais seção `[asm_only_func]`.
- 3523 fontes C compiladas em `native/build_x5_gamecore.py` (0 falhas).
- Layout DSi (`build/native/x5-link-dsi/layout.json`), 60 módulos:
  - main base `0x02400000`, imagem `0xDE970`, código `0x024E0000`,
    `main` `0x02501E15`, BSS `0x02507020..0x0250C460`, blob `0x107020`.
  - slot A `0x02600000`, slot B `0x02620000`; arenas lowram `0x02800000`
    (`0xF0000`), highram `0x028F0000`, scratchpad `0x02900000`, tcb `0x02901000`.
  - 217 autostubs DSi (164 `psyq_service` + 53 `b_dispatch`), thunks de 16 bytes
    com literal em `even+12`.
- Runtime nativo DSi em `native/x5/runtime/` + renderer em `native/x5/render/`:
  - `x5_cd.c`: drive CD virtual (DAT/BIN, TOC, preload de overlays, callbacks).
  - `x5_tasks.c`/`x5_tasks_asm.S`: OpenTh/CloseTh/ChangeTh/YIELD/exit.
  - `x5_frame.c`/`x5_frame_asm.S`: VSync, callbacks CD na CB stack, PAD.
  - `x5_services.c`: PAD, stream/MDEC fake, SPU/SS, eventos/cartão, libc/math.
  - `x5_gpu.c` + `x5_ds_video.c`: serviços GPU PSY-Q, OT/GP0, rasterizador PS1
    software (VRAM 1024×512 em `0x02A00000`) e apresentação Mode 5 BMP16
    256×192 (bit 15 alpha=1 obrigatório no BMP16 DS).
  - `x5_main.c`: loader NitroFS via calico `nitrorom`, cache dos 59 overlays em
    `0x02B00000`, zeragem BSS/arenas, patch dos 217 thunks, entrada do jogo em
    Thumb/SVC com SP `0x02FF0000`.
- Correções de portabilidade aplicadas em `native/build_x5_gamecore.py`:
  `func_80050C60` e `func_80032CEC` recebem o argumento em `r0` (pin MIPS `$4`
  removido corretamente) e chamadas sem argumento passam o objeto local.

## Integração X4 -> X5

- `native/build_x4x5.py` gera `build/native/x4x5/mmx4_x5_dsi.elf` e
  `.nds` (327.924.736 bytes) com:
  - frontend X4 Beta 10 (`flow.o` + `main.c`/`n06_gpu.c`/`n063_arm7_audio.c`);
  - runtime X5 nativo (`-DX5_INTEGRATED`) e blobs X5 no NitroFS raiz;
  - `nitroFSInit` substituído por `nitroFSMount(nitroromGetSelf())`;
  - FAT/logs X4 mantidos apenas em modo NTR (em DSi HLE o probe FAT trava sem
    imagem SD);
  - hook pós-créditos no loop X4: detecta `state==11` e, na transição para
    título (`state==0`), fecha X4 e chama `x5_launch_from_x4()`.
- ELF integrado: `__heap_start_ntr=0x0231D4B0`, `.twl.bss` até `0x0237D700`,
  `__heap_start_twl=0x0237D700` (< `0x02400000`, RAM usada pelo X5).
- ROM final entregue no Windows: `C:\Users\Administrator\mmx4_x5_dsi.nds`.

## Validação em melonDS (DSi HLE, `melonDS.toml` restaurado com LimitFPS=true)

- X4 inicia em modo DSi (logo/título e modo atração com Zero) sem tela branca.
- Build de teste com créditos reais (`X4_X5_CREDITS_TEST`) atravessou créditos
  do X4 e entrou no X5 nativo sem intervenção.
- X5 no ROM integrado: boot NitroFS, patch 217/217 binds, tela “Now Loading”,
  título “PRESS START BUTTON”, seleção/menus, cutscene de abertura e estágio
  inicial (`READY`, X, Sigma, diálogo, HUD e cenário) renderizados em 256×192.
- Automação de teste (`X5_AUTO_INPUT`, `X5_TRACE_STATE`, `X5_FAST_PRESENT`,
  `X5_SKIP_DRAW_BEFORE_FRAME`) é só de build; o `.nds` final não usa esses
  defines.

## Comandos úteis

```sh
# Recompilar jogo + link DSi (dentro do WSL)
python3 native/build_x5_gamecore.py
python3 native/link_x5_modules.py --dsi --out build/native/x5-link-dsi

# Runtime X5 standalone
python3 native/x5/build_x5_runtime.py --copy-to /mnt/c/.../x5.nds

# ROM integrado final (sem flags de debug)
python3 native/build_x4x5.py --copy-to /mnt/c/Users/Administrator/mmx4_x5_dsi.nds

# Teste automático de créditos -> X5 e estágio
python3 native/build_x4x5.py --credits-test --auto-frames 200 \
  --x5-debug --x5-fast --x5-skip-draw 5200
```

## Pendências / riscos

- Teste em Nintendo DSi físico ainda não realizado.
- Desempenho do rasterizador PS1 software no ARM9 134 MHz não foi medido em
  hardware; cenas de estágio com ~900 nós/frame podem ficar abaixo de 60 fps.
- Áudio do X5 é HLE silencioso (serviços SPU/SS/XA/stream retornam o mesmo do
  harness); não há saída PCM.
- Saves/progressão: X5 não persiste (serviços de cartão retornam 0); X4 salva
  apenas em modo NTR/FAT (em DSi HLE o FAT é pulado para evitar travamento).
- `referencias/mmx5-decomp` permanece somente leitura; sem commits no repo.
