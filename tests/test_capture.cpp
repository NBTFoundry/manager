// SPDX-License-Identifier: MPL-2.0
/* Unit tests for input-capture control record, classifier, 5s escape, and diag ring. */
#include "../plugin/hmi_key.hpp"
#include "nbt/capture/back.h"
#include "nbt/capture/classifier.h"
#include "nbt/capture/control.h"
#include "nbt/capture/diag.h"
#include "nbt/capture/key.h"
#include "nbt/capture/number_keys.h"
#include "nbt/capture/route.h"
#include "nbt/ccs.h"
#include "nbt/gui/capture_watch.hpp"
#include "nbt/process/hmi_environment.hpp"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                        \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

static size_t build_dsi_most(unsigned char *out, uint32_t hdr2, uint32_t tx_type, uint32_t vtag,
                             uint32_t vval, uint8_t fblock, uint8_t inst, uint16_t fkt, uint8_t op,
                             const unsigned char *data, uint32_t data_len) {
    memset(out, 0, 48 + data_len);
    out[8] = (unsigned char)hdr2;
    out[9] = (unsigned char)(hdr2 >> 8);
    out[10] = (unsigned char)(hdr2 >> 16);
    out[11] = (unsigned char)(hdr2 >> 24);
    unsigned char *m = out + 16;
    m[0] = (unsigned char)tx_type;
    m[4] = (unsigned char)vtag;
    m[8] = (unsigned char)vval;
    m[16] = fblock;
    m[17] = inst;
    m[18] = (unsigned char)fkt;
    m[19] = (unsigned char)(fkt >> 8);
    m[20] = op;
    m[28] = (unsigned char)data_len;
    m[29] = (unsigned char)(data_len >> 8);
    if (data_len && data) {
        memcpy(m + 32, data, data_len);
    }
    return 48 + data_len;
}

static int test_control_format_parse_and_shmem(void) {
    nbt_ccs_config ccs;
    nbt_ccs_defaults(&ccs);
    ccs.knob_instance = 0x05;
    ccs.knob_back_slot = 3;
    nbt_capture_control c, parsed;
    nbt_capture_control_init(&c, 1234, 99u, 7u, &ccs);
    c.state = NBT_CAPTURE_ON;
    c.watchdog_ms = 1000u;
    c.escape_enabled = 0;

    char buf[NBT_CAPTURE_CONTROL_MAX];
    const int n = nbt_capture_control_format(&c, buf, sizeof(buf));
    CHECK(n > 0);
    CHECK(nbt_capture_control_parse(buf, (size_t)n, &parsed) == 0);
    CHECK(parsed.gui_pid == 1234 && parsed.session_id == 99u && parsed.generation == 7u);
    CHECK(parsed.state == NBT_CAPTURE_ON && parsed.knob_instance == 0x05 &&
          parsed.knob_back_slot == 3 && parsed.watchdog_ms == 1000u && parsed.escape_enabled == 0);

    /* Reject malformed / truncated / leading-zero / trailing bytes. */
    CHECK(nbt_capture_control_parse(buf, (size_t)n - 1, &parsed) != 0);
    char dup[NBT_CAPTURE_CONTROL_MAX];
    memcpy(dup, buf, (size_t)n + 1);
    dup[n - 1] = 'x';
    CHECK(nbt_capture_control_parse(dup, (size_t)n, &parsed) != 0);
    CHECK(nbt_capture_control_parse("v1 pid=01 sid=1 gen=1 st=0 k=03 c=01 inst=01,03 kb=1 cb=1 "
                                    "wd=1500 esc=1\n",
                                    61, &parsed) != 0);

    char dir[] = "/tmp/nbt-cap-XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    char ctrl_path[256], sym_path[256], live_path[256];
    snprintf(ctrl_path, sizeof(ctrl_path), "%s/ctrl", dir);
    snprintf(sym_path, sizeof(sym_path), "%s/sym", dir);
    snprintf(live_path, sizeof(live_path), "%s/live", dir);
    CHECK(nbt_capture_control_write(ctrl_path, &c) == 0);
    memset(&parsed, 0, sizeof(parsed));
    CHECK(nbt_capture_control_read(ctrl_path, &parsed) == 0);
    CHECK(parsed.generation == 7u && parsed.watchdog_ms == 1000u);

    /* Symlink and world-writable files must be rejected. */
    CHECK(symlink(ctrl_path, sym_path) == 0);
    CHECK(nbt_capture_control_read(sym_path, &parsed) != 0);
    CHECK(chmod(ctrl_path, 0622) == 0);
    CHECK(nbt_capture_control_read(ctrl_path, &parsed) != 0);

    FILE *lf = fopen(live_path, "w");
    CHECK(lf != NULL);
    fprintf(lf, "1234 50000\n");
    fclose(lf);
    CHECK(chmod(live_path, 0600) == 0);
    uint64_t ts = 0;
    CHECK(nbt_capture_liveness_read(live_path, 1234, &ts) == 0 && ts == 50000u);
    CHECK(nbt_capture_liveness_read(live_path, 9999, &ts) != 0);

    unlink(ctrl_path);
    unlink(sym_path);
    unlink(live_path);
    rmdir(dir);
    return 0;
}

