# native/x5/content — ferramentas de conteúdo do X5 standalone

Ferramentas offline e backend de save para completar o pacote do Mega Man X5
no DSi. Nada aqui altera `referencias/`, `private/` nem o runtime; os artefatos
gerados vão para `build/` (ignorado pelo git). Relatório completo:
`docs/X5_CONTENT_AUDIT.md`.

## Arquivos

| arquivo | função |
|---|---|
| `analyze_x5_content.py` | auditoria de disco, NitroFS, overlays, binds, tabelas de fases, XA/VAB/filmes e artefatos; grava `build/native/x5-audio/content_audit.json` |
| `xa_to_pcm_x5.c` | decodificador XA ADPCM do X5 (faixas de `XA/BGM.XA`; modo dump 2352 ou `--extracted` 2336) para PCM16LE mono 18900 Hz |
| `prepare_x5_music.py` | gera as 31 faixas `build/native/x5-audio/music/NN.pcm` + `music_manifest.json` |
| `catalog_x5_sound.py` | cataloga os 130 VABs (85 membros do DAT) e os 2 SEPs (membros 89/91); `--extract DIR` exporta `.hdr`/`.body` |
| `prepare_x5_movies.py` | gera `00.xmv/.pcm` (CAPLOGO) e `01.xmv/.pcm` (X5OP) em `build/native/x5-movies`; requer FFmpeg (ou `--check-only`) |
| `stage_x5_content.py` | monta `build/native/x5-content-stage/` (`x5audio/music/` + `movies/` + `content_manifest.json`) para o empacotador |
| `x5_save.c/.h` | memory card virtual PSY-Q (open/read/write/close/format/firstfile/nextfile, eventos, `_card_*`) com journals FAT e fallback RAM |
| `test_x5_save_host.c` | teste host do save (gcc) — rotação/corrupção de journals, RAM-only, portas 0/1 |
| `test_x5_movie_host.c` | teste host dos filmes gerados usando `native/src/x4_movie.c` (headers, LZ10, alpha, PCM) |
| `README.md` | este arquivo |

## Comandos (WSL, na raiz do repo)

```sh
python3 native/x5/content/analyze_x5_content.py
python3 native/x5/content/catalog_x5_sound.py \
    --extract build/tmp/x5-content/sfx-src
python3 native/x5/content/prepare_x5_music.py --extracted \
    --out build/native/x5-audio/music
# sem FFmpeg no WSL, valide só as origens:
python3 native/x5/content/prepare_x5_movies.py --check-only --from-extracted
# com FFmpeg (X5_FFMPEG=/caminho/ffmpeg.exe ou no PATH):
X5_FFMPEG=/caminho/ffmpeg.exe python3 native/x5/content/prepare_x5_movies.py \
    --from-extracted --out build/native/x5-movies
python3 native/x5/content/stage_x5_content.py
# testes host:
mkdir -p build/tmp/x5-content/test_save_root
gcc -std=gnu11 -O2 -Wall -Wextra -I native/x5/content \
    native/x5/content/x5_save.c native/x5/content/test_x5_save_host.c \
    -o build/tmp/x5-content/test_x5_save && build/tmp/x5-content/test_x5_save
gcc -std=gnu11 -O2 -I native native/x5/content/test_x5_movie_host.c \
    native/src/x4_movie.c -lm -o build/tmp/x5-content/test_x5_movie_host && \
    build/tmp/x5-content/test_x5_movie_host build/native/x5-movies
```

`prepare_x5_music.py` aceita `--disc "/mnt/c/.../Dump/Mega Man X5.bin"`
(padrão) ou `--extracted` (usa `referencias/mmx5-decomp/extracted/us/XA/BGM.XA`).
`prepare_x5_movies.py` idem para os STRs (`--disc` lê o dump bruto;
`--from-extracted` envolve os STRs 2336 B/setor em setores 2352 sintéticos).
No ambiente auditado não havia `ffmpeg` no PATH do WSL; o encode real foi
validado com o FFmpeg 9.1 do cache do scoop (`ffmpeg#9.1#6eb690f.7z`)
extraído apenas para o temp do Windows (`X5_FFMPEG=.../ffmpeg.exe`), sem
copiar dumps para o Windows. O encode com `--disc` e `--from-extracted`
gerou arquivos idênticos para o filme 0.

