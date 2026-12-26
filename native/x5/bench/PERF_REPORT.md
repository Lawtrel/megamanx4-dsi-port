# Relatório de desempenho — X5 nativo no DSi (melonDS DSi HLE)

Data: 2026-12-23  
Base medida: commit `2a6d3aa` (`HEAD`), snapshot instrumentado em
`build/native/x5-bench/src` com SHA-256
`25cca2f91c5e68a1d8874563278f69a1a3deaf3372a9469a276fb54c46d2edaf`
(`build/native/x5-bench/snapshot.sha256`).  
Alvo: 60 fps no ARM9 do DSi = **16.667 µs por iteração** (558.565 ticks do
timer de 33,513982 MHz).

> Observação de concorrência: durante a coleta outros subagentes estavam
> editando `native/x5/runtime/` e `native/x5/render/` na working tree
> (`x5_services.c`, `x5_tasks.c`, `x5_frame.c`, `x5_main.c`, etc.). Para ter
> números reproduzíveis, o build de benchmark copiou os fontes de `git HEAD`
> (`2a6d3aa`) para `build/native/x5-bench/src`, aplicou os patches de
> instrumentação só nas cópias e compilou dali. As otimizações em andamento
> dos outros subagentes **não** estão incluídas nestes números.

---

## 1. Metodologia

### Build instrumentado

- `native/x5/bench/build_bench.py` copia `native/x5/runtime/` e
  `native/x5/render/` de `git HEAD` para `build/native/x5-bench/src/`, copia
  `native/x5/bench/x5_bench.[ch]` e aplica `patch_sources.py` nas cópias
  (nenhum fonte versionado é editado), gera o ELF e o NDS em
  `build/native/x5-bench/out/x5_bench.nds` (52.741.120 bytes).
- Compilação igual à do runtime real: runtime em Thumb `-Os` (`x5_tasks.c` e
  `x5_bench.c` em ARM), renderer em Thumb `-O2` com `X5_HOT`
  (`target("arm")`) nas funções quentes; `-DX5_AUTO_INPUT`.
- `X5_BENCH_SKIP_UNTIL=5500`: até o frame 5500 (contador `x5_frame_count`),
  `DrawOTag`, `PutDrawEnv` e o present retornam cedo, só para acelerar
  boot/título/cutscene. A partir do frame 5500 tudo é real: rasterizador
  completo, `x5_platform_present` com espera de VBlank por polling de
  `REG_VCOUNT`, `DC_FlushRange` e DMA. A medição começa no frame 5551.
- Auto-input: o mesmo do harness (`START` em f=2000, `CROSS` em 2300/3000,
  `RIGHT` 5600–7000, `SQUARE` 6100, `CROSS` 6400/6600/6800), estendido após
  f=7000 com um ciclo de 600 frames (andar 400, atirar, pular) para manter
  gameplay contínuo durante a coleta longa.
- Console de texto na tela inferior atualizado a cada ~30 iterações
  (`VSync(0)`): janela recente (`~30 iterações`, média/máx) e acumulado desde
  f>=5551, mais top 12 opcodes GP0 por tempo médio/frame e contagem total.
  A impressão acontece depois de registrar o fim da iteração e o próximo
  intervalo é descartado, então o custo do console não entra nas médias.
- O loop principal do X5 chama `VSync(0)` e `VSync(1)` por iteração. O
  runtime atual avança `x5_frame_count` nos dois (ver §6), então `f` conta 2
  por iteração; as iterações medidas são as entradas de `VSync(0)` (`v0`).

### Timers de hardware (IRQ/FIQ mascaradas)

- `tickGetCount()` não serve (IRQ desabilitada). Foram usados os timers do DS:
  - **TM2+TM3 em cascata, prescaler 1**: base de 33,513982 MHz (1 ciclo).
  - **TM0, prescaler 64**: 523.437,5 Hz (1 tick = 64 ciclos = 1,91 µs,
    wrap de 125 ms), usado por nó/primitiva dentro do `DrawOTag` por ser
    leitura única de 16 bits e imune a latch.
- **Importante (melonDS)**: o melonDS não implementa o latch do GBATEK
  (`TimerGetCounter()` lê o contador sem latch). Ler TM2L e depois TM3L de
  forma ingênua gera glitches de ±65.536 ciclos (~1,96 ms) quando o low
  estoura entre as leituras; isso corrompia buckets por opcode (underflow de
  2³²) e a medição do flush. O código final usa leitura segura
  `lo1, hi, lo2; se lo2<lo1, relê hi`.