static int test_classifier_and_escape(void) {
    nbt_capture_control ctrl;
    nbt_capture_control_init(&ctrl, 42, 10u, 5u, NULL);
    ctrl.state = NBT_CAPTURE_ON;

    unsigned char raw[128];
    unsigned char rot[5] = {0, 0, 1, 0, 0};
    size_t len = build_dsi_most(raw, 0x80000001u, 0, 2, 1, 0xE5, 0x03, 0x0C46, 0x0C, rot, 5);
    nbt_dsi_c_stream stream;
    memset(&stream, 0, sizeof(stream));
    stream.capacity = (uint32_t)len;
    stream.populated = (uint32_t)len;
    stream.buffer = raw;

    nbt_capture_packet pkt;
    CHECK(nbt_capture_inspect_stream(&stream, &ctrl, &pkt) == 0 && pkt.is_candidate &&
          !pkt.has_hard_back);

    /* Segmented, error, and unrelated messages must NOT become candidates. */
    stream.flags = 1u;
    CHECK(nbt_capture_inspect_stream(&stream, &ctrl, &pkt) == 0 && !pkt.is_candidate);
    stream.flags = 0u;
    size_t seg_len = build_dsi_most(raw, 0x80000001u, 1, 2, 19, 0xE5, 0x03, 0x0C46, 0x0C, rot, 5);
    stream.populated = (uint32_t)seg_len;
    CHECK(nbt_capture_inspect_stream(&stream, &ctrl, &pkt) == 0 && !pkt.is_candidate);
    size_t other_fkt = build_dsi_most(raw, 0x80000001u, 0, 2, 1, 0xE5, 0x03, 0x0C48, 0x0C, rot, 5);
    stream.populated = (uint32_t)other_fkt;
    CHECK(nbt_capture_inspect_stream(&stream, &ctrl, &pkt) == 0 && !pkt.is_candidate);

    /* Favourite keys (centre stack 0x15 C02), any instance, press and release:
     * held. Its volume button (C01) and the master volume (0x20) are not. */
    unsigned char fav[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    stream.capacity = (uint32_t)sizeof(raw);
    stream.populated =
        (uint32_t)build_dsi_most(raw, 0x80000001u, 0, 2, 1, 0x15, 0x07, 0x0C02, 0x0C, fav, 8);
    CHECK(nbt_capture_inspect_stream(&stream, &ctrl, &pkt) == 0 && pkt.is_candidate &&
          !pkt.has_hard_back);
    fav[2] = 1;
    stream.populated =
        (uint32_t)build_dsi_most(raw, 0x80000001u, 0, 2, 1, 0x15, 0x01, 0x0C02, 0x0C, fav, 8);
    CHECK(nbt_capture_inspect_stream(&stream, &ctrl, &pkt) == 0 && pkt.is_candidate);
    stream.populated =
        (uint32_t)build_dsi_most(raw, 0x80000001u, 0, 2, 1, 0x15, 0x01, 0x0C01, 0x0C, fav, 8);
    CHECK(nbt_capture_inspect_stream(&stream, &ctrl, &pkt) == 0 && !pkt.is_candidate);
    stream.populated =
        (uint32_t)build_dsi_most(raw, 0x80000001u, 0, 2, 1, 0x15, 0x01, 0x0C02, 0x01, fav, 8);
    CHECK(nbt_capture_inspect_stream(&stream, &ctrl, &pkt) == 0 && !pkt.is_candidate);
    stream.populated =
        (uint32_t)build_dsi_most(raw, 0x80000001u, 0, 2, 1, 0x20, 0x01, 0x0C08, 0x0C, fav, 8);
    CHECK(nbt_capture_inspect_stream(&stream, &ctrl, &pkt) == 0 && !pkt.is_candidate);

    /* Tilt-left on 0xC46 is NOT hard BACK; only slot 1 on 0xC47/0xC4F is. */
    unsigned char tilt_left[5] = {0, 0, 0, 0, 10};
    stream.populated =
        (uint32_t)build_dsi_most(raw, 0x80000001u, 0, 2, 1, 0xE5, 0x03, 0x0C46, 0x0C, tilt_left, 5);
    nbt_capture_escape_state esc;
    nbt_capture_escape_init(&esc);
    CHECK(nbt_capture_inspect_stream(&stream, &ctrl, &pkt) == 0 && pkt.is_candidate &&
          !pkt.has_hard_back);
    CHECK(nbt_capture_evaluate(&pkt, &ctrl, 1, 0, 1000, &esc) == NBT_CAP_DECISION_SUPPRESS);
    CHECK(nbt_capture_evaluate(&pkt, &ctrl, 1, 0, 7000, &esc) == NBT_CAP_DECISION_SUPPRESS);

    /* Hard BACK press at 8000ms, then release at 13000ms -> release triggers escape! */
    unsigned char back_down[7] = {0, 1, 0, 0, 0, 0, 0};
    unsigned char back_up[7] = {0};
    stream.capacity = (uint32_t)sizeof(raw);
    stream.populated =
        (uint32_t)build_dsi_most(raw, 0x80000001u, 0, 2, 1, 0xE5, 0x03, 0x0C47, 0x0C, back_down, 7);
    CHECK(nbt_capture_inspect_stream(&stream, &ctrl, &pkt) == 0 && pkt.has_hard_back &&
          pkt.hard_back_held);
    CHECK(nbt_capture_evaluate(&pkt, &ctrl, 1, 1, 8000, &esc) == NBT_CAP_DECISION_FORWARD);
    CHECK(nbt_capture_evaluate(&pkt, &ctrl, 1, 0, 8000, &esc) == NBT_CAP_DECISION_SUPPRESS);
    stream.populated =
        (uint32_t)build_dsi_most(raw, 0x80000001u, 0, 2, 1, 0xE5, 0x03, 0x0C47, 0x0C, back_up, 7);
    CHECK(nbt_capture_inspect_stream(&stream, &ctrl, &pkt) == 0 && pkt.has_hard_back &&
          !pkt.hard_back_held);
    CHECK(nbt_capture_evaluate(&pkt, &ctrl, 1, 0, 13000, &esc) == NBT_CAP_DECISION_ESCAPE);
    CHECK(esc.held_ms == 5000u); /* the escape record's "BACK held 5.0 s" */

    /* Generation replay (gen <= 5) stays latched off; new generation (6) re-enables. */
    CHECK(nbt_capture_evaluate(&pkt, &ctrl, 1, 0, 14000, &esc) == NBT_CAP_DECISION_FORWARD);
    ctrl.generation = 4u;
    CHECK(nbt_capture_evaluate(&pkt, &ctrl, 1, 0, 14100, &esc) == NBT_CAP_DECISION_FORWARD);
    ctrl.generation = 6u;
    CHECK(nbt_capture_evaluate(&pkt, &ctrl, 1, 0, 14200, &esc) == NBT_CAP_DECISION_SUPPRESS);

    /* A BACK hold begun in generation 6 whose release went by uncaptured: the
     * first message of generation 7, 10 s later, is held, not an escape (car,
     * 2026-11-18: a knob push escaped and OPTION then reached iDrive). */
    stream.populated =
        (uint32_t)build_dsi_most(raw, 0x80000001u, 0, 2, 1, 0xE5, 0x03, 0x0C47, 0x0C, back_down, 7);
    CHECK(nbt_capture_inspect_stream(&stream, &ctrl, &pkt) == 0 && pkt.hard_back_held);
    CHECK(nbt_capture_evaluate(&pkt, &ctrl, 1, 0, 15000, &esc) == NBT_CAP_DECISION_SUPPRESS);
    ctrl.generation = 7u;
    stream.populated =
        (uint32_t)build_dsi_most(raw, 0x80000001u, 0, 2, 1, 0xE5, 0x03, 0x0C46, 0x0C, tilt_left, 5);
    CHECK(nbt_capture_inspect_stream(&stream, &ctrl, &pkt) == 0);
    esc.dropped = 0;
    CHECK(nbt_capture_evaluate(&pkt, &ctrl, 1, 0, 25000, &esc) == NBT_CAP_DECISION_SUPPRESS);
    /* ... and the dropped hold is reported for the record, with its age. */
    CHECK(esc.dropped && esc.dropped_generation == 6u && esc.held_ms == 10000u);

    /* escape_enabled = 0 (during active install) ignores 5s hold. */
    ctrl.escape_enabled = 0;
    stream.capacity = (uint32_t)sizeof(raw);
    stream.populated =
        (uint32_t)build_dsi_most(raw, 0x80000001u, 0, 2, 1, 0xE5, 0x03, 0x0C47, 0x0C, back_down, 7);
    CHECK(nbt_capture_inspect_stream(&stream, &ctrl, &pkt) == 0);
    CHECK(nbt_capture_evaluate(&pkt, &ctrl, 1, 0, 20000, &esc) == NBT_CAP_DECISION_SUPPRESS);
    CHECK(nbt_capture_evaluate(&pkt, &ctrl, 1, 0, 27000, &esc) == NBT_CAP_DECISION_SUPPRESS);

    /* Hard vs tilt separation in nbt_ccs_back_key_held */
    nbt_ccs ccs_state;
    nbt_ccs_init(&ccs_state, NULL);
    nbt_input out[16];
    nbt_ccs_feed(&ccs_state, 0xE5, 0x03, 0x0C46, 0x0C, tilt_left, 5, out, 16);
    CHECK(nbt_ccs_back_held(&ccs_state) == 1 && nbt_ccs_back_key_held(&ccs_state) == 0);
    nbt_ccs_feed(&ccs_state, 0xE5, 0x03, 0x0C47, 0x0C, back_down, 7, out, 16);
    CHECK(nbt_ccs_back_key_held(&ccs_state) == 1);
    return 0;
}

/* The GUI's note: escaped for its generation only, observer, or no live shim. */
static int test_capture_watch(void) {
    using nbt::gui::CaptureWatch;
    nbt_capture_diag_shm snap;
    memset(&snap, 0, sizeof(snap));
    snap.magic = NBT_CAPTURE_DIAG_MAGIC;
    snap.version = NBT_CAPTURE_DIAG_VERSION;
    snap.pid = 1;
    snap.slots[3].seq = snap.slots[3].seq_end = 3;
    snap.slots[3].kind = NBT_CAPTURE_DIAG_ESCAPE;
    snap.slots[3].generation = 41;
    CHECK(CaptureWatch::classify(&snap, 42, true) == CaptureWatch::Blocking);
    CHECK(CaptureWatch::classify(&snap, 41, true) == CaptureWatch::Escaped);
    snap.slots[3].seq_end = 2; /* torn slot: not read */
    CHECK(CaptureWatch::classify(&snap, 41, true) == CaptureWatch::Blocking);
    CHECK(CaptureWatch::classify(&snap, 41, false) == CaptureWatch::NotLoaded);
    CHECK(CaptureWatch::classify(NULL, 41, true) == CaptureWatch::NotLoaded);
    snap.observer_mode = 1;
    CHECK(CaptureWatch::classify(&snap, 41, true) == CaptureWatch::Observer);
    CaptureWatch watch;
    CHECK(!watch.poll(NULL, 41, true, 0) && !watch.note()[0]); /* not watched */
    return 0;
}

static uint32_t g_seen = 0;
static void count_slot(const nbt_capture_diag_slot *slot, void *) {
    if (slot->kind == NBT_CAPTURE_DIAG_OBSERVE) {
        ++g_seen;
    }
}

static int test_diag_ring_overrun(void) {
    nbt_capture_diag_shm shm;
    memset(&shm, 0, sizeof(shm));
    shm.magic = NBT_CAPTURE_DIAG_MAGIC;
    shm.version = NBT_CAPTURE_DIAG_VERSION;
    shm.observer_mode = 1;
    shm.pid = 77;
    for (uint32_t seq = 1; seq <= NBT_CAPTURE_DIAG_SLOTS + 5u; ++seq) {
        nbt_capture_diag_slot *s = &shm.slots[seq % NBT_CAPTURE_DIAG_SLOTS];
        s->seq = seq;
        s->seq_end = seq;
        s->kind = NBT_CAPTURE_DIAG_OBSERVE;
        s->timestamp_ms = 1000u + seq;
    }
    shm.write_seq = NBT_CAPTURE_DIAG_SLOTS + 5u;
    uint32_t cursor = 0, missed = 0;
    nbt_capture_diag_drain(&shm, &cursor, &missed, count_slot, NULL);
    CHECK(missed == 5u && g_seen == NBT_CAPTURE_DIAG_SLOTS &&
          cursor == NBT_CAPTURE_DIAG_SLOTS + 5u);
    return 0;
}

/* The hidden audio connection: its note, and ConnectionMaster's table without it. */
static int test_route_note_and_table(void) {
    char text[64];
    int32_t pid = 0;
    uint16_t conn = 0;
    const int n = nbt_capture_route_format(4242, 0x1d0, text, sizeof(text));
    CHECK(n > 0 && !strcmp(text, "NBTROUTE1 4242 1d0\n"));
    CHECK(nbt_capture_route_parse(text, (size_t)n, &pid, &conn) == 0 && pid == 4242 &&
          conn == 0x1d0);
    static const char *const bad[] = {
        "NBTROUTE1 4242 1d0",     "NBTROUTE1 0 1d0\n",     "NBTROUTE1 4242 0\n",
        "NBTROUTE1 4242 1D0\n",   "NBTROUTE1 4242 1d0 \n", "NBTROUTE2 4242 1d0\n",
        "NBTROUTE1 4242 12345\n", "NBTROUTE1 -1 1d0\n",    "NBTROUTE1 99999999999 1d0\n",
        "NBTROUTE1 042 1d0\n",    "NBTROUTE1 42 01d0\n"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        CHECK(nbt_capture_route_parse(bad[i], strlen(bad[i]), &pid, &conn) != 0);
    }
    CHECK(nbt_capture_route_format(0, 0x1d0, text, sizeof(text)) < 0 &&
          nbt_capture_route_format(1, 0, text, sizeof(text)) < 0 &&
          nbt_capture_route_format(4242, 0x1d0, text, 8) < 0);
    char path[] = "/tmp/nbt-route-XXXXXX";
    const int fd = mkstemp(path);
    CHECK(fd >= 0 && write(fd, "NBTROUTE1 77 b8\n", 16) == 16 && close(fd) == 0);
    CHECK(nbt_capture_route_read(path, &pid, &conn) == 0 && pid == 77 && conn == 0xb8);
    CHECK(chmod(path, 0666) == 0 && nbt_capture_route_read(path, &pid, &conn) != 0);
    CHECK(unlink(path) == 0 && nbt_capture_route_read(path, &pid, &conn) != 0);

    /* The car's table with the media connection built (2026-11-27): the phone's
     * reference channel 0x1c1, then 0x1d0. */
    unsigned char buf[160];
    const unsigned char both[] = {0, 0, 0x01, 0xC1, 0x00, 0x01, 0xD0, 0x00};
    size_t len = build_dsi_most(buf, 0x80000001u, 0, 2, 1, 0x03, 0x00, 0x0C03, 0x0C, both, 8);
    unsigned char before[160];
    memcpy(before, buf, len);
    /* Reported only, not a byte changed (the observer build). */
    CHECK(nbt_capture_table_hide(buf, len, 0x1d0, 0, 0) == NBT_CAPTURE_TABLE_REWRITTEN &&
          !memcmp(buf, before, len));
    CHECK(nbt_capture_table_hide(buf, len, 0x1d0, 0, 1) == NBT_CAPTURE_TABLE_REWRITTEN);
    const unsigned char one[] = {0, 0, 0x01, 0xC1, 0x00, 0, 0, 0};
    CHECK(buf[16 + 28] == 5 && !memcmp(buf + 48, one, 8) && !memcmp(buf, before, 16 + 28));
    /* Now as iDrive knew it before: nothing left to take out. */
    CHECK(nbt_capture_table_hide(buf, len, 0x1d0, 0, 1) == NBT_CAPTURE_TABLE_NONE);
    /* Rows on both sides stay in order; a table of that connection alone is empty. */
    const unsigned char three[] = {0,    0,    0x01, 0xD0, 0x00, 0x00, 0x05,
                                   0x01, 0x01, 0xD0, 0x02, 0x01, 0xC1, 0x00};
    len = build_dsi_most(buf, 0x80000001u, 0, 2, 1, 0x03, 0x00, 0x0C03, 0x0C, three, 14);
    CHECK(nbt_capture_table_hide(buf, len, 0x1d0, 0, 1) == NBT_CAPTURE_TABLE_REWRITTEN);
    const unsigned char two[] = {0, 0, 0x00, 0x05, 0x01, 0x01, 0xC1, 0x00, 0, 0, 0, 0, 0, 0};
    CHECK(buf[16 + 28] == 8 && !memcmp(buf + 48, two, 14));
    const unsigned char alone[] = {0, 0, 0x01, 0xD0, 0x00};
    len = build_dsi_most(buf, 0x80000001u, 0, 2, 1, 0x03, 0x00, 0x0C03, 0x0C, alone, 5);
    CHECK(nbt_capture_table_hide(buf, len, 0x1d0, 0, 1) == NBT_CAPTURE_TABLE_REWRITTEN &&
          buf[16 + 28] == 2);
    /* A row sent alone (position 2): held when it is that connection's. */
    const unsigned char row[] = {2, 0, 0x01, 0xD0, 0x00};
    len = build_dsi_most(buf, 0x80000001u, 0, 2, 1, 0x03, 0x00, 0x0C03, 0x0C, row, 5);
    memcpy(before, buf, len);
    CHECK(nbt_capture_table_hide(buf, len, 0x1d0, 0, 1) == NBT_CAPTURE_TABLE_ROW &&
          !memcmp(buf, before, len));
    CHECK(nbt_capture_table_hide(buf, len, 0x1c1, 0, 1) == NBT_CAPTURE_TABLE_NONE);
    /* Everything else goes by untouched: another function, operation, FBlock or
     * client message, a length that is no table, more rows than iDrive reads,
     * a length beyond the stream. */
    struct {
        uint32_t hdr2, vval;
        uint8_t fblock;
        uint16_t fkt;
        uint8_t op;
        uint32_t data_len;
    } const other[] = {
        {0x80000001u, 1, 0x03, 0x0C02, 0x0C, 8}, {0x80000001u, 1, 0x03, 0x0C03, 0x01, 8},
        {0x80000001u, 1, 0x20, 0x0C03, 0x0C, 8}, {0x80000002u, 1, 0x03, 0x0C03, 0x0C, 8},
        {0x80000001u, 5, 0x03, 0x0C03, 0x0C, 8}, {0x80000001u, 1, 0x03, 0x0C03, 0x0C, 7},
        {0x80000001u, 1, 0x03, 0x0C03, 0x0C, 2}};
    for (size_t i = 0; i < sizeof(other) / sizeof(other[0]); ++i) {
        len = build_dsi_most(buf, other[i].hdr2, 0, 2, other[i].vval, other[i].fblock, 0x00,
                             other[i].fkt, other[i].op, both, other[i].data_len);
        memcpy(before, buf, len);
        CHECK(nbt_capture_table_hide(buf, len, 0x1d0, 0, 1) == NBT_CAPTURE_TABLE_NONE &&
              !memcmp(buf, before, len));
    }
    unsigned char many[2 + 21 * 3];
    memset(many, 0, sizeof(many));
    for (size_t r = 0; r < 21; ++r) {
        many[2 + 3 * r] = 0x01;
        many[3 + 3 * r] = 0xD0;
    }
    len = build_dsi_most(buf, 0x80000001u, 0, 2, 1, 0x03, 0x00, 0x0C03, 0x0C, many, sizeof(many));
    CHECK(nbt_capture_table_hide(buf, len, 0x1d0, 0, 1) == NBT_CAPTURE_TABLE_NONE);
    len = build_dsi_most(buf, 0x80000001u, 0, 2, 1, 0x03, 0x00, 0x0C03, 0x0C, both, 8);
    CHECK(nbt_capture_table_hide(buf, len - 1, 0x1d0, 0, 1) == NBT_CAPTURE_TABLE_NONE &&
          nbt_capture_table_hide(buf, 40, 0x1d0, 0, 1) == NBT_CAPTURE_TABLE_NONE &&
          nbt_capture_table_hide(NULL, len, 0x1d0, 0, 1) == NBT_CAPTURE_TABLE_NONE &&
          nbt_capture_table_hide(buf, len, 0, 0, 1) == NBT_CAPTURE_TABLE_NONE);
    return 0;
}

/* The capture shim between the car's connection table and iDrive while the
 * media connection 0x1d0 is hidden: each whole table as a DSI message, and the
 * table iDrive then reads (kept from the last one when a message is held). */
struct IdriveTable {
    nbt_capture_told told;
    std::vector<uint16_t> reads;
    bool held;
    IdriveTable() : held(false) {
        memset(&told, 0, sizeof(told));
    }
    void send(const std::vector<uint16_t> &rows, uint16_t conn) {
        std::vector<unsigned char> payload(2, 0);
        for (size_t i = 0; i < rows.size(); ++i) {
            payload.push_back(static_cast<unsigned char>(rows[i] >> 8));
            payload.push_back(static_cast<unsigned char>(rows[i]));
            payload.push_back(0);
        }
        unsigned char buf[160];
        const size_t len = build_dsi_most(buf, 0x80000001u, 0, 2, 1, 0x03, 0x00, 0x0C03, 0x0C,
                                          &payload[0], static_cast<uint32_t>(payload.size()));
        nbt_capture_table table;
        memset(&table, 0, sizeof(table));
        uint16_t instead = 0;
        (void)nbt_capture_table_rows(buf, len, &table);
        held = nbt_capture_table_tell(&table, conn, &told, &instead) != 0;
        if (held) {
            return;
        }
        (void)nbt_capture_table_hide(buf, len, conn, instead, 1);
        reads.clear();
        for (size_t at = 50; at + 3 <= 48u + buf[16 + 28]; at += 3) {
            reads.push_back(static_cast<uint16_t>(buf[at] << 8 | buf[at + 1]));
        }
    }
};
typedef std::vector<uint16_t> Rows;
static Rows rows_of(uint16_t a, uint16_t b = 0, uint16_t c = 0, uint16_t d = 0) {
    const uint16_t all[] = {a, b, c, d};
    Rows rows;
    for (size_t i = 0; i < 4 && all[i]; ++i) {
        rows.push_back(all[i]);
    }
    return rows;
}
/* iDrive never reads that the driver's source left for the hidden connection,
 * nor that it came back (car, 0.31.2). */
static int test_table_told() {
    IdriveTable idrive;
    /* Bluetooth playing: forwarded as it is. */
    idrive.send(rows_of(0x1c1, 0xc7), 0);
    CHECK(!idrive.held && idrive.reads == rows_of(0x1c1, 0xc7));
    /* Ours next to it, then in its place, then nothing at all, then ours. */
    idrive.send(rows_of(0x1c1, 0xc7, 0x1d0), 0x1d0);
    CHECK(idrive.reads == rows_of(0x1c1, 0xc7));
    idrive.send(rows_of(0x1c1, 0x1d0), 0x1d0);
    CHECK(idrive.held && idrive.reads == rows_of(0x1c1, 0xc7));
    idrive.send(rows_of(0x1c1), 0x1d0);
    CHECK(idrive.held);
    idrive.send(rows_of(0x1c1, 0x1d0), 0x1d0);
    CHECK(idrive.held);
    /* Released, the driver's source built again: as iDrive knew it. */
    idrive.send(rows_of(0x1c1), 0x1d0);
    CHECK(idrive.held);
    idrive.send(rows_of(0x1c1, 0xc7), 0x1d0);
    CHECK(!idrive.held && idrive.reads == rows_of(0x1c1, 0xc7));
    /* The driver chose another source meanwhile, ours gone or not yet. */
    idrive.send(rows_of(0x1c1, 0x1d0), 0x1d0);
    idrive.send(rows_of(0x1c1, 0x1d0, 0x68), 0x1d0);
    CHECK(!idrive.held && idrive.reads == rows_of(0x1c1, 0x68));
    idrive.send(rows_of(0x1c1, 0x1d0), 0x1d0);
    CHECK(idrive.held);
    idrive.send(rows_of(0x1c1, 0xbe), 0x1d0);
    CHECK(!idrive.held && idrive.reads == rows_of(0x1c1, 0xbe));
    /* No note: every table as it is, an empty one too. */
    idrive.send(Rows(), 0);
    CHECK(!idrive.held && idrive.reads.empty());
    /* Told of the connection itself before its note: hiding it is no loss. */
    idrive.send(rows_of(0x1c1, 0x1d0), 0);
    CHECK(idrive.reads == rows_of(0x1c1, 0x1d0));
    idrive.send(rows_of(0x1c1, 0x1d0), 0x1d0);
    CHECK(!idrive.held && idrive.reads == rows_of(0x1c1));
    /* Nothing known yet, iDrive just started: forwarded. */
    IdriveTable fresh;
    fresh.send(rows_of(0x1c1, 0x1d0), 0x1d0);
    CHECK(!fresh.held && fresh.reads == rows_of(0x1c1));
    nbt_capture_table table;
    memset(&table, 0, sizeof(table));
    uint16_t instead = 0;
    CHECK(nbt_capture_table_tell(NULL, 0x1d0, &fresh.told, &instead) == 0 &&
          nbt_capture_table_tell(&table, 0x1d0, NULL, &instead) == 0 &&
          nbt_capture_table_tell(&table, 0x1d0, &fresh.told, NULL) == 0);
    return 0;
}
/* A guidance prompt (0x58), a call (0x90) or CarPlay's own call, Siri and sounds (0x317 to 0x31e)
 * over an application's sound:
 * iDrive reads each begin and end. From 0.31.3 to 0.55.1 the end was held back
 * with the driver's source, so iDrive read the first prompt as speaking for
 * good and never saw another begin (Android Auto with Waze: the volume could
 * not be set during guidance). */
static int test_table_told_guidance() {
    const uint16_t over[] = {0x58, 0x90, 0x317, 0x319, 0x31b, 0x31e};
    for (size_t o = 0; o < sizeof(over) / sizeof(over[0]); ++o) {
        IdriveTable idrive;
        const Rows music = rows_of(0x1c1, 0xc7);
        idrive.send(music, 0);
        idrive.send(rows_of(0x1c1, 0x1d0), 0x1d0);
        for (int prompt = 0; prompt < 3; ++prompt) {
            idrive.send(rows_of(0x1c1, 0x1d0, over[o]), 0x1d0);
            CHECK(!idrive.held && idrive.reads == rows_of(0x1c1, 0xc7, over[o]));
            idrive.send(rows_of(0x1c1, 0x1d0), 0x1d0);
            CHECK(!idrive.held && idrive.reads == music);
        }
        /* The application's sound over: nothing new for iDrive. */
        idrive.send(rows_of(0x1c1), 0x1d0);
        CHECK(idrive.held);
        idrive.send(music, 0x1d0);
        CHECK(idrive.reads == music);
        /* No music of the driver's: they come and go all the same. */
        IdriveTable quiet;
        quiet.send(rows_of(0x1c1), 0);
        quiet.send(rows_of(0x1c1, 0x1d0), 0x1d0);
        for (int prompt = 0; prompt < 2; ++prompt) {
            quiet.send(rows_of(0x1c1, 0x1d0, over[o]), 0x1d0);
            CHECK(!quiet.held && quiet.reads == rows_of(0x1c1, over[o]));
            quiet.send(rows_of(0x1c1, 0x1d0), 0x1d0);
            CHECK(!quiet.held && quiet.reads == rows_of(0x1c1));
        }
    }
    /* A prompt speaking while the application's sound begins or ends. */
    IdriveTable idrive;
    idrive.send(rows_of(0x1c1, 0xc7, 0x58), 0);
    idrive.send(rows_of(0x1c1, 0x58), 0x1d0);
    CHECK(idrive.held);
    idrive.send(rows_of(0x1c1, 0x58, 0x1d0), 0x1d0);
    CHECK(idrive.held && idrive.reads == rows_of(0x1c1, 0xc7, 0x58));
    idrive.send(rows_of(0x1c1, 0x1d0), 0x1d0);
    CHECK(!idrive.held && idrive.reads == rows_of(0x1c1, 0xc7));
    idrive.send(rows_of(0x1c1, 0x1d0, 0x58), 0x1d0);
    idrive.send(rows_of(0x1c1, 0x58), 0x1d0);
    idrive.send(rows_of(0x1c1), 0x1d0);
    CHECK(idrive.held);
    idrive.send(rows_of(0x1c1, 0xc7), 0x1d0);
    CHECK(!idrive.held && idrive.reads == rows_of(0x1c1, 0xc7));
    /* A call that takes the hidden connection away: iDrive hears of it. */
    idrive.send(rows_of(0x1c1, 0x1d0), 0x1d0);
    idrive.send(rows_of(0x1c1, 0x90), 0x1d0);
    CHECK(!idrive.held && idrive.reads == rows_of(0x1c1, 0x90));
    CHECK(nbt_capture_conn_interrupts(0x58) && nbt_capture_conn_interrupts(0x90) &&
          !nbt_capture_conn_interrupts(0xc7) && !nbt_capture_conn_interrupts(0x1d0) &&
          !nbt_capture_conn_interrupts(0x01) && !nbt_capture_conn_interrupts(0x68));
    return 0;
}

/* The table as it is, published for the hidden connection's holder: the rows
 * of a whole table only, written when they change. */
static int test_table_published(void) {
    unsigned char buf[160];
    nbt_capture_table table, last;
    memset(&last, 0, sizeof(last));
    memset(&table, 0, sizeof(table));
    /* Bluetooth audio (0xc7) playing, then the media connection in its place. */
    const unsigned char bt[] = {0, 0, 0x01, 0xC1, 0x00, 0x00, 0xC7, 0x00};
    size_t len = build_dsi_most(buf, 0x80000001u, 0, 2, 1, 0x03, 0x00, 0x0C03, 0x0C, bt, 8);
    CHECK(nbt_capture_table_rows(buf, len, &table) == 0 && table.known && table.count == 2 &&
          table.rows[0] == 0x1c1 && table.rows[1] == 0xc7);
    char text[NBT_CAPTURE_TABLE_TEXT_MAX];
    CHECK(nbt_capture_table_format(&table, text, sizeof(text)) == 17 &&
          !strcmp(text, "NBTTABLE1 1c1 c7\n"));
    char path[] = "/tmp/nbt-table-XXXXXX";
    const int fd = mkstemp(path);
    CHECK(fd >= 0 && close(fd) == 0);
    CHECK(nbt_capture_table_publish(path, &table, &last) == 1 && last.count == 2);
    CHECK(nbt_capture_table_publish(path, &table, &last) == 0);
    const unsigned char media[] = {0, 0, 0x01, 0xC1, 0x00, 0x01, 0xD0, 0x00};
    len = build_dsi_most(buf, 0x80000001u, 0, 2, 1, 0x03, 0x00, 0x0C03, 0x0C, media, 8);
    CHECK(nbt_capture_table_rows(buf, len, &table) == 0 &&
          nbt_capture_table_publish(path, &table, &last) == 1);
    /* Shorter than the last: the old line's end cut. */
    const unsigned char none[] = {0, 0, 0x01, 0xC1, 0x00};
    len = build_dsi_most(buf, 0x80000001u, 0, 2, 1, 0x03, 0x00, 0x0C03, 0x0C, none, 5);
    CHECK(nbt_capture_table_rows(buf, len, &table) == 0 &&
          nbt_capture_table_publish(path, &table, &last) == 1);
    char got[64] = "";
    FILE *fp = fopen(path, "r");
    const size_t n = fp ? fread(got, 1, sizeof(got) - 1, fp) : 0;
    if (fp) {
        fclose(fp);
    }
    CHECK(n == 14 && !strcmp(got, "NBTTABLE1 1c1\n"));
    /* Empty, 20 rows, and what is no whole table: a row alone, another message. */
    table.count = 0;
    CHECK(nbt_capture_table_format(&table, text, sizeof(text)) == 10 &&
          !strcmp(text, "NBTTABLE1\n"));
    table.count = NBT_CAPTURE_TABLE_ROWS_MAX;
    for (uint32_t r = 0; r < table.count; ++r) {
        table.rows[r] = 0xffff;
    }
    CHECK(nbt_capture_table_format(&table, text, sizeof(text)) == 110 &&
          nbt_capture_table_format(&table, text, 110) < 0);
    nbt_capture_table untouched = table;
    const unsigned char row[] = {2, 0, 0x01, 0xD0, 0x00};
    len = build_dsi_most(buf, 0x80000001u, 0, 2, 1, 0x03, 0x00, 0x0C03, 0x0C, row, 5);
    CHECK(nbt_capture_table_rows(buf, len, &table) < 0);
    len = build_dsi_most(buf, 0x80000001u, 0, 2, 1, 0x03, 0x00, 0x0C02, 0x0C, media, 8);
    CHECK(nbt_capture_table_rows(buf, len, &table) < 0 &&
          !memcmp(&table, &untouched, sizeof(table)));
    /* A file another may write is refused. */
    CHECK(chmod(path, 0666) == 0 && nbt_capture_table_publish(path, &table, &last) < 0);
    CHECK(unlink(path) == 0);
    return 0;
}

/* The MENU press for iDrive's welcome screen (nbt/capture/key.h, plugin/hmi_key.cpp). */
static int test_key_for_idrive(void) {
    unsigned char buf[96], out[NBT_CAPTURE_KEY_MESSAGE_MAX];
    const unsigned char knob[8] = {0x67, 0x80, 0x04, 0, 0, 0, 0, 0xFF};
    const unsigned char other[2] = {0, 0};
    nbt_capture_key_template t;
    memset(&t, 0, sizeof(t));
    CHECK(nbt_capture_key_message(&t, 3, 0x0C47, 0, 1, out, sizeof(out)) == 0);
    /* Segmented, TX status, non-status and other DSI messages give no envelope. */
    size_t len = build_dsi_most(buf, 0x80000001u, 1, 2, 19, 0xCD, 1, 0x202, 0x0C, other, 2);
    CHECK(!nbt_capture_key_learn(&t, buf, len));
    len = build_dsi_most(buf, 0x80000001u, 0, 2, 5, 0xCD, 1, 0x202, 0x0C, other, 2);
    CHECK(!nbt_capture_key_learn(&t, buf, len));
    len = build_dsi_most(buf, 0x80000001u, 0, 2, 1, 0xCD, 1, 0x202, 0x01, other, 2);
    CHECK(!nbt_capture_key_learn(&t, buf, len));
    len = build_dsi_most(buf, 0x80000002u, 0, 2, 1, 0xCD, 1, 0x202, 0x0C, other, 2);
    CHECK(!nbt_capture_key_learn(&t, buf, len) && !nbt_capture_key_learn(&t, buf, 40));
    /* Another FBlock's status first; the controller's then wins for good. */
    len = build_dsi_most(buf, 0x80000001u, 0, 2, 1, 0xCD, 1, 0x202, 0x0C, other, 2);
    buf[16 + 12] = 0x34; /* dst */
    buf[16 + 14] = 0x77; /* src */
    CHECK(nbt_capture_key_learn(&t, buf, len) && t.kind == NBT_CAPTURE_KEY_OTHER);
    len = build_dsi_most(buf, 0x80000001u, 0, 2, 1, 0xE5, 3, 0x0C46, 0x0C, knob, 8);
    buf[16 + 14] = 0x55;
    CHECK(nbt_capture_key_learn(&t, buf, len) && t.kind == NBT_CAPTURE_KEY_CONTROLLER);
    len = build_dsi_most(buf, 0x80000001u, 0, 2, 1, 0xCD, 1, 0x202, 0x0C, other, 2);
    CHECK(!nbt_capture_key_learn(&t, buf, len) && t.envelope[16 + 14] == 0x55);
    /* MENU down in slot 0 of knob 03, as the controller sends it; the
     * classifier sees the controller's hard keys. */
    len = nbt_capture_key_message(&t, 3, 0x0C47, 0, 1, out, sizeof(out));
    CHECK(len == 55 && out[16 + 14] == 0x55 && out[16 + 16] == 0xE5 && out[16 + 17] == 3 &&
          out[16 + 18] == 0x47 && out[16 + 19] == 0x0C && out[16 + 20] == 0x0C &&
          out[16 + 28] == 7 && out[48] == 1 && out[49] == 0 && out[54] == 0);
    nbt_capture_packet pkt;
    CHECK(nbt_capture_classify_bytes(out, len, NULL, &pkt) == 0 && pkt.has_most &&
          pkt.fblock == 0xE5 && pkt.fkt == 0x0C47);
    len = nbt_capture_key_message(&t, 3, 0x0C4F, 6, 0, out, sizeof(out));
    CHECK(len == 56 && out[16 + 18] == 0x4F && out[16 + 28] == 8 && out[54] == 0 &&
          out[55] == 0x07);
    CHECK(nbt_capture_key_message(&t, 3, 0x0C46, 0, 1, out, sizeof(out)) == 0 &&
          nbt_capture_key_message(&t, 3, 0x0C47, 7, 1, out, sizeof(out)) == 0 &&
          nbt_capture_key_message(&t, 0x100, 0x0C47, 0, 1, out, sizeof(out)) == 0 &&
          nbt_capture_key_message(&t, 3, 0x0C47, 0, 1, out, 54) == 0);
    /* The knob and its MENU slot from manager/controller.conf. */
    unsigned instance = 9, slot = 9;
    nbt::plugin::menuKey(NULL, 0, &instance, &slot);
    CHECK(instance == 3 && slot == 0);
    static const char conf[] = "NBTCTL1\n# x\nknob_instance=0a\nknob_menu_slot=4\nrelease=0\n";
    nbt::plugin::menuKey(conf, sizeof(conf) - 1, &instance, &slot);
    CHECK(instance == 0x0a && slot == 4);
    static const char bad[] = "NBTCTL1\nknob_instance=zz\nknob_menu_slot=7\n";
    nbt::plugin::menuKey(bad, sizeof(bad) - 1, &instance, &slot);
    CHECK(instance == 3 && slot == 0);
    static const char untagged[] = "knob_menu_slot=2\n";
    nbt::plugin::menuKey(untagged, sizeof(untagged) - 1, &instance, &slot);
    CHECK(slot == 0);
    return 0;
}

/* The knob alone (turn, push, tilt), of either controller: what is kept from
 * iDrive while an application is shown over its own screen. Not a hard key's
 * press or release, nor a number key. */
static int test_knob_of_a_message(void) {
    struct {
        uint8_t fblock, inst;
        uint16_t fkt;
        unsigned char data[8];
        uint32_t size;
        int knob;
    } const kMessages[] = {
        {0xE5, 0x03, 0x0C46, {0, 0, 1, 0, 0}, 5, 1},          /* a turn */
        {0xE5, 0x03, 0x0C46, {0, 0, 0, 0, 10}, 5, 1},         /* a tilt */
        {0xE5, 0x03, 0x0C47, {1, 0, 0, 0, 0, 0, 0}, 7, 0},    /* MENU */
        {0xE5, 0x03, 0x0C4F, {0, 0, 0, 0, 0, 0, 0}, 7, 0},    /* let go */
        {0xE5, 0x01, 0x0C10, {0, 0, 0, 0, 0, 0x1E, 0}, 7, 1}, /* the older one's turn */
        {0xE5, 0x01, 0x0C20, {0, 0, 0, 1, 0, 0x1E, 1}, 7, 1}, /* its push */
        {0xE5, 0x01, 0x0C20, {0, 0, 0, 1, 0, 0, 1}, 7, 0},    /* its MENU */
        {0xE5, 0x01, 0x0C20, {0, 0, 0, 0, 0, 0, 1}, 7, 0},    /* let go */
        {0x15, 0x0C, 0x0C02, {0, 0, 2, 0, 0, 0, 0, 0}, 8, 0}, /* a number key */
    };
    unsigned char msg[64];
    nbt_capture_control ctrl;
    nbt_capture_back_control(NULL, &ctrl);
    for (size_t i = 0; i < sizeof(kMessages) / sizeof(kMessages[0]); ++i) {
        nbt_capture_packet packet;
        const size_t n =
            build_dsi_most(msg, 0x80000001u, 0, 2, 1, kMessages[i].fblock, kMessages[i].inst,
                           kMessages[i].fkt, 0x0C, kMessages[i].data, kMessages[i].size);
        CHECK(nbt_capture_classify_bytes(msg, n, &ctrl, &packet) == 0 && packet.is_candidate &&
              packet.knob == kMessages[i].knob);
    }
    return 0;
}

/* BACK kept from iDrive while an application holds it (nbt/capture/back.h). */
static int test_back_keep(void) {
    nbt_capture_back_layout layout = {0x05, 0x02, 3, 4};
    nbt_capture_control ctrl;
    nbt_capture_back_control(&layout, &ctrl);
    CHECK(ctrl.knob_instance == 0x05 && ctrl.ccs_instance == 0x02 && ctrl.knob_back_slot == 3 &&
          ctrl.ccs_back_slot == 4 && ctrl.instance_count == 2);
    nbt_capture_back_control(NULL, &ctrl);
    CHECK(ctrl.knob_instance == 0x03 && ctrl.ccs_instance == 0x01 && ctrl.knob_back_slot == 1 &&
          ctrl.ccs_back_slot == 1 && ctrl.instance_count == 2);

    unsigned char msg[64];
    const unsigned char down[7] = {0, 1, 0, 0, 0, 0, 0}, up[7] = {0, 0, 0, 0, 0, 0, 0};
    const unsigned char ccs_down[7] = {0, 0, 0, 1, 0, 0, 2}, ccs_up[7] = {0, 0, 0, 0, 0, 0, 2};
    nbt_capture_packet pressed, released, ccs_pressed, ccs_released, other;
    size_t n = build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0xE5, 0x03, 0x0C47, 0x0C, down, 7);
    CHECK(nbt_capture_classify_bytes(msg, n, &ctrl, &pressed) == 0 && pressed.hard_back_held);
    n = build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0xE5, 0x03, 0x0C47, 0x0C, up, 7);
    CHECK(nbt_capture_classify_bytes(msg, n, &ctrl, &released) == 0 && released.has_hard_back &&
          !released.hard_back_held);
    n = build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0xE5, 0x01, 0x0C20, 0x0C, ccs_down, 7);
    CHECK(nbt_capture_classify_bytes(msg, n, &ctrl, &ccs_pressed) == 0 &&
          ccs_pressed.hard_back_held);
    n = build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0xE5, 0x01, 0x0C20, 0x0C, ccs_up, 7);
    CHECK(nbt_capture_classify_bytes(msg, n, &ctrl, &ccs_released) == 0 &&
          ccs_released.has_hard_back && !ccs_released.hard_back_held);
    n = build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0xE5, 0x07, 0x0C47, 0x0C, down, 7);
    CHECK(nbt_capture_classify_bytes(msg, n, &ctrl, &other) == 0 && !other.is_candidate);

    nbt_capture_back_state st;
    memset(&st, 0, sizeof(st));
    int hold = 9;
    /* No keep: BACK goes to iDrive. */
    CHECK(nbt_capture_back_step(&st, &pressed, 1000, &hold) == NBT_CAPTURE_BACK_PASS && !hold);
    CHECK(nbt_capture_back_step(&st, &released, 1100, &hold) == NBT_CAPTURE_BACK_PASS && !hold);
    /* Kept: the press held, and its state again after the keep ended; the
     * knob's release goes through, a new press goes to iDrive. */
    st.keep_until_ms = 1200 + NBT_CAPTURE_BACK_KEEP_MS;
    CHECK(nbt_capture_back_step(&st, &other, 1200, &hold) == NBT_CAPTURE_BACK_PASS && !hold);
    CHECK(nbt_capture_back_step(&st, &pressed, 1300, &hold) == NBT_CAPTURE_BACK_KEPT && hold &&
          st.press_ms == 1300);
    st.keep_until_ms = 0;
    CHECK(nbt_capture_back_step(&st, &pressed, 1400, &hold) == NBT_CAPTURE_BACK_HELD && hold);
    CHECK(nbt_capture_back_step(&st, &released, 1500, &hold) == NBT_CAPTURE_BACK_RELEASED &&
          !hold && st.up_ms == 1500 && !st.press_ms);
    CHECK(nbt_capture_back_step(&st, &pressed, 1600, &hold) == NBT_CAPTURE_BACK_PASS && !hold);
    CHECK(nbt_capture_back_step(&st, &released, 1700, &hold) == NBT_CAPTURE_BACK_PASS && !hold);
    /* The older controller's release is held with its press. */
    st.keep_until_ms = 5000;
    CHECK(nbt_capture_back_step(&st, &ccs_pressed, 2000, &hold) == NBT_CAPTURE_BACK_KEPT && hold);
    CHECK(nbt_capture_back_step(&st, &ccs_released, 2100, &hold) == NBT_CAPTURE_BACK_RELEASED &&
          hold && st.up_ms == 2100);
    /* A keep not renewed ends; a press whose release never came is let go. */
    CHECK(nbt_capture_back_step(&st, &pressed, 5000, &hold) == NBT_CAPTURE_BACK_PASS && !hold);
    st.keep_until_ms = 6000;
    CHECK(nbt_capture_back_step(&st, &pressed, 5500, &hold) == NBT_CAPTURE_BACK_KEPT);
    CHECK(nbt_capture_back_step(&st, &pressed, 5499 + NBT_CAPTURE_BACK_LATCH_MS, &hold) ==
              NBT_CAPTURE_BACK_HELD &&
          hold);
    CHECK(nbt_capture_back_step(&st, &pressed, 5500 + NBT_CAPTURE_BACK_LATCH_MS, &hold) ==
              NBT_CAPTURE_BACK_PASS &&
          !hold && !st.press_ms);

    /* The layout from manager/controller.conf, OPTION the first slot that is
     * neither MENU nor BACK. */
    nbt_capture_keys_layout read;
    nbt::plugin::keysLayout(NULL, 0, &read);
    CHECK(read.knob_instance == 0x03 && read.ccs_instance == 0x01 && read.knob_back_slot == 1 &&
          read.ccs_back_slot == 1 && read.knob_option_slot == 2 && read.ccs_option_slot == 2);
    static const char conf[] =
        "NBTCTL1\nknob_instance=0a\nccs_instance=02\nknob_back_slot=3\nccs_back_slot=9\n";
    nbt::plugin::keysLayout(conf, sizeof(conf) - 1, &read);
    CHECK(read.knob_instance == 0x0a && read.ccs_instance == 0x02 && read.knob_back_slot == 3 &&
          read.ccs_back_slot == 1 && read.knob_option_slot == 1 && read.ccs_option_slot == 2);
    static const char swapped[] =
        "NBTCTL1\nknob_menu_slot=1\nknob_back_slot=0\nccs_menu_slot=2\nccs_back_slot=0\n";
    nbt::plugin::keysLayout(swapped, sizeof(swapped) - 1, &read);
    CHECK(read.knob_back_slot == 0 && read.knob_option_slot == 2 && read.ccs_back_slot == 0 &&
          read.ccs_option_slot == 1);
    return 0;
}

