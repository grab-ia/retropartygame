#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT_DIR"

COMMON_SRCS=(src/core/*.c src/minigames/*.c)

echo "=== [check-consoles] Checking Dreamcast (KallistiOS mock) ==="
for src in "${COMMON_SRCS[@]}" src/platform/dreamcast/*.c; do
    gcc -std=c99 -Wall -Wextra -Werror -fsyntax-only \
        -Isrc -Itests/mock_sdk/dc -DDCG_PLATFORM_DC "$src"
done
echo "=== [check-consoles] Dreamcast OK ==="

echo "=== [check-consoles] Checking PlayStation 2 (ps2sdk mock) ==="
for src in "${COMMON_SRCS[@]}" src/platform/ps2/*.c; do
    gcc -std=c99 -Wall -Wextra -Werror -fsyntax-only \
        -Isrc -Itests/mock_sdk/ps2 -DDCG_PLATFORM_PS2 "$src"
done
echo "=== [check-consoles] PlayStation 2 OK ==="
