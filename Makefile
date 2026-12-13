CC := gcc
CFLAGS := -std=c99 -Wall -Wextra -Werror -O2 -Isrc

CORE_SRCS := \
	src/core/math3d.c \
	src/core/input.c \
	src/core/mesh.c \
	src/core/textures.c \
	src/core/sw_pipeline.c \
	src/core/audio_synth.c \
	src/core/render3d_common.c \
	src/core/game.c

MG_SRCS := $(wildcard src/minigames/*.c)

PC_SRCS := \
	src/platform/pc/platform_pc.c \
	src/platform/pc/render3d_pc.c \
	src/platform/pc/audio_pc.c \
	src/platform/pc/main_pc.c

PC_BUILD := build/pc
PC_BIN := $(PC_BUILD)/dreamcastagne
TEST_BIN := $(PC_BUILD)/test_core

SDL2_CFLAGS := $(shell pkg-config --cflags sdl2 2>/dev/null || echo "")
SDL2_LIBS := $(shell pkg-config --libs sdl2 2>/dev/null || echo "-lSDL2")

.PHONY: all pc test smoke check-consoles dc ps2 ps2-iso clean

all: pc

pc: $(PC_BIN)

$(PC_BIN): $(CORE_SRCS) $(MG_SRCS) $(PC_SRCS)
	@mkdir -p $(PC_BUILD)
	$(CC) $(CFLAGS) $(SDL2_CFLAGS) $^ -o $@ $(SDL2_LIBS) -lGL -lm

$(TEST_BIN): $(CORE_SRCS) $(MG_SRCS) tests/test_core.c
	@mkdir -p $(PC_BUILD)
	$(CC) $(CFLAGS) $^ -o $@ -lm

test: $(TEST_BIN)
	./$(TEST_BIN)

smoke: $(PC_BIN)
	LIBGL_ALWAYS_SOFTWARE=1 SDL_AUDIODRIVER=dummy xvfb-run -a ./$(PC_BIN) --smoke-test 360

check-consoles:
	./tests/check_consoles.sh

dc:
	./scripts/build_dc.sh

ps2:
	./scripts/build_ps2.sh

# ISO bootable (SYSTEM.CNF + ELF) ; PS2_VMODE=PAL|NTSC (défaut NTSC)
ps2-iso: ps2
	./scripts/build_ps2_iso.sh

clean:
	rm -rf build build-cmake
