#include "core/input.h"
#include "core/math3d.h"

#include <math.h>
#include <string.h>

#define DCG_STICK_DEADZONE 0.18f

void input_init(dcg_input_t *input) {
    memset(input, 0, sizeof(*input));
}

void input_begin_frame(dcg_input_t *input) {
    input->toggle_debug = false;
    input->toggle_bot_mask = 0u;
}

void input_update_pad(dcg_pad_t *pad, float ax, float ay, uint32_t buttons, bool connected) {
    uint32_t prev = pad->held;
    float len;

    pad->connected = connected;
    if (!connected) {
        pad->axis_x = 0.0f;
        pad->axis_y = 0.0f;
        pad->held = 0u;
        pad->pressed = 0u;
        pad->released = prev;
        return;
    }

    /* Fold D-pad into analog axes when stick is neutral */
    if (dcg_absf(ax) < 0.1f && dcg_absf(ay) < 0.1f) {
        if (buttons & DCG_BTN_LEFT)  ax -= 1.0f;
        if (buttons & DCG_BTN_RIGHT) ax += 1.0f;
        if (buttons & DCG_BTN_UP)    ay -= 1.0f;
        if (buttons & DCG_BTN_DOWN)  ay += 1.0f;
    }

    /* Radial deadzone & normalization */
    len = sqrtf(ax * ax + ay * ay);
    if (len < DCG_STICK_DEADZONE) {
        ax = 0.0f;
        ay = 0.0f;
    } else if (len > 1.0f) {
        ax /= len;
        ay /= len;
    } else {
        float scaled = (len - DCG_STICK_DEADZONE) / (1.0f - DCG_STICK_DEADZONE);
        float factor = scaled / len;
        ax *= factor;
        ay *= factor;
    }

    pad->axis_x   = dcg_clampf(ax, -1.0f, 1.0f);
    pad->axis_y   = dcg_clampf(ay, -1.0f, 1.0f);
    pad->held     = buttons;
    pad->pressed  = buttons & ~prev;
    pad->released = (~buttons) & prev;
}