/* OPTION kept from iDrive while an application holds it (nbt/capture/back.h):
 * the classifier and the step as for BACK, on OPTION's slot. */
static int test_option_keep(void) {
    nbt_capture_control ctrl;
    CHECK(nbt_capture_option_control(NULL, &ctrl) == 0 && ctrl.knob_instance == 0x03 &&
          ctrl.ccs_instance == 0x01 && ctrl.knob_back_slot == 2 && ctrl.ccs_back_slot == 2);
    const nbt_capture_keys_layout none = {0x03, 0x01, 1, 1, NBT_CCS_SLOTS, NBT_CCS_SLOTS};
    CHECK(nbt_capture_option_control(&none, &ctrl) == -1);
    const nbt_capture_keys_layout layout = {0x03, 0x01, 1, 1, 2, 2};
    CHECK(nbt_capture_option_control(&layout, &ctrl) == 0);

    unsigned char msg[64];
    const unsigned char down[7] = {0, 0, 1, 0, 0, 0, 0}, up[7] = {0, 0, 0, 0, 0, 0, 0};
    const unsigned char back_down[7] = {0, 1, 0, 0, 0, 0, 0};
    const unsigned char ccs_down[7] = {0, 0, 0, 1, 0, 0, 4}, ccs_up[7] = {0, 0, 0, 0, 0, 0, 4};
    nbt_capture_packet pressed, released, back, ccs_pressed, ccs_released;
    size_t n = build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0xE5, 0x03, 0x0C47, 0x0C, down, 7);
    CHECK(nbt_capture_classify_bytes(msg, n, &ctrl, &pressed) == 0 && pressed.hard_back_held);
    n = build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0xE5, 0x03, 0x0C47, 0x0C, up, 7);
    CHECK(nbt_capture_classify_bytes(msg, n, &ctrl, &released) == 0 && released.has_hard_back &&
          !released.hard_back_held);
    n = build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0xE5, 0x03, 0x0C47, 0x0C, back_down, 7);
    CHECK(nbt_capture_classify_bytes(msg, n, &ctrl, &back) == 0 && back.has_hard_back &&
          !back.hard_back_held); /* BACK is not OPTION */
    n = build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0xE5, 0x01, 0x0C20, 0x0C, ccs_down, 7);
    CHECK(nbt_capture_classify_bytes(msg, n, &ctrl, &ccs_pressed) == 0 &&
          ccs_pressed.hard_back_held);
    n = build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0xE5, 0x01, 0x0C20, 0x0C, ccs_up, 7);
    CHECK(nbt_capture_classify_bytes(msg, n, &ctrl, &ccs_released) == 0 &&
          ccs_released.has_hard_back && !ccs_released.hard_back_held);

    nbt_capture_back_state st;
    memset(&st, 0, sizeof(st));
    int hold = 9;
    st.keep_until_ms = 1000 + NBT_CAPTURE_BACK_KEEP_MS;
    CHECK(nbt_capture_back_step(&st, &back, 1000, &hold) == NBT_CAPTURE_BACK_PASS && !hold);
    CHECK(nbt_capture_back_step(&st, &pressed, 1100, &hold) == NBT_CAPTURE_BACK_KEPT && hold);
    CHECK(nbt_capture_back_step(&st, &pressed, 1200, &hold) == NBT_CAPTURE_BACK_HELD && hold);
    CHECK(nbt_capture_back_step(&st, &released, 1300, &hold) == NBT_CAPTURE_BACK_RELEASED && !hold);
    CHECK(nbt_capture_back_step(&st, &ccs_pressed, 1400, &hold) == NBT_CAPTURE_BACK_KEPT && hold);
    CHECK(nbt_capture_back_step(&st, &ccs_released, 1500, &hold) == NBT_CAPTURE_BACK_RELEASED &&
          hold);

    /* No OPTION slot on the knob: its messages are not OPTION's. */
    const nbt_capture_keys_layout ccs_only = {0x03, 0x01, 1, 1, NBT_CCS_SLOTS, 2};
    CHECK(nbt_capture_option_control(&ccs_only, &ctrl) == 0);
    n = build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0xE5, 0x03, 0x0C47, 0x0C, back_down, 7);
    CHECK(nbt_capture_classify_bytes(msg, n, &ctrl, &back) == 0 && !back.has_hard_back);
    return 0;
}

