// SPDX-License-Identifier: MPL-2.0
/* Preloaded DSIClientDataResponse shim: zero heap/static init. The car build is
 * active (-DNBT_CAPTURE_OBSERVER=0); the observer default only forwards. It
 * holds the controller's messages while the manager captures, and takes the
 * hidden audio connection out of the connection table iDrive reads
 * (docs/input-capture.md). It also hands iDrive one key when the plugin asks
 * (shim_key.c), and keeps BACK from it while an application holds its screen
 * (shim_back.c). */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "nbt/capture/back.h"
#include "nbt/capture/classifier.h"
#include "nbt/capture/control.h"
#include "nbt/capture/number_keys.h"
#include "nbt/capture/route.h"
#include "shim_back.h"
#include "shim_diag.h"
#include "shim_env.h"
#include "shim_key.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef NBT_CAPTURE_OBSERVER
#define NBT_CAPTURE_OBSERVER 1
#endif

typedef void (*dsi_data_response_fn)(void *, void *);
void DSIClientDataResponse(void *client, void *stream);

static pthread_once_t g_once = PTHREAD_ONCE_INIT;
static pthread_mutex_t g_state_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_key_t g_reentry_key;
static int g_reentry_ready = 0;

static dsi_data_response_fn g_real_fn = NULL;
static int g_process_ok = 0;

static int g_has_read = 0;
static uint64_t g_last_read_ms = 0;
static int g_cached_ok = 0;
static nbt_capture_control g_cached_ctrl;
static uint64_t g_cached_live_ts = 0;
static nbt_capture_escape_state g_escape;
static nbt_number_keys_owner g_number_keys = NBT_NUMBER_KEYS_UP;

static dsi_data_response_fn resolve_real_dsi(void) {
    const char *base_lib = NBT_CAPTURE_DSI_BASE_LIB;
    void *sym = dlsym(RTLD_NEXT, "DSIClientDataResponse");
    void *handle = NULL;
    if (sym && sym != (void *)&DSIClientDataResponse) {
        return (dsi_data_response_fn)sym;
    }
#ifdef NBT_TESTING
    {
        const char *override_lib = getenv("NBT_TEST_DSI_BASE_LIB");
        if (override_lib && override_lib[0]) {
            base_lib = override_lib;
        }
    }
#endif
    handle = dlopen(base_lib, RTLD_NOLOAD | RTLD_LAZY);
    if (handle) {
        sym = dlsym(handle, "DSIClientDataResponse");
        if (sym && sym != (void *)&DSIClientDataResponse) {
            return (dsi_data_response_fn)sym;
        }
    }
    return NULL;
}

static void init_shim(void) {
    nbt_capture_escape_init(&g_escape);
    if (pthread_key_create(&g_reentry_key, NULL) == 0) {
        g_reentry_ready = 1;
    }
    g_real_fn = resolve_real_dsi();
    g_process_ok = nbt_shim_is_hmi_process();
    if (g_process_ok) {
        (void)nbt_shim_diag_open(NBT_CAPTURE_OBSERVER);
        if (!g_real_fn) {
            /* Nothing can be forwarded; say so instead of failing silently. */
            pthread_mutex_lock(&g_state_lock);
            nbt_shim_diag_record(NBT_CAPTURE_DIAG_UNRESOLVED, 0, 0, 0, 0, nbt_shim_monotonic_ms(),
                                 0, 0, 0);
            pthread_mutex_unlock(&g_state_lock);
        }
    }
}

__attribute__((visibility("default"))) int nbt_capture_selftest_begin(const char *dir,
                                                                      dsi_data_response_fn forward,
                                                                      uint64_t (*clock)(void),
                                                                      int *observer) {
    (void)pthread_once(&g_once, init_shim);
    if (g_process_ok || !forward || nbt_shim_is_hmi_process() ||
        nbt_shim_selftest_set(dir, clock)) {
        return -1;
    }
    pthread_mutex_lock(&g_state_lock);
    g_real_fn = forward;
    g_has_read = 0;
    g_cached_ok = 0;
    nbt_capture_escape_init(&g_escape);
    (void)nbt_shim_diag_open(NBT_CAPTURE_OBSERVER);
    pthread_mutex_unlock(&g_state_lock);
    g_process_ok = 1;
    if (observer) {
        *observer = NBT_CAPTURE_OBSERVER ? 1 : 0;
    }
    return nbt_shim_diag_ready() ? 0 : -1;
}

