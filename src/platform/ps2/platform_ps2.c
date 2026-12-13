#include "core/math3d.h"
#include "core/platform.h"

#include <kernel.h>
#include <libpad.h>
#include <loadfile.h>
#include <sifrpc.h>
#include <tamtypes.h>
#include <timer.h>

static char g_pad_buf[DCG_MAX_PLAYERS][256] __attribute__((aligned(64)));
static int  g_pad_port[DCG_MAX_PLAYERS] = { 0, 1, 0, 1, 0, 1, 0, 1 };
static int  g_pad_slot[DCG_MAX_PLAYERS] = { 0, 0, 1, 1, 2, 2, 3, 3 };
static bool g_pad_opened[DCG_MAX_PLAYERS] = { false };

bool platform_init(const char *title, int width, int height) {
    int i;
    (void)title;
    (void)width;
    (void)height;

    SifLoadModule("rom0:SIO2MAN", 0, NULL);
    SifLoadModule("rom0:MTAPMAN", 0, NULL);
    SifLoadModule("rom0:PADMAN", 0, NULL);

    padInit(0);
    for (i = 0; i < DCG_MAX_PLAYERS; ++i) {
        if (padPortOpen(g_pad_port[i], g_pad_slot[i], g_pad_buf[i]) != 0) {
            g_pad_opened[i] = true;
        }
    }
    return true;
}

void platform_shutdown(void) {
    int i;
    for (i = 0; i < DCG_MAX_PLAYERS; ++i) {
        if (g_pad_opened[i]) {
            padPortClose(g_pad_port[i], g_pad_slot[i]);
            g_pad_opened[i] = false;
        }
    }
    padEnd();
}

void platform_poll_input(dcg_input_t *input) {
    int i;
    input_begin_frame(input);

    for (i = 0; i < DCG_MAX_PLAYERS; ++i) {
        struct padButtonStatus buttons;
        float ax = 0.0f, ay = 0.0f;
        uint32_t btns = 0u;
        bool connected = false;

        if (g_pad_opened[i]) {
            int state = padGetState(g_pad_port[i], g_pad_slot[i]);
            if (state == PAD_STATE_STABLE || state == PAD_STATE_FINDCTP1) {
                if (padRead(g_pad_port[i], g_pad_slot[i], &buttons) != 0) {
                    uint16_t raw = (uint16_t)(0xFFFFu ^ buttons.btns);
                    connected = true;

                    if (raw & PAD_UP)       btns |= DCG_BTN_UP;
                    if (raw & PAD_DOWN)     btns |= DCG_BTN_DOWN;
                    if (raw & PAD_LEFT)     btns |= DCG_BTN_LEFT;
                    if (raw & PAD_RIGHT)    btns |= DCG_BTN_RIGHT;
                    if (raw & PAD_CROSS)    btns |= DCG_BTN_A;
                    if (raw & PAD_CIRCLE)   btns |= DCG_BTN_B;
                    if (raw & PAD_SQUARE)   btns |= DCG_BTN_X;
                    if (raw & PAD_TRIANGLE) btns |= DCG_BTN_Y;
                    if (raw & PAD_L1)       btns |= DCG_BTN_L;
                    if (raw & PAD_R1)       btns |= DCG_BTN_R;
                    if (raw & PAD_START)    btns |= DCG_BTN_START;
                    if (raw & PAD_SELECT)   btns |= DCG_BTN_SELECT;

                    ax = ((float)buttons.ljoy_h - 128.0f) / 127.0f;
                    ay = ((float)buttons.ljoy_v - 128.0f) / 127.0f;
                }
            }
        }

        ax = dcg_clampf(ax, -1.0f, 1.0f);
        ay = dcg_clampf(ay, -1.0f, 1.0f);
        input_update_pad(&input->pads[i], ax, ay, btns, connected);
    }
}

uint64_t platform_get_time_ms(void) {
    /* EE bus clock ~147.456 MHz or system timer ticks -> ms */
    return (uint64_t)(GetTimerSystemTime() / 147456ULL);
}

void platform_set_vmu_status(const char *line1, int score) {
    (void)line1;
    (void)score;
}
