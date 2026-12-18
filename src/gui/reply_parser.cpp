// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/reply_parser.hpp"

#include "nbt/bundled.h"
#include "nbt/install_progress.h"
#include "nbt/manager_settings.h"
#include "nbt/permissions.h"
#include "nbt/util.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

namespace nbt {
namespace gui {
namespace {

static const size_t kFieldsMax = kAppsMax + 2;

bool hex64(const char *s) {
    return strlen(s) == 64 && strspn(s, "0123456789abcdef") == 64;
}

bool digits(const char *s, size_t min, size_t max) {
    size_t n = 0;
    for (; s[n]; ++n) {
        if (n >= max || s[n] < '0' || s[n] > '9') {
            return false;
        }
    }
    return n >= min;
}

bool validHost(const char *s) {
    char copy[32];
    unsigned parts = 0;
    uint64_t value = 0;
    if (strlen(s) >= sizeof(copy)) {
        return false;
    }
    strcpy(copy, s);
    char *colon = strchr(copy, ':');
    if (!colon || strchr(colon + 1, ':')) {
        return false;
    }
    *colon = 0;
    if (!digits(colon + 1, 1, 5) || nbt_parse_u64(colon + 1, &value, 0) || value > 65535) {
        return false;
    }
    for (char *part = copy, *dot = NULL; part; part = dot ? dot + 1 : NULL) {
        if ((dot = strchr(part, '.')) != NULL) {
            *dot = 0;
        }
        if (++parts > 4 || !digits(part, 1, 3) || nbt_parse_u64(part, &value, 0) || value > 255) {
            return false;
        }
    }
    return parts == 4;
}

int optionalField(const char *field, char *out, size_t size, size_t max, unsigned flags) {
    if (!strcmp(field, "-")) {
        out[0] = 0;
        return 0;
    }
    if (!nbt_token_valid(field, max, flags) || strlen(field) >= size) {
        return -1;
    }
    strcpy(out, field);
    return 0;
}

int parseNames(const char *reply, const char *tag, char *copy, char **f, uint64_t *count) {
    char number[8];
    const size_t tagLength = strlen(tag);
    if (strncmp(reply, tag, tagLength) || reply[tagLength] != '\t') {
        return -1;
    }
    const char *tab = reply + tagLength;
    size_t i = 0;
    for (; tab[1 + i] && tab[1 + i] != '\t'; ++i) {
        if (i + 1 >= sizeof(number)) {
            return -1;
        }
        number[i] = tab[1 + i];
    }
    number[i] = 0;
    return !digits(number, 1, 2) || nbt_parse_u64(number, count, 0) || *count > kAppsMax ||
                   ReplyParser::split(copy, reply, f, static_cast<size_t>(*count) + 2)
               ? -1
               : 0;
}

// "<application>" or "<application>|<value>": the value ("" without), NULL if malformed.
const char *entry(char *field, size_t valueMax) {
    char *value = strchr(field, '|');
    if (value) {
        *value++ = 0;
    }
    const bool ok = !value || (*value && strlen(value) <= valueMax);
    return ok && nbt_token_valid(field, kIdMax, 0) ? (value ? value : "") : NULL;
}

} // namespace

int ReplyParser::split(char *copy, const char *reply, char **fields, size_t want) {
    const size_t length = strlen(reply);
    size_t count = 1;
    if (!length || length >= kReplyMax || want > kFieldsMax) {
        return -1;
    }
    memcpy(copy, reply, length + 1);
    fields[0] = copy;
    for (char *p = copy; *p; ++p) {
        const unsigned char ch = static_cast<unsigned char>(*p);
        if (ch != '\t' && (ch < 32 || ch > 126)) {
            return -1;
        }
        if (*p != '\t') {
            continue;
        }
        if (count == want) {
            return -1;
        }
        *p = 0;
        fields[count++] = p + 1;
    }
    return count == want ? 0 : -1;
}

bool ReplyParser::isError(const char *reply) {
    return !strncmp(reply, "ERR ", 4) && nbt_token_valid(reply + 4, 32, 0);
}

bool ReplyParser::samePackage(const WorkerStatus &a, const WorkerStatus &b) {
    return a.state == W_VERIFIED && b.state == W_VERIFIED && !strcmp(a.app, b.app) &&
           !strcmp(a.proposed, b.proposed) && a.sequence == b.sequence &&
           !strcmp(a.digest, b.digest) && !strcmp(a.developer, b.developer) &&
           a.permissions == b.permissions && a.newPermissions == b.newPermissions;
}

int ReplyParser::parseStatus(const char *reply, WorkerStatus &s) {
    char copy[kReplyMax], *f[11];
    // The ninth field, the developer key's name, came with developer keys; the
    // tenth, `perm:<hex>:<hex>`, with permissions (docs/permissions.md); the
    // eleventh, `run:<index>:<total>`, with update runs, or `batch:<count>`
    // (a batch's review) and `batch:<count>:<installed>` (its end) with update
    // batches (PROTOCOL.md), or `recv:<received>:<count>` while a batch arrives.
    const bool eleven = reply && !split(copy, reply, f, 11);
    unsigned runIndex = 0, runTotal = 0, batchTotal = 0, batchInstalled = 0, recvDone = 0,
             recvTotal = 0;
    bool batchDone = false;
    char runEnd = 0;
    if (eleven && !strncmp(f[10], "batch:", 6)) {
        const int n = sscanf(f[10], "batch:%2u:%2u%c", &batchTotal, &batchInstalled, &runEnd);
        batchDone = n == 2;
        if ((n != 1 && n != 2) || (!batchTotal && !batchDone) || batchTotal > 16 ||
            batchInstalled > batchTotal || !isdigit(static_cast<unsigned char>(f[10][6])) ||
            (batchDone && !isdigit(static_cast<unsigned char>(f[10][strlen(f[10]) - 1])))) {
            return -1;
        }
    } else if (eleven && !strncmp(f[10], "recv:", 5)) {
        if (sscanf(f[10], "recv:%2u:%2u%c", &recvDone, &recvTotal, &runEnd) != 2 || !recvTotal ||
            recvDone > recvTotal || recvTotal > 16 ||
            !isdigit(static_cast<unsigned char>(f[10][5]))) {
            return -1;
        }
    } else if (eleven && (sscanf(f[10], "run:%2u:%2u%c", &runIndex, &runTotal, &runEnd) != 2 ||
                          !runIndex || runIndex > runTotal || runTotal > 16)) {
        return -1;
    }
    const bool ten = eleven || (reply && !split(copy, reply, f, 10));
    const bool nine = ten || (reply && !split(copy, reply, f, 9));
    unsigned granted = 0, added = 0;
    if (!reply || (!nine && split(copy, reply, f, 8)) || strcmp(f[0], "STATUS") ||
        (ten && nbt_permissions_parse(f[9], &granted, &added))) {
        return -1;
    }
    memset(&s, 0, sizeof(s));
    s.permissions = granted;
    s.newPermissions = added;
    s.runIndex = runIndex;
    s.runTotal = runTotal;
    s.batchTotal = batchTotal;
    s.batchInstalled = batchInstalled;
    s.batchDone = batchDone;
    s.recvDone = recvDone;
    s.recvTotal = recvTotal;
    if (nine && strcmp(f[8], "-")) {
        const size_t n = strlen(f[8]);
        if (!n || n >= sizeof(s.developer) || f[8][0] == ' ' || f[8][n - 1] == ' ' ||
            strchr(f[8], '|')) {
            return -1;
        }
        strcpy(s.developer, f[8]);
    }
    if (strlen(f[1]) != 1 || f[1][0] < '0' || f[1][0] > '7') {
        return -1;
    }
    s.state = f[1][0] - '0';
    if (optionalField(f[2], s.app, sizeof(s.app), kIdMax, 0) ||
        optionalField(f[3], s.installed, sizeof(s.installed), kIdMax,
                      NBT_TOKEN_UPPER | NBT_TOKEN_DOT) ||
        optionalField(f[4], s.proposed, sizeof(s.proposed), kIdMax,
                      NBT_TOKEN_UPPER | NBT_TOKEN_DOT) ||
        !digits(f[5], 1, 20) || nbt_parse_u64(f[5], &s.sequence, 0) || !f[7][0] ||
        strlen(f[7]) >= sizeof(s.message)) {
        return -1;
    }
    if (!strcmp(f[6], "-")) {
        s.digest[0] = 0;
    } else if (hex64(f[6])) {
        memcpy(s.digest, f[6], 65);
    } else {
        return -1;
    }
    if (strcmp(f[7], "-")) {
        strcpy(s.message, f[7]);
    }
    if (batchTotal && !batchDone) { // a batch's review: its digest, no application
        if (s.state != W_VERIFIED || s.app[0] || s.proposed[0] || !s.digest[0] || s.sequence) {
            return -1;
        }
    } else if (s.batchDone) { // a batch's end
        if ((s.state != W_INSTALLED && s.state != W_FAILED) || s.proposed[0] || s.digest[0] ||
            s.sequence) {
            return -1;
        }
    } else if (s.state == W_VERIFIED || s.state == W_INSTALLING) {
        if (!s.app[0] || !s.proposed[0] || !s.digest[0]) {
            return -1;
        }
    } else if (s.digest[0] || s.sequence || (s.proposed[0] && s.state != W_RECEIVING)) {
        return -1; // a package arriving may say its version: its manifest's, not checked yet
    }
    return 0;
}

int ReplyParser::parseProgress(const char *reply, unsigned &step, unsigned &percent) {
    char copy[kReplyMax], *f[3];
    uint64_t a = 0, b = 0;
    if (!reply || split(copy, reply, f, 3) || strcmp(f[0], "PROGRESS") || !digits(f[1], 1, 1) ||
        !digits(f[2], 1, 3) || nbt_parse_u64(f[1], &a, 0) || nbt_parse_u64(f[2], &b, 0) ||
        a > NBT_STEPS || b > 100) {
        return -1;
    }
    step = static_cast<unsigned>(a);
    percent = static_cast<unsigned>(b);
    return 0;
}

int ReplyParser::parseApps(UiController &ui, const char *reply) {
    char copy[kReplyMax], *f[kFieldsMax];
    uint64_t count = 0;
    if (parseNames(reply, "APPS", copy, f, &count)) {
        return -1;
    }
    ui.appCount = 0; // a malformed list is a protocol error: the GUI stops
    for (size_t i = 0; i < count; ++i) {
        const char *value = entry(f[i + 2], 6); // "update": disabled until updated
        if (!value || (value[0] && strcmp(value, "update")) ||
            ui.appIndex(f[i + 2]) != ui.appCount) { // or listed twice
            return -1;
        }
        ui.needsUpdate[i] = value[0] != 0;
        strcpy(ui.apps[ui.appCount++], f[i + 2]);
    }
    memset(ui.running, 0, sizeof(ui.running));
    memset(ui.service, 0, sizeof(ui.service));
    memset(ui.appStatus, 0, sizeof(ui.appStatus));
    return 0;
}

// RUNNING ("<app>|<status>" or "<app>") or SERVICES (`status` NULL): each app once.
static int parseAppSet(UiController &ui, const char *reply, const char *head, unsigned char *flags,
                       char (*status)[kAppStatusMax + 1]) {
    char copy[kReplyMax], *f[kFieldsMax];
    unsigned char set[kAppsMax] = {};
    char text[kAppsMax][kAppStatusMax + 1] = {};
    uint64_t count = 0;
    if (parseNames(reply, head, copy, f, &count)) {
        return -1;
    }
    bool target = false; // RUNNING also lists the self test's applications, never listed
    for (size_t i = 0; i < count; ++i) {
        const char *value = entry(f[i + 2], status ? kAppStatusMax : 0);
        target = target || (value && !strcmp(f[i + 2], ui.target));
        const size_t j = value ? ui.appIndex(f[i + 2]) : ui.appCount;
        if (j == ui.appCount && value && nbt_app_bundled(f[i + 2])) {
            continue;
        }
        if (j == ui.appCount || set[j]) {
            return -1;
        }
        set[j] = 1;
        strcpy(text[j], value);
    }
    memcpy(flags, set, sizeof(set));
    if (status) { // RUNNING
        memcpy(status, text, sizeof(text));
        ui.targetRunning = target;
    }
    return 0;
}
int ReplyParser::parseRunning(UiController &ui, const char *reply) {
    return parseAppSet(ui, reply, "RUNNING", ui.running, ui.appStatus);
}
int ReplyParser::parseServices(UiController &ui, const char *reply) {
    return parseAppSet(ui, reply, "SERVICES", ui.service, NULL);
}

// No credential in the session reply: the QR contains Wi-Fi details only.
int ReplyParser::parseSession(UiController &ui, const char *reply) {
    char copy[kReplyMax], *f[4];
    const bool wifi = !split(copy, reply, f, 4);
    if ((!wifi && split(copy, reply, f, 2)) || strcmp(f[0], "SESSION") || !validHost(f[1]) ||
        (wifi && (!wifiSsidValid(f[2]) || !wifiPassValid(f[3])))) {
        nbt_clear(copy, sizeof(copy));
        return -1;
    }
    ui.go(Waiting);
    ui.message[0] = ui.app[0] = 0;
    strcpy(ui.host, f[1]);
    const bool ok = !wifi || ui.setWifi(f[2], f[3]);
    nbt_clear(copy, sizeof(copy));
    return ok ? 0 : -1;
}

} // namespace gui
} // namespace nbt