int nbt_shim_acts(void) {
    (void)pthread_once(&g_once, init_shim);
    return g_process_ok;
}

/* The GUI that wrote the record still exists (a dead GUI never holds capture). */
static int gui_alive(int32_t pid) {
    return pid > 0 && (kill((pid_t)pid, 0) == 0 || errno == EPERM);
}

static int client_is_most_server(const void *client) {
    static const char kMost[] = "MOSTSubSystem.DSYSMOSTServer";
    const unsigned char *p = (const unsigned char *)client;
    return client != NULL && memcmp(p + 0x20u, kMost, sizeof(kMost)) == 0;
}

static int liveness_fresh(uint64_t live_ts, uint32_t watchdog_ms, uint64_t now_ms) {
    if (live_ts > now_ms + 5000u) {
        return 0;
    }
    if (now_ms <= live_ts) {
        return 1;
    }
    return (now_ms - live_ts) < (uint64_t)watchdog_ms;
}

/* Controller and favourite-key status messages: the only ones capture may hold. */
static int is_input_message(const nbt_capture_packet *p) {
    if (!p->has_most || p->op != 0x0Cu) {
        return 0;
    }
    if (p->fblock == NBT_CAPTURE_FBLOCK_CENTER_STACK) {
        return p->fkt == NBT_CAPTURE_FKT_FAVOURITES;
    }
    return p->fblock == 0xE5u && (p->fkt == 0x0C46u || p->fkt == 0x0C47u || p->fkt == 0x0C4Fu ||
                                  p->fkt == 0x0C10u || p->fkt == 0x0C20u);
}

static void observe_focus_events(const nbt_dsi_c_stream *stream, const nbt_capture_packet *p,
                                 nbt_capture_decision decision) {
    if (!p->has_most || p->op != 0x0Cu || decision != NBT_CAP_DECISION_FORWARD ||
        nbt_shim_selftesting()) {
        return;
    }
    uint8_t kind, detail = 0;
    if (p->fblock == 0x24u && p->inst == 0x0Eu && (p->fkt == 0x0C9Du || p->fkt == 0x0C8Fu)) {
        // AuxIn_CurrentAudioFileInfo and AuxIn_PlayerStatus, Bluetooth instance.
        kind = NBT_CAPTURE_DIAG_BLUETOOTH_MEDIA;
    } else if ((p->fblock == 0xE5u &&
                (p->fkt == 0x0C47u || p->fkt == 0x0C4Fu || p->fkt == 0x0C20u)) ||
               (p->fblock == NBT_CAPTURE_FBLOCK_CENTER_STACK && p->fkt >= 0x0C02u &&
                p->fkt <= 0x0C07u)) {
        /* What the key says of the driver's intent: only MENU or a mode key
         * keeps an application from coming back (nbt/gui/app_return.hpp). */
        nbt_capture_packet keyed = *p;
        const uint8_t plain = p->fblock == 0xE5u ? nbt_shim_plain_keys(stream, &keyed) : 0u;
        kind = NBT_CAPTURE_DIAG_NATIVE_KEY;
        detail = nbt_capture_native_key(&keyed, plain);
    } else {
        return;
    }
    pthread_mutex_lock(&g_state_lock);
    nbt_shim_diag_record(kind, p->fblock, p->fkt, p->inst, p->op, nbt_shim_monotonic_ms(), 0, 0,
                         detail);
    pthread_mutex_unlock(&g_state_lock);
}

/* A favourite-key message the manager would hold: iDrive's all the same when
 * the application on the panel leaves it the number keys. */
static int number_keys_handed(const nbt_capture_packet *p) {
    const int handed = g_number_keys == NBT_NUMBER_KEYS_UP &&
                       gui_alive(nbt_number_keys_read(nbt_shim_number_keys_path()));
    return nbt_number_keys_step(&g_number_keys, p->favourites_down, handed);
}

