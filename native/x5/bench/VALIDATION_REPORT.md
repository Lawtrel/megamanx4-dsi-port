# Validação dinâmica e benchmark — X5 nativo DSi (melonDS DSi HLE)

Data: 2026-12-24 (coleta entre 16:30 e 18:30, horário local)
Escopo: validação jogável + desempenho do X5 standalone atual, sem editar
fontes versionados (`runtime/`, `render/`, `content/`, `native/build_*.py`,
`native/dsi/`, `native/src/`, `referencias/`). Todo o harness novo está em
`native/x5/bench/`; builds/resultados de teste em `build/native/x5-val/` e
`build/tmp/`.

Objeto validado (ROM final do usuário):
- `C:\Users\Administrator\mmx5_dsi.nds` = `build/native/x5-runtime/x5.nds`
  (52.796.416 bytes, 2026-12-24 08:20, SHA-256
  `b9e0fda50b6469809124cf5e9f0ab210caa072954f91a50aad72cf5adf604e22`).
- Build instrumentado: `build/native/x5-bench/out/x5_bench.nds`
  (52.833.280 bytes, compilado 17:56 da working tree;
  `build/native/x5-bench/snapshot-opt.sha256` =
  `cc1ccdaf6f78b6bd20692684e771e347f71349ac0b606d44d9833bde138d4698`,
  base git `2a6d3aa`).
- Observação de concorrência: a partir de ~18:01 outros subagentes
  reescreveram `native/x5/render/x5_ds_video.c`/`x5_gpu.c` para um novo
  compositor (`x5_3d.c/.h`) que **não compila ainda** (static assert
  `TileMeta size` em `x5_3d.c:66`). A varredura de fases usou o snapshot
  `build/native/x5-val/pinned_src_clean` (runtime da working tree + render
  antigo desinstrumentado por `build/native/x5-val/depatch.py`), que
  corresponde ao renderer do ROM final das 08:20. Os números deste relatório
  valem para o ROM de 08:20 / snapshot de 17:56; reexecutar o harness quando o
  novo renderer/áudio estiverem integrados.

---

## 1. Resumo executivo

| Critério para validação no DSi físico | Estado atual |
|---|---|
| Boot, logos, título e cutscene inicial | **OK** (boot até título em ~10 s no melonDS sem limite de FPS; ~30 s com LimitFPS=true) |
| Título ocioso / modo atração | **FALHA (crash P0)** — sem input, o ROM final sempre crasha no modo atração (~32 s sem limite; entre 55–75 s com LimitFPS=true) por bug de chamada sem argumento em `func_8005388C.c` |
| Estágio inicial (c=0,d=0) jogável | **OK** — com auto-input melhorado (CROSS pulsado + gameplay) anda, atira, pula e corre por 60 s+ sem crash |
| Todas as fases | **NÃO** — de 8 fases principais (c=1..8,d=0): 4 carregam e rodam (c=3,4,6,8), 2 crasham ao carregar (c=2 e c=7), 2 carregam mas crasham durante gameplay (c=1 andando para a direita; c=5) |
| Seleção de fase / menus | **NÃO confirmado** — cheat de estado 5 carrega estado 6,3 mas desenha tela azul com artefato ciano; salto direto para c=13,d=1 crasha em `func_8002B474` |
| Finais/créditos/chefes | **NÃO validados** (sem cheat/fluxo que complete as fases) |
| Áudio PCM | **AUSENTE** — 100% silencioso; serviços `Ss*/Spu*/St*/DecDCT*` são stubs que retornam 0; hooks `x5_audio_hook_*` fracos vazios; nada escrito no DSP do DS |
| 60 fps constantes (≤16,67 ms/iteração) | **NÃO** — ~22,1–23,3 ms/iteração em gameplay estável (~43–45 fps de tempo convidado); média acumulada 24,3–25,2 ms (~40–41 fps); pior frame 54,6 ms; fps real com LimitFPS=true ≈ **42,4 fps** (regressão últimos 15 s) |
| Pronto para validação no DSi físico? | **Ainda não** — há crashes bloqueantes, fases quebradas, áudio inexistente e 60 fps não atingido |

---

## 2. Metodologia

- melonDS 1.1 em DSi HLE (`ConsoleType=1`, NAND DSi, DSP HLE, JIT off,
  `DirectBoot=true`), template `melonDS.toml.dsi_working_hle`; `LimitFPS`
  alternado entre `false` (coleta rápida) e `true` (taxa real). O
  `melonDS.toml` original do usuário é salvo/restaurado (restaurado ao final).
