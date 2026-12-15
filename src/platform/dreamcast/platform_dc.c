#include "core/font8x8.h"
#include "core/math3d.h"
#include "core/platform.h"

#include <arch/timer.h>
#include <dc/maple.h>
#include <dc/maple/controller.h>
#include <dc/maple/vmu.h>
#include <kos.h>
#include <stdio.h>
#include <string.h>

static char g_last_vmu_line[32];
static int  g_last_vmu_score = -999999;
static int  g_last_vmu_count = -1;

bool platform_init(const char *title, int width, int height) {
    (void)title;
    (void)width;
    (void)height;
    g_last_vmu_line[0] = '\0';
    g_last_vmu_score = -999999;
    g_last_vmu_count = -1;
    return true;
}

void platform_shutdown(void) {
}

void platform_poll_input(dcg_input_t *input) {
    int i;
    input_begin_frame(input);

    for (i = 0; i < DCG_MAX_PLAYERS; ++i) {
        maple_device_t *dev = (i < 4) ? maple_enum_type(i, MAPLE_FUNC_CONTROLLER) : NULL;
        cont_state_t *st = NULL;
        float ax = 0.0f, ay = 0.0f;
        uint32_t btns = 0u;
        bool connected = false;

        if (dev) {
            st = (cont_state_t *)maple_dev_status(dev);
        }
        if (st) {
            connected = true;
            ax = (float)st->joyx / 128.0f;
            ay = (float)st->joyy / 128.0f;

            if (st->buttons & CONT_DPAD_UP)    btns |= DCG_BTN_UP;
            if (st->buttons & CONT_DPAD_DOWN)  btns |= DCG_BTN_DOWN;
            if (st->buttons & CONT_DPAD_LEFT)  btns |= DCG_BTN_LEFT;
            if (st->buttons & CONT_DPAD_RIGHT) btns |= DCG_BTN_RIGHT;
            if (st->buttons & CONT_A)          btns |= DCG_BTN_A;
            if (st->buttons & CONT_B)          btns |= DCG_BTN_B;
            if (st->buttons & CONT_X)          btns |= DCG_BTN_X;
            if (st->buttons & CONT_Y)          btns |= DCG_BTN_Y;
            if (st->buttons & CONT_START)      btns |= DCG_BTN_START;
            if (st->ltrig > 40)                btns |= DCG_BTN_L;
            if (st->rtrig > 40)                btns |= DCG_BTN_R;

            if ((st->buttons & (CONT_A | CONT_B | CONT_X | CONT_Y | CONT_START)) ==
                (CONT_A | CONT_B | CONT_X | CONT_Y | CONT_START)) {
                input->quit_requested = true;
            }
        }

        ax = dcg_clampf(ax, -1.0f, 1.0f);
        ay = dcg_clampf(ay, -1.0f, 1.0f);
        input_update_pad(&input->pads[i], ax, ay, btns, connected);
        if ((input->pads[i].held & (DCG_BTN_L | DCG_BTN_R | DCG_BTN_X)) ==
                (DCG_BTN_L | DCG_BTN_R | DCG_BTN_X) &&
            (input->pads[i].pressed & (DCG_BTN_L | DCG_BTN_R | DCG_BTN_X)) != 0u) {
            input->toggle_debug = true;
        }
    }
}

uint64_t platform_get_time_ms(void) {
    return (uint64_t)timer_ms_gettime64();
}

static void vmu_set_px(uint8_t bitmap[192], int x, int y) {
    int vx, vy;
    if (x < 0 || x >= 48 || y < 0 || y >= 32) return;
    /* Flip 180 deg because Dreamcast VMU mounts inverted inside controller */
    vx = 47 - x;
    vy = 31 - y;
    bitmap[vy * 6 + (vx >> 3)] |= (uint8_t)(0x80u >> (vx & 7));
}

static void vmu_draw_char(uint8_t bitmap[192], int px, int py, char c) {
    int r, col;
    int idx = (unsigned char)c - 32;
    if (idx < 0 || idx >= 96) idx = 0;
    for (r = 0; r < 8; ++r) {
        uint8_t bits = DCG_FONT8X8[idx][r];
        for (col = 0; col < 8; ++col) {
            if ((bits >> (7 - col)) & 1u) {
                vmu_set_px(bitmap, px + col, py + r);
            }
        }
    }
}

static void vmu_draw_line_centered(uint8_t bitmap[192], int py, const char *s, int len) {
    int x0, k;
    if (len <= 0) return;
    if (len > 6) len = 6;
    x0 = (6 - len) * 4;
    for (k = 0; k < len; ++k) {
        vmu_draw_char(bitmap, x0 + k * 8, py, s[k]);
    }
}

void platform_set_vmu_status(const char *line1, int score) {
    maple_device_t *vmu_devs[8];
    uint8_t bitmap[192];
    char score_str[16];
    int vmu_cnt = 0;
    int i, x, len;
    const char *lbl = line1 ? line1 : "DREAMCASTAGNE";

    for (i = 0; i < 8; ++i) {
        maple_device_t *vmu = maple_enum_type((size_t)i, MAPLE_FUNC_LCD);
        if (!vmu) break;
        vmu_devs[vmu_cnt++] = vmu;
    }

    if (vmu_cnt == 0) {
        g_last_vmu_count = 0;
        return;
    }

    if (vmu_cnt == g_last_vmu_count &&
        strncmp(g_last_vmu_line, lbl, sizeof(g_last_vmu_line) - 1) == 0 &&
        g_last_vmu_score == score) {
        return;
    }

    strncpy(g_last_vmu_line, lbl, sizeof(g_last_vmu_line) - 1);
    g_last_vmu_line[sizeof(g_last_vmu_line) - 1] = '\0';
    g_last_vmu_score = score;
    g_last_vmu_count = vmu_cnt;

    memset(bitmap, 0, sizeof(bitmap));
    for (x = 0; x < 48; ++x) {
        vmu_set_px(bitmap, x, 0);
        vmu_set_px(bitmap, x, 31);
    }

    len = (int)strlen(lbl);
    if (len <= 6) {
        for (x = 0; x < 48; x += 2) {
            vmu_set_px(bitmap, x, 15);
        }
        vmu_draw_line_centered(bitmap, 5, lbl, len);
        snprintf(score_str, sizeof(score_str), "%5dP", score);
        vmu_draw_line_centered(bitmap, 19, score_str, (int)strlen(score_str));
    } else {
        int split = -1;
        int line1_len, line2_ofs, line2_len;
        for (i = (len < 6 ? len : 6); i >= 1; --i) {
            if (lbl[i] == ' ') {
                split = i;
                break;
            }
        }
        if (split > 0) {
            line1_len = split;
            line2_ofs = split + 1;
            while (lbl[line2_ofs] == ' ') ++line2_ofs;
        } else {
            line1_len = 6;
            line2_ofs = 6;
            if (lbl[line2_ofs] == ' ') ++line2_ofs;
        }
        line2_len = (int)strlen(lbl + line2_ofs);
        if (line2_len > 6) line2_len = 6;

        for (x = 0; x < 48; x += 2) {
            vmu_set_px(bitmap, x, 20);
        }
        vmu_draw_line_centered(bitmap, 2, lbl, line1_len);
        vmu_draw_line_centered(bitmap, 11, lbl + line2_ofs, line2_len);
        snprintf(score_str, sizeof(score_str), "%5dP", score);
        vmu_draw_line_centered(bitmap, 22, score_str, (int)strlen(score_str));
    }

    for (i = 0; i < vmu_cnt; ++i) {
        vmu_draw_lcd(vmu_devs[i], bitmap);
    }
}
