#!/usr/bin/env bash
# Run the X5 runtime host tests and the ARM/Unicorn integration test.
set -euo pipefail
cd "$(dirname "$0")"
TMP="${TMPDIR:-/tmp}/x5-runtime-tests"
mkdir -p "$TMP"

gcc -no-pie -O0 -Wall -Wextra -I.. test_tasks_host.c ../x5_tasks.c -o "$TMP/test_tasks_host"
"$TMP/test_tasks_host"

gcc -O0 -Wall -Wextra -fno-builtin -I.. test_services_host.c ../x5_services.c ../x5_frame.c -lm -o "$TMP/test_services_host"
"$TMP/test_services_host"

if [ -x /home/law/.local/x5env/bin/python ]; then
  /home/law/.local/x5env/bin/python test_vsync_unicorn.py
else
  echo "SKIP test_vsync_unicorn.py: /home/law/.local/x5env/bin/python (unicorn) not found"
fi