- Captura da janela via `PrintWindow` (`native/x5/bench/val_capture.ps1`);
  screenshots 272×448 com tela superior 256×192 e console de texto na inferior.
- Decodificação automática do console 8×8 do libnds com
  `native/x5/bench/decode_console.py` (fonte 1bpp extraída de `libnds9.a`,
  `default_font_bin` → `build/native/x5-val/font.bin`; bit 0 = pixel esquerdo,
  correção importante em relação ao decoder experimental anterior).
- Timers de hardware no build de benchmark (`native/x5/bench/x5_bench.c`):
  TM2+TM3 em cascata a 33,513982 MHz e TM0/64; relógio DSi 134 MHz e caches
  ligados (`t=1` no autoteste; `BT tot=333 ms`, `ld=240 ms`, `zr=27 ms`,
  `nit=0`, `bind=0`, `init=29 ms`).
- Auto-input de teste em cópias (`native/x5/bench/val_build.py`):
  - `auto`: schedule original (`--auto-input`, START em f=2000, CROSS em 2300/3000, RIGHT 5600–7000, etc.).
  - `keep_pushing`: START 300/900/1500, CROSS pulsado (4 de 40 frames) até f=5200, depois ciclo de gameplay (RIGHT, SQUARE, CROSS, CIRCLE).
  - `idle`: START 600/900/1200/1500 + CROSS até f=1800, sem gameplay (para isolar crashes de input).
  - `--jump C,D[,ID,SEL,CHAR]`: quando `g_playthrough_state[0]==1` (logo após `init_new_game`), força `g[0]=7` com `(c,d)` alvo; o próprio jogo executa `select_file_load`/`load_stage`/setup (estados 7→8→9→10), sem editar o módulo main.
  - `--jump-state N`: força `g[0]=N` (ex.: 5 = handler que carrega a sala de seleção de fase c=0xD,d=1).
- Varredura de fases: `native/x5/bench/val_stage_sweep.py` (build por fase,
  LimitFPS=false, capturas em 4,7,10,13,16,19,22,25,28,31 s, classificação
  automática pelo console). Resultados brutos por fase em
  `build/native/x5-val/sweep/all1/` (`*.txt` + screenshots `sNN_*.png`).
- Benchmark: `native/x5/bench/bench_suite.py` com o schedule novo
  (`patch_sources_opt.py`: CROSS a cada 40 frames até f=6900; gameplay a partir
  de f=6600; `X5_BENCH_SKIP_UNTIL=6400`, `X5_BENCH_MEASURE_FROM=6601`) e
  relatório com tabela fixa de opcodes. Resultados em
  `build/native/x5-val/bench/cur_ff1/` e `cur_lf1/`.
- Evidências visuais selecionadas em `build/native/x5-val/evidence/`.

---

## 3. Auditoria do ROM final (`mmx5_dsi.nds`, sem auto-input)

### 3.1 Linha do tempo (melonDS DSi HLE, LimitFPS=false)

| Tempo (parede) | Tela | Observação |
|---|---|---|
| 0–8 s | preta | boot do runtime + carga inicial/CD |
| 11–14 s | logo “MEGA MAN X5 / PRESS START BUTTON / ©CAPCOM” | título inicial renderizado |
| 17 s | preta | transição |
| 20 s | “Now Loading” | |
| 23 s | título com fundo da cidade, X e “PRESS START BUTTON” | modo atração |
| 26–29 s | cena da cidade com X/Zero/Sigma | animação do modo atração |
| **~31–32 s** | **“X5 ARM9 EXCECAO 2 / PC=02508e5c LR=02506527”** | crash determinístico |

Com `LimitFPS=true` a mesma sequência aparece em ~30–35 s (logo), ~55 s
(atração) e o crash é observado entre 55 s e 75 s. Evidências:
`evidence/fin_014…`, `fin_020…`, `fin_023…`, `fin_032…`, `final_035…`,
`final_055…`, `final_075…`.

### 3.2 Crash P0 — `apply_object_motion()` sem argumento

- Sintoma: `X5 ARM9 EXCECAO 2`, `PC=02508e5c` (`apply_object_motion`),
  `LR=02506527` (`func_8005388C+0xc2`), `R0=00000001`.
- Causa raiz confirmada no código gerado (main.bin em `0x02506464`):
  `func_8005388C.c` (decomp) linha 23 chama `apply_object_motion();` sem
  argumento; o compilador deixa `r0` com valor residual (`1`) e
  `apply_object_motion` faz `ldr r1,[r0,#0x20]` → data abort. O ramo é
  `obj[0x85]==0 && obj[0x67]!=0 && (obj[0x70]&8) && obj[6]==0`.