- Autoteste no boot (tela de ambiente, `build/native/x5-bench/results/ff_004_boot_env.png`):
  - um frame de VCOUNT medido: `tmr32=560191`, `tmr16x64=560192`
    (referência 558.565 ciclos = 16,667 ms; diferença 0,3% pela fase do
    polling de VCOUNT);
  - 4.096 leituras consecutivas: maior salto = 19 ciclos; `ok=1`.
- Conversão usada: `µs = ticks × 1.000.000 / 33.513.982`.
- Overhead da instrumentação: ~0,3–0,5 ms/frame dentro do `DrawOTag`
  (leitura do TM0 por nó, ~717 nós/frame + chamadas); o total `DRW` inclui
  isso. A soma das classes de opcode fica ~0,3–0,4 ms abaixo do `DRW`.

### Relação timer × clock do DSi / cache

- `REG_SCFG_CLK = 0x9187` → bit 0 = 1 (`SCFG_CLK_CPU_134MHz`), CPU a
  134,06 MHz (também bits 1,2,7,8,12,15 ligados).
- CP15 control register `c1 = 0x0005507D` → **I-cache ligado** (bit 12) e
  **D-cache ligado** (bit 2). Portanto o build já roda com cache e clock
  máximo do DSi; o gargalo não é clock/cache desligados.
- `x5_main.c` chama `setCpuClock(true)` e o código roda em SVC/Thumb com
  IRQ/FIQ mascaradas.

### Execução no melonDS

- `C:\Users\Administrator\Documents\Dump\melonDS.exe` (melonDS 1.1).
- O `melonDS.toml` encontrado no início estava com `ConsoleType=0` (modo DS,
  `isDSiMode()` retornava falso e o X5 parava em "MODO DSi NECESSARIO").
  Foi usado como base o backup validado `melonDS.toml.dsi_working_hle`
  (`ConsoleType=1`, `NANDPath=dsi_nand.bin`, DSP HLE, SD desligado), com
  `LimitFPS` alternado entre `false` (coleta rápida) e `true` (tempo real).
  No final o `melonDS.toml` original foi restaurado do backup feito antes.
- `[JIT] Enable = false` no config (interpretador). O host consegue emular
  apenas ~1,08× tempo real durante gameplay renderizado; com `LimitFPS=true`
  fica em ~1,0×.
- Captura: `native/x5/bench/run_melon_bench.ps1` (cópia do script usado em
  `%TEMP%\opencode\x5emu\bench_capture.ps1`) usando `PrintWindow`; screenshots
  representativos em `build/native/x5-bench/results/`.

### Amostra

- **LimitFPS=false**: 84 s de parede; **1350 iterações medidas** (f>=5551),
  ~54 s de gameplay convidado; screenshots em 18 s (READY/fade), 48 s e 84 s
  (gameplay), mais o boot aos 4 s.
- **LimitFPS=true**: 40 s de parede; **420 iterações medidas**; usado para
  comparar tempos convidados e medir a taxa real apresentada no host.

---

## 2. Números medidos

### Boot / carregamento (tempo convidado, timer de 33,513982 MHz)

| Fase | Tempo |
|---|---:|
| Boot do runtime (`BT tot`) | **786 ms** |
| `x5_load_blobs` (NitroFS: `main.bin` + 59 overlays; HEAD lê todos no boot) | 693 ms |
| Zeragem BSS/arenas/slots | 27 ms |
| Init (`x5_cd/tasks/services/gpu_init`, inclui espera de VBlank do vídeo) | 29 ms |
| `nitroromGetSelf`, binds, clock | <1 ms cada |
| Leituras de CD via `x5_cd_fs_read` até o estágio (`ROCK_X5.DAT/BIN`) | **2413 ms** em 5456 chamadas |
| Preloads de overlay (`x5_cd_preload_overlay`) | 1 ms em 5 chamadas |
| Frames até o primeiro present real (f=5501) | ~2750 iterações (f=5501) |
| READY / início do gameplay (f≈5600–5700) | ~2800–2850 iterações |
| Tempo de parede até o estágio (host, LimitFPS=false, JIT off) | ~15 s |

