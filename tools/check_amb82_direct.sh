#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p .pio/amb82-host
g++ -std=c++11 -Wall -Wextra -Werror -fsanitize=undefined,address \
  -Isrc -Iinclude tests/amb82_direct.cpp -o .pio/amb82-host/amb82_direct
.pio/amb82-host/amb82_direct
python3 tests/check_amb82_routes.py