- Reproduções: (1) modo atração do título sem input (ROM final); (2) fase
  c=16,d=0 (overlay 0x1A) no sweep, mesmo PC/LR. Não ocorreu no estágio
  inicial c=0,d=0 em 60 s+ de auto-input.
- Correção sugerida (para o agente principal, em
  `native/build_x5_gamecore.py` → `ABS_PATCHES`):
  `"main/func_8005388C.c": [("apply_object_motion();", "apply_object_motion(obj);", 1)]`.
  Vale auditar outras chamadas sem argumento para funções com parâmetro
  (busca heurística encontrou ~225 ocorrências, a maioria falso positivo por
  protótipos entre arquivos, mas `func_8005388C` é comprovadamente um bug).

### 3.3 Outros achados no ROM final

- Tela inferior permanece preta (sem logs no build final; esperado).
- Não há indício de save funcional (serviços de cartão retornam 0; não testado
  gravar/ler save nesta rodada).
- Sem áudio (item 6).
- Boot/título levam ~10 s sem limite de FPS / ~30 s com LimitFPS=true no
  melonDS (o tempo de boot do runtime é 333 ms; o restante é fluxo do jogo,
  leitura de CD e renderização lenta).

---

## 4. Build com auto-input (`build/tmp/x5_auto.nds`)

- Schedule original: atinge título em ~30 s (f≈1980), START em f=2000 inicia
  novo jogo; cutscene (artwork/CAPCOM em 40 s, Terra em 50 s, loading em 60 s);
  estágio inicial c=0,d=0 em 70 s (f≈6000, estado 10; antes: estado 1,3 c=14
  em 40 s, estado 20,3 c=11 em 50 s, estado 7 c=0 em 60 s).
- Em 75–85 s aparece o diálogo “Sigma appeared suddenly and moved…” e o jogo
  **fica preso nessa página até 180 s**: o schedule original não pressiona mais
  nenhum botão após CROSS em f=6800. Não houve crash em 180 s.
- Build com auto-input melhorado (`keep_pushing`, em `build/tmp/x5_keeppush.nds`):
  título 10 s → artwork 20 s → Terra 30 s → loading 40 s → estágio inicial 50 s
  → diálogo 60–66 s → gameplay real de 72 s a 114 s (X anda, atira, pula,
  dash) sem crash. Confirma que o fluxo título→novo jogo→cutscene→estágio
  inicial é funcional quando há inputs para avançar os diálogos.
- Carga do estágio inicial: ~10–15 s de tempo de parede no melonDS
  (LimitFPS=false ≈ 8 s; LimitFPS=true ≈ 15 s), dos quais ~2,1 s são leitura
  de CD medida (`CD=2101 ms / 5046 chamadas`, `PL=23 ms / 5`). É um tempo de
  espera alto para o padrão de console; candidato a otimização de fluxo/CD.

---

## 5. Varredura de fases (cheat de salto, builds de teste)

Tabela: `(c,d)` = `g_playthrough_state[0x0C], [0x0D]`; overlay = índice em
`g_ovl_idx_stage_sub[c*2+d]` (0x00–0x1D). Cada execução é um boot limpo com
`keep_pushing` + salto no estado 1; capturas até 31 s (estado 10 já visível
tipicamente em 16–19 s com LimitFPS=false). “LOAD_OK” = chegou ao estado 10 e
renderizou a fase nas capturas; “+CRASH” = crash depois de carregar;
“CRASH_LOAD” = crash antes de chegar ao estado 10.