Observação: o overlay de título/cutscene consome ~2750 iterações antes do
estágio; com `VSync(0)+VSync(1)` isso aparece como f≈5500 no contador.

### Desempenho por iteração — acumulado (n=1350, LimitFPS=false)

Base 60 fps = **16.667 µs**.

| Componente | Média (µs) | Máx (µs) | % do orçamento 16,67 ms | % da iteração |
|---|---:|---:|---:|---:|
| **Total por iteração (`TOT`)** | **52.455** | **182.302** | **314,7%** | 100% |
| **DrawOTag (`DRW`)** | **30.718** | **151.913** | **184,3%** | 58,6% |
| — sprite `0x7D` (raw textured var.) | 21.802 | — | 130,8% | 41,6% |
| — sprite `0x62` (fullscreen semi-transp., 320×240) | 883 | — | 5,3% | 1,7% |
| — polígono `0x2D` (raw textured quad) | 6.833 | — | 41,0% | 13,0% |
| — polígono `0x3A` (gouraud/semi quad) | 715 | — | 4,3% | 1,4% |
| — comando `0xE1` (texpage) | 131 | — | 0,8% | 0,2% |
| — polígono `0x38` | 18 | — | 0,1% | 0,0% |
| — laço/overhead do OT | ~336 | — | ~2,0% | ~0,6% |
| **ENV (PutDrawEnv + PutDispEnv)** | **3.463** | 3.463 | **20,8%** | 6,6% |
| — clear interno do PutDrawEnv (`EC`) | 3.460 | — | 20,8% | 6,6% |
| **PRESENT total (`PRE`)** | **15.895** | **26.790** | **95,4%** | 30,3% |
| — conversão 256×192 (`C`) | 6.866 | — | 41,2% | 13,1% |
| — espera de VBlank (`V`) | 5.819 | — | 34,9% | 11,1% |
| — `DC_FlushRange` 96 KB (`F`) | 160 | — | 1,0% | 0,3% |
| — DMA 96 KB (`D`) | 3.044 | — | 18,3% | 5,8% |
| — overhead do present | ~6 | — | ~0,0% | 0,0% |
| **REST (lógica/serviços/VSync/pad/CD callbacks)** | **2.203** | 2.764 | **13,2%** | 4,2% |
| LoadImage direto fora do OT (`LD`) | 209 | — | 1,3% | 0,4% |
| **Trabalho sem a espera de VBlank** | **46.636** | — | **279,8%** | — |
| **Present fixo sem espera (C+F+D)** | **10.070** | — | **60,4%** | — |

Conferência: `DRW 30.718 + ENV 3.463 + PRE 15.895 + REST 2.203 + LD 209 ≈
52.488 µs ≈ TOT 52.455 µs` (arredondamento/overhead de ~33 µs).

Contagens por frame (n=1350): **717 nós/frame**, 1 chamada a `DrawOTag` por
iteração; `0x7D` = 736.813 chamadas (545,8/frame, **39,9 µs cada** ≈ 1.339
ciclos); `0x2D` = 25.489 chamadas (18,9/frame, **362 µs cada** ≈ 12.130
ciclos); `0x3A` = 439 chamadas (**2,2 ms cada**); `0x38` = 104 chamadas
(234 µs cada); `0x62` = 38 chamadas (**31,4 ms cada**); `0xE1` = 246.856
chamadas (182,9/frame, custo desprezível). Os opcodes `0x65` e `0x28`
citados no probe Unicorn não apareceram nesta janela de gameplay do estágio
1 (f=5551..8338); ocorrem em outras cenas/cutscenes/telas.

### Janelas exemplares (média/máx em µs)

| Janela | TOT | DRW | ENV | PRE | C / V / F / D | REST | POL | SPR | Nós | LD |
|---|---|---|---|---|---|---|---|---|---|---|
| 18 s (janela READY/fade) | 53.807 / 99.455 | 31.933 / 78.907 | 3.463 | 16.022 / 25.494 | 6.866 / 5.946 / 160 / 3.044 | 1.935 | 4.303 | 27.113 | 781 | 451 |
| 48 s (gameplay, 30 it.) | 49.927 / 55.329 | 23.500 / 26.960 | 3.463 | 20.624 / 23.810 | 6.866 / **10.549** / 160 / 3.044 | 2.223 | 4.288 | 18.702 | 679 | 112 |
| 84 s (gameplay, 30 it.) | 50.445 / 60.460 | 29.511 / 32.555 | 3.463 | 14.971 / 25.146 | 6.866 / 4.896 / 160 / 3.044 | 2.288 | 9.612 | 19.957 | 717 | 209 |

