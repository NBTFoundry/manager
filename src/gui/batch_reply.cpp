// SPDX-License-Identifier: MPL-2.0
/* BATCH, a phone's update batch for its review (PROTOCOL.md "Update batches"). */
#include "nbt/gui/reply_parser.hpp"

#include "nbt/util.h"

#include <stdio.h>
#include <string.h>

namespace nbt {
namespace gui {
namespace {

/* A token, or "-" for none. */
int field(const char *value, char *out, size_t size, size_t max, unsigned flags) {
    if (!strcmp(value, "-")) {
        out[0] = 0;
        return 0;
    }
    if (!nbt_token_valid(value, max, flags) || strlen(value) >= size) {
        return -1;
    }
    strcpy(out, value);
    return 0;
}

} // namespace

/* BATCH\t<count>\t<app>|<installed>|<version>|<new permissions>|<developer>|<outcome>...
 * (PROTOCOL.md "Update batches"). */
int ReplyParser::parseBatch(UiController &ui, const char *reply) {
    char copy[kReplyMax], *f[18];
    unsigned count = 0;
    char digit = 0;
    if (!reply || sscanf(reply, "BATCH\t%2u%c", &count, &digit) < 1 || count > 16 ||
        split(copy, reply, f, count + 2) || strcmp(f[0], "BATCH") ||
        strspn(f[1], "0123456789") != strlen(f[1]) || (f[1][0] == '0' && f[1][1])) {
        return -1;
    }
    BatchList list = BatchList();
    for (size_t i = 0; i < count; ++i) {
        char *part[6];
        char *p = f[i + 2];
        for (int k = 0; k < 6; ++k) {
            part[k] = p;
            p = k < 5 ? strchr(p, '|') : NULL;
            if (k < 5) {
                if (!p) {
                    return -1;
                }
                *p++ = 0;
            }
        }
        BatchItem &item = list.items[list.count];
        unsigned added = 0;
        if (field(part[0], item.app, sizeof(item.app), kIdMax, 0) ||
            field(part[1], item.installed, sizeof(item.installed), kIdMax,
                  NBT_TOKEN_UPPER | NBT_TOKEN_DOT) ||
            field(part[2], item.version, sizeof(item.version), kIdMax,
                  NBT_TOKEN_UPPER | NBT_TOKEN_DOT) ||
            strlen(part[3]) > 8 || sscanf(part[3], "%x", &added) != 1 ||
            strlen(part[4]) >= sizeof(item.developer)) {
            return -1;
        }
        item.newPermissions = added;
        if (strcmp(part[4], "-")) {
            strcpy(item.developer, part[4]);
        }
        if (!strcmp(part[5], "kept") || !strcmp(part[5], "installed") ||
            !strcmp(part[5], "failed")) {
            item.kept = item.app[0] != 0;
            if (!item.kept) {
                return -1;
            }
        } else if (!strncmp(part[5], "left:", 5) && strlen(part[5] + 5) < sizeof(item.reason)) {
            strcpy(item.reason, strcmp(part[5] + 5, "-") ? part[5] + 5 : "");
        } else {
            return -1;
        }
        ++list.count;
    }
    ui.batch = list;
    if (ui.screen == Review && ui.inBatch()) {
        ui.focus = ui.batchRows(); // Cancel
    }
    return 0;
}

} // namespace gui
} // namespace nbt
