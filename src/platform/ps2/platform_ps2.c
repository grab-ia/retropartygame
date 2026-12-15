#include "core/math3d.h"
#include "core/platform.h"

#include <kernel.h>
#include <libmtap.h>
#include <libpad.h>
#include <loadfile.h>
#include <sifrpc.h>
#include <tamtypes.h>
#include <timer.h>
#include <string.h>

/* Manettes : jusqu'à 2 ports x 4 slots (multitap). Voir ps2sdk ee/rpc/multitap/README.
 * Ordre des joueurs : port 0 slot 0, puis slots 1..3 du port 0 si multitap,
 * puis port 1 slot 0, puis slots 1..3 du port 1 si multitap. Les 4 premiers
 * emplacements de cette liste sont les joueurs 1 à 4 ; sans multitap on retombe à 2 joueurs. */
#define PS2_PORTS 2
#define PS2_SLOTS 4
#define PS2_MTAP_RESCAN_FRAMES 30

static char g_pad_buf[PS2_PORTS][PS2_SLOTS][256] __attribute__((aligned(64)));
static bool g_pad_opened[PS2_PORTS][PS2_SLOTS];
static bool g_pad_mode_req[PS2_PORTS][PS2_SLOTS]; /* padSetMainMode déjà demandé */
static bool g_mtap_ok = false;
static bool g_mtap_connected[PS2_PORTS];
static int  g_player_port[DCG_MAX_PLAYERS];
static int  g_player_slot[DCG_MAX_PLAYERS];
static int  g_player_count = 0;
static int  g_rescan_timer = 0;

static void ps2_open_pad(int port, int slot) {
    if (!g_pad_opened[port][slot]) {
        g_pad_opened[port][slot] = padPortOpen(port, slot, g_pad_buf[port][slot]) != 0;
        g_pad_mode_req[port][slot] = false;
    }
}

static void ps2_close_pad(int port, int slot) {
    if (g_pad_opened[port][slot]) {
        padPortClose(port, slot);
        g_pad_opened[port][slot] = false;
    }
    g_pad_mode_req[port][slot] = false;
}

/* Une seule fois par port/slot : si la manette sait faire DualShock/analogique, on
 * bascule en mode analogique (sans effet sur un pad numérique pur). */
static void ps2_try_enable_analog(int port, int slot) {
    int n, k;
    if (g_pad_mode_req[port][slot]) {
        return;
    }
    n = padInfoMode(port, slot, PAD_MODETABLE, -1);
    for (k = 0; k < n; ++k) {
        int t = padInfoMode(port, slot, PAD_MODETABLE, k);
        if (t == PAD_TYPE_DUALSHOCK || t == PAD_TYPE_ANALOG) {
            padSetMainMode(port, slot, PAD_MMODE_DUALSHOCK, PAD_MMODE_UNLOCK);
            break;
        }
    }
    g_pad_mode_req[port][slot] = true;
}

static void ps2_scan_controllers(void) {
    int port, slot;

    g_player_count = 0;
    for (port = 0; port < PS2_PORTS; ++port) {
        int max_slot = 1;
        g_mtap_connected[port] = g_mtap_ok && mtapGetConnection(port) == 1;
        if (g_mtap_connected[port]) max_slot = PS2_SLOTS;

        for (slot = 0; slot < PS2_SLOTS; ++slot) {
            if (slot < max_slot) {
                ps2_open_pad(port, slot);
                if (g_pad_opened[port][slot] && g_player_count < DCG_MAX_PLAYERS) {
                    g_player_port[g_player_count] = port;
                    g_player_slot[g_player_count] = slot;
                    ++g_player_count;
                }
            } else {
                /* Multitap absent ou débranché : on ferme les slots 1..3. */
                ps2_close_pad(port, slot);
            }
        }
    }
}