O `V` (espera de VBlank) varia de ~2,5 ms a ~15,4 ms conforme a fase: como o
trabalho (~45–50 ms) perde vários VBlanks, a espera só alinha a apresentação
ao próximo VBlank e adiciona de 0 a 16,7 ms; **não é trabalho útil**.

### Pior caso

- **TOT máx = 182,3 ms**, **DRW máx = 151,9 ms** — frames de fade/READY com
  3–4 sprites `0x62` de tela cheia (320×240, semi-transparente, não
  texturizado), ~31,4 ms cada, somados a `0x7D`+polígonos. As 38 ocorrências
  de `0x62` estão concentradas no início do estágio (fade/READY).
- Depois do fade, o pior frame típico fica em ~55–60 ms (ex.: 60,46 ms na
  janela de 84 s; `TOT` máximo acumulado sem os frames de fade ≈ 60–67 ms nas
  janelas de gameplay).

### Comportamento com LimitFPS=true × false e FPS do host

Medido por `v0` (contador de chamadas `VSync(0)` = iterações apresentadas)
entre screenshots, com timestamps de parede:

| Config | Intervalo | Δ iterações (`v0`) | Taxa no host | Tempo convidado médio/iteração | Velocidade de emulação |
|---|---|---:|---:|---:|---:|
| LimitFPS=false | 48,07 s → 84,05 s (35,98 s) | 744 | **20,7 iterações/s** | 52,5 ms | ~1,08× tempo real (host quase no limite, JIT off) |
| LimitFPS=true | 32,00 s → 40,00 s (8,0 s) | 155 | **19,4 iterações/s** | ~54–55 ms | ~1,0× (limitado pelo melonDS) |

- Com `LimitFPS=true`, o jogo apresenta ~19,4 fps (não 60): cada iteração
  leva ~52–57 ms de tempo convidado, então o limite de 60 Hz do emulador não
  ajuda — o emulador só entrega 1 iteração a cada ~52 ms.
- O OSD do título do melonDS mostrou `[58/60]`–`[63/60]` (e `[46/60]`–`[69/60]`
  com LimitFPS=false), mas isso não é o fps de jogo; o fps real medido por
  `v0`/tempo de parede é ~19–21 iterações/s.
- Os tempos convidados (timers) medidos com LimitFPS=true e false são
  coerentes entre si (ex.: `C=6866 µs`, `D=3044 µs`, `ENV=3463 µs` idênticos;
  `TOT` acumulado 55,4 ms em n=420 no LimitFPS=true vs ~56–57 ms em n≈420 no
  LimitFPS=false), confirmando que a medição por timer é independente do
  limitador do host.
- `[JIT] Enable=false` faz o host mal passar de 1,08× tempo real durante
  gameplay renderizado. Para iterar mais rápido no emulador, JIT ajudaria no
  host, mas não mudaria os ciclos convidados medidos.

---

## 3. Hotspots (ordem de impacto)

1. **DrawOTag / rasterizador software: 30,7 ms (58,6% da iteração, 184% do
   orçamento)** — sozinho já é quase 2× o orçamento de 16,67 ms.
   - **`0x7D` (sprite texturizado raw, variável): 21,8 ms/frame** para ~546
     sprites/frame (~39,9 µs cada, ~5,2 ciclos/pixel em sprites 16×16). É
     130,8% do orçamento e 71% do `DrawOTag`. O caminho rápido ARM já está
     perto do limite de banda do ARM9; não há como ganhar 3–4× só com
     micro-otimização de loop.
   - **`0x2D` (quad texturizado raw): 6,8 ms/frame** (18,9 quads/frame,
     ~362 µs cada); **`0x3A`: 0,7 ms/frame** (439 ocorrências, ~2,2 ms cada);
     **`0x38`: 0,02 ms/frame**.
   - **`0x62` (retângulo fullscreen semi-transparente não texturizado): ~31,4
     ms por ocorrência** — 38 chamadas no início do estágio causam os piores
     frames (até 151,9 ms de `DrawOTag`, 182,3 ms totais). O caminho
     `RasterSprite` não texturizado+semi usa `SpritePut`/`BlendPixel` por
     pixel com branches e empacotamento de cor por pixel; é o pior custo por
     pixel do renderer.
   - Soma das classes no acumulado: `SPR 22.685 µs` = `0x7D 21.802` +
     `0x62 883`; `POL 7.567 µs` ≈ `0x2D 6.833` + `0x3A 715` + `0x38 18`.
