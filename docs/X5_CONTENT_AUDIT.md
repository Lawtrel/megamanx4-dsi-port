# Auditoria de conteúdo — Mega Man X5 DSi (standalone)

Data: 2026-12-24. Fonte dos dados: `build/native/x5-audio/content_audit.json`
(gerado por `native/x5/content/analyze_x5_content.py`),
`build/native/x5-audio/sound_catalog.json`, `music_manifest.json` e os testes
listados no fim. Nenhum dado de jogo foi copiado para fora de `build/`; os
dumps originais permanecem apenas no WSL.

## 1. Integridade dos dumps e arquivos core

- `SLUS_013.34` (SHA-1 `476e55ff4ac698a1ee0654c0f08804a5837bd2f3`), `ROCK_X5.DAT`
  (47.935.488 B) e `ROCK_X5.BIN` (1.384.448 B) conferem com os hashes do dump
  original e com a cópia extraída de `referencias/mmx5-decomp/extracted/us`.
- `ROCK_X5.BIN`: 59 membros de overlay, todos com par imagem/código carregado
  pelo linker nativo; `layout_ok=True`, `verify_ok=True`, sem issues de layout.
- `ROCK_X5.DAT`: 172 membros (165 packs + 7 raws), 85 membros contêm headers
  VAB (`pBAV`) e 2 membros contêm `pQES` (SEPs 89 e 91).
- NitroFS do build standalone: 62 arquivos core (`main.bin`, 59 `ovlNN.bin`,
  `ROCK_X5.DAT`, `ROCK_X5.BIN`), 52.484.484 B de payload, todos presentes.

## 2. Tabelas de fases e binds

- Todas as tabelas de fase (`D_8006FC54`, `g_ovl_idx_stage_b`,
  `D_8006FC64`, `D_8006FC94`, `D_8006FC98`, `D_8006FC9C`, `D_8006FCA0`,
  `D_8006FCA4`, `D_8006FCA8`, `D_8006FCAC`, `D_8006FCB0`, `D_8006FCBC`,
  `D_8006FCD0`, `D_8006FD00`, `D_8006FD30`, `D_8006FD3C`, `g_ovl_idx_stage_sub`,
  `g_ovl_idx_stage_c`, `D_800703C8`, `D_80070ED0`, `D_8007D758`) foram
  validadas sem entradas inválidas nos índices usados pelo jogo.
- 217 binds: 53 `b_dispatch`, 164 serviços PSY-Q (104 stubs zero/-1 e 60 reais
  no levantamento inicial). Após a integração de áudio e save, deixaram de ser
  stubs: `SsInit/SsStart/SsEnd/SsQuit`, `SsVab*`, `SsUt*`, `Spu*`, `SsSep*`,
  `SsSeq*`, `SsSet*`, `OpenEvent/EnableEvent/TestEvent`, `_card_*`,
  `open/close/read/write/format/firstfile/nextfile`. Permanecem stubs de
  stream/MDEC (`StGetNext`, `StSetStream`, `DecDCT*`, `StSetRing`, ...) e
  utilidades sem efeito no port.
- Categorias de não resolvidos no link: 23 dados mortos/ausentes
  (`INTR_OBJ_*`, `PDRESRES_OBJ_*`, `SYS_OBJ_*`), 7 helpers libgcc e 2 símbolos
  absolutos de VRAM (`g_ovl_a_vram`, `g_ovl_b_vram`), todos resolvidos pelo
  runtime/compilador.

## 3. Música (XA → PCM)

- 31 faixas da tabela `D_800705DC` (`XA/BGM.XA`, LBA 35289): todas com
  `start/end/channel/loop` válidos; 4 one-shot (`0,1,24,28`), 27 em loop;
  total de 165.737 setores e ~8839 s.
- `native/x5/content/prepare_x5_music.py` decodifica para PCM16LE mono
  18.900 Hz: **31 arquivos, 334.125.792 B**, em
  `build/native/x5-audio/music/NN.pcm` + `music_manifest.json`; regeração
  completa confere com o manifesto.
- Runtime (`native/x5/runtime/x5_audio.c`): procura `x5music/NN.pcm`,
  `x5audio/music/NN.pcm` e `x5mNN.pcm` (raiz). O empacotador standalone grava
  as 31 faixas como `x5mNN.pcm` na raiz do NitroFS para não depender de
  resolução de subdiretório.
- Saída via Maxmod (`MM_STREAM_16BIT_STEREO`, 18.900 Hz, stream manual chamado
  em `x5_frame.c` a cada VSync). O estado de áudio no melonDS DSi HLE mostrou
  `mst=3 tr=2 act=1`, `vab=64`, `on=219`, `out=3.186.424` amostras após 105 s
  de execução, confirmando inicialização do Maxmod, abertura de VABs, key-ons
  e callback de stream ativo.

## 4. SFX / SPU / SEP