## Integração resumida

### Save (`x5_save.c`)

1. Em `native/x5/runtime/x5_services.c`, remover os stubs que `x5_save.c`
   substitui (linhas atuais ~139/163 e ~334–348 e ~499–508):
   - `static uint32_t x5_event_next` e sua reinicialização em
     `x5_services_state_init` (só era usado por `OpenEvent`);
   - `x5svc_OpenEvent`, `x5svc_EnableEvent`, `X5_ZERO(TestEvent)`;
   - `X5_ZERO(_card_clear)`, `X5_ZERO(_card_info)`, `X5_ZERO(_card_load)`;
   - `X5_ZERO(format/close/read/write/firstfile/nextfile)` e `x5svc_open`.
   Manter `X5_ZERO(InitCARD/StartCARD/_bu_init/InitMemcards)` e
   `WaitEvent`/`ResetCallback`/`StopCallback`: `InitMemcards` do jogo é
   símbolo interno do módulo main (não está no bind table), e os demais
   continuam no-op.
2. Em `native/x5/build_x5_runtime.py::compile_all`, adicionar
   `sources.append((ROOT / "native/x5/content/x5_save.c", "thumb", "-O2",
   ["-fno-builtin"]))`. O build integrado (`native/build_x4x5.py`) herda o
   objeto via `--integrated-objects`/`x5_objs.json`.
3. Em `native/x5/runtime/x5_main.c`, incluir `"x5_save.h"` e, em
   `x5_runtime_entry` antes de `x5_start_game` (após `x5_services_reset()`):
   `x5_save_reset();` e, quando houver FAT, `x5_save_set_root("sd:/mmx5")`.
   Criar o diretório com `mkdir("sd:/mmx5", 0777)` depois de
   `fatInitDefault()` (em build de hardware; ver abaixo).
   Sem FAT o cartão funciona em RAM (menus/save/load/format OK na sessão;
   não persiste). No melonDS DSi HLE sem imagem SD, **não** chamar
   `fatInitDefault()` (trava; mesmo critério de `native/dsi/n05_flow_main.c`);
   para hardware físico, habilitar por define de build (ex.: `X5_SAVE_FAT`) e
   tentar `sd:/mmx5`/`fat:/mmx5`, chamando `x5_save_set_root(NULL)` se falhar.
4. O arquivo do cartão tem 0x2000 bytes (`BASLUS-01334`); journals em
   `<root>/mmx5_save<port>_a.dat`, `..._b.dat` (portas 0/1), cabeçalho de
   24 bytes + CRC32 do payload e do cabeçalho.

### Áudio

- Música: 31 arquivos `NN.pcm` (00..1e), PCM16LE mono 18900 Hz, em
  `build/native/x5-audio/music`; `flag=0` (faixas 0,1,24,28) é one-shot,
  `flag=1` é loop. O `stage_x5_content.py` coloca em
  `build/native/x5-content-stage/x5audio/music/NN.pcm`, que é um dos
  caminhos previstos em `native/x5/runtime/x5_audio.h` (o outro é
  `x5music/NN.pcm` ou raiz `x5mNN.pcm`, nome do `native/x5/audio/`).
  `native/x5/audio/x5_xa_decode.c` e `xa_to_pcm_x5.c` produziram PCM
  bit-idêntico nas faixas testadas (0 e 2) e a regeração completa das 31
  faixas confere com o `music_manifest.json`.
- Runtime de áudio: `x5_audio.c` ainda não existia no momento da auditoria;
  `x5_audio.h` declara `x5_audio_cd_*`, `x5_audio_frame_tick` etc., mas
  `x5_cd.c`/`x5_frame.c`/`build_x5_runtime.py` ainda não os chamam/compilam.
  Também falta um leitor NitroFS genérico para `x5audio/music/*.pcm` (o
  `x5_resolve_file` de `x5_main.c` só cobre os 62 arquivos core).
