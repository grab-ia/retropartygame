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

# Garde-fou pile (#43) : le thread principal KallistiOS n'a que 64 Ko de pile
# (THD_KERNEL_STACK_SIZE, kernel/arch/dreamcast/include/arch/stack.h) et un débordement
# fait planter la Dreamcast au boot (« SH4 exception when blocked » sous Flycast).
# Toute frame > 16 Ko doit passer en static. Mesure x86 : ordre de grandeur, pas valeur SH-4 exacte.
echo "=== [check-consoles] Checking stack frames (<= 16 KiB) ==="
for src in "${COMMON_SRCS[@]}" src/platform/dreamcast/*.c; do
    gcc -std=c99 -O2 -c -Wstack-usage=16384 -Werror -o /dev/null \
        -Isrc -Itests/mock_sdk/dc -DDCG_PLATFORM_DC "$src"
done
for src in src/platform/ps2/*.c; do
    gcc -std=c99 -O2 -c -Wstack-usage=16384 -Werror -o /dev/null \
        -Isrc -Itests/mock_sdk/ps2 -DDCG_PLATFORM_PS2 "$src"
done
echo "=== [check-consoles] Stack frames OK ==="

echo "=== [check-consoles] Checking C99 vs DCG_PLATFORM_DC equivalence ==="
TMP_DC_EQUIV="$(mktemp -d)"
trap 'rm -rf "$TMP_DC_EQUIV"' EXIT
gcc -std=c99 -Wall -Wextra -Werror -O2 -Isrc \
    src/core/math3d.c src/core/mesh.c src/core/sw_pipeline.c tests/test_dc_equiv.c \
    -o "$TMP_DC_EQUIV/dc_equiv_c99" -lm
gcc -std=c99 -Wall -Wextra -Werror -O2 -Isrc -Itests/mock_sdk/dc -DDCG_PLATFORM_DC \
    src/core/math3d.c src/core/mesh.c src/core/sw_pipeline.c tests/test_dc_equiv.c \
    -o "$TMP_DC_EQUIV/dc_equiv_dc" -lm
"$TMP_DC_EQUIV/dc_equiv_c99" --dump "$TMP_DC_EQUIV/ref.bin"
"$TMP_DC_EQUIV/dc_equiv_dc" --verify "$TMP_DC_EQUIV/ref.bin"
echo "=== [check-consoles] DC equivalence OK ==="
