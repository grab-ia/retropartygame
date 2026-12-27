#include "core/platform.h"
#include "core/math3d.h"
#include "platform/pc/pc_internal.h"

#include <SDL2/SDL.h>
#include <stdio.h>
#include <string.h>

static SDL_Window        *g_window = NULL;
static SDL_GLContext      g_gl_ctx = NULL;
static SDL_GameController *g_controllers[DCG_MAX_PLAYERS] = { NULL };
static SDL_JoystickID     g_controller_ids[DCG_MAX_PLAYERS];
static bool               g_p2_kbd_active = false;
static bool               g_p3_kbd_active = false;
static bool               g_fullscreen = false;

static void toggle_fullscreen(void) {
    if (!g_window) return;
    g_fullscreen = !g_fullscreen;
    if (SDL_SetWindowFullscreen(g_window,
            g_fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0u) != 0) {
        g_fullscreen = !g_fullscreen;
    }
}

static void close_controller_slot(int slot) {
    if (slot < 0 || slot >= DCG_MAX_PLAYERS) return;
    if (g_controllers[slot]) {
        SDL_GameControllerClose(g_controllers[slot]);
        g_controllers[slot] = NULL;
        g_controller_ids[slot] = -1;
    }
}

static void open_controller_device(int dev_index) {
    int slot;
    SDL_GameController *ctrl;
    SDL_Joystick *joy;
    SDL_JoystickID jid;

    if (!SDL_IsGameController(dev_index)) return;
    ctrl = SDL_GameControllerOpen(dev_index);
    if (!ctrl) return;
    joy = SDL_GameControllerGetJoystick(ctrl);
    jid = SDL_JoystickInstanceID(joy);

    for (slot = 0; slot < DCG_MAX_PLAYERS; ++slot) {
        if (g_controllers[slot] && g_controller_ids[slot] == jid) {
            SDL_GameControllerClose(ctrl);
            return;
        }
    }
    for (slot = 0; slot < DCG_MAX_PLAYERS; ++slot) {
        if (!g_controllers[slot]) {
            g_controllers[slot] = ctrl;
            g_controller_ids[slot] = jid;
            return;
        }
    }
    SDL_GameControllerClose(ctrl);
}

bool platform_init(const char *title, int width, int height) {
    int i, num_joy;

    g_fullscreen = false;
    for (i = 0; i < DCG_MAX_PLAYERS; ++i) {
        g_controllers[i] = NULL;
        g_controller_ids[i] = -1;
    }

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) != 0) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return false;
    }

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
    {
        static const int msaa_levels[3] = { 4, 2, 0 };
        int m_idx;
        const char *win_title = title ? title : "DreamCastagne";
        int win_w = (width > 0) ? width : 960;
        int win_h = (height > 0) ? height : 720;

        for (m_idx = 0; m_idx < 3; ++m_idx) {
            int samples = msaa_levels[m_idx];
            SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, samples > 0 ? 1 : 0);
            SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, samples);
            g_window = SDL_CreateWindow(
                win_title,
                SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                win_w, win_h,
                SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_SHOWN
            );
            if (!g_window) continue;
            g_gl_ctx = SDL_GL_CreateContext(g_window);
            if (g_gl_ctx) break;
            SDL_DestroyWindow(g_window);
            g_window = NULL;
        }
    }
    if (!g_gl_ctx) {
        fprintf(stderr, "SDL_GL_CreateContext failed: %s\n", SDL_GetError());
        if (g_window) {
            SDL_DestroyWindow(g_window);
            g_window = NULL;
        }
        SDL_Quit();
        return false;
    }

    SDL_GL_SetSwapInterval(1);

    num_joy = SDL_NumJoysticks();
    for (i = 0; i < num_joy; ++i) {
        open_controller_device(i);
    }
    return true;
}

