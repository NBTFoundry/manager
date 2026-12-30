// SPDX-License-Identifier: MPL-2.0
/* Host LD_PRELOAD harness exercising real preload interposition, caching,
 * clock expiry, reconnect reuse, concurrent initialization, and active suppression. */
#include "nbt/capture/back.h"
#include "nbt/capture/control.h"
#include "nbt/capture/diag.h"
#include "nbt/capture/key.h"
#include "nbt/capture/number_keys.h"

#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern void DSIClientDataResponse(void *client, void *stream);
extern uint32_t nbt_fake_dsi_base_count(void);
extern size_t nbt_fake_dsi_base_last(unsigned char *out, size_t size);
extern void (*g_reenter_hook)(void *client, void *stream);

static size_t make_rotary_stream(unsigned char *buf, nbt_dsi_c_stream *s) {
    memset(buf, 0, 64);
    buf[8] = 0x01;
    buf[11] = 0x80; /* 0x80000001 */
    unsigned char *m = buf + 16;
    m[4] = 2;
    m[8] = 1;
    m[16] = 0xE5;
    m[17] = 0x03;
    m[18] = 0x46;
    m[19] = 0x0C;
    m[20] = 0x0C;
    m[28] = 5;
    m[32 + 2] = 1;
    memset(s, 0, sizeof(*s));
    s->capacity = 64;
    s->populated = 53;
    s->read_pos = 0;
    s->buffer = buf;
    return 53;
}

/* The knob's hard key state (0xC47) with `slot` held or not: 1 BACK, 2 OPTION. */
static size_t make_hard_key_stream(unsigned char *buf, nbt_dsi_c_stream *s, unsigned slot,
                                   uint8_t held) {
    memset(buf, 0, 64);
    buf[8] = 0x01;
    buf[11] = 0x80;
    unsigned char *m = buf + 16;
    m[4] = 2;
    m[8] = 1;
    m[16] = 0xE5;
    m[17] = 0x03;
    m[18] = 0x47;
    m[19] = 0x0C;
    m[20] = 0x0C;
    m[28] = 7;
    m[32 + slot] = held;
    memset(s, 0, sizeof(*s));
    s->capacity = 64;
    s->populated = 55;
    s->read_pos = 0;
    s->buffer = buf;
    return 55;
}

static size_t make_hard_back_stream(unsigned char *buf, nbt_dsi_c_stream *s, uint8_t held) {
    return make_hard_key_stream(buf, s, 1u, held);
}

/* The favourite keys' status (0x15.0C.C02), key 3 at `value` (1 touched, 2 pressed). */
static void make_favourite_stream(unsigned char *buf, nbt_dsi_c_stream *s, uint8_t value) {
    make_hard_key_stream(buf, s, 2u, value);
    buf[16 + 16] = 0x15;
    buf[16 + 17] = 0x0C;
    buf[16 + 18] = 0x02;
}

static void write_clock(const char *path, uint64_t ms) {
    FILE *f = fopen(path, "w");
    if (f) {
        fprintf(f, "%llu\n", (unsigned long long)ms);
        fclose(f);
    }
}

static void write_live(const char *path, pid_t pid, uint64_t ms) {
    FILE *f = fopen(path, "w");
    if (f) {
        fprintf(f, "%ld %llu\n", (long)pid, (unsigned long long)ms);
        fclose(f);
    }
}

struct worker_arg {
    pthread_barrier_t *bar;
    unsigned char *client;
};

static void *concurrent_worker(void *arg) {
    struct worker_arg *w = (struct worker_arg *)arg;
    unsigned char buf[64];
    nbt_dsi_c_stream s;
    make_rotary_stream(buf, &s);
    pthread_barrier_wait(w->bar);
    for (int i = 0; i < 4; ++i) {
        DSIClientDataResponse(w->client, &s);
    }
    return NULL;
}

