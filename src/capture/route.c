// SPDX-License-Identifier: MPL-2.0
/* The hidden audio connection: its note, the connection-table filter, and
 * the table published as it is. */
#include "nbt/capture/route.h"

#include "nbt/capture/control.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define ROUTE_MAGIC "NBTROUTE1 "
#define ROUTE_MAX 40u
#define DSI_HEADER_BYTES 16u
#define MOST_HEADER_BYTES 32u
#define DSI_INFO_PROCESS_MSG 0x80000001u
#define MOST_OP_STATUS 0x0Cu
#define ROW_BYTES 3u
#define TABLE_MAGIC "NBTTABLE1"

static uint32_t le32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put_le32(unsigned char *p, uint32_t v) {
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

int nbt_capture_route_parse(const char *text, size_t size, int32_t *pid, uint16_t *conn) {
    const size_t magic = sizeof(ROUTE_MAGIC) - 1u;
    uint32_t p = 0, c = 0;
    size_t i = magic, digits = 0;
    if (!text || !pid || !conn || size < magic + 4u || size > ROUTE_MAX ||
        memcmp(text, ROUTE_MAGIC, magic) != 0) {
        return -1;
    }
    for (; i < size && text[i] >= '0' && text[i] <= '9' && digits < 10u; ++i, ++digits) {
        p = p * 10u + (uint32_t)(text[i] - '0');
        if (p > 0x7fffffffu) {
            return -1;
        }
    }
    /* One spelling per value: no leading zero, lower-case hex. */
    if (!digits || !p || text[magic] == '0' || i >= size || text[i++] != ' ' || i >= size ||
        text[i] == '0') {
        return -1;
    }
    for (digits = 0; i < size && digits < 4u; ++i, ++digits) {
        const char ch = text[i];
        if (ch >= '0' && ch <= '9') {
            c = c * 16u + (uint32_t)(ch - '0');
        } else if (ch >= 'a' && ch <= 'f') {
            c = c * 16u + (uint32_t)(ch - 'a') + 10u;
        } else {
            break;
        }
    }
    if (!digits || !c || i + 1u != size || text[i] != '\n') {
        return -1;
    }
    *pid = (int32_t)p;
    *conn = (uint16_t)c;
    return 0;
}

int nbt_capture_route_format(int32_t pid, uint16_t conn, char *out, size_t size) {
    int n;
    if (!out || pid <= 0 || !conn) {
        return -1;
    }
    n = snprintf(out, size, ROUTE_MAGIC "%ld %x\n", (long)pid, (unsigned)conn);
    return n > 0 && (size_t)n < size ? n : -1;
}

int nbt_capture_route_read(const char *path, int32_t *pid, uint16_t *conn) {
    char text[ROUTE_MAX + 1u];
    size_t used = 0;
    const int fd = nbt_capture_open_shmem_checked(path, 0);
    if (fd < 0) {
        return -1;
    }
    for (;;) {
        const ssize_t n = read(fd, text + used, sizeof(text) - used);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            break;
        }
        used += (size_t)n;
        if (used == sizeof(text)) {
            break;
        }
    }
    close(fd);
    return used <= ROUTE_MAX ? nbt_capture_route_parse(text, used, pid, conn) : -1;
}

/* The connection table's data (its two position bytes, then the rows) in a
 * DSI data response, or NULL for any other message; `p` the MOST header. */
static unsigned char *table_data(unsigned char *bytes, size_t length, unsigned char **p_out,
                                 uint32_t *rows_out) {
    unsigned char *p;
    uint32_t tx_type, variant_value, data_len, rows;
    size_t plen;
    if (!bytes || length < DSI_HEADER_BYTES + MOST_HEADER_BYTES ||
        le32(bytes + 8u) != DSI_INFO_PROCESS_MSG) {
        return NULL;
    }
    p = bytes + DSI_HEADER_BYTES;
    plen = length - DSI_HEADER_BYTES;
    tx_type = le32(p);
    variant_value = le32(p + 8u);
    data_len = le32(p + 28u);
    /* The same messages nbt_capture_classify_bytes reads: whole, not TX status. */
    if (le32(p + 4u) != 2u || data_len > plen - MOST_HEADER_BYTES ||
        (tx_type == 1u && variant_value >= 19u && variant_value <= 21u) ||
        (variant_value >= 4u && variant_value <= 9u)) {
        return NULL;
    }
    if (p[16] != NBT_CAPTURE_FBLOCK_CONNECTION_MASTER ||
        (uint16_t)((uint16_t)p[18] | ((uint16_t)p[19] << 8)) != NBT_CAPTURE_FKT_CONNECTION_TABLE ||
        p[20] != MOST_OP_STATUS || data_len < 2u + ROW_BYTES || (data_len - 2u) % ROW_BYTES != 0u) {
        return NULL;
    }
    rows = (data_len - 2u) / ROW_BYTES;
    if (rows > NBT_CAPTURE_TABLE_ROWS_MAX) {
        return NULL;
    }
    *p_out = p;
    *rows_out = rows;
    return p + MOST_HEADER_BYTES;
}

