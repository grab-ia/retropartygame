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
DC_EQUIV_SRCS := src/core/math3d.c src/core/mesh.c src/core/sw_pipeline.c tests/test_dc_equiv.c
DC_EQUIV_C99 := $(PC_BUILD)/dc_equiv_c99
DC_EQUIV_DC := $(PC_BUILD)/dc_equiv_dc
DC_EQUIV_REF := $(PC_BUILD)/dc_equiv_c99.bin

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

$(DC_EQUIV_C99): $(DC_EQUIV_SRCS)
	@mkdir -p $(PC_BUILD)
	$(CC) $(CFLAGS) $^ -o $@ -lm

$(DC_EQUIV_DC): $(DC_EQUIV_SRCS)
	@mkdir -p $(PC_BUILD)
	$(CC) $(CFLAGS) -Itests/mock_sdk/dc -DDCG_PLATFORM_DC $^ -o $@ -lm

test: $(TEST_BIN) $(DC_EQUIV_C99) $(DC_EQUIV_DC)
	./$(TEST_BIN)
	./$(DC_EQUIV_C99) --dump $(DC_EQUIV_REF)
	./$(DC_EQUIV_DC) --verify $(DC_EQUIV_REF)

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