- SFX/SPU: 130 VABs (v7) nos membros 85 do DAT; catálogo em
  `build/native/x5-audio/sound_catalog.json`; headers/bodies exportáveis com
  `catalog_x5_sound.py --extract`. O pareamento header↔body é por tamanho
  (`u32(header,4)==len(body)`); `u32(header,0)` é o offset do `pBAV`; tabela de
  comandos em `header+8..pBAV`. SEPs raw: membros 89 e 91 (`pQES` em +8 e
  +0x474). O jogo carrega VABs/SEP para RAM do X5 antes de chamar
  `SsVabOpenHeadSticky`/`SsVabTransBodyPartly`/`SsSepOpenJ`; o motor de áudio
  pode consumir esses ponteiros direto (não é obrigatório empacotar SFX no
  NitroFS; `stage_x5_content.py --sfx DIR` só copia um diretório opcional).
- Filmes: `00.xmv/00.pcm` (CAPLOGO, 90 quadros) e `01.xmv/01.pcm` (X5OP,
  989 quadros), formato X4MV0001 256x192 15 fps + PCM16LE mono 18900 Hz (1260
  amostras/quadro), compatível com `native/src/x4_movie.c`; requerem FFmpeg no
  build e um leitor NitroFS para `movies/` (o runtime standalone atual não
  monta devoptab `nitro:/`; o build integrado X4 chama `nitroFSMount`).
  O HLE atual (`StGetNext` fake) pula os filmes em 90/989 VSyncs
  (~1,5 s e ~16,5 s) sem imagem/áudio. Detalhes de integração (id 0 =
  `func_8001A30C`/`D_80070C34[0]`; id 1 = `func_8001A028(1)` via
  `func_8001E810`) no relatório.

## Estado dos testes (2026-12-24)

- `analyze_x5_content.py`: executado; DAT/BIN/STR/XA do dump e do
  `referencias/mmx5-decomp/extracted/us` conferem; 62 arquivos core no
  NitroFS, 59 overlays sem issues, binds 217 (53 b_dispatch + 164 PSY-Q,
  104 stubs zero/-1, 60 reais).
- `prepare_x5_music.py --extracted`: 31 faixas, 334.125.792 bytes; regeração
  completa em `build/tmp` idêntica ao manifesto; `--disc` conferido na faixa 0.
- `catalog_x5_sound.py --extract`: 130 VABs, 0 headers/bodies sem par; 260
  arquivos `.hdr/.body` conferem com extração anterior.
- `prepare_x5_movies.py`: `--check-only` valida 2 STRs; encode real com
  FFmpeg 9.1 validado (`--from-extracted` e `--disc` idênticos no filme 0):
  `00.xmv` 2.168.085 B + `00.pcm` 226.800 B; `01.xmv` 40.625.344 B +
  `01.pcm` 2.492.280 B; total 45.512.509 B. `test_x5_movie_host.c` decodifica
  os 2 filmes completos (alpha bit 15 OK, PCM não silencioso).
- `stage_x5_content.py`: 37 arquivos listados, 379.654.609 bytes (379,7 MB)
  em `build/native/x5-content-stage/` (`x5audio/music`, `movies`).
- `x5_save.c`: teste host passa sem warnings (`-Wall -Wextra -Wpedantic
  -Wshadow -Wconversion`), inclusive duas execuções seguidas; compila com
  `arm-none-eabi-gcc` Thumb/ARMv5TE; cobre rotação de journals, corrupção do
  banco mais novo, fallback RAM-only, portas 0/1, format/clear e caminhos
  inválidos.
- `test_cd_host.c` (runtime, apenas leitura): `test_cd_host: OK`.

## Avisos de empacotamento

- Standalone: core 52.484.484 B + stage 379.654.609 B ≈ 432,1 MB de
  arquivos (antes do overhead do ndstool; perto do limite prático de 512 MB).
- Integrado X4+X5: o ROM atual X4+X5 já tem 327.924.736 B; somar o stage X5
  daria ~708 MB, provavelmente acima do suportado pelo menu/instalador DSi.
  Decidir entre ROM standalone completo, compressão/redução do áudio (ex.:
  ADPCM) ou conjunto reduzido no integrado. Ver `docs/X5_CONTENT_AUDIT.md`.