nbt_capture_table_result nbt_capture_table_hide(unsigned char *bytes, size_t length, uint16_t conn,
                                                int rewrite) {
    unsigned char *p = NULL, *data;
    uint32_t rows = 0, kept = 0, r;
    if (!conn || !(data = table_data(bytes, length, &p, &rows))) {
        return NBT_CAPTURE_TABLE_NONE;
    }
    if (data[0] != 0u) { /* one row, at position data[0]: all of it or nothing */
        return rows == 1u && data[1] == 0u && data[2] == (unsigned char)(conn >> 8) &&
                       data[3] == (unsigned char)conn
                   ? NBT_CAPTURE_TABLE_ROW
                   : NBT_CAPTURE_TABLE_NONE;
    }
    if (data[1] != 0u) {
        return NBT_CAPTURE_TABLE_NONE;
    }
    for (r = 0; r < rows; ++r) {
        const unsigned char *row = data + 2u + r * ROW_BYTES;
        if (row[0] != (unsigned char)(conn >> 8) || row[1] != (unsigned char)conn) {
            ++kept;
        }
    }
    if (kept == rows) {
        return NBT_CAPTURE_TABLE_NONE;
    }
    if (rewrite) {
        uint32_t to = 0;
        for (r = 0; r < rows; ++r) {
            const unsigned char *row = data + 2u + r * ROW_BYTES;
            if (row[0] != (unsigned char)(conn >> 8) || row[1] != (unsigned char)conn) {
                memmove(data + 2u + to * ROW_BYTES, row, ROW_BYTES);
                ++to;
            }
        }
        memset(data + 2u + kept * ROW_BYTES, 0, (size_t)(rows - kept) * ROW_BYTES);
        put_le32(p + 28u, 2u + kept * ROW_BYTES);
    }
    return NBT_CAPTURE_TABLE_REWRITTEN;
}

int nbt_capture_table_rows(const unsigned char *bytes, size_t length, nbt_capture_table *out) {
    unsigned char *p = NULL;
    const unsigned char *data;
    uint32_t rows = 0, r;
    /* Read only: table_data takes the buffer as nbt_capture_table_hide does. */
    if (!out || !(data = table_data((unsigned char *)(uintptr_t)bytes, length, &p, &rows)) ||
        data[0] != 0u || data[1] != 0u) {
        return -1;
    }
    for (r = 0; r < rows; ++r) {
        const unsigned char *row = data + 2u + r * ROW_BYTES;
        out->rows[r] = (uint16_t)(((uint16_t)row[0] << 8) | row[1]);
    }
    out->count = rows;
    out->known = 1;
    return 0;
}

static int table_has(const nbt_capture_table *table, uint16_t conn) {
    uint32_t r;
    for (r = 0; r < table->count; ++r) {
        if (table->rows[r] == conn) {
            return 1;
        }
    }
    return 0;
}

int nbt_capture_table_shown(const nbt_capture_table *table, uint16_t conn,
                            nbt_capture_table *shown) {
    nbt_capture_table next;
    uint32_t r;
    int fresh = 0;
    if (!table || !shown || table->count > NBT_CAPTURE_TABLE_ROWS_MAX) {
        return 0;
    }
    memset(&next, 0, sizeof(next));
    next.known = 1;
    for (r = 0; r < table->count; ++r) {
        if (conn && table->rows[r] == conn) {
            continue;
        }
        next.rows[next.count++] = table->rows[r];
        fresh = fresh || !shown->known || !table_has(shown, table->rows[r]);
    }
    if (conn && shown->known && shown->count <= NBT_CAPTURE_TABLE_ROWS_MAX && !fresh) {
        for (r = 0; r < shown->count; ++r) {
            if (shown->rows[r] != conn && !table_has(&next, shown->rows[r])) {
                return 1; /* a row iDrive knows left, nothing came: its place was taken */
            }
        }
    }
    *shown = next;
    return 0;
}

int nbt_capture_table_format(const nbt_capture_table *table, char *out, size_t size) {
    size_t used;
    uint32_t r;
    if (!table || !out || table->count > NBT_CAPTURE_TABLE_ROWS_MAX ||
        size < sizeof(TABLE_MAGIC) + 1u) {
        return -1;
    }
    memcpy(out, TABLE_MAGIC, sizeof(TABLE_MAGIC) - 1u);
    used = sizeof(TABLE_MAGIC) - 1u;
    for (r = 0; r < table->count; ++r) {
        const int n = snprintf(out + used, size - used, " %x", (unsigned)table->rows[r]);
        if (n <= 0 || (size_t)n >= size - used) {
            return -1;
        }
        used += (size_t)n;
    }
    if (used + 2u > size) {
        return -1;
    }
    out[used++] = '\n';
    out[used] = '\0';
    return (int)used;
}

int nbt_capture_table_publish(const char *path, const nbt_capture_table *table,
                              nbt_capture_table *last) {
    char text[NBT_CAPTURE_TABLE_TEXT_MAX];
    const int length = nbt_capture_table_format(table, text, sizeof(text));
    int fd, res;
    ssize_t count;
    if (length <= 0 || !last) {
        return -1;
    }
    if (last->known && last->count == table->count &&
        !memcmp(last->rows, table->rows, table->count * sizeof(table->rows[0]))) {
        return 0;
    }
    /* One write, then the rest cut: a reader between the two finds the new
     * line first, and reads up to its end only. */
    fd = nbt_capture_open_shmem_checked(path, 1);
    if (fd < 0) {
        return -1;
    }
    do {
        count = write(fd, text, (size_t)length);
    } while (count < 0 && errno == EINTR);
    res = count == (ssize_t)length && !ftruncate(fd, (off_t)length) ? 1 : -1;
    if (close(fd)) {
        res = -1;
    }
    if (res == 1) {
        *last = *table;
    }
    return res;
}
