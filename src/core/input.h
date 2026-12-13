#ifndef DCG_INPUT_H
#define DCG_INPUT_H

#include "core/types.h"

typedef enum dcg_button_t {
    DCG_BTN_UP     = (1u << 0),
    DCG_BTN_DOWN   = (1u << 1),
    DCG_BTN_LEFT   = (1u << 2),
    DCG_BTN_RIGHT  = (1u << 3),
    DCG_BTN_A      = (1u << 4),
    DCG_BTN_B      = (1u << 5),
    DCG_BTN_X      = (1u << 6),
    DCG_BTN_Y      = (1u << 7),
    DCG_BTN_L      = (1u << 8),
    DCG_BTN_R      = (1u << 9),
    DCG_BTN_START  = (1u << 10),
    DCG_BTN_SELECT = (1u << 11)
} dcg_button_t;

typedef struct dcg_pad_t {
    bool     connected;
    float    axis_x;
    float    axis_y;
    uint32_t held;
    uint32_t pressed;
    uint32_t released;
} dcg_pad_t;

typedef struct dcg_input_t {
    dcg_pad_t pads[DCG_MAX_PLAYERS];
    bool      quit_requested;
    bool      toggle_debug;
    uint8_t   toggle_bot_mask;
} dcg_input_t;

void input_init(dcg_input_t *input);
void input_begin_frame(dcg_input_t *input);
void input_update_pad(dcg_pad_t *pad, float ax, float ay, uint32_t buttons, bool connected);

#endif /* DCG_INPUT_H */
