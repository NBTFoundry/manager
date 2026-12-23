// SPDX-License-Identifier: MPL-2.0
// Who is on the MOST bus, and what the controllers report (vmost_client.hpp).
#ifndef __QNX__

#include "vmost_client.hpp"

#include "nbt/log.h"

#include <string.h>

namespace nbt {
namespace most {
namespace vmost {
namespace {

const uint8_t kAnyDevice = 0xff; // iDrive's programs give FFFF as their address

/* vmostd passes on a function's reports to the programs that asked for them alone. */
struct Reports {
    uint8_t fblock, instFirst, instLast;
    uint8_t count;
    uint16_t functions[3];
};
const Reports kReports[] = {{0xe5, 0x01, 0x02, 2, {0xc10, 0xc20, 0}}, // docs/controller-input.md
                            {0xe5, 0x03, 0xff, 3, {0xc46, 0xc47, 0xc4f}},
                            {0x15, 0x0c, 0x0c, 1, {0xc02, 0, 0}}};

/* The device that has `key` (fblock << 8 | inst) by the registry; 0: none. */
uint16_t deviceOf(const Client &client, uint16_t key) {
    for (size_t i = 0; i + 4 <= client.registryBytes; i += 4) {
        const uint8_t *entry = client.registry + i;
        if ((entry[2] << 8 | entry[3]) == key) {
            return static_cast<uint16_t>(entry[0] << 8 | entry[1]);
        }
    }
    return 0;
}

} // namespace

void askRegistry(Client &client, unsigned attempt) {
    // The network master is the ring's first node; BMW's own example asks every node.
    const uint16_t masters[] = {0x0400, 0x03c8};
    const Message message = {masters[attempt % 2],
                             kRegistryKey >> 8,
                             kRegistryKey & 0xff,
                             kRegistryFunction,
                             1,
                             0,
                             NULL,
                             0};
    (void)client.send(&message);
}

void askReports(Client &client) {
    uint16_t wanted[kKeysMax], keys[kKeysMax], devices[kKeysMax];
    size_t wantedCount = 0, count = 0;
    {
        core::LockGuard guard(client.lock);
        wantedCount = client.keyCount;
        memcpy(wanted, client.keys, wantedCount * sizeof(wanted[0]));
        for (size_t i = 0; i < client.keyCount; ++i) {
            const uint16_t device = deviceOf(client, client.keys[i]);
            if (device) {
                keys[count] = client.keys[i];
                devices[count++] = device;
            }
        }
    }
    for (size_t i = 0; i < wantedCount; ++i) {
        (void)client.shadow(static_cast<uint8_t>(wanted[i] >> 8), static_cast<uint8_t>(wanted[i]));
    }
    for (size_t i = 0; i < count; ++i) {
        const uint8_t fblock = static_cast<uint8_t>(keys[i] >> 8);
        const uint8_t inst = static_cast<uint8_t>(keys[i]);
        for (size_t j = 0; j < sizeof(kReports) / sizeof(kReports[0]); ++j) {
            const Reports &reports = kReports[j];
            if (reports.fblock != fblock || inst < reports.instFirst || inst > reports.instLast) {
                continue;
            }
            uint8_t data[3 + 2 * 3] = {1 /* SetFunction */, kAnyDevice, kAnyDevice};
            for (unsigned k = 0; k < reports.count; ++k) {
                data[3 + 2 * k] = static_cast<uint8_t>(reports.functions[k] >> 8);
                data[4 + 2 * k] = static_cast<uint8_t>(reports.functions[k]);
            }
            const Message message = {devices[i], fblock,
                                     inst,       kNotification,
                                     0,          static_cast<uint16_t>(3 + 2 * reports.count),
                                     data,       0};
            const int failed = client.send(&message);
            nbt_logf("MOST: reports of %02X.%02X at %04X %s", fblock, inst, devices[i],
                     failed ? "not asked for" : "asked for");
        }
    }
}

size_t registryPayload(Client &client, uint8_t *payload, size_t size) {
    core::LockGuard guard(client.lock);
    const size_t bytes = client.registryBytes < size - 4 ? client.registryBytes : (size - 4) & ~3u;
    put32(payload, static_cast<uint32_t>(bytes / 4));
    for (size_t i = 0; i < bytes; i += 4) {
        const uint8_t *entry = client.registry + i;
        put16(payload + 4 + i, static_cast<unsigned>(entry[0] << 8 | entry[1]));
        put16(payload + 6 + i, static_cast<unsigned>(entry[2] << 8 | entry[3]));
    }
    return 4 + bytes;
}

} // namespace vmost
} // namespace most
} // namespace nbt

#endif