int main(int argc, char **argv) {
    const int expect_active = argc > 1 && strcmp(argv[1], "active") == 0;
    const char *ctrl_path = getenv("NBT_TEST_CAPTURE_CONTROL");
    const char *live_path = getenv("NBT_TEST_GUI_LIVENESS");
    const char *clock_path = getenv("NBT_TEST_CAPTURE_CLOCK_FILE");
    const char *diag_path = getenv("NBT_TEST_CAPTURE_DIAG");
    if (!ctrl_path || !live_path || !clock_path || !diag_path) {
        return 2;
    }
    write_clock(clock_path, 1000);
    nbt_capture_control ctrl;
    nbt_capture_control_init(&ctrl, getpid(), 11u, 2u, NULL);
    ctrl.state = NBT_CAPTURE_ON;
    if (nbt_capture_control_write(ctrl_path, &ctrl) != 0) {
        return 3;
    }
    write_live(live_path, getpid(), 1000);

    /* Concurrent initialization across 6 threads with MOSTSubSystem.DSYSMOSTServer client. */
    unsigned char client_most[0xE0];
    memset(client_most, 0, sizeof(client_most));
    memcpy(client_most + 0x20, "MOSTSubSystem.DSYSMOSTServer", 29);

    pthread_t th[6];
    pthread_barrier_t bar;
    pthread_barrier_init(&bar, NULL, 6);
    struct worker_arg warg = {&bar, client_most};
    for (int i = 0; i < 6; ++i) {
        pthread_create(&th[i], NULL, concurrent_worker, &warg);
    }
    for (int i = 0; i < 6; ++i) {
        pthread_join(th[i], NULL);
    }
    pthread_barrier_destroy(&bar);

    /* Verify non-destructive stream cursor: forward count depends on observer vs active. */
    uint32_t expected = expect_active ? 0u : 24u;
    if (nbt_fake_dsi_base_count() != expected) {
        fprintf(stderr, "concurrent forward count=%u expected=%u\n", nbt_fake_dsi_base_count(),
                expected);
        return 4;
    }

    /* Other client + freed/reused client must forward unchanged. */
    unsigned char raw[64];
    nbt_dsi_c_stream s;
    make_rotary_stream(raw, &s);
    memcpy(client_most + 0x20, "OtherService.Server", 20);
    DSIClientDataResponse(client_most, &s);
    if (s.read_pos != 0 || nbt_fake_dsi_base_count() != expected + 1u) {
        return 5;
    }
    /* Reconnect back to MOSTSubSystem.DSYSMOSTServer on same struct resumes classification. */
    memcpy(client_most + 0x20, "MOSTSubSystem.DSYSMOSTServer", 29);

    /* Heartbeat expiry within the 100ms cache window must fail open immediately at 2500ms! */
    write_clock(clock_path, 2450); /* live=1000 -> age=1450 < 1500, cached read at 2450 */
    DSIClientDataResponse(client_most, &s);
    if (!expect_active && nbt_fake_dsi_base_count() != expected + 2u) {
        return 6;
    }
    if (expect_active && nbt_fake_dsi_base_count() != expected + 1u) {
        return 7;
    }
    uint32_t before_expire = nbt_fake_dsi_base_count();
    write_clock(clock_path,
                2500); /* only +50ms later (<100ms cache!), age=1500 >= 1500 -> EXPIRED */
    DSIClientDataResponse(client_most, &s);
    if (nbt_fake_dsi_base_count() != before_expire + 1u) {
        fprintf(stderr, "expiry failed to forward within cache window\n");
        return 8;
    }

    /* Fresh heartbeat at 2600ms + 5s escape test (press at 2600, release at 7600 -> escape!). */
    write_clock(clock_path, 2600);
    write_live(live_path, getpid(), 2600);
    nbt_dsi_c_stream bs;
    unsigned char bbuf[64];
    make_hard_back_stream(bbuf, &bs, 1);
    uint32_t before_back = nbt_fake_dsi_base_count();
    DSIClientDataResponse(client_most, &bs);
    write_clock(clock_path, 7600);
    write_live(live_path, getpid(), 7600);
    make_hard_back_stream(bbuf, &bs, 0);
    DSIClientDataResponse(client_most, &bs);
    /* Active mode drops the release that crossed 5s AND latches generation=2 off; observer forwards
     * both. */
    if (!expect_active && nbt_fake_dsi_base_count() != before_back + 2u) {
        return 9;
    }
    if (expect_active && nbt_fake_dsi_base_count() != before_back) {
        return 10;
    }
    /* Next input with SAME generation=2 must forward even in active mode! */
    write_clock(clock_path, 7750);
    write_live(live_path, getpid(), 7750);
    DSIClientDataResponse(client_most, &s);
    if (nbt_fake_dsi_base_count() != (expect_active ? before_back + 1u : before_back + 3u)) {
        return 11;
    }
    /* Nested reentrant callback must tail-forward without deadlock/suppression. */
    uint32_t before_nest = nbt_fake_dsi_base_count();
    g_reenter_hook = DSIClientDataResponse;
    memcpy(client_most + 0x20, "OtherService.Server", 20);
    DSIClientDataResponse(client_most, &s);
    if (nbt_fake_dsi_base_count() != before_nest + 2u) {
        return 12;
    }

    /* A key for iDrive (nbt/capture/key.h): the press after the next message
     * for iDrive's MOST client, as 0xC47 then 0xC4F; the release 100 ms on. */
    {
        unsigned char last[96];
        const uint32_t base = nbt_fake_dsi_base_count();
        const uint32_t sent = expect_active ? 2u : 0u;
        /* As the plugin finds it in iDrive (plugin/hmi_key.cpp). */
        nbt_capture_press_key_fn nbt_capture_press_key;
        *(void **)&nbt_capture_press_key = dlsym(RTLD_DEFAULT, NBT_CAPTURE_KEY_SYMBOL);
        if (!nbt_capture_press_key) {
            return 18;
        }
        const int rc = nbt_capture_press_key(3u, 0u);
        memcpy(client_most + 0x20, "MOSTSubSystem.DSYSMOSTServer", 29);
        if (rc != (expect_active ? 0 : -1) || nbt_capture_press_key(3u, 9u) != -1 ||
            (expect_active && nbt_capture_press_key(3u, 0u) != -1)) {
            return 14;
        }
        write_clock(clock_path, 9000);
        unsigned char obuf[64];
        nbt_dsi_c_stream os;
        make_rotary_stream(obuf, &os);
        obuf[16 + 16] = 0xCD; /* another FBlock's status: forwarded */
        DSIClientDataResponse(client_most, &os);
        size_t n = nbt_fake_dsi_base_last(last, sizeof(last));
        if (nbt_fake_dsi_base_count() != base + 1u + sent ||
            (expect_active && (n != 56u || last[16 + 16] != 0xE5 || last[16 + 18] != 0x4F ||
                               last[48] != 1u || last[55] != 0x07))) {
            return 15;
        }
        write_clock(clock_path, 9050);
        DSIClientDataResponse(client_most, &os);
        write_clock(clock_path, 9100);
        DSIClientDataResponse(client_most, &os);
        n = nbt_fake_dsi_base_last(last, sizeof(last));
        if (nbt_fake_dsi_base_count() != base + 3u + 2u * sent ||
            (expect_active && (n != 56u || last[16 + 18] != 0x4F || last[48] != 0u))) {
            return 16;
        }
        if (expect_active && nbt_capture_press_key(3u, 0u) != 0) {
            return 17; /* free again */
        }
        write_clock(clock_path, 9200);
        DSIClientDataResponse(client_most, &os);
        write_clock(clock_path, 9300);
        DSIClientDataResponse(client_most, &os);
    }

    /* BACK kept from iDrive while an application holds it (nbt/capture/back.h),
     * the manager not capturing: as the plugin asks for it (plugin/hmi_key.cpp). */
    {
        nbt_capture_keep_back_fn keep;
        nbt_dsi_c_stream ks;
        unsigned char kbuf[64];
        uint64_t up = 7;
        *(void **)&keep = dlsym(RTLD_DEFAULT, NBT_CAPTURE_BACK_SYMBOL);
        if (!keep) {
            return 19;
        }
        ctrl.state = NBT_CAPTURE_OFF;
        if (nbt_capture_control_write(ctrl_path, &ctrl) != 0) {
            return 20;
        }
        write_clock(clock_path, 10000);
        const uint32_t base = nbt_fake_dsi_base_count();
        make_hard_back_stream(kbuf, &ks, 1);
        DSIClientDataResponse(client_most, &ks);
        make_hard_back_stream(kbuf, &ks, 0);
        DSIClientDataResponse(client_most, &ks);
        if (nbt_fake_dsi_base_count() != base + 2u) {
            return 21; /* no keep: to iDrive */
        }
        if (keep(1, NULL, &up) != (expect_active ? 0 : -1) || up != 0u) {
            return 22;
        }
        make_hard_back_stream(kbuf, &ks, 1);
        DSIClientDataResponse(client_most, &ks);
        if (nbt_fake_dsi_base_count() != base + (expect_active ? 2u : 3u) ||
            (expect_active && keep(0, NULL, &up) != 1)) {
            return 23; /* the press held; down when the keep ends */
        }
        write_clock(clock_path, 10100);
        make_hard_back_stream(kbuf, &ks, 0);
        DSIClientDataResponse(client_most, &ks);
        if (nbt_fake_dsi_base_count() != base + (expect_active ? 3u : 4u) ||
            (expect_active && (keep(0, NULL, &up) != 0 || up != 10100u))) {
            return 24; /* the knob's release goes through */
        }
        keep(0, NULL, &up);
    }

    /* BACK and OPTION kept (NBT_CAPTURE_KEYS_SYMBOL), as a plugin of 0.40.2 or
     * later asks for them; the BACK-only call above keeps OPTION for iDrive. */
    {
        nbt_capture_keep_keys_fn keep;
        nbt_dsi_c_stream ks;
        unsigned char kbuf[64];
        uint64_t up = 7;
        *(void **)&keep = dlsym(RTLD_DEFAULT, NBT_CAPTURE_KEYS_SYMBOL);
        if (!keep) {
            return 25;
        }
        write_clock(clock_path, 11000);
        const uint32_t base = nbt_fake_dsi_base_count();
        make_hard_key_stream(kbuf, &ks, 2u, 1);
        DSIClientDataResponse(client_most, &ks);
        make_hard_key_stream(kbuf, &ks, 2u, 0);
        DSIClientDataResponse(client_most, &ks);
        if (nbt_fake_dsi_base_count() != base + 2u) {
            return 26; /* no keep: OPTION to iDrive */
        }
        if (keep(1, NULL, &up) != (expect_active ? 0 : -1)) {
            return 27;
        }
        make_hard_key_stream(kbuf, &ks, 2u, 1);
        DSIClientDataResponse(client_most, &ks);
        DSIClientDataResponse(client_most, &ks);
        if (nbt_fake_dsi_base_count() != base + (expect_active ? 2u : 4u)) {
            return 28; /* the press and its repeat held */
        }
        make_hard_key_stream(kbuf, &ks, 2u, 0);
        DSIClientDataResponse(client_most, &ks);
        if (nbt_fake_dsi_base_count() != base + (expect_active ? 3u : 5u)) {
            return 29; /* the knob's release goes through */
        }
        make_hard_back_stream(kbuf, &ks, 1);
        DSIClientDataResponse(client_most, &ks);
        if (nbt_fake_dsi_base_count() != base + (expect_active ? 3u : 6u) ||
            (expect_active && keep(0, NULL, &up) != 1)) {
            return 30; /* BACK kept too */
        }
        make_hard_back_stream(kbuf, &ks, 0);
        DSIClientDataResponse(client_most, &ks);
    }

    /* The knob kept too (NBT_CAPTURE_KNOB_SYMBOL): an application shown over
     * iDrive's own screen. MENU stays iDrive's; a keep not renewed ends. */
    {
        nbt_capture_keep_knob_fn keep;
        nbt_dsi_c_stream ks;
        unsigned char kbuf[64];
        *(void **)&keep = dlsym(RTLD_DEFAULT, NBT_CAPTURE_KNOB_SYMBOL);
        if (!keep) {
            return 40;
        }
        write_clock(clock_path, 12000);
        uint32_t count = nbt_fake_dsi_base_count();
        make_rotary_stream(kbuf, &ks);
        DSIClientDataResponse(client_most, &ks);
        if (nbt_fake_dsi_base_count() != ++count) {
            return 41; /* no keep: to iDrive */
        }
        if (keep(1) != (expect_active ? 0 : -1)) {
            return 42;
        }
        DSIClientDataResponse(client_most, &ks);
        count += expect_active ? 0u : 1u;
        if (nbt_fake_dsi_base_count() != count) {
            return 43;
        }
        make_hard_key_stream(kbuf, &ks, 0u, 1);
        DSIClientDataResponse(client_most, &ks);
        make_hard_key_stream(kbuf, &ks, 0u, 0);
        DSIClientDataResponse(client_most, &ks);
        count += 2u;
        if (nbt_fake_dsi_base_count() != count) {
            return 44; /* MENU, the driver's way out */
        }
        write_clock(clock_path, 12000 + NBT_CAPTURE_BACK_KEEP_MS);
        make_rotary_stream(kbuf, &ks);
        DSIClientDataResponse(client_most, &ks);
        if (nbt_fake_dsi_base_count() != ++count) {
            return 45; /* not renewed */
        }
        if (keep(1) != (expect_active ? 0 : -1) || keep(0) != (expect_active ? 0 : -1)) {
            return 46;
        }
        DSIClientDataResponse(client_most, &ks);
        if (nbt_fake_dsi_base_count() != ++count) {
            return 47;
        }
    }

    /* The number keys: the manager's while it captures, iDrive's while an
     * application that leaves them to it is shown (nbt/capture/number_keys.h).
     * Everything else stays held, and a press stays where it went. */
    const char *keys_path = getenv("NBT_TEST_NUMBER_KEYS");
    if (keys_path) { /* a run that names its note: never the unit's own */
        nbt_dsi_c_stream fs;
        unsigned char fbuf[64];
        nbt_capture_control_init(&ctrl, getpid(), 11u, 9u, NULL);
        ctrl.state = NBT_CAPTURE_ON;
        write_clock(clock_path, 20000);
        write_live(live_path, getpid(), 20000);
        if (nbt_capture_control_write(ctrl_path, &ctrl) != 0) {
            return 32;
        }
        static const uint8_t press[] = {1, 2, 1, 0};
        uint32_t count = nbt_fake_dsi_base_count();
        for (int step = 0; step < 6; ++step) {
            /* 0 no note, 1 noted, 2 the note gone after the touch, 3 noted
             * after the touch, 4 a holder that died, 5 noted again. */
            const int noted = step == 1 || step == 2 || step == 5;
            const int idrive = !expect_active || noted;
            (void)unlink(keys_path);
            if (noted && nbt_number_keys_write(keys_path, getpid()) != 0) {
                return 33;
            }
            if (step == 4 && nbt_number_keys_write(keys_path, 0x7ffffff0) != 0) {
                return 33;
            }
            for (size_t i = 0; i < sizeof(press); ++i) {
                make_favourite_stream(fbuf, &fs, press[i]);
                DSIClientDataResponse(client_most, &fs);
                count += idrive ? 1u : 0u;
                if (nbt_fake_dsi_base_count() != count) {
                    fprintf(stderr, "number keys, step %d message %u: %u forwarded, not %u\n", step,
                            (unsigned)i, nbt_fake_dsi_base_count(), count);
                    return 34;
                }
                if (i == 0 && step == 2) {
                    (void)unlink(keys_path);
                } else if (i == 0 && step == 3 && nbt_number_keys_write(keys_path, getpid()) != 0) {
                    return 33;
                }
            }
        }
        make_rotary_stream(fbuf, &fs); /* the knob stays the application's */
        DSIClientDataResponse(client_most, &fs);
        if (nbt_fake_dsi_base_count() != count + (expect_active ? 0u : 1u)) {
            return 35;
        }
        /* The ring says what each message of the last press was (key 3 touched,
         * pressed, touched, released), and of the one that reached iDrive that
         * a favourite was pressed: the plugin sends the manager aside for it. */
        {
            static const uint8_t detail[] = {0x31, 0x32, 0x31, 0x00};
            static const uint8_t native[] = {NBT_CAPTURE_NATIVE_PLAIN, NBT_CAPTURE_NATIVE_FAVOURITE,
                                             NBT_CAPTURE_NATIVE_PLAIN, NBT_CAPTURE_NATIVE_PLAIN};
            nbt_capture_diag_shm ring;
            uint32_t seq, seen = 0;
            /* No ring: another process than iDrive (the end says so, 13). */
            const int ring_read = nbt_capture_diag_read(diag_path, &ring) == 0;
            if (ring_read && ring.write_seq < 9u) {
                return 36;
            }
            /* Per message a forwarded record then the native key's; the knob's last. */
            for (seq = ring.write_seq - 8u; ring_read && seq < ring.write_seq; ++seq) {
                const nbt_capture_diag_slot *slot = &ring.slots[seq % NBT_CAPTURE_DIAG_SLOTS];
                const uint32_t at = seen / 2u;
                const int forwarded = seen % 2u == 0u;
                if (slot->seq != seq || slot->fblock != 0x15 || slot->fkt != 0x0C02 ||
                    slot->kind !=
                        (forwarded ? NBT_CAPTURE_DIAG_OBSERVE : NBT_CAPTURE_DIAG_NATIVE_KEY) ||
                    slot->detail != (forwarded ? detail[at] : native[at])) {
                    fprintf(stderr, "number keys, record %u: kind %u detail 0x%02x\n", seen,
                            (unsigned)slot->kind, (unsigned)slot->detail);
                    return 37;
                }
                ++seen;
            }
        }
        (void)unlink(keys_path);
    }

    nbt_capture_diag_shm snap;
    if (nbt_capture_diag_read(diag_path, &snap) != 0 ||
        snap.observer_mode != (expect_active ? 0u : 1u) || snap.write_seq < 3u) {
        return 13;
    }
    puts("capture-shim-test: OK");
    return 0;
}