| c,d | ovl | Resultado | Evidência / crash |
|---|---|---|---|
| 0,0 | 00 | **LOAD_OK** | estágio inicial: diálogo, HUD, X anda/atira/pula; 60 s+ de gameplay no keep_pushing |
| 1,0 | 01 | **LOAD+CRASH** | fase do caminhão: renderiza HUD/X; **andando para a direita (sem tiros/pulos)** crasha em ~2 s: `PC=02016a34/02016a44` (`PutDispEnv`), `LR=02508b75` (`main+0x30`), `D_8009E794=0x79a3701a`. Idle, só tiro e só pulo **não** crasharam em 37 s |
| 2,0 | 02 | **CRASH_LOAD** | `EXCECAO 3`, `PC=00004404`, `LR=026062f7` (`func_800EEE10_ovl02+0x152`, `set_animation` via `func_800EF3CC_ovl26`); `R3=5ca54000` (entrada de tabela de animação inválida) |
| 2,1 | 03 | **LOAD_OK** | fase espacial/cyber renderizada (X, HUD) |
| 3,0 | 04 | **LOAD_OK** | caverna azul renderizada |
| 4,0 | 05 | **LOAD_OK** | fase mecânica renderizada |
| 4,1 | 06 | **LOAD_OK** | tela READY + lava renderizada |
| 5,0 | 07 | **LOAD+CRASH** | READY renderizado; crash ~3 s após carregar em `PutDispEnv` (`PC=02016a44`, `LR=02508b75`), `D_8009E794=0x89eb18d2` |
| 6,0 | 08 | **LOAD_OK** | ruínas ao ar livre renderizadas |
| 6,1 | 09 | **LOAD_OK** | torre vermelha/verde renderizada |
| 7,0 | 0A | **CRASH_LOAD** | `PC=024e9d58` (`get_tile_attr_bottom+7`), `LR=02613fd3` (`water_wake_main_ovl10+0x5e`), durante estado 7/9 |
| 8,0 | 0B | **LOAD_OK** | convés de aeronave + diálogo renderizados |
| 9,0 | 0C | **LOAD_OK** | torre vermelha/pôr do sol renderizada |
| 9,1 | 0D | **CRASH_LOAD** | `PC=0250c24e` (`init_checkpoint_positions+0x1d`): entrada `D_80072D10[9][1]` nula (`R3=0x4c`) — combinação provavelmente não carregável direto pelo estado 7 |
| 10,0 | 0E | **LOAD_OK** | cidade neon “NG” renderizada |
| 10,1 | 0F | **CRASH_LOAD** | mesmo null em `D_80072D10[10][1]` (`R3=0x54`) |
| 11,0 | 10 | **CRASH_LOAD** | `PC=0250787c` (`func_80056458+0x9b`), `LR=025078d1` (`func_800565BC+0x18`), `R0=0248e7a0` (`g_class3_slots`); testado com `id=0` (c=0xB usa `g[0x1D]` para escolher dados; pode exigir id válido) |
| 11,1 | 11 | **CRASH_LOAD** | null em `D_80072D10[11][1]` (`R3=0x5c`) |
| 12,0 | 12 | **LOAD_OK** | fase hex/cyber renderizada |
| 12,1 | 13 | **CRASH_LOAD** | null em `D_80072D10[12][1]` (`R3=0x64`) |
| 13,0 | 14 | **CRASH_LOAD** | `PC=024f88e6` (`func_8002B474+0x15`): `D_80072EAC[13][0]` nulo |
| 13,1 | 15 | **CRASH_LOAD** | mesmo `D_80072EAC[13][1]` nulo via estado 7. **Via cheat de estado 5** (fluxo da sala de seleção): carrega estado 6,3 (c=13,d=1) mas desenha **tela azul com polígono ciano** no topo, sem menu visível (35 s observados) — seleção de fase não confirmada |
| 14,0 | 16 | **CRASH_LOAD** | `func_8002B474`: `D_80072EAC[14][0]` nulo |
| 14,1 | 17 | **CRASH_LOAD** | idem `[14][1]` |
| 15,0 | 18 | **CRASH_LOAD** | idem `[15][0]` |
| 15,1 | 19 | **CRASH_LOAD** | idem `[15][1]` |
| 16,0 | 1A | **LOAD+CRASH** | carrega (estado 10) e ~3 s depois crasha no bug P0 `apply_object_motion` (`PC=02508e5c`, `LR=02506527`, `R0=1`) |
| 17,0 | 1B | **LOAD_OK** | fase roxa escura renderizada |
| 18,0 | 1C | **LOAD_OK** | caverna rosa renderizada |
| 22,0 | 1D | **LOAD_OK** | sala azul com consoles renderizada |

Resumo: 14 combinações carregam e renderizam; 3 crasham depois de carregar
(c=1,5,16); 13 crasham antes de carregar. Combinações c=19..21 não têm overlay
na tabela (`g_ovl_idx_stage_sub` = 0) e não foram testadas.

Ressalvas importantes:
- Os crashes de c=9,1 / 10,1 / 11,1 / 12,1 em `init_checkpoint_positions` são
  por entradas nulas em `D_80072D10`; esses `(c,d)` provavelmente não são
  carregados pelo caminho estado 7→10 no fluxo real (ou o tabela precisa de
  inicialização/fluxo específico). Não afirmar que são bugs de jogo sem
  validar o fluxo real.
