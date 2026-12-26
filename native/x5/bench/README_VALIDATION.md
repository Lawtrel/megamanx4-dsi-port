# Harness de validação e benchmark — X5 nativo DSi (melonDS DSi HLE)

Ferramentas criadas/atualizadas em 2026-12-24 para validar o X5 standalone
(`mmx5_dsi.nds`) e o build instrumentado no melonDS 1.1 (DSi HLE), sem editar
fontes versionados. Relatório principal: `VALIDATION_REPORT.md`.

## Arquivos

- `build_bench.py` (existente) — build instrumentado a partir do snapshot
  `git HEAD` ou da working tree (`--working-tree`); gera
  `build/native/x5-bench/out/x5_bench.nds`.
- `patch_sources_opt.py` — patches de instrumentação aplicados só nas cópias
  em `build/native/x5-bench/src`; em 24/12 o auto-input foi estendido
  (CROSS a cada 40 frames até f=6900; gameplay contínuo a partir de f=6600) e o
  relatório ganhou tabela fixa de opcodes (7D/2D/3A/62/65/28) e coluna de áudio.
- `x5_bench.c/h` — contadores dos timers de hardware; `X5_BENCH_SKIP_UNTIL=6400`,
  `X5_BENCH_MEASURE_FROM=6601`.
- `decode_console.py` — decodifica o console 8x8 (fonte 1bpp do libnds,
  `build/native/x5-val/font.bin`) de screenshots 272x448 do melonDS.
- `bench_suite.py` — orquestra build + execução no melonDS (LimitFPS true/false)
  + decodificação + regressão de fps real por `v0` (VSync(0)) x tempo.
- `val_build.py` — build de validação em `build/native/x5-val/` a partir de
  cópia dos fontes (working tree ou `--src-root` snapshot):
  `--preset auto|keep_pushing|idle|menus`, `--trace[ -custom ]`,
  `--jump C,D[,ID,SEL,CHAR]` (cheat que força `g[0]=7` → o próprio jogo chama
  `select_file_load`/`load_stage`, estados 7→8→9→10) e `--tour` (múltiplas
  fases na mesma sessão).
- `val_stage_sweep.py` — varre combinações `(c,d)` da tabela de fases
  (`g_ovl_idx_stage_sub`) com o cheat de salto, captura telas e classifica
  LOAD_OK / LOAD_OK_THEN_CRASH / CRASH_BEFORE_LOAD / STUCK.
- `val_capture.ps1`, `montage.ps1`, `upscale.ps1` — captura via `PrintWindow`
  no Windows, com troca de `LimitFPS` no `melonDS.toml` DSi HLE
  (`C:\Users\Administrator\Documents\Dump\melonDS.toml.dsi_working_hle`),
  montagem de contact sheets e upscale para leitura.

## Atualização (pós-integração de áudio/conteúdo)

`build_bench.py`, `patch_sources*.py` e `val_build.py` ainda assumem o layout
antigo de overlay (blob único no slot) e os stubs de áudio; não foram
reexecutados nesta rodada. A validação final usou o próprio
`native/x5/build_x5_runtime.py` com `--with-content --trace-state
--auto-input` (build de debug com contador `P=` de frames apresentados e
estatísticas `3D`/`AUDIO` no console inferior) e o ROM final sem debug em
`C:\Users\Administrator\mmx5_dsi.nds`. Resultados e limitações estão em
`VALIDATION_REPORT.md` (histórico) e `docs/X5_CONTENT_AUDIT.md` (atual).

## Cuidados

- `melonDS.toml` original do usuário é salvo em
  `C:\Users\Administrator\AppData\Local\Temp\opencode\x5emu\melonDS.toml.orig_val`
  e restaurado com `val_capture.ps1 -RestoreOrig` (ou cópia manual).
- Builds/resultados ficam em `build/native/x5-val/` e `build/native/x5-bench/`;
  `.nds`/`.png` temporários do Windows ficam em
  `C:\Users\Administrator\AppData\Local\Temp\opencode\x5val\` e devem ser
  removidos ao final.
- `native/x5/build_x5_runtime.py --auto-input` sobrescreve
  `build/native/x5-runtime/x5.nds`; backup do ROM final em
  `build/native/x5-val/x5_final_backup.nds` (restaurar ao final).
- Outros subagentes editando `native/x5/runtime`/`render` ao mesmo tempo podem
  quebrar a compilação da working tree; use `--src-root` com snapshot em
  `build/native/x5-val/pinned_src_clean` (runtime da working tree + render
  antigo desinstrumentado por `build/native/x5-val/depatch.py`).
