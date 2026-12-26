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

## Fase de desempenho X5 standalone (2026-12-24)

Objetivo: X5 standalone a 60 fps no ARM9 do DSi antes de retomar a transição
X4→X5. Resultado parcial: grande ganho (≈19 fps → ≈39–49 fps no melonDS DSi
HLE, build instrumentado), mas **ainda acima do orçamento de 16,67 ms/frame
para 60 fps constantes**.

### Otimizações integradas

- Renderer (`native/x5/render/`):
  - cache de tiles 16×16 decodificados (2048 entradas em RAM fixa
    `0x02640000..`, arena com `_Static_assert`), metadados `TileKey`
    intercalados, `PalCache` com hash de paleta e tabela par/`mask2`;
  - `TileDecode4Fast` decodifica 4bpp alinhado sem wrap usando tabela de pares
    (2 pixels/store); `TileBlit16` copia linhas opacas com `LDM/STM` (struct
    `TileRow32`) e linhas parciais com máscaras branchy + caminho denso
    `LDM/STM`; `0x7D/0x65` têm fast path de clip sem ramificações;
  - `DrawOTag`, `ClearOTagR`, `PutDrawEnv`, `PutDispEnv`, `Draw_ClearImage`,
    `Draw_LoadImage/Store/Move`, `TileCells*`, `TileGeoInit` em ARM;
  - `Draw_ClearImage`/`FillRowOpaque` desenrolado (8 words), clear do
    framebuffer ~3,46 → 1,19–1,26 ms;
  - `LoadImage` compara o destino antes de escrever/invalidar: uploads
    idênticos viram no-op (2 de ~4 strips/frame são iguais no estágio);
  - `TileGeoInit` rastreia a faixa exata de 4 words/fonte do tile 4bpp
    (menos invalidações falsas);
  - `RasterRawRectAxis` reconhece os quads `0x2D` eixo-alinhados (todos os
    observados) e interpola UV com passo incremental em 1,3 ms/frame;
  - `BlendRowABR` SWAR para retângulos semi-transparentes ABR 1/2/3;
  - apresentação DS com `dmaCopyWords` (32 bits; DMA 3,04 → 1,52 ms).
- Runtime (`native/x5/runtime/`): serviços PSY-Q otimizados (memcpy/memset/
  strcpy ARM, rsin/rcos Q12, ratan2 inteiro, scheduler com hash, frame/pad/CD
  mais rápidos); carregamento lazy dos 59 overlays e chunks de 64 KiB no
  NitroFS (boot ~786 → ~317 ms).
- Jogo (`native/build_x5_gamecore.py`): módulo **main** compilado `-O3`
  (overlays permanecem `-Os` para caber nos slots de 128 KiB; layout estável,
  `layout_ok=True`). `REST` caiu ~2,20 → ~1,75 ms/frame.
- Compilação do renderer em ARM `-O3` no `build_x5_runtime.py`/bench.

### Medições (melonDS DSi HLE, timers de hardware, `native/x5/bench/`)

- Baseline (`2a6d3aa`): ~52,5 ms/iteração (~19,4 fps); DrawOTag 30,7 ms
  (sprite 0x7D 21,8 ms, 0x2D 6,8 ms), present 15,9 ms (conversão 6,9 + wait
  5,8 + DMA 3,0), clear 3,46 ms, REST 2,2 ms.
- Otimizado (build instrumentado): janela estável de gameplay ~20–21 ms de
  intervalo (~47–50 fps), média acumulada ~23,4 ms (~39–43 fps); trabalho por
  frame ~18 ms. Componentes típicos: 0x7D ~8,8–9,1 ms, 0x2D ~1,3 ms,
  clear ~1,2 ms, conversão 320×240→256×192 ~2,0–2,2 ms, DMA 96 KiB ~1,52 ms,
  REST ~1,75 ms. Relatório completo em `native/x5/bench/PERF_REPORT.md`.
- Validação visual standalone (auto-input em build de teste): boot NitroFS,
  logos, cutscene, título, “PRESS START BUTTON” e estágio renderizando.
  ROM standalone final: `C:\Users\Administrator\mmx5_dsi.nds`
  (52.796.416 bytes), sem flags de debug/auto-input.

### Pendências

- **60 fps ainda não atingido**: o gargalo restante é o renderizador software
  PS1 (≈10 ms/frame) + conversão/DMA/apresentação e clear (~5 ms). O próximo
  passo indicado é migrar o compositor para o GPU 3D do DS (arquitetura do X4
  em `native/dsi/n06_gpu.c`/`x4_video.c`) ou renderizar num framebuffer nativo
  256×192 mapeado na grade 5:4.
- Teste em DSi físico, saves e áudio PCM continuam pendentes; transição
  X4→X5 não foi revalidada nesta fase (por instrução, fica para depois do 60 fps).

## Atualização 25/12 — standalone completo com conteúdo/PCM

- **ROM final standalone**: `C:\Users\Administrator\mmx5_dsi.nds`,
  432.551.936 B, SHA-256
  `4a69ce7aa9e3a53e0f9f74ed56359a9053557545590674a80eed05d884b94dbf`,
  com 31 faixas PCM 18,9 kHz (`x5m00..1e.pcm` na raiz), 5 arquivos de filmes
  em `movies/`, 62 arquivos core e overlays em layout imagem/código separado.