2. **Present (conversão + DMA + flush): 10,07 ms fixos por iteração (60,4%
   do orçamento)**, fora a espera de VBlank:
   - **conversão 320×240→256×192: 6,87 ms** (41,2% do orçamento) — laço
     escalar com dois mapas `int16` (`x5_xmap`/`x5_ymap`), branch por pixel,
     load de fonte na VRAM (1024×512, 1 MB) e store em `x5_present_buf`.
     ~140 ciclos por linha (256 px) ≈ 4,7 ciclos/pixel.
   - **DMA de 96 KB para o VRAM: 3,04 ms** (18,3% do orçamento) — ~32 MB/s
     (cópia síncrona do `dmaCopy` do libnds; 24.576 words de 32 bits em
     ~102 mil ciclos ≈ 4,15 ciclos/word).
   - **`DC_FlushRange` 96 KB: 0,16 ms** (1,0%) — não é hotspot (o flush
     limpa/invalida linha a linha, mas é barato na emulação).
   - **espera de VBlank: 5,82 ms em média** (34,9% do orçamento) — puro
     alinhamento de fase; só vira folga real quando o trabalho cair abaixo
     de 16,67 ms.
3. **PutDrawEnv (`EC` clear interno): 3,46 ms (20,8% do orçamento)** — o
   `PutDrawEnv` do jogo tem `isbg=1` e limpa 320×240 na VRAM PS1 todo frame
   com `Draw_ClearImage` escalar em `uint16` (76.800 pixels, ~1,5 ciclos/px).
   O setup do env em si custa ~3 µs; praticamente todo o custo é o clear.
4. **REST (lógica do jogo + serviços + VSync/pad + CD callbacks): 2,2 ms
   (13,2% do orçamento)** — pequeno; não é gargalo. Leituras de CD e preloads
   não ocorreram durante as iterações medidas (foram 2,4 s antes do estágio).
5. **`0xE1`/`0xE3`/`0xE5` e laço do OT: ~0,5 ms/frame** — desprezível.

---

## 4. Cabe em 16,67 ms?

**Não.** Situação atual (média acumulada, LimitFPS=false):

- **52,5 ms por iteração** = **315% do orçamento de 60 fps** → ~**19 fps**
  (janela de gameplay típica 49,9–50,4 ms ≈ 20 fps; pior caso 182,3 ms).
- Removendo a espera de VBlank (que não é trabalho), o trabalho real é
  **46,6 ms = 280% do orçamento**; é preciso reduzir ~2,8× o trabalho total
  (3,15× no total observado) para caber em 16,67 ms.
- **Somente present fixo (10,07 ms) + clear do PutDrawEnv (3,46 ms) + REST
  (2,2 ms) + LoadImage (0,2 ms) = 15,9 ms (95,6% do orçamento)** — mesmo com
  o rasterizador custando zero, sobra menos de 0,8 ms para desenhar. O
  gargalo é dividido entre **renderer (58,6%)** e **present+clear (40,6%)**.

Orçamento alvo sugerido (para 60 fps com margem):

| Componente | Atual | Alvo |
|---|---:|---:|
| DrawOTag | 30,7 ms | ≤ 8–10 ms |
| Present fixo (C+F+D) | 10,1 ms | ≤ 4–5 ms (ou sobreposto) |
| PutDrawEnv clear | 3,5 ms | ≤ 0,5 ms |
| REST + LoadImage | 2,4 ms | ~2–2,5 ms |
| Espera VBlank | 5,8 ms | vira folga (0–16,7 ms) |
| **Trabalho total** | **46,6 ms** | **≤ 14–15 ms** |

---

## 5. Recomendações concretas (com base também na arquitetura do X4)

### A. Renderer: migrar para o GPU 3D do DS como compositor de quads (essencial)

