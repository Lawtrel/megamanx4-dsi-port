# Lote de portes das 60 funções asm_only restantes (X5 -> ARM9 nativo)

Escopo: as 60 funções listadas em `build/native/x5-link-dsi/unresolved.txt` (`[asm_only_func]`).
Portas derivadas de `referencias/mmx5-decomp/asm/us` (US), sem endereços PS1 crus no C.

## Resultado

- 60/60 funções portadas em `native/x5/asm_port/ports/`.
- 66/66 portas do diretório (incluindo as 6 já existentes) compilam individualmente com devkitARM (`arm-none-eabi-gcc`, flags de `native/build_x5_gamecore.py`, includes de `build/native/x5-gamecore/include`, `referencias/mmx5-decomp/include` e `build/native/x5-gamecore/src`).
- Cada objeto define exatamente o símbolo `func_*` esperado (verificado com `nm --defined-only`), sem endereços PS1 absolutos (`audit_ports.py`).
- Por instrução, **não foi executado** rebuild completo de `build/native/x5-gamecore` nem relink de `build/native/x5-link-dsi`; isso fica para o agente principal.
- `func_800F2560_ovl20` foi salvo em `ports/ovl20/func_800F2560_ovl20.c` para sobrescrever no build o arquivo de referência que só tem `INCLUDE_ASM` no ramo US.
- Serviços externos usados por `func_80016850`: `SsIsEos`, `SsSeqStop`, `SsSepStop`, `SsSepPlay`, `SsSeqPlay` (biblioteca PSY-Q/HLE, como as demais chamadas de som do projeto).
- Ajustes de revisão: `func_800FD530_ovl07` e `func_800FD8F8_ovl34` (resultado `res==1` não altera `+0x8C`; `res==0` limpa; `res==2/3` marca); `func_800F1EA4_ovl11` usa shift aritmético `>>1` como o `sra`; `func_80054610` mantém as quatro chamadas a `func_8002B5B4(0x86)`; referências a `D_8009A0B4`/`D_8009A0AA` viraram offsets de `g_Player`.

## Lista das 60 funções portadas (compilação individual OK)