- **Áudio PCM integrado**: `x5_audio.c`/`x5_spu.c` (VAB/ADPCM/ADSR/SEP/Maxmod
  stream 18,9 kHz) compilados e ligados; música via NitroFS confirmada no
  melonDS (`M tr=2 id=64 sz=12993120`); `Ss*/Spu*/SsSep*` reais no bind table.
- **Save**: `x5_save.c` integrado (journal duplo + fallback RAM). O ROM final
  foi empacotado sem `--save-fat` porque `fatInitDefault()` prende no melonDS
  DSi HLE sem imagem SD; a flag `--save-fat` ativa persistência em `sd:/mmx5`
  para o cartão físico.
- **Bugs corrigidos nesta rodada**:
  - hitbox nula em `get_tile_attr_bottom/top/below` (fase 7 / READY);
  - `CdControlB` copiando 8 bytes em buffers de 1 byte (crash título→atração);
  - tabelas de bytes `0x80030200`/`0x80041514` corrompidas pelo conversor de
    dados (ovl00/01/07; crash do demo de atração em f7219);
  - `stop_sound` com grupo de som nulo (data abort no demo em f7751).
- **Validação**: testes host runtime/render/3D/save OK; Unicorn 20 combinações
  de fase + atração 9500 frames sem crash; melonDS DSi HLE final ocioso 160 s
  sem crash (título/atração/READY) e build debug com auto-input 105 s com
  estágio 0, áudio ativo e 3D GPU path em ~99% dos frames.
- **Pendências**: medir fps no DSi físico (no melonDS com rasterizador 3D por
  software e JIT off a fase 0 ficou em ~20–28 fps apresentados, com custo ARM9
  puro ~3 ms/iteração); testar save FAT com SD; reproduzir filmes (hoje HLE
  `StGetNext` pula); validar fases/chefes/finais no hardware; retomar
  integração X4→X5 (tamanho do ROM integrado com todo o conteúdo X5 passa de
  700 MB — precisará compactar/reduzir áudio).

## Atualização 26/12 — reestruturação X4 (standalone), diag e correção de áudio

- **ROM final standalone atualizada**: `C:\Users\Administrator\mmx5_dsi.nds`,
  436.567.040 B, SHA-256
  `84d508fc35247dd45b367540c2f513717f8652ade95ffb3dd7d7f9b4f0c9966a`,
  87 arquivos no NitroFS (31 faixas PCM 18,9 kHz, 5 filmes, 51 bancos SFX,
  62 arquivos core), build **sem** `--diag`/trace/auto-input.
- **Renderer alinhado ao modelo X4**: split prepare/present em
  `native/x5/render/x5_3d.c` — `x5_3d_end_frame()` constrói a display list,
  planeja uploads e faz flush das fontes na CPU antes do VBlank;
  `x5_3d_present()` só espera a janela, faz os uploads DMA planejados e
  submete com `glCallList`/`glFlush(GL_TRANS_MANUALSORT)`. Stats movidos para
  `x5_gpu_stats.h`. Investigação pixel a pixel dos pixels brutos da captura
  de gameplay descartou o artefato de grade escura de 16 px (era
  reescalonamento da pré-visualização, não do framebuffer).
- **Diagnóstico estilo X4**: novo painel opcional compile-time `X5_DIAG`
  (`native/x5/runtime/x5_diag.c/.h`, flag `--diag` no build), tela inferior
  com FPS/frames/tempo, GPU 3D (quads, fallback, uploads, waits, cache),
  áudio (música/posição, VAB/KEY/SEP, SPU/SFX), memória/overlays e crash
  estruturado; refresh a cada 15 frames apresentados, escreve só linhas
  alteradas. O HUD improvisado de `X5_TRACE_STATE` no hook de present foi
  removido. Validado no melonDS: painel legível, `FB 0` no título, música
  e SFX ativos em gameplay.
- **Áudio — correção importante**: o contrato síncrono estilo X4
  (`soundSynchronize()` em play/stop do backend ARM7) **trava a thread do
  jogo no primeiro SFX** (tela READY congelada) porque a thread do jogo X5
  roda em SVC com IRQ mascarada e o ack do FIFO do Calico é via IRQ.
  Restaurado o backend assíncrono com liberação deferida de pins do cache
  por 2 ticks de frame (`x5_sfx_tick`), agora correta (pin só baixa quando
  o deferimento vence). Sem o sync: frames avançam, SFX tocam (KEY/SPU
  ativos) e o jogo sai do READY para gameplay.
- **Validação 26/12 (melonDS 1.1 DSi HLE)**: testes host render/3D/runtime
  verdes (incl. novo `test_x5_diag_host` e Unicorn vsync); ROM final sem
  crash 150 s (título → READY → gameplay demo com X e Zero em fases
  distintas, música tr=2 e SFX ativos no build diag). O crash `c=11`
  (`func_80056458`) ocorre só em saltos diretos `(c,d)` do sweep, que pulam
  o fluxo real `load_stage`/CD que popula os ponteiros de buffer do
  scratchpad via callback `func_80014A30` — não reproduz no fluxo real;
  `InitGeom` do PSY-Q é só GTE e não deve ser usado para isso.
- **Pendências**: fps no DSi físico; save FAT com SD; filmes (HLE pula);
  integração X4→X5 (ROM integrado >700 MB, precisa estratégia de tamanho).