- c=11,0 foi testado com `id=0`; `load_stage` usa `g[0x1D]` para escolher
  dados desse grupo — repetir com ids 2..9 (valores de checkpoints) quando
  possível.
- Os crashes de c=13..15 em `func_8002B474` (`D_80072EAC` nulo) indicam que
  esses grupos não usam o caminho estado 7 (provável: telas/finais/modos
  especiais com handlers próprios 4/5/6/20).
- A varredura confirma **entrada e primeiros frames** de cada fase, não a
  conclusão (chefe/saída/próxima fase). Chefes, finais e créditos do X5 não
  foram percorridos.

---

## 6. Benchmark de desempenho (estado atual, janela 2026-12-24 17:56)

Build: `build/native/x5-bench/out/x5_bench.nds` (working tree sem as edições
WIP de render/áudio iniciadas após 18:01). Schedule novo garante gameplay real
do estágio inicial (confirmado visualmente em todas as capturas de 9 s a 58 s:
X andando/atirando/dash, inimigos e efeitos). `t=1` (timers válidos).
Boot: `BT tot=333 ms` (`ld=240`, `zr=27`, `init=29`, `nit/bind/clk≈0`).

### 6.1 LimitFPS=false — acumulado (R=3090 iterações, 58 s de parede)

| Componente | Média (µs) | Máx (µs) | % do orçamento 16,67 ms |
|---|---:|---:|---:|
| **TOTAL por iteração (`T`)** | **24.344** | **54.575** | **146,1%** |
| **DrawOTag (`D`)** | **11.644** | 33.990 | 69,9% |
| — `0x7D` sprite raw texturizado | 9.163 /frame (440,9 chamadas/frame) | — | 55,0% |
| — `0x2D` quad raw texturizado | 1.743 /frame (23,4 chamadas/frame) | — | 10,5% |
| — `0x3A` / `0x62` / `0x65` / `0x28` | 0 / 0 / 0 / 0 | — | 0% (não aparecem no gameplay do estágio inicial) |
| **ENV (`E`)** | **1.256** | 1.257 | 7,5% |
| — clear do PutDrawEnv (`EC`) | 1.253 | — | 7,5% |
| **Present (`P`)** | **9.198** | 20.519 | 55,2% |
| — conversão 320×240→256×192 (`C`) | 2.124 | — | 12,7% |
| — espera de VBlank (`V`) | 5.390 | — | 32,3% (não é trabalho útil) |
| — `DC_FlushRange` 96 KB (`F`) | 160 | — | 1,0% |
| — DMA 96 KB→VRAM (`D`) | 1.517 | — | 9,1% |
| **REST (`R`)** | **1.629** | 2.316 | 9,8% |
| LoadImage direto (`LD`) | ~460–890 | — | 2,8–5,3% |
| **Trabalho sem espera de VBlank (`T−V`)** | **18.954** | — | **113,7%** |

Janela de 30 frames em 58 s: `T=22.729` (máx 33.102), `D=11.255`, `E=1.256`,
`P=7.719` (`C=2.124`, `V=3.912`, `F=160`, `DMA=1.517`), `R=1.607`,
`EC=1.253`, `POL=1.417`, `SPR=9.393` (`0x7D=9.393`, 12.892 chamadas/30 frames =
429,7/frame; `0x2D=1.276`, 508/30 = 16,9/frame), `N=586` nós/frame,
`LD=888 µs`. Janelas de 17–50 s ficam em T≈22,1–26,9 ms (típico 22,1–23,3 ms);
a janela inicial de 9–13 s (transição/READY) tem T 31,8–35,3 ms.

### 6.2 LimitFPS=true — taxa real apresentada

Execução de 46 s de parede, capturas a cada 2 s; `v0` = contador de chamadas
`VSync(0)` (uma por iteração apresentada) lido na 1ª linha do console.

- Regressão linear `v0 × tempo` (11–45 s): **40,77 fps**.
- Últimos 15 s (31–45 s): **42,44 fps** (v0 4470→5059 em 14 s; ≈42,1–42,6 fps
  em janelas de 14–24 s). Ou seja, **~42–43 fps reais**, não 60.