static int evaluate_call(const nbt_dsi_c_stream *stream, uint64_t now_ms, nbt_capture_decision *dec,
                         uint64_t *gen_out, uint8_t *diag_kind, nbt_capture_packet *pkt_out) {
    nbt_capture_control ctrl;
    int authorized = 0;
    *dec = NBT_CAP_DECISION_FORWARD;
    *gen_out = 0;
    *diag_kind = 0;
    memset(pkt_out, 0, sizeof(*pkt_out));

    pthread_mutex_lock(&g_state_lock);
    if (!g_has_read || now_ms < g_last_read_ms || now_ms - g_last_read_ms >= NBT_CAPTURE_CACHE_MS) {
        nbt_capture_control fresh;
        uint64_t live_ts = 0;
        g_has_read = 1;
        g_last_read_ms = now_ms;
        if (nbt_capture_control_read(nbt_shim_control_path(), &fresh) == 0 &&
            fresh.state == NBT_CAPTURE_ON &&
            nbt_capture_liveness_read(nbt_shim_liveness_path(), (pid_t)fresh.gui_pid, &live_ts) ==
                0 &&
            liveness_fresh(live_ts, fresh.watchdog_ms, now_ms) && gui_alive(fresh.gui_pid)) {
            g_cached_ctrl = fresh;
            g_cached_live_ts = live_ts;
            g_cached_ok = 1;
        } else {
            g_cached_ok = 0;
        }
    }
    if (g_cached_ok) {
        if (!liveness_fresh(g_cached_live_ts, g_cached_ctrl.watchdog_ms, now_ms)) {
            g_cached_ok = 0; /* expired within cache window: never retain authorization */
            *diag_kind = NBT_CAPTURE_DIAG_EXPIRED;
            *gen_out = g_cached_ctrl.generation;
        } else {
            ctrl = g_cached_ctrl;
            authorized = 1;
        }
    }
    if (!authorized && g_escape.hard_back_held) {
        /* Capture is off: a BACK hold cannot go on counting toward the escape,
         * since its release is not seen here. */
        nbt_shim_diag_record(
            NBT_CAPTURE_DIAG_HOLD_DROPPED, 0, 0, 0, 0, now_ms, g_escape.back_generation, 0,
            nbt_shim_tenths(now_ms >= g_escape.back_press_ms ? now_ms - g_escape.back_press_ms
                                                             : 0));
        g_escape.hard_back_held = 0;
        g_escape.back_press_ms = 0;
    }
    if (authorized) {
        (void)nbt_capture_inspect_stream(stream, &ctrl, pkt_out);
        if (pkt_out->is_candidate) {
            *dec = nbt_capture_evaluate(pkt_out, &ctrl, 1, NBT_CAPTURE_OBSERVER ? 1 : 0, now_ms,
                                        &g_escape);
            *gen_out = ctrl.generation;
            if (g_escape.dropped) {
                nbt_shim_diag_record(NBT_CAPTURE_DIAG_HOLD_DROPPED, 0, 0, 0, 0, now_ms,
                                     g_escape.dropped_generation, 1u,
                                     nbt_shim_tenths(g_escape.held_ms));
                g_escape.dropped = 0;
            }
            if (*dec == NBT_CAP_DECISION_SUPPRESS &&
                pkt_out->fblock == NBT_CAPTURE_FBLOCK_CENTER_STACK && number_keys_handed(pkt_out)) {
                *dec = NBT_CAP_DECISION_FORWARD;
            }
            if (*dec == NBT_CAP_DECISION_SUPPRESS) {
                *diag_kind = NBT_CAPTURE_DIAG_SUPPRESS;
            } else if (*dec == NBT_CAP_DECISION_ESCAPE) {
                g_cached_ok = 0;
                *diag_kind = NBT_CAPTURE_DIAG_ESCAPE;
            } else {
                *diag_kind = NBT_CAPTURE_DIAG_OBSERVE;
            }
        }
    }
    if (!authorized) {
        g_number_keys = NBT_NUMBER_KEYS_UP; /* iDrive has them all now */
    }
    if (*diag_kind != 0) {
        nbt_shim_diag_record(*diag_kind, pkt_out->fblock, pkt_out->fkt, pkt_out->inst, pkt_out->op,
                             now_ms, *gen_out, authorized ? 1u : 0u,
                             *diag_kind == NBT_CAPTURE_DIAG_ESCAPE
                                 ? nbt_shim_tenths(g_escape.held_ms)
                                 : pkt_out->favourite); /* 0 but for 0xC02 */
    }
    pthread_mutex_unlock(&g_state_lock);
    return authorized;
}