/* The number keys left to iDrive (nbt/capture/number_keys.h): the note, and a
 * press that stays with whom it went to until its release. */
static int test_number_keys(void) {
    static const char *const bad[] = {"NBTKEYS1 42",           "NBTKEYS1 0\n",
                                      "NBTKEYS1 042\n",        "NBTKEYS1 \n",
                                      "NBTKEYS2 42\n",         "NBTKEYS1 4 2\n",
                                      "NBTKEYS1 -1\n",         "NBTKEYS1 42\n\n",
                                      "NBTKEYS1 2147483648\n", ""};
    CHECK(nbt_number_keys_parse("NBTKEYS1 42\n", 12) == 42);
    CHECK(nbt_number_keys_parse("NBTKEYS1 2147483647\n", 20) == 2147483647);
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        CHECK(nbt_number_keys_parse(bad[i], strlen(bad[i])) == -1);
    }
    char dir[] = "/tmp/nbt-keys-XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    char path[64];
    snprintf(path, sizeof(path), "%s/note", dir);
    CHECK(nbt_number_keys_read(path) == -1);
    CHECK(nbt_number_keys_write(path, 0) == -1 && nbt_number_keys_write(path, 2147483647) == 0);
    CHECK(nbt_number_keys_write(path, 77) == 0 && nbt_number_keys_read(path) == 77);
    nbt_number_keys_remove(path, 78); /* another application's by now */
    CHECK(nbt_number_keys_read(path) == 77);
    nbt_number_keys_remove(path, 77);
    CHECK(access(path, F_OK) != 0 && rmdir(dir) == 0);

    nbt_number_keys_owner owner = NBT_NUMBER_KEYS_UP;
    CHECK(!nbt_number_keys_step(&owner, 1, 0) && !nbt_number_keys_step(&owner, 1, 1) &&
          !nbt_number_keys_step(&owner, 0, 1)); /* held to its release, handed or not */
    CHECK(nbt_number_keys_step(&owner, 1, 1) && nbt_number_keys_step(&owner, 1, 0) &&
          nbt_number_keys_step(&owner, 0, 0)); /* iDrive's to its release */
    CHECK(!nbt_number_keys_step(&owner, 0, 0) && nbt_number_keys_step(&owner, 0, 1));

    /* What the shim records of a number key (its forwarded or held record's
     * detail): key 3 touched, pressed, touched, released; and what a press
     * that reached iDrive says (the native key record's). */
    unsigned char msg[64];
    nbt_capture_packet pkt;
    static const unsigned char states[] = {1, 2, 1, 0};
    static const unsigned char details[] = {0x31, 0x32, 0x31, 0x00};
    for (size_t i = 0; i < sizeof(states); ++i) {
        unsigned char keys[8] = {0, 0, states[i], 0, 0, 0, 0, 0};
        const size_t n =
            build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0x15, 0x0C, 0x0C02, 0x0C, keys, 8);
        CHECK(nbt_capture_classify_bytes(msg, n, NULL, &pkt) == 0 && pkt.favourite == details[i]);
        CHECK(nbt_capture_native_key(&pkt, 0) ==
              (states[i] == 2 ? NBT_CAPTURE_NATIVE_FAVOURITE : NBT_CAPTURE_NATIVE_PLAIN));
    }
    const unsigned char two[8] = {1, 0, 0, 0, 0, 0, 0, 2}; /* the one pressed is named */
    size_t n = build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0x15, 0x0C, 0x0C02, 0x0C, two, 8);
    CHECK(nbt_capture_classify_bytes(msg, n, NULL, &pkt) == 0 && pkt.favourite == 0x82);
    return 0;
}