| Função | Arquivo | Compilação |
|---|---|---|
| `func_80016850` | `ports/main/func_80016850.c` | OK |
| `func_80016E78` | `ports/main/func_80016E78.c` | OK |
| `func_80018AEC` | `ports/main/func_80018AEC.c` | OK |
| `func_80019130` | `ports/main/func_80019130.c` | OK |
| `func_80020BF4` | `ports/main/func_80020BF4.c` | OK |
| `func_8002CA10` | `ports/main/func_8002CA10.c` | OK |
| `func_8002F460` | `ports/main/func_8002F460.c` | OK |
| `func_80032844` | `ports/main/func_80032844.c` | OK |
| `func_800336D4` | `ports/main/func_800336D4.c` | OK |
| `func_80033AA4` | `ports/main/func_80033AA4.c` | OK |
| `func_80033E14` | `ports/main/func_80033E14.c` | OK |
| `func_80037E14` | `ports/main/func_80037E14.c` | OK |
| `func_80038008` | `ports/main/func_80038008.c` | OK |
| `func_80042494` | `ports/main/func_80042494.c` | OK |
| `func_80046608` | `ports/main/func_80046608.c` | OK |
| `func_800535C8` | `ports/main/func_800535C8.c` | OK |
| `func_80054610` | `ports/main/func_80054610.c` | OK |
| `func_800549E8` | `ports/main/func_800549E8.c` | OK |
| `func_800F56D8_ovl00` | `ports/ovl00/func_800F56D8_ovl00.c` | OK |
| `func_800F7C7C_ovl00` | `ports/ovl00/func_800F7C7C_ovl00.c` | OK |
| `func_800F15AC_ovl00` | `ports/ovl00/ovl00_800F15AC.c` | OK |
| `func_800EF424_ovl01` | `ports/ovl01/func_800EF424_ovl01.c` | OK |
| `func_800F71E8_ovl01` | `ports/ovl01/ovl01_800F71E8.c` | OK |
| `func_800F26AC_ovl03` | `ports/ovl03/func_800F26AC_ovl03.c` | OK |
| `func_800F31A0_ovl03` | `ports/ovl03/func_800F31A0_ovl03.c` | OK |
| `func_800F5E58_ovl03` | `ports/ovl03/func_800F5E58_ovl03.c` | OK |
| `func_800EEA20_ovl06` | `ports/ovl06/func_800EEA20_ovl06.c` | OK |
| `func_800EEC50_ovl07` | `ports/ovl07/func_800EEC50_ovl07.c` | OK |
| `func_800EEF88_ovl07` | `ports/ovl07/func_800EEF88_ovl07.c` | OK |
| `func_800FD530_ovl07` | `ports/ovl07/func_800FD530_ovl07.c` | OK |
| `func_800F1934_ovl08` | `ports/ovl08/func_800F1934_ovl08.c` | OK |
| `func_800EF44C_ovl09` | `ports/ovl09/func_800EF44C_ovl09.c` | OK |
| `func_800F08E0_ovl09` | `ports/ovl09/func_800F08E0_ovl09.c` | OK |
| `func_800F2234_ovl09` | `ports/ovl09/func_800F2234_ovl09.c` | OK |
| `func_800F6FE0_ovl09` | `ports/ovl09/func_800F6FE0_ovl09.c` | OK |
| `func_800F7D28_ovl09` | `ports/ovl09/func_800F7D28_ovl09.c` | OK |
| `func_800F7FC4_ovl09` | `ports/ovl09/func_800F7FC4_ovl09.c` | OK |
| `func_800EFB68_ovl10` | `ports/ovl10/func_800EFB68_ovl10.c` | OK |
| `func_800F02F0_ovl10` | `ports/ovl10/func_800F02F0_ovl10.c` | OK |
| `func_800F2EF0_ovl10` | `ports/ovl10/func_800F2EF0_ovl10.c` | OK |
| `func_800F1EA4_ovl11` | `ports/ovl11/func_800F1EA4_ovl11.c` | OK |
| `func_800EF988_ovl12` | `ports/ovl12/func_800EF988_ovl12.c` | OK |
| `func_800EF988_ovl14` | `ports/ovl14/func_800EF988_ovl14.c` | OK |
| `func_800EEC00_ovl18` | `ports/ovl18/func_800EEC00_ovl18.c` | OK |
| `func_800F4A08_ovl18` | `ports/ovl18/func_800F4A08_ovl18.c` | OK |
| `func_800EF858_ovl20` | `ports/ovl20/func_800EF858_ovl20.c` | OK |
| `func_800F2560_ovl20` | `ports/ovl20/func_800F2560_ovl20.c` | OK |
| `func_800F01CC_ovl25` | `ports/ovl25/func_800F01CC_ovl25.c` | OK |
| `func_800F7D68_ovl27` | `ports/ovl27/func_800F7D68_ovl27.c` | OK |
| `func_800F25DC_ovl28` | `ports/ovl28/func_800F25DC_ovl28.c` | OK |
| `func_800F7578_ovl28` | `ports/ovl28/func_800F7578_ovl28.c` | OK |
| `func_800F8A20_ovl28` | `ports/ovl28/func_800F8A20_ovl28.c` | OK |
| `func_800F6BE0_ovl29` | `ports/ovl29/func_800F6BE0_ovl29.c` | OK |
| `func_800FA18C_ovl31` | `ports/ovl31/func_800FA18C_ovl31.c` | OK |
| `func_800FCE44_ovl31` | `ports/ovl31/func_800FCE44_ovl31.c` | OK |
| `func_800FD8F8_ovl34` | `ports/ovl34/func_800FD8F8_ovl34.c` | OK |
| `func_800FA740_ovl35` | `ports/ovl35/func_800FA740_ovl35.c` | OK |
| `func_800FF4EC_ovl35` | `ports/ovl35/func_800FF4EC_ovl35.c` | OK |
| `func_800FA0BC_ovl36` | `ports/ovl36/func_800FA0BC_ovl36.c` | OK |
| `func_800FA058_ovl39` | `ports/ovl39/func_800FA058_ovl39.c` | OK |

## Portas já existentes (também OK na checagem individual)

- `func_80026570` -> `ports/main/func_80026570.c`
- `func_80026CAC` -> `ports/main/func_80026CAC.c`
- `func_8002C938` -> `ports/main/func_8002C938.c`
- `func_8002FCC8` -> `ports/main/func_8002FCC8.c`
- `func_8003EA98` -> `ports/main/func_8003EA98.c`
- `func_800FA39C_ovl40` -> `ports/ovl40/ovl40_800FA39C.c`