/* ConnectionMaster's connection table on its way to iDrive: published as it
 * is (for the connection's holder), then, while the process that noted an
 * audio connection lives, without it (iDrive would switch to that source's
 * own screen), the driver's source it replaced named in its row. 1: hold the
 * message. */
static int hide_route(nbt_dsi_c_stream *stream, const nbt_capture_packet *pre) {
    static nbt_capture_table published;
    static nbt_capture_told told;
    nbt_capture_table table;
    int32_t pid = 0;
    uint16_t conn = 0, instead = 0;
    nbt_capture_table_result found;
    int whole, held = 0;
    /* nbt_capture_inspect_stream found a message: the stream's fields are sane. */
    unsigned char *bytes = (unsigned char *)(uintptr_t)stream->buffer + stream->read_pos;
    const size_t length = stream->populated - stream->read_pos;
    if (!pre->has_most || pre->fblock != NBT_CAPTURE_FBLOCK_CONNECTION_MASTER ||
        pre->fkt != NBT_CAPTURE_FKT_CONNECTION_TABLE || pre->op != 0x0Cu) {
        return 0;
    }
    whole = nbt_capture_table_rows(bytes, length, &table) == 0;
    if (whole) {
        pthread_mutex_lock(&g_state_lock);
        (void)nbt_capture_table_publish(nbt_shim_table_path(), &table, &published);
        pthread_mutex_unlock(&g_state_lock);
    }
    if (nbt_capture_route_read(nbt_shim_route_path(), &pid, &conn) != 0 || !gui_alive(pid)) {
        conn = 0;
    }
    if (whole) { /* what iDrive is told: never that the driver's source left for ours */
        pthread_mutex_lock(&g_state_lock);
        held = nbt_capture_table_tell(&table, NBT_CAPTURE_OBSERVER ? 0 : conn, &told, &instead);
        if (held) {
            nbt_shim_diag_record(NBT_CAPTURE_DIAG_ROUTE_HIDDEN, pre->fblock, pre->fkt, pre->inst,
                                 pre->op, nbt_shim_monotonic_ms(), 0, 0, 3);
        }
        pthread_mutex_unlock(&g_state_lock);
    }
    if (held) {
        return 1;
    }
    if (!conn) {
        return 0;
    }
    found = nbt_capture_table_hide(bytes, length, conn, instead, NBT_CAPTURE_OBSERVER ? 0 : 1);
    if (found == NBT_CAPTURE_TABLE_NONE) {
        return 0;
    }
    pthread_mutex_lock(&g_state_lock);
    nbt_shim_diag_record(NBT_CAPTURE_DIAG_ROUTE_HIDDEN, pre->fblock, pre->fkt, pre->inst, pre->op,
                         nbt_shim_monotonic_ms(), 0, 0, (uint8_t)found);
    pthread_mutex_unlock(&g_state_lock);
    return !NBT_CAPTURE_OBSERVER && found == NBT_CAPTURE_TABLE_ROW;
}

/* The manager does not capture: BACK and OPTION kept from iDrive while an
 * application holds its screen, and the knob while it is shown over iDrive's own
 * (shim_back.c). 1: hold the message. */