- O título do melonDS mostra `[60/60]` (OSD do host), que não é o fps do jogo.
- Números convidados com LimitFPS=true (janela em 45 s): `T=23.166`,
  `D=11.010`, `E=1.257`, `P=8.835` (`C=2.124`, `V=5.028`, `F=160`,
  `DMA=1.517`), `R=1.608`, `EC=1.253`, `POL=2.121`, `SPR=8.447`
  (`0x7D=8.447`, `0x2D=1.898`); acumulado `T=25.248`, `D=11.933`,
  `P=9.812` (`V=6.005`), `R=1.670`. Coerente com LimitFPS=false → a medição
  por timers é independente do limitador do host.

### 6.3 Cabe em 60 fps?

**Não.** Em gameplay estável o trabalho real (sem esperar VBlank) é
**~18,8–19,0 ms** (janela/acumulado), ~113–114% do orçamento de 16,67 ms;
o total com a espera de VBlank fica em **22,1–25,2 ms** (~40–45 fps de tempo
convidado, ~42,4 fps reais). Para 60 fps constantes com margem é preciso
reduzir ~4–5 ms/iteração:

- `0x7D` sprites: 8,4–9,4 ms/frame (420–441 sprites/frame) — maior parcela;
- Present fixo `C+F+DMA` = 3,80 ms + clear `EC` = 1,25 ms + REST/LD ≈ 2,1–2,5 ms
  → ~7,2–7,6 ms fixos;
- `0x2D` quads: 1,3–2,2 ms/frame;
- Espera de VBlank (`V`): 3,9–6,0 ms; vira folga quando o trabalho cair abaixo
  de 16,67 ms.
- Opcodes `0x3A`/`0x62` não apareceram no gameplay do estágio inicial; os piores
  frames (máx 54,6 ms) ocorrem na transição/READY e em cenas de cutscene/fade
  (historicamente `0x62` chega a ~31 ms por chamada).

---

## 7. Áudio PCM

**Silencioso (sem saída PCM).** Evidência no código do runtime atual:
- `x5_services.c`: `SsInit/SsStart/SsEnd/SsQuit` chamam hooks fracos
  `x5_audio_hook_init/start/stop` que são vazios; `SsUtKeyOnV`, `_SsNoteOn`,
  `Spu*`, `SsSeqPlay`, `SsSepPlay`, `SsSetMVol`, `StGetNext`, `DecDCT*` e
  todos os demais serviços de som/stream retornam 0 (ou preenchem cabeçalho
  falso) sem tocar no hardware de som do DS.
- Não há implementação forte de `x5_audio_hook_*` em `native/x5/runtime` nem em
  `native/x5/render`; nenhum uso de `soundEnable`/`SCHANNEL`/DMA de áudio.
- O benchmark imprime `A=0` (tempo de áudio zero) e o console não mostra
  nenhuma atividade de áudio.
- Arquivos novos de outros subagentes (`native/x5/audio/`, `native/x5/content/`,
  `native/x5/runtime/x5_audio.h`) ainda não estão ligados no build do ROM final
  (08:20) nem no build de benchmark (17:56). Quando forem integrados, será
  necessário revalidar (incluindo XA/CD-DA, BGM e SFX).

---

## 8. Problemas encontrados (priorizados)

1. **P0 — Crash no modo atração do título (ROM final, sem input) e em c=16,0**:
   `func_8005388C.c:23` chama `apply_object_motion()` sem `obj` → PC=0x02508e5c,
   LR=0x02506527, R0=1. Correção de 1 linha em `ABS_PATCHES` do
   `build_x5_gamecore.py` (agente principal).
2. **P0 — Fase c=2,d=0 (ovl02) crasha ao carregar**: `EXCECAO 3` PC=0x4404,
   LR=0x026062f7 (`func_800EEE10_ovl02+0x152`, `set_animation`) com tabela de
   animação inválida (`R3=0x5ca54000`). Impede completar as 8 fases.
3. **P0 — Fase c=7,d=0 (ovl10) crasha ao carregar**: PC=0x024e9d58
   (`get_tile_attr_bottom+7`), LR=0x02613fd3 (`water_wake_main_ovl10+0x5e`).
4. **P0 — Fases c=1,d=0 e c=5,d=0 crasham em gameplay**: `D_8009E794`
   (ponteiro do disp env em `0x0248e794`, vizinho de `g_class3_slots` em
   `0x0248e7a0`) é corrompido (0x79a3701a / 0x89eb18d2) e o loop principal
   chama `PutDispEnv` com ponteiro inválido (PC=0x02016a34/0x02016a44,
   LR=0x02508b75). Em c=1, andar para a direita já reproduz em ~2 s; idle, só
   tiro e só pulo não reproduzem. Investigar escrita fora dos limites em
   `g_class3_slots`/objetos da fase ou ponteiro de draw info.
