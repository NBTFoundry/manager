// SPDX-License-Identifier: MPL-2.0
// Capability `wifi` (bridge 1.21, docs/wifi-bridge.md).
#include "nbt/core/secure.hpp"
#include "nbt/core/system.hpp"
#include "nbt/log.h"
#include "nbt/platform/unit.hpp"
#include "nbt/process/car_link_services.hpp"
#include "nbt/process/wireless_log.hpp"
#include "nbt/worker/access_point.hpp"
#include "nbt/worker/phone_network.hpp"
#include "nbt/worker/wifi_direct.hpp"

#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

namespace nbt {
namespace process {

namespace {

const char *interfaceOf(uint8_t network) {
    const char *name = network == NBT_WIFI_DIRECT ? "wfd0" : platform::accessPoint();
#ifdef NBT_TESTING
    const char *test =
        getenv(network == NBT_WIFI_DIRECT ? "NBT_TEST_WIFI_DIRECT_IF" : "NBT_TEST_WIFI_HOTSPOT_IF");
    if (test && test[0]) {
        name = test;
    }
#endif
    return name;
}

bool parseMac(const char *text, uint8_t out[6]) {
    unsigned b[6];
    if (strlen(text) != 17 ||
        sscanf(text, "%2x:%2x:%2x:%2x:%2x:%2x", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) != 6) {
        return false;
    }
    for (unsigned i = 0; i < 6; ++i) {
        out[i] = static_cast<uint8_t>(b[i]);
    }
    return true;
}

uint64_t clockMs() {
    const core::Result<uint64_t> at = core::monotonicMs();
    return at.ok() ? at.value() : 0;
}

/* A uaputl value as one log token: [A-Za-z0-9./+-] kept, spaces as '-', "?" when empty. */
const char *token(const char *value, char *out, size_t capacity) {
    size_t used = 0;
    for (const char *p = value; *p && used + 1 < capacity; ++p) {
        const char c = *p;
        const bool kept = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                          (c >= '0' && c <= '9') || c == '.' || c == '/' || c == '+' || c == '-';
        if (kept || (c == ' ' && used && out[used - 1] != '-' && p[1] && p[1] != ' ')) {
            out[used++] = kept ? c : '-';
        }
    }
    out[used] = 0;
    return used ? out : "?";
}

/* The access point as the first answer found it, then what uaputl says of it (after the
 * answer: the reads take a few hundred milliseconds). */
void logAccessPoint(const nbt_wifi_ap &ap, uint64_t askedMs) {
    const uint64_t answeredMs = clockMs();
    if (!ap.up) {
        wirelessLog("wifi %s down", ap.ifname);
        return;
    }
    wirelessLog("wifi %s up creds=%s read=%lums", ap.ifname,
                ap.passes && ap.ssid[0] ? "ok" : "unread",
                static_cast<unsigned long>(answeredMs - askedMs));
    worker::AccessPointDetails d;
    if (!worker::accessPointDetails(answeredMs + 5000u, &d)) {
        wirelessLog("wifi %s details unread", ap.ifname);
        return;
    }
    char mode[16], bss[16], protocol[24], cipher[24];
    const char *band = d.channel >= 1 && d.channel <= 14    ? "2.4GHz"
                       : d.channel >= 32 && d.channel < 200 ? "5GHz"
                                                            : "?";
    wirelessLog("wifi %s ch=%u band=%s mode=%s bss=%s sec=%s cipher=%s read=%lums", ap.ifname,
                d.channel, band, token(d.mode, mode, sizeof(mode)), token(d.bss, bss, sizeof(bss)),
                token(d.protocol, protocol, sizeof(protocol)),
                token(d.cipher, cipher, sizeof(cipher)),
                static_cast<unsigned long>(clockMs() - answeredMs));
}

} // namespace

bool wifiFacts(uint8_t network, nbt_wifi_ap *out) {
    if (!out || network > NBT_WIFI_DIRECT) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->network = network;
    const char *iface = interfaceOf(network);
    if (strlen(iface) > NBT_WIFI_IFNAME_MAX) {
        return false;
    }
    memcpy(out->ifname, iface, strlen(iface) + 1);
    if (network == NBT_WIFI_DIRECT && !platform::unit().phoneGroup) {
        return true;
    }
    char ip[40] = {0}, mac[18] = {0};
    struct in_addr address;
    if (worker::interfaceReady(iface, ip) && inet_pton(AF_INET, ip, &address) == 1) {
        out->up = NBT_WIFI_UP;
        memcpy(out->ip, &address, 4);
    }
    worker::phoneBssid(iface, mac);
    (void)parseMac(mac, out->bssid);
    if (network == NBT_WIFI_HOTSPOT) {
        if (platform::unit().apTool || platform::unit().apConfig) {
            if (out->up == NBT_WIFI_UP) {
                const core::Result<uint64_t> at = core::monotonicMs();
                if (at.ok() &&
                    worker::accessPointCredentials(at.value() + 2500u, out->ssid, out->pass[0])) {
                    out->passes = 1;
                } else {
                    out->ssid[0] = 0;
                    out->passes = 0;
                }
            }
            return true;
        }
        char pass[2][worker::kWifiPassMax + 1];
        out->passes = static_cast<uint8_t>(worker::savedHotspot(out->ssid, pass));
        for (unsigned i = 0; i < out->passes; ++i) {
            memcpy(out->pass[i], pass[i], sizeof(out->pass[i]));
        }
        core::secureClear(pass, sizeof(pass));
        return true;
    }
    // Wi-Fi Direct: the group as the worker last brought it up, else the car's
    // files (WFDPass.conf, the name from the CarPlay configs or persistency).
    if (worker::readWfdLive(out->ssid, out->pass[0])) {
        out->passes = 1;
        return true;
    }
    out->ssid[0] = 0;
    if (worker::readSavedWfdPassphrase(out->pass[0])) {
        out->passes = 1;
    }
    (void)worker::savedWfdSsid(out->ssid, NULL);
    return true;
}

WifiService::~WifiService() {
    stopThread();
}

bool WifiService::start(const char *app, int fd) {
    return startThread(app, fd);
}

void WifiService::stop() {
    stopThread();
}

void WifiService::datagram(const uint8_t *data, size_t size) {
    uint8_t kind = 0, network = 0;
    if (nbt_wifi_wire_decode(data, size, &kind, &network, NULL) || kind != NBT_WIFI_ASK) {
        return; // only questions come this way
    }
    nbt_wifi_ap ap;
    uint8_t out[NBT_WIFI_WIRE_MAX];
    const uint64_t askedMs = clockMs();
    const int n = wifiFacts(network, &ap) ? nbt_wifi_wire_answer(&ap, out, sizeof(out)) : -1;
    if (n > 0) {
        static bool told[2];
        const bool first = !told[network];
        if (first) {
            told[network] = true;
            nbt_logf("host %s: Wi-Fi %s: %s on %s, name %s, %u passphrase(s)", app_,
                     network == NBT_WIFI_DIRECT ? "Direct" : "hotspot", ap.up ? "up" : "down",
                     ap.ifname, ap.ssid[0] ? "known" : "unknown", static_cast<unsigned>(ap.passes));
        }
        (void)tell(out, static_cast<size_t>(n));
        if (first && network == NBT_WIFI_HOTSPOT && wirelessLogOn()) {
            logAccessPoint(ap, askedMs);
        }
    }
    core::secureClear(&ap, sizeof(ap));
    core::secureClear(out, sizeof(out));
}

} // namespace process
} // namespace nbt