O X4 nativo já resolveu o mesmo problema em `native/dsi/n06_gpu.c` +
`native/src/x4_video.c` (ver também `native/dsi/n05_flow_main.c` para
orçamento/medição e `native/build_n05_flow.py` para o fluxo de build/testes):

- `n06_gpu.c` converte comandos 2D em **quads do GPU 3D** (`FIFO_BEGIN
  GL_QUADS`, `FIFO_TEX_COORD`, `FIFO_VERTEX16/XY`, `FIFO_TEX_FORMAT`,
  `FIFO_PAL_FORMAT`, `FIFO_POLY_FORMAT`), com `GL_RGB256` para texturas
  indexadas 4/8bpp, blend por alpha/polygon ID para transparência, ordenação
  por chave e buffer FIFO montado na CPU; uploads de texturas/paletas dirty
  acontecem em janela segura de VBlank (`safe_copy`/`UPLOAD_LAST_START=204`,
  trocando bancos de VRAM com `vramSetBank*`).
- `x4_video.c` mantém cache conteúdo-endereçado de tiles (256 B indexados,
  chave por fonte/stride/bits/paleta/versão, hash buckets) e paletas (256
  cores, slots GPU, lista de dirty tiles/paletas), evitando reupload total.

Para o X5, o equivalente seria:

1. Manter a VRAM PS1 (1 MB) e a OT como estão, mas em vez de rasterizar
   pixels no ARM9, **decodificar os comandos do OT em quads do GPU 3D**:
   - `0x7D`/`0x65` (sprites texturizados) → quad com textura CLUT/raw;
   - `0x2D`/`0x3A`/`0x38`/`0x28` (polígonos/quads, incluindo gouraud e
     semi-transparente) → `GL_QUADS`/triângulos com cor por vértice e alpha
     (o hardware faz interpolação e blend);
   - `0x62` (retângulo semi-transparente fullscreen) → quad sólido com
     `POLY_ALPHA`/blend (custo de CPU quase zero; elimina o pior caso de
     31–152 ms);
   - `0xE1`/janela de textura/máscara → estado do comando de textura;
   - `0x02`/`0xA0`/`0x80` (Clear/Load/MoveImage) alimentam o cache de
     tiles/paletas dirty em vez de mexer em VRAM por pixel.
2. Espelhar o modelo do X4: cache de tiles 4/8bpp decodificados e paletas
   (com partículas dirty) e upload apenas do que mudou dentro da janela de
   VBlank; montar a lista FIFO por frame (X4 já faz isso com radix sort e
   escrita de 4 opcodes por word — para ~700–900 quads do X5 o custo de CPU
   deve ficar em poucos ms, dentro do alvo de 8–10 ms).
3. Alternativa intermediária (se quiser manter software rasterizer em
   alguns casos): usar o 2D/OBJ do DS para sprites 16×16 e BG tiles para o
   cenário; mas o GPU 3D já cobre quad affine, CLUT, blend e ordenação,
   sendo o caminho já provado no X4.

**Por que não basta otimizar o rasterizador software**: só `0x7D` custa
21,8 ms para ~140 mil pixels/frame (~5,2 ciclos/px no caminho ARM já
especializado). Mesmo um ganho de 2× deixaria ~11 ms só de sprites, mais
6,8 ms de polígonos, estourando o orçamento junto com present+clear. O
caminho CPU pode melhorar (ver B/C abaixo), mas **não fecha 60 fps no
estágio 1 sem descarregar o raster no hardware**.

### B. Present: reduzir os 10,07 ms fixos para ≤4–5 ms

1. **Conversão (6,87 ms → ~1,5–2,5 ms)**:
   - Especializar o caso 320×240 → 256×192 (escala exata 5:4 nos dois eixos)
     sem `x5_xmap`/`x5_ymap`, sem branch `sx>=0` por pixel e com ponteiro de
     linha pré-calculado por linha (256 saídas para 320 entradas, 192 linhas
     para 240). Processar 4 pixels de saída por vez (5 words de origem)
     usando leituras de 32 bits e máscara `0x7FFF`; eliminar o teste de
     limites no caminho comum (a área de display é sempre 0,0,320,240 ou
     0,240,320,240).
   - Se possível, usar o motor 2D (BG bitmap com escala/rotação ou DMA por
     linha) para uma cópia escalada por hardware; mesmo sem isso, o loop
     especializado deve cortar 2–3×.