/* What a key that reached iDrive says of the driver's intent
 * (nbt_capture_native_key): only MENU or a mode key is a choice of another
 * function of iDrive's. */
static int test_native_key_class(void) {
    unsigned char msg[64];
    nbt_capture_packet pkt;
    const uint8_t plain = 1u << 1 | 1u << 2; /* BACK and OPTION, the default slots */
    static const uint8_t kKnob[7] = {
        NBT_CAPTURE_NATIVE_MODE, NBT_CAPTURE_NATIVE_PLAIN, NBT_CAPTURE_NATIVE_PLAIN,
        NBT_CAPTURE_NATIVE_MODE, NBT_CAPTURE_NATIVE_MODE,  NBT_CAPTURE_NATIVE_MODE,
        NBT_CAPTURE_NATIVE_MODE}; /* MENU BACK OPTION COM MEDIA NAV MAP */
    for (unsigned slot = 0; slot < 7; ++slot) {
        unsigned char keys[8] = {0, 0, 0, 0, 0, 0, 0, 0x07};
        keys[slot] = 1;
        for (unsigned fkt = 0x0C47; fkt <= 0x0C4F; fkt += 8) {
            const size_t n =
                build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0xE5, 0x03, static_cast<uint16_t>(fkt),
                               0x0C, keys, fkt == 0x0C47 ? 7 : 8);
            CHECK(nbt_capture_classify_bytes(msg, n, NULL, &pkt) == 0 &&
                  pkt.hard_keys == 1u << slot &&
                  nbt_capture_native_key(&pkt, plain) == kKnob[slot]);
        }
        /* The older controller: an event for each key, its bit in the key cluster. */
        const unsigned char down[7] = {0, 0, 0, 1, 0, 0, static_cast<unsigned char>(1u << slot)};
        const unsigned char up[7] = {0, 0, 0, 0, 0, 0, static_cast<unsigned char>(1u << slot)};
        size_t n = build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0xE5, 0x01, 0x0C20, 0x0C, down, 7);
        CHECK(nbt_capture_classify_bytes(msg, n, NULL, &pkt) == 0 &&
              nbt_capture_native_key(&pkt, plain) == kKnob[slot]);
        n = build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0xE5, 0x01, 0x0C20, 0x0C, up, 7);
        CHECK(nbt_capture_classify_bytes(msg, n, NULL, &pkt) == 0 && !pkt.hard_keys &&
              nbt_capture_native_key(&pkt, plain) == NBT_CAPTURE_NATIVE_PLAIN);
    }
    /* A release (every key up), the push and the tilts, and the knob itself. */
    const unsigned char none[7] = {0, 0, 0, 0, 0, 0, 0};
    size_t n = build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0xE5, 0x03, 0x0C47, 0x0C, none, 7);
    CHECK(nbt_capture_classify_bytes(msg, n, NULL, &pkt) == 0 &&
          nbt_capture_native_key(&pkt, plain) == NBT_CAPTURE_NATIVE_PLAIN);
    const unsigned char push[7] = {0, 0, 0, 1, 0, 0x1E, 1}, tilt[7] = {0, 0, 0, 1, 8, 0x1D, 0};
    n = build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0xE5, 0x01, 0x0C20, 0x0C, push, 7);
    CHECK(nbt_capture_classify_bytes(msg, n, NULL, &pkt) == 0 && pkt.is_candidate &&
          nbt_capture_native_key(&pkt, plain) == NBT_CAPTURE_NATIVE_PLAIN);
    n = build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0xE5, 0x01, 0x0C20, 0x0C, tilt, 7);
    CHECK(nbt_capture_classify_bytes(msg, n, NULL, &pkt) == 0 &&
          nbt_capture_native_key(&pkt, plain) == NBT_CAPTURE_NATIVE_PLAIN);
    const unsigned char knob[5] = {0, 0, 1, 1, 4};
    n = build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0xE5, 0x03, 0x0C46, 0x0C, knob, 5);
    CHECK(nbt_capture_classify_bytes(msg, n, NULL, &pkt) == 0 &&
          nbt_capture_native_key(&pkt, plain) == NBT_CAPTURE_NATIVE_PLAIN);
    /* Another layout (manager/controller.conf): BACK on slot 4, OPTION on 0. */
    nbt_capture_back_layout layout = {0x03, 0x01, 4, 4};
    nbt_capture_control ctrl;
    nbt_capture_back_control(&layout, &ctrl);
    const unsigned char slot4[7] = {0, 0, 0, 0, 1, 0, 0}, slot1[7] = {0, 1, 0, 0, 0, 0, 0};
    n = build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0xE5, 0x03, 0x0C47, 0x0C, slot4, 7);
    CHECK(nbt_capture_classify_bytes(msg, n, &ctrl, &pkt) == 0 &&
          nbt_capture_native_key(&pkt, 1u << 4 | 1u << 0) == NBT_CAPTURE_NATIVE_PLAIN);
    n = build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0xE5, 0x03, 0x0C47, 0x0C, slot1, 7);
    CHECK(nbt_capture_classify_bytes(msg, n, &ctrl, &pkt) == 0 &&
          nbt_capture_native_key(&pkt, 1u << 4 | 1u << 0) == NBT_CAPTURE_NATIVE_MODE);
    /* The centre stack: AM/FM and MODE may show a source's screen; eject,
     * skip, the audio key and the volume button choose none. */
    static const uint8_t kStack[7] = {NBT_CAPTURE_NATIVE_PLAIN,  NBT_CAPTURE_NATIVE_PLAIN,
                                      NBT_CAPTURE_NATIVE_SOURCE, NBT_CAPTURE_NATIVE_PLAIN,
                                      NBT_CAPTURE_NATIVE_PLAIN,  NBT_CAPTURE_NATIVE_SOURCE,
                                      NBT_CAPTURE_NATIVE_PLAIN}; /* C01 ... C07, C02 all up */
    for (unsigned fkt = 0x0C01; fkt <= 0x0C07; ++fkt) {
        n = build_dsi_most(msg, 0x80000001u, 0, 2, 1, 0x15, 0x0C, static_cast<uint16_t>(fkt), 0x0C,
                           none, 1);
        CHECK(nbt_capture_classify_bytes(msg, n, NULL, &pkt) == 0 &&
              nbt_capture_native_key(&pkt, plain) == kStack[fkt - 0x0C01]);
    }
    CHECK(nbt_capture_native_key(NULL, 0) == NBT_CAPTURE_NATIVE_PLAIN);
    return 0;
}

int main(void) {
    if (test_control_format_parse_and_shmem() || test_classifier_and_escape() ||
        test_diag_ring_overrun() || test_capture_watch() || test_route_note_and_table() ||
        test_table_published() || test_table_told() || test_table_told_guidance() ||
        test_key_for_idrive() || test_back_keep() || test_option_keep() ||
        test_knob_of_a_message() || test_number_keys() || test_native_key_class()) {
        return 1;
    }
    puts("capture-test: OK");
    return 0;
}
