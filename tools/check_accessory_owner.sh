#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p .pio/accessory-host
g++ -std=c++11 -Wall -Wextra -Werror -fsanitize=undefined -Isrc tests/accessory_owner.cpp -o .pio/accessory-host/owner
.pio/accessory-host/owner
