// SPDX-License-Identifier: MPL-2.0
/* The audio connection iDrive is not to see (docs/input-capture.md, "The
 * media connection"): its holder's note, the filter the capture shim runs
 * over ConnectionMaster's connection table on its way to iDrive, and the
 * table as it is, published for that holder. C99, no heap. */
#ifndef NBT_CAPTURE_ROUTE_H
#define NBT_CAPTURE_ROUTE_H

#include "nbt/capture/protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

/* "NBTROUTE1 <pid> <connection, hex>\n": 0 and the two values, or -1. */
int nbt_capture_route_parse(const char *text, size_t size, int32_t *pid, uint16_t *conn);
int nbt_capture_route_format(int32_t pid, uint16_t conn, char *out, size_t size);
/* The note at `path`, with the checks of the shim's other /dev/shmem files. */
int nbt_capture_route_read(const char *path, int32_t *pid, uint16_t *conn);

/* What nbt_capture_table_hide found in a DSI data response. */
typedef enum {
    NBT_CAPTURE_TABLE_NONE = 0, /* another message, or no row of that connection */
    /* The whole table (position 0): its rows of `conn` were taken out in place
     * and the MOST data length shortened; to be forwarded. */
    NBT_CAPTURE_TABLE_REWRITTEN = 1,
    /* One row sent alone (position > 0), of `conn`: to be held back. */
    NBT_CAPTURE_TABLE_ROW = 2
} nbt_capture_table_result;

/* `bytes`/`length`: the stream from its read position, as
 * nbt_capture_classify_bytes takes it. Only ConnectionMaster's
 * HighSyncConnectionTableExt status (FBlock 0x03, 0xC03) in the layout
 * HmiMain3D reads is touched: two position bytes, then rows of a connection
 * id (big-endian) and one byte, at most 20. `rewrite` 0: reports without
 * changing a byte. */
nbt_capture_table_result nbt_capture_table_hide(unsigned char *bytes, size_t length, uint16_t conn,
                                                int rewrite);

/* ConnectionMaster's table as it is, before any row is hidden: what the SDK's
 * audio route reads to learn which connection its own took the place of, and
 * builds that one again when it releases its own (docs/input-capture.md). */
typedef struct {
    uint16_t rows[NBT_CAPTURE_TABLE_ROWS_MAX];
    uint32_t count;
    int known; /* 0: nothing read yet */
} nbt_capture_table;

/* The connection ids of a whole table (position 0) in `bytes`, as
 * nbt_capture_table_hide takes them, in their order: 0, or -1 for any other
 * message (`out` unchanged). */
int nbt_capture_table_rows(const unsigned char *bytes, size_t length, nbt_capture_table *out);
/* What iDrive is to be told of a whole table while `conn` (0: none) is
 * hidden. `table` is the table as it is, `shown` what iDrive was last told.
 * Building the hidden connection takes the driver's source out of the table,
 * and releasing it brings that source back: told of either, iDrive counts a
 * new entertainment source and switches to its screen (car, 0.31.2: the
 * manager closed half a second after `0xc7 ... built again`). So a table that
 * only lost rows iDrive knows is held back, and iDrive keeps reading the
 * source as playing. 1: hold the message. 0: forward it (without `conn`);
 * `shown` then follows. */
int nbt_capture_table_shown(const nbt_capture_table *table, uint16_t conn,
                            nbt_capture_table *shown);
/* "NBTTABLE1[ <connection, hex>]...\n": its length, or -1. */
int nbt_capture_table_format(const nbt_capture_table *table, char *out, size_t size);
/* Writes `table` to `path` (with the checks of the shim's other /dev/shmem
 * files) unless `*last` holds the same rows; `*last` follows what was
 * written. 1 written, 0 unchanged, -1 not written. */
int nbt_capture_table_publish(const char *path, const nbt_capture_table *table,
                              nbt_capture_table *last);

#ifdef __cplusplus
}
#endif
#endif
