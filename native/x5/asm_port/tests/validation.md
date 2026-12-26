# ASM port validation notes

Validation uses the Unicorn harness (native/x5/emulator.py) which boots the
linked ARM9 X5 modules with Python PSY-Q HLE.

- `func_800FA39C_ovl40` (ports/ovl40/ovl40_800FA39C.c):
  before port the intro-stage handler stayed at gps=20,7 forever (autostub).
  After port `gps` advances 20,7 -> 20,8 at f4270 and 20,9 at f4270/4390 in
  build/emu-logs/emu8.log, then 20,11 and state 7.
- `func_80026570` / `func_8002FCC8` (ports/main/):
  before port `unimplemented stubs` listed both; after port the list is empty
  for these and the opening stage runs `run_stage_frame`/`check_menu_open`.
- Opening stage smoke run (build/emu-logs/emu18.log and emu19.log):
  boot -> CAPLOGO -> second FMV -> title/new game -> char select -> ovl40/ovl16
  cutscene -> select_file_load (0x5C 925696-byte DAT bundle) -> ovl00 stage.
  Holding RIGHT moves px (0x900000 -> ...); CROSS jumps (actions 6/7, py changes
  at f6210-6230); release settles to idle.  This validates input, animation,
  collision and player state machine logic.
- Data fix validated: animation word 0x80010004 (raw data, not a pointer) was
  mis-relocated to 0x02400004 by convert_x5_data.py; after keeping raw
  0x80010004 numeric the X idle animation advances through all frames and exits
  the beam-in stage-entry state at f~6110 (action 20 -> 3 -> 4 walk).