2. **DMA (3,04 ms → ≤1,5 ms ou sobrepor)**:
   - O `dmaCopy` de 96 KB está rodando síncrono (espera conclusão) a
     ~32 MB/s. Usar buffer de present duplo (dois `x5_present_buf`) e DMA
     assíncrono no canal 3, esperando o DMA anterior só antes de reutilizar o
     buffer, ou converter direto para a área de VRAM visível. Sobrepor o DMA
     (~3 ms) com a lógica do próximo frame já libera ~3 ms de CPU.
   - `DC_FlushRange` (0,16 ms) não precisa de otimização.
3. **Espera de VBlank**: manter o polling atual; quando o trabalho cair
   abaixo de 16,67 ms ela passa a ser a folga natural do frame (sem custo de
   CPU).

### C. PutDrawEnv / clear (3,46 ms → ~0–0,5 ms)

- O clear 320×240 é feito pixel a pixel em `Draw_ClearImage`. Substituir por
  stores de 32 bits desenrolados (2 pixels por store, 4× unroll) ou DMA fill
  por linha (o destino é a VRAM PS1 em RAM principal, com stride 1024;
  preencher 320 px × 240 linhas com `dmaFillWords` por linha ou um loop
  32-bit já deve cair para ~0,5–1 ms).
- Verificar se o clear é realmente necessário todo frame: o cenário do X5
  redesenha o fundo inteiro; se for possível desligar o `isbg` (ou pular o
  clear quando a cena cobre 320×240), o custo vai a ~0 — mas validar visual
  em telas com áreas transparentes/letterbox.
- O resto do `PutDrawEnv`/`PutDispEnv` custa ~3 µs/frame; não precisa mexer.

### D. Otimizações pontuais no rasterizador software (caso mantenha fallback)

- **`0x62` untextured+semi (31,4 ms cada, pior caso 152 ms)**: criar caminho
  ARM especializado para retângulo sólido semi-transparente com ABR fixo,
  processando 4 pixels por word (32 bits) e blend empacotado sem branches
  por pixel; deve reduzir 5–10× (para ~3–6 ms por fullscreen). Também
  considerar mesclar/fazer fade no present (escalar cor no buffer de saída)
  em vez de desenhar 3–4 overlays fullscreen.
- **`0x2D`/`0x3A` (quads grandes)**: hoje 362 µs/quad e 2,2 ms/quad; se
  permanecerem na CPU, limitar por área/scanline e evitar divisões por
  vértice; mas o ganho real vem do GPU 3D.
- **`0x7D` (spr 16×16)**: o laço já está em ARM e ~5,2 ciclos/px; tentar
  processar 4 pixels/iteração com stores de 32 bits e remover checagem de
  clip por pixel quando `x0,y0` estão dentro da área (a maioria dos sprites
  do HUD/cenário está), mas isso no máximo ~1,5–2×.

### E. Runtime / VSync(1) — correção de semântica (não é gargalo, mas afeta contagem)

- O loop principal do X5 (`referencias/mmx5-decomp/src/main/main.c`) chama
  `VSync(0)` no topo e `VSync(1)` no meio de cada iteração.
- No PSY-Q real (`referencias/mmx4-decomp/tools/psyz/decomp/src/libetc/vsync.c`),
  `VSync(1)` **não espera nem avança frame**: retorna o HCount decorrido
  desde o último VBlank (`mode==1: return elapsed`). `mode>=2` espera
  `mode` frames; `mode<0` retorna contador.
- O runtime atual (`x5_frame.c`) avança `frames = mode` para todo `mode>0`,
  então `VSync(1)` avança `x5_frame` e ainda faz `x5_gpu_present` retornar
  cedo (`mode != 0`), dobrando o contador de frames por iteração (f=2×
  iteração) e zerando o valor de retorno (HCount=0). Recomenda-se:
  - `mode==1`: retornar um HCount sintético (ex.: `REG_VCOUNT`/ciclos desde o
    último VBlank) sem avançar `x5_frame` nem chamar present;
  - manter `mode==0` avançando 1 frame e apresentando; `mode>=2` avançando
    `mode` frames (ou `mode-1` conforme `vsync.c`) e apresentando ao final;
  - ajustar o agendamento do `X5_AUTO_INPUT` se quiser manter paridade exata
    com o harness Unicorn (hoje ele também avança frame em `VSync(1)`).