void platform_shutdown(void) {
    int i;
    for (i = 0; i < DCG_MAX_PLAYERS; ++i) {
        close_controller_slot(i);
    }
    if (g_gl_ctx) {
        SDL_GL_DeleteContext(g_gl_ctx);
        g_gl_ctx = NULL;
    }
    if (g_window) {
        SDL_DestroyWindow(g_window);
        g_window = NULL;
    }
    SDL_Quit();
}

void platform_poll_input(dcg_input_t *input) {
    SDL_Event ev;
    const Uint8 *keys;
    uint32_t tap_p1 = 0u, tap_p2 = 0u, tap_p3 = 0u;
    int i;

    input_begin_frame(input);

    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
        case SDL_QUIT:
            input->quit_requested = true;
            break;
        case SDL_KEYDOWN:
            if (!ev.key.repeat) {
                switch (ev.key.keysym.scancode) {
                case SDL_SCANCODE_W: tap_p1 |= DCG_BTN_UP; break;
                case SDL_SCANCODE_S: tap_p1 |= DCG_BTN_DOWN; break;
                case SDL_SCANCODE_A: tap_p1 |= DCG_BTN_LEFT; break;
                case SDL_SCANCODE_D: tap_p1 |= DCG_BTN_RIGHT; break;
                case SDL_SCANCODE_UP:    if (g_p3_kbd_active) tap_p3 |= DCG_BTN_UP;    else tap_p1 |= DCG_BTN_UP;    break;
                case SDL_SCANCODE_DOWN:  if (g_p3_kbd_active) tap_p3 |= DCG_BTN_DOWN;  else tap_p1 |= DCG_BTN_DOWN;  break;
                case SDL_SCANCODE_LEFT:  if (g_p3_kbd_active) tap_p3 |= DCG_BTN_LEFT;  else tap_p1 |= DCG_BTN_LEFT;  break;
                case SDL_SCANCODE_RIGHT: if (g_p3_kbd_active) tap_p3 |= DCG_BTN_RIGHT; else tap_p1 |= DCG_BTN_RIGHT; break;
                case SDL_SCANCODE_SPACE:
                case SDL_SCANCODE_Z: tap_p1 |= DCG_BTN_A; break;
                case SDL_SCANCODE_J:
                    if (g_p2_kbd_active) tap_p2 |= DCG_BTN_LEFT; else tap_p1 |= DCG_BTN_A;
                    break;
                case SDL_SCANCODE_LSHIFT:
                case SDL_SCANCODE_BACKSPACE:
                case SDL_SCANCODE_X: tap_p1 |= DCG_BTN_B; break;
                case SDL_SCANCODE_RETURN:
                    if (ev.key.keysym.mod & KMOD_ALT) {
                        toggle_fullscreen();
                    } else {
                        tap_p1 |= DCG_BTN_START;
                    }
                    break;
                case SDL_SCANCODE_ESCAPE: tap_p1 |= DCG_BTN_START; break;
                case SDL_SCANCODE_I: g_p2_kbd_active = true; tap_p2 |= DCG_BTN_UP; break;
                case SDL_SCANCODE_K: g_p2_kbd_active = true; tap_p2 |= DCG_BTN_DOWN; break;
                case SDL_SCANCODE_L: g_p2_kbd_active = true; tap_p2 |= DCG_BTN_RIGHT; break;
                case SDL_SCANCODE_U: g_p2_kbd_active = true; tap_p2 |= DCG_BTN_A; break;
                case SDL_SCANCODE_O: g_p2_kbd_active = true; tap_p2 |= DCG_BTN_B; break;
                case SDL_SCANCODE_RCTRL:
                case SDL_SCANCODE_KP_0:
                    g_p3_kbd_active = true;
                    tap_p3 |= DCG_BTN_A;
                    break;
                case SDL_SCANCODE_RSHIFT:
                case SDL_SCANCODE_KP_PERIOD:
                    g_p3_kbd_active = true;
                    tap_p3 |= DCG_BTN_B;
                    break;
                default: break;
                }
                switch (ev.key.keysym.sym) {
                case SDLK_F1: input->toggle_bot_mask |= (1u << 0); break;
                case SDLK_F2: input->toggle_bot_mask |= (1u << 1); break;
                case SDLK_F3: input->toggle_bot_mask |= (1u << 2); break;
                case SDLK_F4: input->toggle_bot_mask |= (1u << 3); break;
                case SDLK_F5: input->toggle_bot_mask |= (1u << 4); break;
                case SDLK_F6: input->toggle_bot_mask |= (1u << 5); break;
                case SDLK_F7: input->toggle_bot_mask |= (1u << 6); break;
                case SDLK_F8: input->toggle_bot_mask |= (1u << 7); break;
                case SDLK_F9: input->toggle_debug = true; break;
                case SDLK_F10: input->quit_requested = true; break;
                case SDLK_F11: toggle_fullscreen(); break;
                default: break;
                }
            }
            break;
        case SDL_CONTROLLERDEVICEADDED:
            open_controller_device(ev.cdevice.which);
            break;
        case SDL_CONTROLLERDEVICEREMOVED:
            for (i = 0; i < DCG_MAX_PLAYERS; ++i) {
                if (g_controllers[i] && g_controller_ids[i] == ev.cdevice.which) {
                    close_controller_slot(i);
                }
            }
            break;
        default:
            break;
        }
    }

    keys = SDL_GetKeyboardState(NULL);
    if (keys[SDL_SCANCODE_I] || keys[SDL_SCANCODE_K] || keys[SDL_SCANCODE_L] ||
        keys[SDL_SCANCODE_U] || keys[SDL_SCANCODE_O]) {
        g_p2_kbd_active = true;
    }
    if (keys[SDL_SCANCODE_RCTRL] || keys[SDL_SCANCODE_RSHIFT] ||
        keys[SDL_SCANCODE_KP_0] || keys[SDL_SCANCODE_KP_PERIOD]) {
        g_p3_kbd_active = true;
    }

    for (i = 0; i < DCG_MAX_PLAYERS; ++i) {
        float ax = 0.0f, ay = 0.0f;
        uint32_t btns = 0u;
        uint32_t tapped = 0u;
        bool connected = false;

        if (g_controllers[i]) {
            SDL_GameController *c = g_controllers[i];
            connected = true;
            ax = (float)SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTX) / 32767.0f;
            ay = (float)SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTY) / 32767.0f;
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_UP))    btns |= DCG_BTN_UP;
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_DOWN))  btns |= DCG_BTN_DOWN;
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_LEFT))  btns |= DCG_BTN_LEFT;
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) btns |= DCG_BTN_RIGHT;
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_A))          btns |= DCG_BTN_A;
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_B))          btns |= DCG_BTN_B;
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_X))          btns |= DCG_BTN_X;
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_Y))          btns |= DCG_BTN_Y;
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_LEFTSHOULDER))  btns |= DCG_BTN_L;
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) btns |= DCG_BTN_R;
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_START))      btns |= DCG_BTN_START;
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_BACK))       btns |= DCG_BTN_SELECT;
        }

        if (i == 0) {
            bool alt_held = (keys[SDL_SCANCODE_LALT] || keys[SDL_SCANCODE_RALT]) != 0;
            connected = true;
            tapped = tap_p1;
            if (keys[SDL_SCANCODE_W] || (!g_p3_kbd_active && keys[SDL_SCANCODE_UP]))    { btns |= DCG_BTN_UP; ay -= 1.0f; }
            if (keys[SDL_SCANCODE_S] || (!g_p3_kbd_active && keys[SDL_SCANCODE_DOWN]))  { btns |= DCG_BTN_DOWN; ay += 1.0f; }
            if (keys[SDL_SCANCODE_A] || (!g_p3_kbd_active && keys[SDL_SCANCODE_LEFT]))  { btns |= DCG_BTN_LEFT; ax -= 1.0f; }
            if (keys[SDL_SCANCODE_D] || (!g_p3_kbd_active && keys[SDL_SCANCODE_RIGHT])) { btns |= DCG_BTN_RIGHT; ax += 1.0f; }
            if (keys[SDL_SCANCODE_SPACE] || keys[SDL_SCANCODE_Z] ||
                (!g_p2_kbd_active && keys[SDL_SCANCODE_J])) btns |= DCG_BTN_A;
            if (keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_BACKSPACE] || keys[SDL_SCANCODE_X]) btns |= DCG_BTN_B;
            if (keys[SDL_SCANCODE_C]) btns |= DCG_BTN_X;
            if (keys[SDL_SCANCODE_V]) btns |= DCG_BTN_Y;
            if (keys[SDL_SCANCODE_Q]) btns |= DCG_BTN_L;
            if (keys[SDL_SCANCODE_E]) btns |= DCG_BTN_R;
            if ((!alt_held && keys[SDL_SCANCODE_RETURN]) || keys[SDL_SCANCODE_ESCAPE]) btns |= DCG_BTN_START;
            if (keys[SDL_SCANCODE_TAB]) btns |= DCG_BTN_SELECT;
        } else if (i == 1 && !g_controllers[1]) {
            if (g_p2_kbd_active) {
                connected = true;
                tapped = tap_p2;
            }
            if (keys[SDL_SCANCODE_I]) { btns |= DCG_BTN_UP; ay -= 1.0f; }
            if (keys[SDL_SCANCODE_K]) { btns |= DCG_BTN_DOWN; ay += 1.0f; }
            if (keys[SDL_SCANCODE_L]) { btns |= DCG_BTN_RIGHT; ax += 1.0f; }
            if (keys[SDL_SCANCODE_U]) btns |= DCG_BTN_A;
            if (keys[SDL_SCANCODE_O]) btns |= DCG_BTN_B;
            if (g_p2_kbd_active && keys[SDL_SCANCODE_J]) { btns |= DCG_BTN_LEFT; ax -= 1.0f; }
        } else if (i == 2 && !g_controllers[2] && g_p3_kbd_active) {
            connected = true;
            tapped = tap_p3;
            if (keys[SDL_SCANCODE_UP])    { btns |= DCG_BTN_UP; ay -= 1.0f; }
            if (keys[SDL_SCANCODE_DOWN])  { btns |= DCG_BTN_DOWN; ay += 1.0f; }
            if (keys[SDL_SCANCODE_LEFT])  { btns |= DCG_BTN_LEFT; ax -= 1.0f; }
            if (keys[SDL_SCANCODE_RIGHT]) { btns |= DCG_BTN_RIGHT; ax += 1.0f; }
            if (keys[SDL_SCANCODE_RCTRL] || keys[SDL_SCANCODE_KP_0]) btns |= DCG_BTN_A;
            if (keys[SDL_SCANCODE_RSHIFT] || keys[SDL_SCANCODE_KP_PERIOD]) btns |= DCG_BTN_B;
        }

        ax = dcg_clampf(ax, -1.0f, 1.0f);
        ay = dcg_clampf(ay, -1.0f, 1.0f);
        {
            uint32_t prev_held = input->pads[i].held;
            input_update_pad(&input->pads[i], ax, ay, btns, connected);
            input->pads[i].pressed |= (tapped & ~prev_held);
        }
    }
}

uint64_t platform_get_time_ms(void) {
#if SDL_VERSION_ATLEAST(2, 0, 18)
    return (uint64_t)SDL_GetTicks64();
#else
    return (uint64_t)SDL_GetTicks();
#endif
}

void platform_set_vmu_status(const char *line1, int score) {
    (void)line1;
    (void)score;
}

void platform_pc_get_drawable_size(int *out_w, int *out_h) {
    int w = 960, h = 720;
    if (g_window) {
        SDL_GL_GetDrawableSize(g_window, &w, &h);
    }
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
}

void platform_pc_swap_buffers(void) {
    if (g_window) {
        SDL_GL_SwapWindow(g_window);
    }
}