static int back_kept(const nbt_dsi_c_stream *stream, uint64_t now_ms) {
    nbt_capture_packet pkt, option_pkt;
    int step = NBT_CAPTURE_BACK_PASS, option_step = NBT_CAPTURE_BACK_PASS;
    const int hold = nbt_shim_back_hold(stream, now_ms, &pkt, &step, &option_pkt, &option_step);
    if (step == NBT_CAPTURE_BACK_KEPT || step == NBT_CAPTURE_BACK_RELEASED ||
        option_step == NBT_CAPTURE_BACK_KEPT || option_step == NBT_CAPTURE_BACK_RELEASED) {
        pthread_mutex_lock(&g_state_lock);
        if (step == NBT_CAPTURE_BACK_KEPT || step == NBT_CAPTURE_BACK_RELEASED) {
            nbt_shim_diag_record(NBT_CAPTURE_DIAG_BACK, pkt.fblock, pkt.fkt, pkt.inst, pkt.op,
                                 now_ms, 0, (uint8_t)hold, (uint8_t)step);
        }
        if (option_step == NBT_CAPTURE_BACK_KEPT || option_step == NBT_CAPTURE_BACK_RELEASED) {
            nbt_shim_diag_record(NBT_CAPTURE_DIAG_OPTION, option_pkt.fblock, option_pkt.fkt,
                                 option_pkt.inst, option_pkt.op, now_ms, 0, (uint8_t)hold,
                                 (uint8_t)option_step);
        }
        pthread_mutex_unlock(&g_state_lock);
    }
    if (nbt_shim_knob_hold(stream, now_ms, &pkt)) {
        pthread_mutex_lock(&g_state_lock);
        nbt_shim_diag_record(NBT_CAPTURE_DIAG_SUPPRESS, pkt.fblock, pkt.fkt, pkt.inst, pkt.op,
                             now_ms, 0, 0, 0);
        pthread_mutex_unlock(&g_state_lock);
        return 1;
    }
    return hold;
}

static void hand_key(void *client, const nbt_dsi_c_stream *stream) {
    uint8_t inst = 0, slot = 0;
    const uint64_t now_ms = nbt_shim_monotonic_ms();
    const int done = nbt_shim_key_after(client, stream, g_real_fn, now_ms, &inst, &slot);
    if (done != NBT_SHIM_KEY_IDLE) {
        pthread_mutex_lock(&g_state_lock);
        nbt_shim_diag_record(NBT_CAPTURE_DIAG_KEY, 0xE5u, 0x0C47u, inst, 0x0Cu, now_ms, 0, slot,
                             (uint8_t)done);
        pthread_mutex_unlock(&g_state_lock);
    }
}

__attribute__((visibility("default"))) void DSIClientDataResponse(void *client, void *stream) {
    nbt_capture_packet pre, pkt;
    nbt_capture_decision dec = NBT_CAP_DECISION_FORWARD;
    uint64_t gen = 0;
    uint8_t diag_kind = 0;
    uint64_t now_ms;

    (void)pthread_once(&g_once, init_shim);
    if (!g_real_fn) {
        return;
    }
    if (!g_process_ok || !g_reentry_ready || !client || !stream ||
        pthread_getspecific(g_reentry_key) != NULL || !client_is_most_server(client)) {
        g_real_fn(client, stream);
        return;
    }
    (void)pthread_setspecific(g_reentry_key, (void *)1);
    if (nbt_capture_inspect_stream((const nbt_dsi_c_stream *)stream, NULL, &pre) == 0) {
        if (is_input_message(&pre)) {
            now_ms = nbt_shim_monotonic_ms();
            if (!evaluate_call((const nbt_dsi_c_stream *)stream, now_ms, &dec, &gen, &diag_kind,
                               &pkt) &&
                back_kept((const nbt_dsi_c_stream *)stream, now_ms)) {
                dec = NBT_CAP_DECISION_SUPPRESS;
            }
        } else if (hide_route((nbt_dsi_c_stream *)stream, &pre)) {
            dec = NBT_CAP_DECISION_SUPPRESS;
        }
        observe_focus_events((const nbt_dsi_c_stream *)stream, &pre, dec);
    }

#if NBT_CAPTURE_OBSERVER
    (void)dec;
    g_real_fn(client, stream);
#else
    if (dec == NBT_CAP_DECISION_FORWARD) {
        g_real_fn(client, stream);
    }
#endif
    hand_key(client, (const nbt_dsi_c_stream *)stream);
    (void)pthread_setspecific(g_reentry_key, NULL);
}