- Impacto em desempenho: nenhum no custo por iteração (o present já ocorre
  uma vez por iteração em `VSync(0)`), mas evita lógica baseada em
  `x5_frame_count`/retorno de HCount rodar com escala errada.

### F. Boot / carregamento

- Boot do runtime: 786 ms (693 ms lendo `main.bin` + 59 overlays do NitroFS
  no HEAD; a working tree atual já mudou para leitura lazy no primeiro
  preload, o que deve reduzir bastante esse número).
- Leituras de CD até o estágio: 2,413 s / 5456 chamadas (não durante o
  gameplay medido). Se o tempo de carregamento importar, ler setores em
  blocos maiores e/ou pré-carregar só o overlay necessário (já em andamento).
- O tempo de parede até o estágio no melonDS (LimitFPS=false, JIT off) é
  ~15 s; em hardware real com o jogo rodando a 60 fps seriam ~47 s de
  título/cutscene até READY, mais o tempo de carregamento.

---

## 6. Arquivos e scripts

- `native/x5/bench/x5_bench.h`, `x5_bench.c` — timers, contabilidade de
  frames/present/serviços/opcodes e relatório no console (tela inferior).
- `native/x5/bench/patch_sources.py` — patches de instrumentação aplicados
  somente nas cópias em `build/native/x5-bench/src/`:
  `x5_main.c` (timers de boot, CD/preload, auto-input estendido),
  `x5_frame.c` (fronteira de iteração em `VSync(0)`), `x5_gpu.c`
  (DrawOTag por nó/opcode, serviços, skip de boot), `x5_ds_video.c`
  (split conversão/espera/flush/DMA).
- `native/x5/bench/build_bench.py` — snapshot de `git HEAD`, aplicação dos
  patches, compilação devkitARM/calico e empacotamento
  `build/native/x5-bench/out/x5_bench.nds`.
- `native/x5/bench/run_melon_bench.ps1` — lançamento do melonDS + captura de
  janela (`PrintWindow`) em horários programados.
- `native/x5/bench/decode_console.py` — utilitário auxiliar de decodificação
  da fonte 8×8 (experimental; os números finais foram lidos dos screenshots
  ampliados em `build/native/x5-bench/results/`).
- `build/native/x5-bench/results/` — screenshots comprovando boot
  (`ff_004_boot_env.png`), READY/fade (`ff_018_ready_fade.png`), gameplay
  LimitFPS=false (`ff_048_gameplay.png`, `ff_084_gameplay.png`) e
  LimitFPS=true (`lf_032_gameplay.png`, `lf_040_gameplay.png`).
- Build atual: `build/native/x5-bench/out/x5_bench.nds` e `.elf`.
- `melonDS.toml`: backup original restaurado ao final; os `.nds`/`.png` de
  teste criados no Windows foram removidos.

---

## Addendum — pós-otimizações (2026-12-24)

Após as otimizações de renderer/runtime/main (-O3), carregamento lazy e
compilação do renderer em ARM:

- Boot do runtime: **~317 ms** (antes 786 ms; NitroFS lazy + chunk 64 KiB).
- Por iteração (bench instrumentado, LimitFPS=false, cena de estágio):
  - janela de 30 frames: **T ≈ 19,9–21,5 ms**, DrawOTag ≈ 9,7–11,2 ms
    (0x7D ≈ 8,8–9,1 ms, 0x2D ≈ 1,3 ms), clear ≈ 1,19–1,26 ms, conversão
    ≈ 2,0–2,2 ms, DMA 96 KiB ≈ 1,52 ms (DMA 32-bit), REST ≈ 1,75 ms;
  - acumulado desde f>=5551: T ≈ 23,4 ms (~39–43 fps em média).
- Com `LimitFPS=true`: **~39,3 fps** medidos por `v0` em 15 s (era ~19,4 fps
  no baseline); picos de janela chegam a ~47–50 fps.
- Ainda acima do orçamento de 16,67 ms/frame para 60 fps constantes. Gargalo
  dominante: rasterizador software/memória (sprites 0x7D) + conversão de
  apresentação/DMA/clear. Próximo passo recomendado: compositor no GPU 3D do
  DS (padrão do X4) ou framebuffer nativo 256×192 direto na grade 5:4.