bool platform_init(const char *title, int width, int height) {
    int port;
    (void)title;
    (void)width;
    (void)height;

    /* Le multitap exige les modules « X » de la ROM (XSIO2MAN/XMTAPMAN/XPADMAN) :
     * MTAPMAN avec SIO2MAN/PADMAN ne suffit pas. Repli sur les modules classiques
     * (2 joueurs, sans multitap) si la ROM ne les fournit pas. */
    if (SifLoadModule("rom0:XSIO2MAN", 0, NULL) >= 0) {
        bool mtap_loaded = SifLoadModule("rom0:XMTAPMAN", 0, NULL) >= 0;
        SifLoadModule("rom0:XPADMAN", 0, NULL);
        g_mtap_ok = mtap_loaded && mtapInit() == 1;
    } else {
        SifLoadModule("rom0:SIO2MAN", 0, NULL);
        SifLoadModule("rom0:PADMAN", 0, NULL);
        g_mtap_ok = false;
    }

    padInit(0);
    if (g_mtap_ok) {
        for (port = 0; port < PS2_PORTS; ++port) {
            mtapPortOpen(port);
        }
    }
    ps2_scan_controllers();
    g_rescan_timer = PS2_MTAP_RESCAN_FRAMES;
    return true;
}

void platform_shutdown(void) {
    int port, slot;
    for (port = 0; port < PS2_PORTS; ++port) {
        for (slot = 0; slot < PS2_SLOTS; ++slot) {
            ps2_close_pad(port, slot);
        }
        if (g_mtap_ok) mtapPortClose(port);
    }
    padEnd();
}

void platform_poll_input(dcg_input_t *input) {
    int i;
    input_begin_frame(input);

    /* Branchement/débranchement à chaud du multitap : re-scan périodique. */
    if (--g_rescan_timer <= 0) {
        ps2_scan_controllers();
        g_rescan_timer = PS2_MTAP_RESCAN_FRAMES;
    }

    for (i = 0; i < DCG_MAX_PLAYERS; ++i) {
        int port = g_player_port[i];
        int slot = g_player_slot[i];
        struct padButtonStatus buttons;
        float ax = 0.0f, ay = 0.0f;
        uint32_t btns = 0u;
        bool connected = false;

        if (i < g_player_count && g_pad_opened[port][slot]) {
            int state = padGetState(port, slot);
            if (state == PAD_STATE_STABLE || state == PAD_STATE_FINDCTP1) {
                /* Une manette en mode numérique (cas fréquent sous PCSX2) ne renseigne
                 * pas les octets des sticks : sans init on lirait 0, soit « stick en haut
                 * à fond » en permanence. On part donc du neutre (0x80) et on n'utilise
                 * les sticks que si le type de manette est analogique. */
                int pad_len;
                memset(&buttons, 0, sizeof(buttons));
                buttons.ok = 0xFFu;      /* invalide tant que padRead ne le remplit pas */
                buttons.btns = 0xFFFFu;  /* actif à l'état bas : 0xFFFF = rien d'appuyé */
                buttons.ljoy_h = 0x80;
                buttons.ljoy_v = 0x80;
                if (state == PAD_STATE_STABLE) {
                    ps2_try_enable_analog(port, slot);
                }
                pad_len = padRead(port, slot, &buttons);
                if (pad_len >= 4 && buttons.ok == 0) {
                    uint16_t raw = (uint16_t)(0xFFFFu ^ buttons.btns);
                    unsigned pad_type = (unsigned)(buttons.mode >> 4);
                    bool analog = (pad_type == 5u || pad_type == 7u);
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

                    if (analog && pad_len >= 8) {
                        ax = ((float)buttons.ljoy_h - 128.0f) / 127.0f;
                        ay = ((float)buttons.ljoy_v - 128.0f) / 127.0f;
                    }
                }
            }
        }

        ax = dcg_clampf(ax, -1.0f, 1.0f);
        ay = dcg_clampf(ay, -1.0f, 1.0f);
        input_update_pad(&input->pads[i], ax, ay, btns, connected);
        /* L1 + R1 + Carré : bascule du HUD debug (équivalent de F9 sur PC). */
        if ((input->pads[i].held & (DCG_BTN_L | DCG_BTN_R | DCG_BTN_X)) ==
                (DCG_BTN_L | DCG_BTN_R | DCG_BTN_X) &&
            (input->pads[i].pressed & (DCG_BTN_L | DCG_BTN_R | DCG_BTN_X)) != 0u) {
            input->toggle_debug = true;
        }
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