5. **P1 — Seleção de fase não confirmada**: estado 5→6 carrega c=13,d=1 mas
   desenha tela azul com artefato ciano (estado 6,3), sem menu; salto direto
   c=13,d=1 crasha em `func_8002B474` (`D_80072EAC` nulo). Validar pelo fluxo
   real pós-estágio inicial ou corrigir dados/fluxo.
6. **P1 — Grupos c=9..15 (d=1 e finais)**: crashes por `D_80072D10`/`D_80072EAC`
   nulos e c=11,d=0 em `func_80056458` (testado com id=0). Podem ser caminhos
   especiais (não estado 7) ou dados faltando; precisam de teste pelo fluxo
   real (estados 4/5/6/20, chefes, finais).
7. **P1 — 60 fps não atingido**: ~22–23 ms estáveis (~42–45 fps); trabalho
   ~19 ms. Necessário GPU 3D/compositor (em andamento por outro agente) e
   redução de present/clear/upload; ver `PERF_REPORT.md` para o histórico e
   alvos por componente.
8. **P1 — Áudio PCM inexistente**: todos os serviços de som são stubs;
   bloqueia o critério “áudio PCM” para o DSi físico.
9. **P2 — Carga lenta de estágio**: ~10–15 s de parede no melonDS (≈8 s sem
   limite, ≈15 s com LimitFPS=true), ~2,1 s de leitura de CD em 5046 chamadas.
10. **P2 — Título/boot**: estado ocioso entra em modo atração que hoje crasha;
    boot até o título ~10 s (LimitFPS=false) / ~30 s (LimitFPS=true) no
    melonDS.

---

## 9. Recomendações / próximos passos

1. Corrigir o P0 `apply_object_motion(obj)` no `build_x5_gamecore.py` e
   reconstruir o ROM/main; revalidar título ocioso (deve sobreviver ao modo
   atração) e c=16,0.
2. Investigar c=2,d=0 (`func_800EEE10_ovl02`/tabela de animação) e c=7,d=0
   (`water_wake_main_ovl10`/`get_tile_attr_bottom`).
3. Investigar corrupção de `D_8009E794` em c=1,d=0/c=5,d=0 (procurar escritas
   fora dos limites em pools de objetos/efeitos; `g_class3_slots` fica
   imediatamente após `D_8009E794`).
4. Implementar/validar seleção de fase pelo fluxo real (estado 5→6) e testar
   chefes/finais/créditos com cheats de progressão (ex.: stage_cleared/boss
   flags) sem alterar fontes versionados.
5. Integrar o novo compositor (`x5_3d`) e o áudio PCM; quando a working tree
   compilar, reexecutar:
   - `python3 native/x5/bench/build_bench.py --working-tree`
   - `python3 native/x5/bench/bench_suite.py --tag <tag>_ff --limitfps false --times ...`
   - `python3 native/x5/bench/bench_suite.py --tag <tag>_lf --limitfps true --times ...`
   - `python3 native/x5/bench/val_build.py ...` / `val_stage_sweep.py ...`
   - `python3 native/x5/bench/decode_console.py <shots>` para ler o console.
6. Só agendar validação no DSi físico quando: todos os crashes P0/P1
   resolvidos, todas as 8 fases + chefes + finais/créditos atravessados com
   save funcional, áudio PCM audível e fps real ≥60 estável (≤16,67 ms/frame)
   no melonDS com timers.

---

## 10. Arquivos criados/atualizados

Em `native/x5/bench/`:
- `VALIDATION_REPORT.md` (este relatório), `README_VALIDATION.md`
- `decode_console.py` (reescrito: decodificação real da fonte 8×8 do libnds)
- `bench_suite.py` (build + execução LimitFPS true/false + fps por `v0`)
- `val_build.py` (builds de validação com `--preset`, `--jump`, `--jump-state`, `--tour`, `--src-root`)
- `val_stage_sweep.py` (varredura de fases com classificação automática)
- `val_capture.ps1`, `montage.ps1`, `upscale.ps1` (cópias dos scripts de captura)
- `patch_sources_opt.py` (schedule novo de auto-input + instrumentação do present/opcodes)
- `x5_bench.c`, `x5_bench.h` (tabela fixa de opcodes 7D/2D/3A/62/65/28, `A=0`, skip/measure 6400/6601)
- `PERF_REPORT.md` (histórico anterior mantido; este relatório complementa)