- Catálogo: 130 VABs em 85 membros do DAT (versão 7, 12.274.208 B de corpos),
  0 headers sem par e 0 corpos sem header; 2 SEPs crus (membros 89 e 91,
  1.256 B cada, `pQES` em +8 e +0x474).
- `native/x5/runtime/x5_spu.c` implementa SPU/VAB/ADPCM/ADSR/SEP nativos
  (24 vozes, RAM SPU de 512 KiB em `0x02E10000`, 16 slots de VAB, 16 acessos
  SEP, fila de 200 eventos por sequência). Sons do jogo carregam VABs/SEPs
  diretamente dos buffers utilizados pelo próprio código do X5 (não é
  necessário empacotar SFX no NitroFS).
- O teste host `test_audio_host` valida VAB, transferência parcial, atributos,
  key-on/off, ADSR/ADPCM, volume/pan, SEP (play/stop/EOF/loop) e música com
  dados reais.

## 5. Filmes (STR → XMV + PCM)

- 2 STRs: `CAPLOGO.STR` (90 quadros) e `X5OP.STR` (989 quadros), codificados
  por `prepare_x5_movies.py` em formato `X4MV0001` (256×192, 15 fps) + PCM16LE
  mono 18.900 Hz (1.260 amostras/quadro): **45.512.509 B** no total
  (`00.xmv`, `00.pcm`, `01.xmv`, `01.pcm`, mais `manifest.json`).
- `test_x5_movie_host.c` decodifica os dois filmes completos (alpha bit 15 ok,
  PCM não silencioso).
- O runtime ainda usa o HLE de `StGetNext`/`DecDCT*` que **pula** os filmes
  (90/989 VSyncs) em vez de exibi-los. Os arquivos são incluídos em
  `movies/` no NitroFS standalone para permitir a integração futura sem
  regravar a ROM; a reprodução nativa na tela é uma pendência (mesmo critério
  de cutscenes desativadas do X4 standalone).

## 6. Save / memory card

- `native/x5/content/x5_save.c` implementa o cartão virtual PSY-Q
  (`BASLUS-01334`, 0x2000 B) com journals duplos A/B, CRC32 de payload e
  cabeçalho, eventos (`OpenEvent/EnableEvent/TestEvent`), `_card_info/load/clear`,
  `open/close/read/write/format/firstfile/nextfile` e fallback RAM-only.
- Integrado ao runtime: `x5_save.c` é compilado no standalone e no integrado;
  `x5_services.c` não define mais os stubs de cartão/eventos/stdio; o
  `x5_main.c` chama `x5_save_reset()`. Com `--save-fat`, `x5_runtime_entry`
  chama `fatInitDefault()` e monta `sd:/mmx5` (ou `fat:/mmx5`); sem a flag o
  cartão funciona na sessão em RAM.
- O `.nds` final standalone foi empacotado **sem `--save-fat`**: no melonDS
  DSi HLE sem imagem SD o `fatInitDefault()` fica preso no boot
  (`REG_SCFG_MC=0x0010`). Para persistência no cartão SD físico, recompilar
  com `python3 native/x5/build_x5_runtime.py --with-content --save-fat ...`
  (o código FAT está pronto e só é ativado por essa flag).
- `test_x5_save_host.c` passa (rotação de journals, corrupção do banco mais
  novo, RAM-only, portas 0/1, formato/clear, caminhos inválidos).

## 7. Fases e correções de runtime relevantes

- Correções aplicadas no gamecore (via `native/build_x5_gamecore.py`):
  `TAIL_WORDS=204` em `func_800203F0.c` (fim do overflow de BSS que corrompia
  `g_tilemap_layer_stride`/`D_8009E794`), `func_8005388C` chamando
  `apply_object_motion(obj)`, overlays em layout separado imagem/código, e
  guarda de ponteiro nulo em `get_tile_attr_bottom/top/below` (o PS1 lê o
  endereço físico 0; o ARM9 falhava no primeiro frame da fase 7 durante o
  READY, antes de `func_8003CD08` inicializar a hitbox do jogador).
- Varredura no Unicorn (emulador nativo, 3600 frames por combinação, cheat de
  entrada pelo estado 7): **20 combinações válidas** rodaram até o limite sem
  crash — `(0,0),(1,0),(2,0),(2,1),(3,0),(4,0),(4,1),(5,0),(6,0),(6,1),
  (7,0),(8,0),(9,0),(10,0),(12,0),(16,0),(17,0),(18,0)`; `(11,0)`/`(11,1)`
  falharam apenas no salto direto por `D_1F800030` ainda não inicializado
  (ponteiro de animação preenchido por cargas anteriores de fases) e por
  `D_80072D10[11][1]` nulo (combinação inválida). `(13,0)..(15,1)` têm
  `D_80072EAC` nulo e não são entradas diretas válidas da tabela.
