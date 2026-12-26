#!/usr/bin/env bash
# Run the X5 runtime host tests and the ARM/Unicorn integration test.
set -euo pipefail
cd "$(dirname "$0")"
TMP="${TMPDIR:-/tmp}/x5-runtime-tests"
mkdir -p "$TMP"

gcc -no-pie -O0 -Wall -Wextra -I.. test_tasks_host.c ../x5_tasks.c -o "$TMP/test_tasks_host"
"$TMP/test_tasks_host"

gcc -O0 -Wall -Wextra -fno-builtin -I.. -DX5_AUDIO_HOST_TEST test_services_host.c ../x5_services.c ../x5_frame.c ../x5_audio.c ../x5_spu.c ../x5_sfx.c -lm -o "$TMP/test_services_host"
"$TMP/test_services_host"

gcc -O0 -Wall -Wextra -fno-builtin -I.. -DX5_AUDIO_HOST_TEST test_cd_host.c ../x5_cd.c ../x5_services.c ../x5_frame.c ../x5_audio.c ../x5_spu.c ../x5_sfx.c -lm -o "$TMP/test_cd_host"
"$TMP/test_cd_host"

gcc -no-pie -O0 -Wall -Wextra -fno-builtin -I.. -DX5_AUDIO_HOST_TEST test_audio_host.c ../x5_audio.c ../x5_spu.c ../x5_sfx.c -lm -o "$TMP/test_audio_host"
"$TMP/test_audio_host"

gcc -no-pie -O0 -Wall -Wextra -fno-builtin -I.. -DX5_AUDIO_HOST_TEST test_sfx_host.c ../x5_sfx.c -lm -o "$TMP/test_sfx_host"
"$TMP/test_sfx_host"

gcc -no-pie -O0 -Wall -Wextra -fno-builtin -I.. -I../../render test_x5_diag_host.c ../x5_diag.c -o "$TMP/test_x5_diag_host"
"$TMP/test_x5_diag_host"

if [ -x /home/law/.local/x5env/bin/python ]; then
  /home/law/.local/x5env/bin/python test_vsync_unicorn.py
else
  echo "SKIP test_vsync_unicorn.py: /home/law/.local/x5env/bin/python (unicorn) not found"
fi