Em `build/native/x5-val/`:
- `evidence/` — screenshots selecionados (ROM final, auto-input, keep_pushing, stage select, bench)
- `sweep/all1/` — 30 pastas de fase com screenshots + `*.txt` (console decodificado) + `summary.txt`
- `bench/cur_ff1/`, `bench/cur_lf1/` — screenshots + `console.txt` + `summary.txt`
- `pinned_src_clean/`, `depatch.py`, `analyze_sweep.py`, `parse_bench.py`, `font.bin`
- `x5_final_backup.nds`, `x5_runtime_final_backup.elf` — backup do ROM/ELF final (restaurados ao final em `build/native/x5-runtime/`)
- `tmp/` — ROMs de sweep/tour (builds temporários; podem ser removidos)

Builds temporários em `build/tmp/`: `x5_auto.nds`, `x5_keeppush.nds`, `x5_val_trace.nds`, `x5_stagesel.nds`, `x5_tour3.nds`, `x5_jump*.nds`, `x5_in_*.nds`, `x5_p2test.nds`, `x5_idle10.nds`.

Limpeza: `melonDS.toml` original restaurado do backup; arquivos `.nds`/`.png`
temporários do Windows removidos (mantidos apenas os `.nds` finais do usuário).


---

## Adendo 2026-12-26 — reestruturação standalone (renderer X4 + diag)

Objeto: ROM standalone refechado de `build/native/x5-runtime/x5.nds`
(436.567.040 B, SHA-256
`84d508fc35247dd45b367540c2f513717f8652ade95ffb3dd7d7f9b4f0c9966a`),
87 arquivos NitroFS, sem `--diag`/trace/auto-input. Template melonDS
usado: `tpl_jit_backup.toml` (cópia restaurada como
`melonDS.toml.dsi_working_hle`; o template anterior de 3.046 B travava o
boot em DSi — faltavam paths absolutos de BIOS/NAND e `FullBIOSBoot`).

Resultados:

- **Testes host**: `run_3d_tests.sh`, `run_host_tests.sh` e
  `run_tests.sh` verdes, incluindo o novo `test_x5_diag_host` e o teste
  Unicorn de vsync.
- **Painel diag (`--diag`)**: tela inferior legível no melonDS
  (FPS/frames divididos, GPU com `FB 0` no título, áudio, memória/OVL e
  crash); refresh a cada 15 frames, só linhas alteradas. No título,
  build diag congelou em 1996 frames — mesmo ponto em que o build final
  sem auto-input já havia avançado para a fase.
- **Regressão encontrada e corrigida**: o contrato síncrono estilo X4
  (`soundSynchronize()` no backend ARM7) congelava o jogo na tela READY
  no primeiro SFX (diag: frames parados em 4345, `KEY 0`, música tr=2 já
  tocando). A thread do jogo X5 roda em SVC com IRQ mascarada, então o
  ack IRQ do FIFO nunca chega. Correção: backend assíncrono +
  liberação deferida de pins do cache SFX por 2 ticks
  (`x5_arm7_audio.c`/`x5_sfx.c`). Builds de teste sem sync e o build
  final corrigido avançam (frames 4945 → 7285 → 12293, `KEY`/`SPU`
  ativos) e saem do READY.
- **ROM final (melonDS DSi HLE, LimitFPS=false)**: sem crash em 150 s —
  título → load de fase → READY → gameplay demo (X na fase inicial e,
  depois, Zero em outra área) → transições/loops de atração. Capturas em
  `final2_cap/` e `final2b_cap/` da coleta; build diag mostra
  `MUS ON TR 2`, `VAB 39`, SFX ativos e `NENHUMA EXCECAO`.
- **Artefato visual**: a suposta grade escura de 16 px nas capturas de
  gameplay não existe nos pixels brutos do framebuffer (análise módulo
  4/8/16 sem escurecimento periódico); era reescalonamento da
  pré-visualização ampliada.
- **Crash `c=11` (`func_80056458`)**: reproduz apenas nos saltos diretos
  `(c,d)` do sweep, que bypassam `load_stage` e o callback CD
  (`func_80014A30`) que preenche os ponteiros de buffer do scratchpad
  (`D_1F800028/30`). Não reproduz no fluxo real (READY→gameplay). O
  `InitGeom` do PSY-Q só inicializa o GTE e não é a origem desses
  ponteiros; nenhuma mudança foi feita ali.
- **Limitações restantes**: FPS real só no DSi físico (no melonDS o
  título `[n/60]` é velocidade do emulador, não do jogo); save FAT com
  SD não testado; filmes pulados pelo HLE; integração X4→X5 pendente.