- Correção no `x5_cd.c`: `CdControlB` deve copiar somente 1 byte de resultado
  para chamadores como `get_cd_status` (buffer `u8 sp10`); `CdSync` mantém os
  8 bytes exigidos pelo laço XA. A versão anterior corrompia a pilha do jogo
  na transição título→atração (crash em ~frame 1172 com PC inválido).
- Conversão de dados (`native/convert_x5_data.py`): palavras `0x80030200`
  (tabelas de bytes `D_800FAC90_ovl00`/`D_800FCC1C_ovl01`) e `0x80041514`
  (`ovl07` em `800FFD7C`) tinham sido trocadas por expressões de ponteiro
  (`func_800300F0+0x110`, `try_start_f_splasher+0x24`), corrompendo a tabela
  de IA do objeto da fase 0 e causando crash no demo de atração em ~frame
  7219. Foram preservadas como bytes crus, conforme
  `config/us/shift/not_pointers.txt`; os blobs de `ovl00`/`ovl01`/`ovl07`
  voltaram a bater com o `ROCK_X5.BIN` original nessas regiões.
- `stop_sound` (`main/sound/stop_sound.c`): no demo de atração, um efeito
  chama `stop_sound(2, 0xF)` com o grupo de som 2 não carregado; no PS1 a
  leitura do ponteiro nulo em `0x3F` era RAM baixa válida, no ARM9 causava
  data abort (~frame 7751). Agora grupo ausente/índice >= 8 é no-op.
- Validação no melonDS DSi HLE do build standalone final com conteúdo
  (432.551.936 B, SHA-256
  `4a69ce7aa9e3a53e0f9f74ed56359a9053557545590674a80eed05d884b94dbf`):
  boot, título, atração, novo jogo, estágio inicial e diálogo renderizam;
  sem crash em 160 s de título/atração ocioso e no build de debug com
  auto-input (105 s) com áudio ativo (estatísticas acima). O auto-input para
  em diálogos sem CROSS (comportamento esperado do schedule de teste).
- Desempenho observado no melonDS DSi HLE (JIT desligado, renderer 3D
  software do emulador): o compositor DS 3D foi usado em praticamente todos
  os frames de gameplay (`fb=29/2511` frames em fallback, ~295 quads/frame,
  ~0,84 uploads/frame), mas a taxa de frames apresentados no emulador caiu
  para ~20–28 fps na fase 0 (contra ~42 fps do renderer software antigo no
  mesmo emulador). O gargalo aparente é a rasterização 3D por software do
  melonDS; o custo ARM9 puro (com `--stub-gpu`) foi ~3 ms/iteração. A taxa
  em hardware DSi real (GPU 3D dedicada) ainda precisa ser medida.

## 8. Tamanho e empacotamento

- Standalone com conteúdo: core ~52,5 MB + 31 PCMs 334,1 MB + filmes 45,5 MB
  → **432.551.936 B** de `.nds` (inclui overhead pequeno do ndstool), abaixo
  do limite prático de 512 MB. Arquivos de música ficam na raiz como
  `x5mNN.pcm`; filmes em `movies/`. SHA-256 do `.nds` final:
  `4a69ce7aa9e3a53e0f9f74ed56359a9053557545590674a80eed05d884b94dbf`.
- Integrado X4+X5: o ROM X4+X5 atual tem ~327,9 MB; somar os 379,7 MB do stage
  X5 ultrapassaria 700 MB. Para o integrado será necessário compactar/reduzir
  música (ex.: ADPCM/IMA) ou empacotar um subconjunto; o standalone completo
  é a prioridade desta fase.

## 9. Testes executados e pendências

- Host (WSL): `run_tests.sh` — `test_tasks_host`, `test_services_host`,
  `test_cd_host`, `test_audio_host`, `test_vsync_unicorn` OK;
  `run_host_tests.sh` e `run_3d_tests.sh` (renderer 3D) OK; `test_x5_save_host`
  OK; `test_x5_movie_host` OK.
- Unicorn: varredura de fases acima; `emu_c7_fixed` sem crash até 4400 frames;
  demo de atração sem input até 9500 frames sem crash após as correções de
  `convert_x5_data.py` e `stop_sound`.
- melonDS DSi HLE: build standalone final com conteúdo/áudio rodou 160 s
  ocioso (título/atração, alternando cenas e READY) sem crash; build de debug
  com auto-input rodou 105 s com estágio inicial renderizado e áudio ativo
  (`M tr=2 id=64 sz=12993120`, `mst=3 tr=2 act=1`, `vab=54`, `on=430`,
  `out` em tempo real). Falta medir fps em hardware DSi real no renderer 3D +
  áudio e validar save FAT com cartão SD.
- Pendências para o DSi físico: teste de todas as fases/chefes/finais no
  hardware, audição do PCM (música + SFX), reprodução dos filmes (opcional
  nesta fase), persistência FAT no cartão SD (recompilar com `--save-fat`) e
  qualificação de desempenho (meta de 60 fps).
