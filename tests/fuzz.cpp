// SPDX-License-Identifier: MPL-2.0
#include <zlib.h>
#include <zstd.h>

#include "nbt/accessory_wire.h"
#include "nbt/bridge.h"
#include "nbt/bridge_hold.h"
#include "nbt/capture/classifier.h"
#include "nbt/capture/control.h"
#include "nbt/capture/route.h"
#include "nbt/capture_wire.h"
#include "nbt/ccs.h"
#include "nbt/cds_policy.h"
#include "nbt/controller_config.h"
#include "nbt/core/span.hpp"
#include "nbt/core/unique_fd.hpp"
#include "nbt/crypto/ec_public_key.hpp"
#include "nbt/diag/standstill.hpp"
#include "nbt/diag_policy.h"
#include "nbt/diag_wire.h"
#include "nbt/files_policy.h"
#include "nbt/gamepad/input.hpp"
#include "nbt/gamepad/reports.hpp"
#include "nbt/gui/car_language.hpp"
#include "nbt/gui/focus_loss.hpp"
#include "nbt/gui/phone_wake.hpp"
#include "nbt/gui/shortcut_record.hpp"
#include "nbt/gui/text.hpp"
#include "nbt/gui/touch_input.hpp"
#include "nbt/gui/worker_text.hpp"
#include "nbt/hud_wire.h"
#include "nbt/lifecycle/transactions.hpp"
#include "nbt/model/installed_record.hpp"
#include "nbt/model/language.hpp"
#include "nbt/most.h"
#include "nbt/most/tunnel.hpp"
#include "nbt/most_policy.h"
#include "nbt/net_policy.h"
#include "nbt/package/manifest_scanner.hpp"
#include "nbt/package/package_verifier.hpp"
#include "nbt/package/patch.hpp"
#include "nbt/package/payload_note.hpp"
#include "nbt/package/release_verifier.hpp"
#include "nbt/package/tar_extractor.hpp"
#include "nbt/process/capture_service.hpp"
#include "nbt/process/car_link_services.hpp"
#include "nbt/settings.h"
#include "nbt/spp_wire.h"
#include "nbt/storage/starter_config.hpp"
#include "nbt/storage/zip_archive.hpp"
#include "nbt/tap_policy.h"
#include "nbt/tap_wire.h"
#include "nbt/touch/input.hpp"
#include "nbt/usb/apple_mux.hpp"
#include "nbt/wifi_wire.h"
#include "nbt/worker/control_protocol.hpp"
#include "nbt/worker/http.hpp"
#include "nbt/worker/phone_actions.hpp"
#include "nbt/worker/phone_wire.hpp"
#include "nbt/worker/usb_files.hpp"
#include "nbt/worker/wifi_direct_most.hpp"

#include <algorithm>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <vector>

namespace {

const size_t kInputMax = 16384;

enum Target {
    GamepadWire,
    GamepadGip,
    GamepadSony,
    Http,
    PhoneWire,
    AppleMux,
    PhoneSignature,
    PhonePair,
    PhoneContext,
    Control,
    PackageHeader,
    PackageManifest,
    ReleaseManifest,
    SettingsSchema,
    SettingsValues,
    ControllerConfig,
    InstalledRecord,
    Journal,
    MostCodec,
    MostJoiner,
    Ccs,
    MostPolicy,
    FilesPolicy,
    BridgeRequirement,
    BridgeStatus,
    WfdMost,
    CaptureControl,
    CaptureStream,
    StarterConfigTarget,
    LanguageTarget,
    CdsPolicy,
    NetPolicy,
    DiagTarget,
    BridgeHold,
    ZipArchiveTarget,
    PayloadNoteTarget,
    TouchFrameTarget,
    MostTunnel,
    ZstdStream,
    PatchHeader,
    PatchSegments,
    AccessoryWire,
    WifiWire,
    SppWire,
    TapWire,
    TapPolicy,
    TapFrame,
    CaptureWire,
    HudWire,
    CaptureBand
};

struct TargetName {
    const char *name;
    Target target;
};

const TargetName kTargets[] = {{"gamepad-wire", GamepadWire},
                               {"gamepad-gip", GamepadGip},
                               {"gamepad-sony", GamepadSony},
                               {"http", Http},
                               {"phone-wire", PhoneWire},
                               {"apple-mux", AppleMux},
                               {"phone-signature", PhoneSignature},
                               {"phone-pair", PhonePair},
                               {"phone-context", PhoneContext},
                               {"control", Control},
                               {"package-header", PackageHeader},
                               {"package-manifest", PackageManifest},
                               {"release-manifest", ReleaseManifest},
                               {"settings-schema", SettingsSchema},
                               {"settings-values", SettingsValues},
                               {"controller-config", ControllerConfig},
                               {"installed-record", InstalledRecord},
                               {"journal", Journal},
                               {"most-codec", MostCodec},
                               {"most-joiner", MostJoiner},
                               {"ccs", Ccs},
                               {"most-policy", MostPolicy},
                               {"files-policy", FilesPolicy},
                               {"bridge-requirement", BridgeRequirement},
                               {"bridge-status", BridgeStatus},
                               {"wfd-most", WfdMost},
                               {"capture-control", CaptureControl},
                               {"capture-stream", CaptureStream},
                               {"starter-config", StarterConfigTarget},
                               {"language", LanguageTarget},
                               {"cds-policy", CdsPolicy},
                               {"net-policy", NetPolicy},
                               {"diag", DiagTarget},
                               {"bridge-hold", BridgeHold},
                               {"zip-archive", ZipArchiveTarget},
                               {"payload-note", PayloadNoteTarget},
                               {"touch-frame", TouchFrameTarget},
                               {"most-tunnel", MostTunnel},
                               {"zstd-stream", ZstdStream},
                               {"patch-header", PatchHeader},
                               {"patch-segments", PatchSegments},
                               {"accessory-wire", AccessoryWire},
                               {"wifi-wire", WifiWire},
                               {"spp-wire", SppWire},
                               {"tap-wire", TapWire},
                               {"tap-policy", TapPolicy},
                               {"tap-frame", TapFrame},
                               {"capture-wire", CaptureWire},
                               {"hud-wire", HudWire},
                               {"capture-band", CaptureBand}};

class Mutator {
public:
    explicit Mutator(uint32_t seed) : state_(seed ? seed : 1) {
    }

    uint32_t next() {
        state_ ^= state_ << 13;
        state_ ^= state_ >> 17;
        state_ ^= state_ << 5;
        return state_;
    }

    size_t below(size_t limit) {
        return limit ? static_cast<size_t>(next() % limit) : 0;
    }

    void mutate(std::vector<uint8_t> *bytes) {
        const unsigned operations = 1 + static_cast<unsigned>(below(6));
        for (unsigned i = 0; i < operations; ++i) {
            switch (below(6)) {
            case 0:
                if (!bytes->empty()) {
                    (*bytes)[below(bytes->size())] ^= static_cast<uint8_t>(1u << below(8));
                }
                break;
            case 1:
                if (!bytes->empty()) {
                    (*bytes)[below(bytes->size())] = static_cast<uint8_t>(next());
                }
                break;
            case 2:
                if (!bytes->empty()) {
                    const size_t at = below(bytes->size());
                    const size_t count = std::min(bytes->size() - at, 1 + below(32));
                    bytes->erase(
                        bytes->begin() + static_cast<std::vector<uint8_t>::difference_type>(at),
                        bytes->begin() +
                            static_cast<std::vector<uint8_t>::difference_type>(at + count));
                }
                break;
            case 3: {
                const size_t count = std::min(kInputMax - bytes->size(), 1 + below(32));
                const size_t at = below(bytes->size() + 1);
                bytes->insert(bytes->begin() +
                                  static_cast<std::vector<uint8_t>::difference_type>(at),
                              count, 0);
                for (size_t j = 0; j < count; ++j) {
                    (*bytes)[at + j] = static_cast<uint8_t>(next());
                }
                break;
            }
            case 4:
                if (bytes->size() < kInputMax) {
                    bytes->push_back(static_cast<uint8_t>(next()));
                }
                break;
            default:
                if (below(20) == 0) {
                    bytes->clear();
                }
                break;
            }
        }
    }

private:
    uint32_t state_;
};

class Commands : public nbt::worker::ControlHandler {
public:
    nbt::core::Status command(char *line, uint64_t nowMs) override {
        (void)line;
        (void)nowMs;
        return nbt::core::Status();
    }
};

/* A one-entry zip archive, "Game/game.cue" holding "FILE x BINARY", stored
 * (method 0) or with a deflate stream of stored blocks (method 8). */
std::vector<uint8_t> zipSeed(unsigned method) {
    static const char kName[] = "Game/game.cue";
    static const char kData[] = "FILE x BINARY";
    const uint32_t nameLength = sizeof(kName) - 1, size = sizeof(kData) - 1;
    std::vector<uint8_t> data(kData, kData + size);
    if (method == 8) { // one final stored deflate block
        const uint8_t head[] = {1, static_cast<uint8_t>(size), 0, static_cast<uint8_t>(~size),
                                0xff};
        data.insert(data.begin(), head, head + sizeof(head));
    }
    const uint32_t crc = static_cast<uint32_t>(
        crc32(0L, reinterpret_cast<const Bytef *>(kData), static_cast<uInt>(size)));
    std::vector<uint8_t> out;
    auto le = [&out](uint32_t value, unsigned bytes) {
        for (unsigned i = 0; i < bytes; ++i) {
            out.push_back(static_cast<uint8_t>(value >> (8 * i)));
        }
    };
    le(0x04034b50, 4);
    le(20, 2);
    le(0, 2);
    le(method, 2);
    le(0, 4);
    le(crc, 4);
    le(static_cast<uint32_t>(data.size()), 4);
    le(size, 4);
    le(nameLength, 2);
    le(0, 2);
    out.insert(out.end(), kName, kName + nameLength);
    out.insert(out.end(), data.begin(), data.end());
    const uint32_t central = static_cast<uint32_t>(out.size());
    le(0x02014b50, 4);
    le(20, 2);
    le(20, 2);
    le(0, 2);
    le(method, 2);
    le(0, 4);
    le(crc, 4);
    le(static_cast<uint32_t>(data.size()), 4);
    le(size, 4);
    le(nameLength, 2);
    le(0, 2);
    le(0, 2);
    le(0, 2);
    le(0, 2);
    le(0, 4);
    le(0, 4);
    out.insert(out.end(), kName, kName + nameLength);
    const uint32_t directory = static_cast<uint32_t>(out.size()) - central;
    le(0x06054b50, 4);
    le(0, 2);
    le(0, 2);
    le(1, 2);
    le(1, 2);
    le(directory, 4);
    le(central, 4);
    le(0, 2);
    return out;
}

void addSeed(std::vector<std::vector<uint8_t>> *seeds, const char *text) {
    seeds->push_back(std::vector<uint8_t>(reinterpret_cast<const uint8_t *>(text),
                                          reinterpret_cast<const uint8_t *>(text) + strlen(text)));
}

void addSeed(std::vector<std::vector<uint8_t>> *seeds, const std::string &text) {
    seeds->push_back(std::vector<uint8_t>(text.begin(), text.end()));
}

void appendBe32(std::vector<uint8_t> *bytes, uint32_t value) {
    for (unsigned shift = 32; shift; shift -= 8) {
        bytes->push_back(static_cast<uint8_t>(value >> (shift - 8)));
    }
}

void appendBe64(std::vector<uint8_t> *bytes, uint64_t value) {
    appendBe32(bytes, static_cast<uint32_t>(value >> 32));
    appendBe32(bytes, static_cast<uint32_t>(value));
}

std::string packageManifest() {
    return "app=test\npackage=00112233445566778899aabbccddeeff\nversion=v1\nsequence=1\n"
           "platform=qnx6.5-armv7le\ncompat=demo-1\nsize=52\nsha256=" +
           std::string(64, '0') + "\n";
}

/* NBTRLS1, or NBTRLS4 (`stored`): the stored digest and each component's stored size. */
std::string releaseManifest(bool stored = false) {
    static const char *const names[] = {
        "launcher",        "gui",        "worker",      "plugin_lib",
        "plugin_manifest", "plugin_xml", "plugin_text", "plugin_images"};
    std::string text = "version=v1\nsequence=1\nplatform=qnx6.5-armv7le\ncompat=demo-1\n";
    if (stored) {
        text += "stored_sha256=" + std::string(64, '1') + "\n";
    }
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        text += names[i];
        text += "_size=52\n";
        text += names[i];
        text += "_sha256=" + std::string(64, '0') + "\n";
        if (stored) {
            text += names[i];
            text += "_stored_size=40\n";
        }
    }
    return text;
}

/* `zstd -19` of a 116-byte ARM ELF head: one frame with its size. */
const uint8_t kZstdFrame[] = {0x28, 0xb5, 0x2f, 0xfd, 0x04, 0x68, 0xdd, 0x00, 0x00, 0x88,
                              0x7f, 0x45, 0x4c, 0x46, 0x01, 0x01, 0x01, 0x00, 0x02, 0x00,
                              0x28, 0x00, 0x63, 0x6f, 0x64, 0x65, 0x63, 0x03, 0x00, 0x70,
                              0x25, 0x0d, 0x30, 0x79, 0x01, 0x17, 0xec, 0x9d, 0x57, 0x45};

std::vector<std::vector<uint8_t>> seeds(Target target) {
    std::vector<std::vector<uint8_t>> out;
    switch (target) {
    case Http:
        addSeed(&out, "GET /v1/nonce HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
        addSeed(&out,
                "POST /v1/upload HTTP/1.1\r\nHost: x\r\nOrigin: http://x\r\nContent-Length: 0\r\n"
                "Content-Type: application/octet-stream\r\n\r\n");
        addSeed(&out, "POST /v1/logs/app HTTP/1.1\r\nHost: x\r\nContent-Length: 5\r\n"
                      "Content-Type: text/plain\r\nX-NBT-Key: "
                      "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\r\n\r\n");
        break;
    case AppleMux: {
        std::vector<uint8_t> seed(20, 0);
        seed[7] = 20;
        seed[11] = 2;
        out.push_back(seed);
        break;
    }
    case PhoneWire: {
        uint8_t bytes[nbt::worker::phonewire::kFrame];
        const size_t n =
            nbt::worker::phonewire::encode(bytes, nbt::worker::phonewire::Hello, 0, NULL, 0);
        out.push_back(std::vector<uint8_t>(bytes, bytes + n));
        break;
    }
    case PhoneSignature:
        out.push_back(std::vector<uint8_t>(105, 0));
        break;
    case PhonePair:
        addSeed(&out, "NBTPAIR1\nname=Phone\nkey=00\n");
        break;
    case PhoneContext:
        addSeed(&out, "{\"speedActual\":0}");
        addSeed(&out,
                "{\"graphicalContext\":{\"visibleContext\":523,\"focusIndex\":0,\"listIndex\":-1,"
                "\"widgetType\":\"LT_Table_ID6L_Pad_Title\",\"menuTitle\":\"Menu\",\"appType\":"
                "\"0\"}}");
        break;
    case Control:
        addSeed(&out, "HELLO 1\nSTATUS\nLIST\nQUIT\n");
        addSeed(&out, "garbage without a newline");
        break;
    case PackageHeader: {
        const std::string manifest = packageManifest();
        std::vector<uint8_t> bytes;
        addSeed(&out, manifest);
        const std::vector<uint8_t> text = out.front();
        out.clear();
        bytes.insert(bytes.end(), reinterpret_cast<const uint8_t *>("NBTMGR1\n"),
                     reinterpret_cast<const uint8_t *>("NBTMGR1\n") + 8);
        appendBe32(&bytes, static_cast<uint32_t>(text.size()));
        appendBe32(&bytes, NBT_SIGNATURE_SIZE);
        appendBe64(&bytes, 52);
        bytes.insert(bytes.end(), text.begin(), text.end());
        bytes.resize(bytes.size() + NBT_SIGNATURE_SIZE, 0);
        const size_t payload = bytes.size();
        bytes.resize(payload + 52, 0);
        bytes[payload] = 0x7f;
        bytes[payload + 1] = 'E';
        bytes[payload + 2] = 'L';
        bytes[payload + 3] = 'F';
        bytes[payload + 4] = 1;
        bytes[payload + 5] = 1;
        bytes[payload + 6] = 1;
        bytes[payload + 16] = 2;
        bytes[payload + 18] = 40;
        out.push_back(bytes);
        break;
    }
    case PackageManifest:
        addSeed(&out, packageManifest());
        addSeed(&out, "app=test\n");
        addSeed(&out, packageManifest() +
                          "setting=a|A|x|x,y\nproperty=Upstream|1.9.117\ntext=About.\ntext=\n");
        // NBTMGR2: the zstd bytes' size and digest after the executable's.
        addSeed(&out, packageManifest() + "stored_size=52\nstored_sha256=" + std::string(64, '1') +
                          "\nproperty=Upstream|1.9.117\n");
        break;
    case ReleaseManifest: {
        addSeed(&out, releaseManifest());
        // NBTRLS3: named components after the fixed roles.
        std::string named = releaseManifest();
        for (const char *name : {"runner", "later_data"}) {
            named +=
                std::string(name) + "_size=52\n" + name + "_sha256=" + std::string(64, 'a') + "\n";
        }
        addSeed(&out, named);
        std::string stored = releaseManifest(true);
        stored +=
            "runner_size=52\nrunner_sha256=" + std::string(64, 'a') + "\nrunner_stored_size=40\n";
        addSeed(&out, stored);
        break;
    }
    case ZstdStream: {
        out.push_back(std::vector<uint8_t>(kZstdFrame, kZstdFrame + sizeof(kZstdFrame)));
        std::vector<uint8_t> twice(kZstdFrame, kZstdFrame + sizeof(kZstdFrame));
        twice.insert(twice.end(), kZstdFrame, kZstdFrame + sizeof(kZstdFrame));
        out.push_back(twice);
        break;
    }
    case PatchHeader: {
        // An application's patch, unsigned: its own package's head, then a segment.
        const std::string package = packageManifest();
        std::vector<uint8_t> head;
        const uint8_t *magic = reinterpret_cast<const uint8_t *>("NBTMGR1\n");
        head.insert(head.end(), magic, magic + 8);
        appendBe32(&head, static_cast<uint32_t>(package.size()));
        appendBe32(&head, NBT_SIGNATURE_SIZE);
        appendBe64(&head, 52);
        head.insert(head.end(), package.begin(), package.end());
        head.resize(head.size() + NBT_SIGNATURE_SIZE + 20, 0);
        const std::string zeros(64, '0');
        const std::string lines =
            "app=test\nversion=v1\nbase_size=52\nbase_sha256=" + zeros +
            "\nsize=52\nsha256=" + zeros + "\nhead_size=" + std::to_string(head.size() - 20) +
            "\nsegments_size=20\nassets=none\nstored_size=" + std::to_string(head.size()) +
            "\nstored_sha256=" + zeros + "\n";
        std::vector<uint8_t> patch;
        magic = reinterpret_cast<const uint8_t *>("NBTDLT1\n");
        patch.insert(patch.end(), magic, magic + 8);
        appendBe32(&patch, static_cast<uint32_t>(lines.size()));
        appendBe32(&patch, NBT_SIGNATURE_SIZE);
        patch.insert(patch.end(), lines.begin(), lines.end());
        patch.resize(patch.size() + NBT_SIGNATURE_SIZE, 0);
        patch.insert(patch.end(), head.begin(), head.end());
        out.push_back(patch);
        break;
    }
    case PatchSegments: {
        std::vector<uint8_t> segment;
        appendBe32(&segment, 16);
        appendBe32(&segment, 4096);
        appendBe32(&segment, sizeof(kZstdFrame));
        segment.insert(segment.end(), kZstdFrame, kZstdFrame + sizeof(kZstdFrame));
        out.push_back(segment);
        break;
    }
    case SettingsSchema:
        addSeed(&out, "NBTSETTINGS1\nsetting=mode|Mode|on|on,off\n");
        break;
    case SettingsValues:
        addSeed(&out, "NBTVALUES1\nmode=off\n");
        break;
    case ControllerConfig:
        addSeed(
            &out,
            "NBTCTL1\nknob_instance=03\nccs_instance=01\ninstances=01,03\ninvert=0\n"
            "knob_menu_slot=0\nknob_back_slot=1\nccs_menu_slot=0\nccs_back_slot=1\nrelease=0\n");
        break;
    case InstalledRecord:
        addSeed(&out, "NBTSTATE1\nsequence=00000000000000000001\nhighwater=00000000000000000001\n"
                      "version=v1\nsha256="
                      "0000000000000000000000000000000000000000000000000000000000000000\n");
        break;
    case Journal:
        addSeed(&out,
                "NBTJ1\ntx=00112233445566778899aabbccddeeff\nphase=PREPARED\n"
                "old_sequence=00000000000000000001\nold_highwater=00000000000000000001\nold_"
                "version=v1\n"
                "old_sha256=0000000000000000000000000000000000000000000000000000000000000000\n"
                "new_sequence=00000000000000000002\nnew_highwater=00000000000000000002\nnew_"
                "version=v2\n"
                "new_sha256=1111111111111111111111111111111111111111111111111111111111111111\n");
        break;
    case GamepadWire: {
        nbt_gamepad_wire_state st = {};
        uint8_t data[NBT_GAMEPAD_WIRE_SIZE];
        st.connected = 1;
        (void)nbt_gamepad_wire_encode(&st, data, sizeof(data));
        out.push_back(std::vector<uint8_t>(data, data + sizeof(data)));
        break;
    }
    case GamepadGip: {
        uint8_t data[18] = {0x20, 0, 1, 14};
        out.push_back(std::vector<uint8_t>(data, data + sizeof(data)));
        break;
    }
    case GamepadSony: {
        uint8_t data[64] = {1, 128, 128, 128, 128, 8, 0, 0, 8};
        out.push_back(std::vector<uint8_t>(data, data + sizeof(data)));
        break;
    }
    case MostCodec:
    case MostJoiner: {
        std::vector<uint8_t> bytes(32, 0);
        bytes[28] = 0x46;
        bytes[29] = 0x0c;
        out.push_back(bytes);
        bytes[4] = 2;
        bytes[5] = 0;
        bytes[8] = 1;
        bytes[16] = 19;
        out.push_back(bytes);
        break;
    }
    case Ccs: {
        const uint8_t rotary[] = {1, 0, 9, 0, 0, 0, 0, 0xff};
        const uint8_t keys[] = {1, 0, 0, 0, 0, 0, 0};
        out.push_back(std::vector<uint8_t>(rotary, rotary + sizeof(rotary)));
        out.push_back(std::vector<uint8_t>(keys, keys + sizeof(keys)));
        break;
    }
    case MostPolicy:
        addSeed(&out, "rx:05.00.621,rx:E5.*.*,tx:82.00.*,ctl:E5.03");
        addSeed(&out, "sub:05.00.621,rx:*.*.*");
        addSeed(&out, "rx:05.00.621,sub:05.*.621,tx:05.00.001");
        break;
    case FilesPolicy:
        addSeed(&out, "sfc,smc,fig,swc|16|1024");
        addSeed(&out, "cue,bin,chd,m3u|700|8000|folders=m3u,cue");
        addSeed(&out, "a,b,c,d,e,f,g,h,i,j,k,l,m,n,o,p|4096|65536");
        addSeed(&out, "Super Game (Europe) [!].sfc");
        break;
    case BridgeRequirement:
        addSeed(&out, "bridge=1.1\nbridge-uses=most\nbridge-optional=show\n"
                      "bridge-most=rx:05.00.621,tx:82.00.*,ctl:E5.03\n");
        addSeed(&out, "bridge=1.2\nbridge-uses=most\nbridge-optional=\n"
                      "bridge-most=rx:05.00.621,sub:05.00.621\n");
        addSeed(&out, "bridge=1.5\nbridge-uses=files\nbridge-optional=most\n"
                      "bridge-most=rx:05.00.621\nbridge-files=sfc,smc|16|1024\n");
        addSeed(&out, "bridge=1.6\nbridge-uses=status\nbridge-optional=hold,car-data,net\n"
                      "bridge-cds=driving.gear,hmi.graphicalContext\n"
                      "bridge-net=tcp:5277@uap0+wfd0\n");
        break;
    case CdsPolicy:
        addSeed(&out, "driving.gear,sensors.PDCStatus,vehicle.dayNightChangeOver");
        addSeed(&out, "a.b,c..d,.e,f.");
        break;
    case DiagTarget:
        addSeed(&out, "12:read+codes+clear,40:read");
        out.push_back(std::vector<uint8_t>{0x01, 0x12, 0x01, 0x00, 0x00, 0x00, 0x22, 0xf4, 0x0c});
        out.push_back(std::vector<uint8_t>{0x81, 0x12, 0x01, 0x00, 0x00, 0x01, 0x62, 0xf4, 0x0c});
        break;
    case MostTunnel: {
        // The tunnel's report: an answer for 0x12, and its refusal.
        const uint8_t answer[] = {0xF0, 0x63, 0x71, 0x01, 0x0F, 0x0B, 0x12,
                                  0x00, 0x05, 0x62, 0xF4, 0x0C, 0x1A, 0xF8};
        const uint8_t refused[] = {0xF0, 0x63, 0x7F, 0x31, 0x31};
        out.push_back(std::vector<uint8_t>(answer, answer + sizeof(answer)));
        out.push_back(std::vector<uint8_t>(refused, refused + sizeof(refused)));
        break;
    }
    case NetPolicy:
        addSeed(&out, "tcp:5277@uap0+wfd0");
        addSeed(&out, "tcp:1@uap0,tcp:65535@wfd0,tcp:80@uap0+wfd0,tcp:8080@wfd0");
        break;
    case ZipArchiveTarget:
        out.push_back(zipSeed(0));
        out.push_back(zipSeed(8));
        break;
    case AccessoryWire: {
        // A HELLO and a DATA frame, size prefixes left out.
        const uint8_t hello[] = {1, 1, 0xff, 0, 0, 0, 0, 0, 'M', 0, 'm', 0, 0, '1', 0, 0, 0};
        const uint8_t data[] = {1, 0x8b, 2, 0, 0, 0, 0, 7, 'a', 'b', 'c'};
        out.push_back(std::vector<uint8_t>(hello, hello + sizeof(hello)));
        out.push_back(std::vector<uint8_t>(data, data + sizeof(data)));
        break;
    }
    case WifiWire: {
        const uint8_t ask[] = {1, 1, 1, 0};
        const uint8_t ap[] = {1,    0x81, 0,   1,   3,   'C', 'a', 'r', 1,    8,    's',
                              'e',  'c',  'r', 'e', 't', '1', '2', 2,   0x11, 0x22, 0x33,
                              0x44, 0x55, 192, 168, 9,   1,   4,   'u', 'a',  'p',  '0'};
        out.push_back(std::vector<uint8_t>(ask, ask + sizeof(ask)));
        out.push_back(std::vector<uint8_t>(ap, ap + sizeof(ap)));
        break;
    }
    case HudWire: {
        nbt_hud_frame f = nbt_hud_make(NBT_HUD_TURN, 1234, 350, 7);
        strcpy(f.label, "Main Street");
        const uint8_t *bytes = reinterpret_cast<const uint8_t *>(&f);
        out.push_back(std::vector<uint8_t>(bytes, bytes + sizeof(f)));
        break;
    }

    case CaptureWire: {
        const uint8_t bar[] = {1, 2, 1, 0}, copied[] = {1, 0x81, 0, 0};
        out.push_back(std::vector<uint8_t>(bar, bar + sizeof(bar)));
        out.push_back(std::vector<uint8_t>(copied, copied + sizeof(copied)));
        break;
    }
    case CaptureBand: {
        // A 2x3 32-bit BMP, bottom row first.
        std::vector<uint8_t> bmp(54 + 2 * 4 * 3, 0x11);
        memset(&bmp[0], 0, 54);
        bmp[0] = 'B';
        bmp[1] = 'M';
        bmp[10] = 54;
        bmp[14] = 40;
        bmp[18] = 2;
        bmp[22] = 3;
        bmp[26] = 1;
        bmp[28] = 32;
        out.push_back(bmp);
        break;
    }
    case SppWire: {
        const uint8_t open[] = {1, 2, 3, 0}, opened[] = {1, 0x82, 3, 0};
        out.push_back(std::vector<uint8_t>(open, open + sizeof(open)));
        out.push_back(std::vector<uint8_t>(opened, opened + sizeof(opened)));
        break;
    }
    case TapWire: {
        const uint8_t state[] = {1, 0x81, 0, 1};
        const uint8_t copy[] = {1, 0x82, 1, 0, 160, 48, 199, 21, 0xc0, 0, 'h', 'a', 'n', 'd'};
        out.push_back(std::vector<uint8_t>(state, state + sizeof(state)));
        out.push_back(std::vector<uint8_t>(copy, copy + sizeof(copy)));
        break;
    }
    case TapPolicy:
        addSeed(&out, "udp:30567@vlan73,tcp:30502@vlan73");
        addSeed(&out, "udp:1@a,udp:65535@en0,udp:30568@vlan73,udp:9@abcdefghijklmno");
        break;
    case TapFrame: {
        // The port (2 bytes), then a VLAN-tagged frame to it.
        const uint8_t frame[] = {0x77, 0x67, 0,  0,    0,    0, 0,   0,    0,   0,   0,   0,   0,
                                 0,    0x81, 0,  0,    73,   8, 0,   0x45, 0,   0,   32,  0,   0,
                                 0x40, 0,    64, 17,   0,    0, 160, 48,   199, 21,  160, 48,  199,
                                 16,   0xc0, 0,  0x77, 0x67, 0, 12,  0,    0,   'h', 'a', 'n', 'd'};
        out.push_back(std::vector<uint8_t>(frame, frame + sizeof(frame)));
        break;
    }
    case TouchFrameTarget: {
        const uint8_t wire[] = {'T', 1, 1, 0, 7, 0, 0, 0, 0, 5, 224, 1, 0, 1, 9, 0, 8, 0};
        out.push_back(std::vector<uint8_t>(wire, wire + sizeof(wire)));
        // One finger down at (640, 240): a whole message in one datagram.
        std::vector<uint8_t> datagram(112, 0);
        const uint8_t ident[] = {0xB0, 0x04, 0x80, 0x02, 0, 0, 0, 0x68};
        memcpy(&datagram[0], ident, sizeof(ident));
        for (size_t r = 0; r < 12; ++r) {
            datagram[16 + 8 * r + 1] = r == 0 ? 0xC5 : r == 11 ? 0xC3 : 0xC1;
            datagram[16 + 8 * r + 3] = static_cast<uint8_t>(r);
        }
        const uint8_t stream[] = {0x40, 1, 0x02, 0x80};
        const uint8_t rest[] = {0x00, 0xF0, 9, 0x10};
        memcpy(&datagram[16 + 8 * 4 + 4], stream, 4);
        memcpy(&datagram[16 + 8 * 5 + 4], rest, 4);
        out.push_back(datagram);
        break;
    }
    case PayloadNoteTarget: {
        // An ARM ET_DYN image with the NBT ABI note of a module.
        std::vector<uint8_t> image(124, 0);
        const uint8_t head[] = {0x7f, 'E', 'L', 'F', 1, 1, 1};
        memcpy(&image[0], head, sizeof(head));
        image[16] = 3;
        image[18] = 40;
        image[28] = 52; // e_phoff
        image[42] = 32; // e_phentsize
        image[44] = 1;  // e_phnum
        image[52] = 4;  // PT_NOTE
        image[56] = 84; // p_offset
        image[68] = 28; // p_filesz
        image[84] = 4;  // namesz
        image[88] = 12; // descsz
        image[92] = 1;  // type
        memcpy(&image[96], "NBT", 4);
        image[100] = 1; // ABI 1.1, module
        image[104] = 1;
        image[108] = 1;
        out.push_back(image);
        break;
    }
    case BridgeHold:
        addSeed(&out, "1700000000000 start android-auto\n");
        addSeed(&out, "12 hold\n");
        addSeed(&out, "1700000000000 12 android-auto peek\n");
        addSeed(&out, "12 aside\n");
        addSeed(&out, "7 {\"gear\":2}\n");
        addSeed(&out, "7 {\"speedActual\":0}\n");
        break;
    case BridgeStatus:
        addSeed(&out, "00000000000000000001 ready\n");
        break;
    case WfdMost: {
        const uint8_t cfg[] = {2,   '0', 0, 2, 'B', 0,   2,   '1', 0,   2,   0,   2,   0,   1, 2,
                               'D', 0,   1, 4, 2,   'P', 'a', 's', 's', 'W', 'o', 'r', 'd', 0};
        out.push_back(std::vector<uint8_t>(cfg, cfg + sizeof(cfg)));
        break;
    }
    case CaptureControl:
        addSeed(&out, "v1 pid=42 sid=1 gen=2 st=1 k=03 c=01 inst=01,03 kb=1 cb=1 wd=1500 esc=1\n");
        break;
    case CaptureStream: {
        std::vector<uint8_t> pkt(55, 0);
        pkt[8] = 0x01;
        pkt[11] = 0x80;
        pkt[16 + 4] = 2;
        pkt[16 + 8] = 1;
        pkt[16 + 16] = 0xE5;
        pkt[16 + 17] = 0x03;
        pkt[16 + 18] = 0x47;
        pkt[16 + 19] = 0x0C;
        pkt[16 + 20] = 0x0C;
        pkt[16 + 28] = 7;
        pkt[16 + 33] = 1;
        out.push_back(pkt);
        // ConnectionMaster's table with the media connection, and its note.
        static const uint8_t kTable[] = {0, 0, 0x01, 0xC1, 0x00, 0x01, 0xD0, 0x00};
        std::vector<uint8_t> table(48 + sizeof(kTable), 0);
        table[8] = 0x01;
        table[11] = 0x80;
        table[16 + 4] = 2;
        table[16 + 8] = 1;
        table[16 + 16] = 0x03;
        table[16 + 18] = 0x03;
        table[16 + 19] = 0x0C;
        table[16 + 20] = 0x0C;
        table[16 + 28] = sizeof(kTable);
        memcpy(&table[48], kTable, sizeof(kTable));
        out.push_back(table);
        addSeed(&out, "NBTROUTE1 4242 1d0\n");
        break;
    }
    case StarterConfigTarget:
        addSeed(&out,
                "<Number>6</Number>\r\n<Name>System_HMI_PRELOAD</Name>\r\n"
                "<EnvName>LD_PRELOAD</EnvName>\r\n<Value>libEGL_X.gpp.so:"
                "libGLESv2_X_FORWARD.gpp.so:libKD_X.gpp.so</Value>\r\n<Overwrite>1</Overwrite>");
        break;
    case LanguageTarget:
        addSeed(&out, "{\"language\":13}");
        addSeed(&out, "Package rejected: signature \xe4\xb8\xad\xe6\x96\x87");
        addSeed(&out, "NBT Manager v3 starts in a moment");
        break;
    }
    return out;
}

nbt::core::Span<const uint8_t> bytes(const std::vector<uint8_t> &input) {
    return nbt::core::Span<const uint8_t>(input.empty() ? NULL : &input[0], input.size());
}

void copyText(const std::vector<uint8_t> &input, char *output) {
    if (!input.empty()) {
        memcpy(output, &input[0], input.size());
    }
    output[input.size()] = 0;
}

void runOne(Target target, const std::vector<uint8_t> &input, FILE *scratch,
            nbt_most_joiner *joiner, nbt_ccs *ccs) {
    char text[kInputMax + 1];
    switch (target) {
    case Http: {
        nbt::worker::http::Request request;
        (void)nbt::worker::http::parseRequest(bytes(input), &request);
        break;
    }
    case AppleMux: {
        nbt::usb::AppleMux mux;
        mux.start();
        mux.sent();
        if (!input.empty()) {
            (void)mux.ingest(&input[0], input.size());
        }
        // Reach the negotiated parser too, with arbitrarily fragmented packets.
        mux.start();
        mux.sent();
        uint8_t version[20] = {};
        version[7] = 20;
        version[11] = 2;
        (void)mux.ingest(version, sizeof(version));
        while (!mux.output().empty()) {
            mux.sent();
        }
        for (unsigned phase = 0; phase < 2; ++phase) {
            for (size_t i = 0; i < input.size(); ++i) {
                if (!mux.ingest(&input[i], 1)) {
                    break;
                }
            }
            (void)mux.finish();
            mux.start();
            mux.sent();
            (void)mux.ingest(version, sizeof(version));
            while (!mux.output().empty()) {
                mux.sent();
            }
            uint8_t synAck[36] = {};
            synAck[3] = 6;
            synAck[7] = 36;
            synAck[8] = 0xfe;
            synAck[9] = 0xed;
            synAck[10] = 0xfa;
            synAck[11] = 0xce;
            synAck[16] = 0x44;
            synAck[17] = 0xf3;
            synAck[18] = 0xc0;
            synAck[27] = 1;
            synAck[28] = 0x50;
            synAck[29] = 18;
            synAck[30] = 1;
            (void)mux.ingest(synAck, sizeof(synAck));
            while (!mux.output().empty()) {
                mux.sent();
            }
        }
        break;
    }
    case PhoneWire: {
        nbt::worker::phonewire::Frame f;
        const int n =
            input.empty() ? 0 : nbt::worker::phonewire::decode(&input[0], input.size(), f);
        if (n > 0) {
            uint8_t encoded[nbt::worker::phonewire::kFrame];
            if (nbt::worker::phonewire::encode(encoded, f.kind, f.id, f.data, f.size) !=
                    static_cast<size_t>(n) ||
                memcmp(encoded, &input[0], static_cast<size_t>(n))) {
                abort();
            }
        }
        break;
    }
    case PhoneSignature:
        if (input.size() >= 97 && input.size() <= 169) {
            (void)nbt::crypto::EcPublicKey::verify(
                &input[0], nbt::core::Span<const uint8_t>(&input[65], 32),
                nbt::core::Span<const uint8_t>(&input[97], input.size() - 97));
        }
        break;
    case PhonePair: {
        copyText(input, text);
        nbt::storage::Phone phone;
        (void)nbt::worker::PhoneActions::parsePair(text, phone);
        nbt::storage::Developer developer;
        (void)nbt::worker::PhoneActions::parseKey(text, developer);
        break;
    }
    case PhoneContext: {
        copyText(input, text);
        unsigned speed = 0;
        nbt::gui::PhoneWake wake;
        (void)nbt::gui::phoneWakeParse(text, input.size(), wake);
        (void)nbt::gui::phoneContextSafe(text);
        (void)nbt::gui::phoneSpeed(text, speed);
        nbt::gui::ScreenInfo screen;
        if (nbt::gui::screenInfoRead(text, screen) &&
            (strlen(screen.widget) >= sizeof(screen.widget) ||
             strlen(screen.title) >= sizeof(screen.title))) {
            abort();
        }
        break;
    }
    case Control: {
        if (input.size() > 2048) {
            break;
        }
        int descriptors[2];
        if (pipe(descriptors)) {
            break;
        }
        nbt::core::UniqueFd reader(descriptors[0]);
        nbt::core::UniqueFd writer(descriptors[1]);
        size_t written = 0;
        while (written < input.size()) {
            const ssize_t count = write(writer.get(), &input[written], input.size() - written);
            if (count < 0 && errno == EINTR) {
                continue;
            }
            if (count <= 0) {
                break;
            }
            written += static_cast<size_t>(count);
        }
        writer.reset();
        Commands commands;
        nbt::worker::ControlProtocol protocol(reader.get());
        for (unsigned i = 0; i < 4 && protocol.read(commands, 1).ok(); ++i) {
        }
        break;
    }
    case PackageHeader:
        if (scratch && !ftruncate(fileno(scratch), 0) && !fseek(scratch, 0, SEEK_SET) &&
            (input.empty() || fwrite(&input[0], 1, input.size(), scratch) == input.size()) &&
            !fflush(scratch) && !fseek(scratch, 0, SEEK_SET)) {
            (void)nbt::package::PackageVerifier::peekApp(fileno(scratch));
        }
        break;
    case PackageManifest:
        for (unsigned format = 1; format <= NBT_PACKAGE_FORMAT_MAX; ++format) {
            (void)nbt::package::PackageVerifier::parseManifestForTesting(bytes(input), 52, format);
        }
        { // the same bytes as an asset archive ("Assets"), checked only, in uneven pieces
            nbt::package::TarExtractor archive(NULL);
            const uint8_t *data = reinterpret_cast<const uint8_t *>(input.data());
            for (size_t at = 0, piece = 1; at < input.size(); at += piece, piece = piece * 3 + 1) {
                const size_t n = input.size() - at < piece ? input.size() - at : piece;
                if (!archive.take(data + at, n).ok()) {
                    break;
                }
            }
            (void)archive.finish();
        }
        break;
    case PatchHeader:
        if (scratch && !ftruncate(fileno(scratch), 0) && !fseek(scratch, 0, SEEK_SET) &&
            (input.empty() || fwrite(&input[0], 1, input.size(), scratch) == input.size()) &&
            !fflush(scratch)) {
            char app[NBT_ID_MAX + 1], version[NBT_VERSION_MAX + 1];
            (void)nbt::package::peekPatch(fileno(scratch));
            (void)nbt_package_peek_arriving(fileno(scratch), app, version);
        }
        break;
    case PatchSegments: {
        // Segments whose signature nobody checked, against an installed file of 8 KiB; the
        // output is of the size the first frame gives, or of a wrong one.
        static FILE *installed = NULL;
        if (!installed && (installed = tmpfile())) {
            for (unsigned i = 0; i < 8192; ++i) {
                fputc(static_cast<int>(i * 7 % 251), installed);
            }
            (void)fflush(installed);
        }
        if (scratch && installed && !ftruncate(fileno(scratch), 0) &&
            !fseek(scratch, 0, SEEK_SET) && fputc(0, scratch) != EOF &&
            (input.empty() || fwrite(&input[0], 1, input.size(), scratch) == input.size()) &&
            !fflush(scratch)) {
            const unsigned long long declared =
                input.size() < 13 ? 0 : ZSTD_getFrameContentSize(&input[12], input.size() - 12);
            nbt::package::Patch patch;
            memset(&patch, 0, sizeof(patch));
            patch.manager = true;
            patch.baseSize = 8192;
            patch.size = declared && declared <= 65536 ? declared : 116;
            patch.segments = 1;
            patch.segmentsSize = input.size();
            (void)nbt::package::applyPatch(fileno(scratch), patch, fileno(installed), -1);
        }
        break;
    }
    case ReleaseManifest:
        for (unsigned format = 1; format <= NBT_RELEASE_FORMAT_MAX; ++format) {
            (void)nbt::package::SignedReleaseVerifier::parseManifestForTesting(bytes(input),
                                                                               format);
        }
        break;
    case ZstdStream:
        // A stored frame as install decodes it: the size its header gives (or
        // a wrong one), to memory and a file, and the ELF head alone.
        if (scratch && !ftruncate(fileno(scratch), 0) && !fseek(scratch, 0, SEEK_SET) &&
            (input.empty() || fwrite(&input[0], 1, input.size(), scratch) == input.size()) &&
            !fflush(scratch)) {
            const unsigned long long declared =
                input.empty() ? 0 : ZSTD_getFrameContentSize(&input[0], input.size());
            const uint64_t size = declared <= 65536 ? declared : 116;
            static uint8_t memory[65536];
            uint8_t first[52];
            size_t firstSize = 0;
            for (unsigned pass = 0; pass < 3; ++pass) {
                nbt::package::PackageStream::Decoded decoded;
                decoded.first = nbt::core::Span<uint8_t>(first, sizeof(first));
                decoded.firstSize = &firstSize;
                if (pass == 0) {
                    decoded.memory = nbt::core::Span<uint8_t>(memory, static_cast<size_t>(size));
                } else if (pass == 1) {
                    decoded.outputFd = open("/dev/null", O_WRONLY);
                } else {
                    decoded.headOnly = true;
                }
                if (lseek(fileno(scratch), 0, SEEK_SET) == 0) {
                    (void)nbt::package::PackageStream::decodeStream(
                        fileno(scratch), NBT_COMPRESSION_ZSTD, input.size(),
                        pass == 1 ? size + 1 : size, decoded, "read", "write");
                }
                if (decoded.outputFd >= 0) {
                    close(decoded.outputFd);
                }
            }
        }
        break;
    case SettingsSchema: {
        nbt_settings settings;
        (void)nbt_settings_schema_parse(input.empty() ? ""
                                                      : reinterpret_cast<const char *>(&input[0]),
                                        input.size(), &settings);
        break;
    }
    case SettingsValues: {
        nbt_settings settings;
        memset(&settings, 0, sizeof(settings));
        (void)nbt_settings_add(&settings, "mode|Mode|on|on,off");
        (void)nbt_settings_values_apply(
            &settings, input.empty() ? "" : reinterpret_cast<const char *>(&input[0]),
            input.size());
        break;
    }
    case ControllerConfig: {
        nbt_ccs_config config;
        (void)nbt_controller_config_parse(
            input.empty() ? "" : reinterpret_cast<const char *>(&input[0]), input.size(), &config);
        break;
    }
    case InstalledRecord:
        copyText(input, text);
        (void)nbt::model::InstalledRecord::parse(nbt::core::Span<const char>(text, input.size()));
        break;
    case Journal:
        copyText(input, text);
        (void)nbt::lifecycle::AppTransactions::parseJournalForTesting(
            nbt::core::Span<const char>(text, input.size()));
        break;
    case MostCodec: {
        nbt_most_message message;
        (void)nbt_most_parse_any(input.empty() ? NULL : &input[0], input.size(), &message);
        break;
    }
    case MostJoiner: {
        nbt_most_message message;
        nbt_most_message joined;
        const int kind =
            nbt_most_parse_any(input.empty() ? NULL : &input[0], input.size(), &message);
        if (kind >= 0) {
            (void)nbt_most_join(joiner, &message, static_cast<nbt_most_class>(kind), &joined);
        }
        break;
    }
    case Ccs: {
        nbt_input actions[16];
        (void)nbt_ccs_feed(ccs, 0xe5, 3, 0xc46, 0x0c, input.empty() ? NULL : &input[0],
                           input.size(), actions, sizeof(actions) / sizeof(actions[0]));
        (void)nbt_ccs_feed(ccs, 0xe5, 1, 0xc10, 0x0c, input.empty() ? NULL : &input[0],
                           input.size(), actions, sizeof(actions) / sizeof(actions[0]));
        break;
    }
    case MostPolicy: {
        nbt_most_policy policy;
        copyText(input, text);
        (void)nbt_most_policy_parse(text, &policy);
        break;
    }
    case FilesPolicy: {
        // The policy, the names a car stores, and a stick's names made stored names.
        nbt_files_policy policy;
        char name[NBT_FILES_NAME_MAX + 1];
        copyText(input, text);
        if (!nbt_files_policy_parse(text, &policy)) {
            (void)nbt_files_policy_accepts(&policy, "game.sfc");
            (void)nbt_files_policy_marks_folder(&policy, "game.cue");
            (void)nbt_files_policy_quota_bytes(&policy);
        }
        (void)nbt_files_name_valid(text);
        (void)nbt_files_listed_name_valid(text);
        if (nbt::worker::UsbFiles::storedName(text, name) && !nbt_files_name_valid(name)) {
            abort(); // a stored name is always valid
        }
        char folder[NBT_FILES_FOLDER_MAX + 1];
        if (nbt::worker::UsbFiles::storedFolderName(text, strlen(text), folder) &&
            !nbt_files_folder_valid(folder)) {
            abort(); // a stored folder name too
        }
        break;
    }
    case CdsPolicy: {
        nbt_cds_policy policy;
        copyText(input, text);
        (void)nbt_cds_policy_parse(text, &policy);
        (void)nbt_cds_name_valid(text, strlen(text));
        break;
    }
    case NetPolicy: {
        nbt_net_policy policy;
        copyText(input, text);
        (void)nbt_net_policy_parse(text, &policy);
        break;
    }
    case DiagTarget: {
        nbt_diag_policy policy;
        nbt_diag_request request;
        nbt_diag_reply reply;
        copyText(input, text);
        if (!nbt_diag_policy_parse(text, &policy) && !input.empty()) {
            (void)nbt_diag_policy_allows(&policy, input[0], &input[0], input.size());
        }
        if (!input.empty()) {
            (void)nbt_diag_request_decode(&input[0], input.size(), &request);
            (void)nbt_diag_reply_decode(&input[0], input.size(), &reply);
            // mhd-monitor allows these 3 bytes and nothing else.
            static const uint8_t kMonitor[] = {0x2c, 0x88, 0x01};
            if (nbt_diag_request_class(&input[0], input.size()) == NBT_DIAG_MHD_MONITOR &&
                (input.size() != 3 || memcmp(&input[0], kMonitor, 3) != 0)) {
                abort();
            }
            // mhd-control: 3 bytes from 2F, never more.
            if (nbt_diag_request_class(&input[0], input.size()) == NBT_DIAG_MHD_CONTROL &&
                (input.size() != 3 || input[0] != 0x2f || input[1] < 1 || input[1] > 3 ||
                 input[2] > 3)) {
                abort();
            }
        }
        break;
    }
    case BridgeHold: {
        // The four bridge 1.6 lines, as raw bytes (no NUL): each parsed line formats back.
        const char *line = input.empty() ? "" : reinterpret_cast<const char *>(&input[0]);
        uint64_t ms = 0, sequence = 0;
        nbt_hold_word word = NBT_HOLD_RELEASE;
        nbt_hold_state state = NBT_HOLD_HELD;
        char app[NBT_HOLD_APP_MAX + 1], value[NBT_CDS_VALUE_MAX + 1], out[NBT_CDS_LINE_MAX + 1];
        if (!nbt_hold_request_parse(line, input.size(), &sequence, &word) &&
            nbt_hold_request_format(sequence, word, out, sizeof(out)) < 0) {
            abort();
        }
        if (!nbt_hold_relay_parse(line, input.size(), &ms, &sequence, app, &word) &&
            nbt_hold_relay_format(ms, sequence, app, word, out, sizeof(out)) < 0) {
            abort();
        }
        if (!nbt_hold_state_parse(line, input.size(), &sequence, &state) &&
            nbt_hold_state_format(sequence, state, out, sizeof(out)) < 0) {
            abort();
        }
        if (!nbt_cds_value_parse(line, input.size(), &sequence, value) &&
            nbt_cds_value_format(sequence, value, out, sizeof(out)) < 0) {
            abort();
        }
        // The diagnostics' speed line read twice: the same sequence is never a new 0.
        nbt::diag::Standstill standstill;
        const int size = static_cast<int>(std::min<size_t>(input.size(), 4096));
        standstill.sample(line, size, 1);
        standstill.sample(line, size, 2);
        char why[200];
        standstill.describe(2, why, sizeof(why));
        if (standstill.still(2) || strlen(why) >= sizeof(why) - 1) {
            abort();
        }
        nbt::gui::ShortcutRecord shortcut; // the App shortcut record: parsed formats back
        if (nbt::gui::shortcutRecordParse(line, input.size(), shortcut) &&
            nbt::gui::shortcutRecordFormat(shortcut, out, sizeof(out)) < 0) {
            abort();
        }
        break;
    }
    case MostTunnel: {
        // A report against a few requests in flight: an answer lies inside it.
        static const uint8_t requests[][3] = {{0x01, 0x0C, 0x00},
                                              {0x22, 0xF4, 0x0C},
                                              {0x19, 0x02, 0xFF},
                                              {0x14, 0xFF, 0xFF},
                                              {0x3E, 0x00, 0x00}};
        for (size_t r = 0; r < 5; ++r) {
            const uint8_t *answer = NULL;
            size_t size = 0;
            uint8_t code = 0;
            if (nbt::most::tunnelReply(input.empty() ? NULL : &input[0], input.size(), 0x12,
                                       requests[r], (r == 0 || r == 4) ? 2 : 3, &answer, &size,
                                       &code) == nbt::most::TunnelAnswer &&
                (!size || answer < &input[0] || answer + size > &input[0] + input.size())) {
                abort();
            }
        }
        break;
    }
    case AccessoryWire: {
        // A frame decoded encodes back to the same bytes; what its body
        // holds stays inside it.
        nbt_accessory_frame f;
        if (!input.empty() && !nbt_accessory_wire_decode(&input[0], input.size(), &f)) {
            std::vector<uint8_t> again(NBT_ACCESSORY_FRAME_MAX);
            const int n = nbt_accessory_wire_encode(f.kind, f.link, f.argument, f.value, f.body,
                                                    f.size, &again[0], again.size());
            if (n != static_cast<int>(input.size() + 4) ||
                memcmp(&again[4], &input[0], input.size()) ||
                nbt_accessory_wire_size(&again[0]) != static_cast<long>(input.size())) {
                abort();
            }
            const char *fields[NBT_ACCESSORY_FIELDS];
            if (f.size && !nbt_accessory_identity_parse(f.body, f.size, fields)) {
                for (unsigned i = 0; i < NBT_ACCESSORY_FIELDS; ++i) {
                    const uint8_t *at = reinterpret_cast<const uint8_t *>(fields[i]);
                    if (at < f.body || at + strlen(fields[i]) >= f.body + f.size) {
                        abort();
                    }
                }
            }
            (void)nbt_accessory_key_check(f.body, f.size);
        }
        break;
    }
    case WifiWire: {
        // A datagram decoded encodes back to the same bytes.
        uint8_t kind = 0, network = 0;
        nbt_wifi_ap ap;
        if (!input.empty() &&
            !nbt_wifi_wire_decode(&input[0], input.size(), &kind, &network, &ap)) {
            uint8_t again[NBT_WIFI_WIRE_MAX];
            const int n = kind == NBT_WIFI_ASK ? nbt_wifi_wire_ask(network, again, sizeof(again))
                                               : nbt_wifi_wire_answer(&ap, again, sizeof(again));
            if (n != static_cast<int>(input.size()) || memcmp(again, &input[0], input.size())) {
                abort();
            }
        }
        break;
    }
    case HudWire: {
        nbt_hud_packet packet;
        if (!input.empty() && nbt_hud_decode(&input[0], input.size(), 1234, packet) &&
            (nbt_hud_size(packet.frame) != input.size() ||
             memcmp(&packet, &input[0], input.size()))) {
            abort();
        }
        break;
    }
    case CaptureWire: {
        nbt_capture_datagram d;
        if (!input.empty() && !nbt_capture_wire_decode(&input[0], input.size(), &d)) {
            uint8_t again[NBT_CAPTURE_WIRE_SIZE];
            if (nbt_capture_wire_encode(d.kind, d.argument, again, sizeof(again)) !=
                    static_cast<int>(input.size()) ||
                memcmp(again, &input[0], input.size())) {
                abort();
            }
        }
        break;
    }
    case CaptureBand: {
        std::vector<uint8_t> copy(input);
        size_t used = 0;
        int height = 0;
        if (!copy.empty() && nbt::process::captureKeepBand(&copy[0], copy.size(), &used, &height) &&
            (used > copy.size() || height <= 0 || height > 4096)) {
            abort();
        }
        break;
    }
    case SppWire: {
        nbt_spp_datagram d;
        if (!input.empty() && !nbt_spp_wire_decode(&input[0], input.size(), &d)) {
            uint8_t again[NBT_SPP_WIRE_SIZE];
            if (nbt_spp_wire_encode(d.kind, d.node, d.argument, again, sizeof(again)) !=
                    static_cast<int>(input.size()) ||
                memcmp(again, &input[0], input.size())) {
                abort();
            }
        }
        break;
    }
    case TapWire: {
        nbt_tap_datagram d;
        if (!input.empty() && !nbt_tap_wire_decode(&input[0], input.size(), &d)) {
            std::vector<uint8_t> again(NBT_TAP_WIRE_MAX);
            if ((d.size && (d.body < &input[0] || d.body + d.size > &input[0] + input.size())) ||
                nbt_tap_wire_encode(d.kind, d.rule, d.argument,
                                    d.kind == NBT_TAP_DATAGRAM ? d.source : NULL, d.port, d.body,
                                    d.size, &again[0],
                                    again.size()) != static_cast<int>(input.size()) ||
                memcmp(&again[0], &input[0], input.size())) {
                abort();
            }
        }
        break;
    }
    case TapPolicy: {
        nbt_tap_policy policy;
        copyText(input, text);
        if (!nbt_tap_policy_parse(text, &policy) &&
            (!policy.count || policy.count > NBT_TAP_POLICY_RULES)) {
            abort();
        }
        break;
    }
    case TapFrame: {
        // What the parse finds stays inside the frame.
        if (input.size() >= 2) {
            const uint16_t port = static_cast<uint16_t>(input[0] << 8 | input[1]);
            uint8_t source[4];
            uint16_t sourcePort = 0;
            const uint8_t *payload = NULL;
            size_t size = 0;
            const uint8_t *frame = &input[0] + 2;
            if (nbt::process::tapDatagram(frame, input.size() - 2, port, source, &sourcePort,
                                          &payload, &size) &&
                (payload < frame || payload + size > frame + input.size() - 2)) {
                abort();
            }
            (void)nbt::process::tapSegment(frame, input.size() - 2, port);
        }
        break;
    }
    case TouchFrameTarget: {
        nbt::touch::Frame frame;
        if (!input.empty() && nbt::touch::decode(&input[0], input.size(), frame)) {
            uint8_t bytes[nbt::touch::kMaxBytes];
            if (nbt::touch::encode(frame, bytes) != input.size() ||
                memcmp(bytes, &input[0], input.size())) {
                abort();
            }
        }
        // The input as datagrams of up to 255 bytes, each led by its length:
        // every sample holds what the reader promises, whatever arrives.
        nbt::gui::TouchFrames frames;
        nbt::gui::TouchTracker tracker(60, 24, 320);
        for (size_t at = 0; at < input.size();) {
            const size_t size = input[at++];
            const size_t have = size < input.size() - at ? size : input.size() - at;
            nbt::gui::TouchSample samples[4];
            const int count = frames.feed(have ? &input[at] : NULL, have, samples, 4);
            at += have;
            for (int i = 0; i < count; ++i) {
                if (samples[i].count > nbt::gui::kTouchContacts) {
                    abort();
                }
                for (size_t c = 0; c < samples[i].count; ++c) {
                    if (samples[i].contacts[c].id >= nbt::gui::kTouchContacts ||
                        samples[i].contacts[c].state < 1 || samples[i].contacts[c].state > 3) {
                        abort();
                    }
                }
                (void)tracker.feed(samples[i]);
            }
        }
        break;
    }
    case PayloadNoteTarget: {
        nbt::package::PayloadNote note;
        if (nbt::package::parsePayloadNote(input.empty() ? NULL : &input[0], input.size(), &note) &&
            note.mode != nbt::package::kPayloadModule && note.mode != nbt::package::kPayloadGuest) {
            abort();
        }
        break;
    }
    case ZipArchiveTarget: {
        // A stick's archive: listed, then each entry unpacked (into /dev/null).
        char path[64];
        snprintf(path, sizeof(path), "/tmp/nbt-fuzz-zip-%d", static_cast<int>(getpid()));
        const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
        const bool written = fd >= 0 && (input.empty() || write(fd, &input[0], input.size()) ==
                                                              static_cast<ssize_t>(input.size()));
        if (fd >= 0) {
            close(fd);
        }
        nbt::storage::ZipArchive zip;
        const int sink = open("/dev/null", O_WRONLY);
        if (written && sink >= 0 && zip.open(path)) {
            for (unsigned i = 0; i < zip.count(); ++i) {
                (void)nbt::storage::ZipArchive::baseName(zip.entry(i).name);
                (void)zip.extract(i, sink, NULL, NULL);
            }
        }
        if (sink >= 0) {
            close(sink);
        }
        unlink(path);
        break;
    }
    case BridgeRequirement: {
        nbt_bridge_requirement requirement;
        copyText(input, text);
        char *cursor = text;
        (void)nbt_bridge_requirement_parse(&cursor, "", &requirement);
        break;
    }
    case GamepadWire: {
        nbt::gamepad::Input reader;
        (void)reader.feed(bytes(input).data(), input.size(), 100);
        nbt::gamepad::Navigation navigation;
        (void)navigation.update(reader.state(), 100);
        break;
    }
    case GamepadGip: {
        nbt::gamepad::GipSession session;
        session.reset(0x045e, 0x02ea);
        nbt_gamepad_wire_state st = {};
        (void)session.feed(bytes(input).data(), input.size(), st);
        uint8_t packet[64];
        for (unsigned i = 0; i < 32; ++i) {
            (void)session.output(packet);
        }
        (void)session.feed(bytes(input).data(), input.size(), st);
        break;
    }
    case GamepadSony: {
        nbt_gamepad_wire_state st = {};
        (void)nbt::gamepad::decodeSony(nbt::gamepad::DualShock4, bytes(input).data(), input.size(),
                                       st);
        (void)nbt::gamepad::decodeSony(nbt::gamepad::DualSense, bytes(input).data(), input.size(),
                                       st);
        break;
    }
    case BridgeStatus: {
        uint64_t sequence;
        char status[NBT_BRIDGE_STATUS_MAX + 1];
        copyText(input, text);
        (void)nbt_bridge_status_parse(text, input.size(), &sequence, status);
        break;
    }
    case WfdMost: {
        nbt_most_wire_message msg;
        memset(&msg, 0, sizeof(msg));
        msg.fblock = nbt::worker::kMostFblockWlan;
        msg.inst = nbt::worker::kMostInstWfd;
        msg.data = bytes(input).data();
        msg.length = static_cast<uint32_t>(input.size());
        msg.fkt = nbt::worker::kFktWlanState3;
        msg.op = nbt::worker::kMostOpStatus;
        nbt::worker::WfdStateReply st;
        (void)nbt::worker::decodeWfdState(msg, &st);
        msg.fkt = nbt::worker::kFktSelectWlanState3;
        msg.op = nbt::worker::kMostOpResultAck;
        nbt::worker::WfdSelectReply sel;
        (void)nbt::worker::decodeWfdSelect(msg, &sel);
        msg.fkt = nbt::worker::kFktWlanConfiguration;
        msg.op = nbt::worker::kMostOpStatus;
        nbt::worker::WfdConfig cfg;
        (void)nbt::worker::decodeWfdConfig(msg, &cfg);
        (void)nbt::worker::validWfdSsid(cfg.ssid);
        (void)nbt::worker::validWfdPassphrase(cfg.passphrase.data(), cfg.passphrase.size());
        break;
    }
    case CaptureControl: {
        nbt_capture_control ctrl;
        copyText(input, text);
        if (nbt_capture_control_parse(text, input.size(), &ctrl) == 0) {
            char formatted[NBT_CAPTURE_CONTROL_MAX];
            (void)nbt_capture_control_format(&ctrl, formatted, sizeof(formatted));
        }
        break;
    }
    case CaptureStream: {
        nbt_capture_control ctrl;
        nbt_capture_control_init(&ctrl, 1, 1u, 1u, NULL);
        ctrl.state = NBT_CAPTURE_ON;
        nbt_capture_packet pkt;
        nbt_dsi_c_stream s;
        memset(&s, 0, sizeof(s));
        s.capacity = static_cast<uint32_t>(input.size());
        s.populated = static_cast<uint32_t>(input.size());
        s.buffer = bytes(input).data();
        (void)nbt_capture_inspect_stream(&s, &ctrl, &pkt);
        // The hidden audio connection: the table rewritten in place (twice: a
        // rewritten table holds no such row), and the note's text.
        std::vector<uint8_t> table(input);
        const uint16_t conn = input.size() > 53 ? static_cast<uint16_t>(input[50] << 8 | input[51])
                                                : static_cast<uint16_t>(0x1d0);
        // The table as it came, published: rows of a whole table, always a line.
        nbt_capture_table rows;
        memset(&rows, 0, sizeof(rows));
        char line[NBT_CAPTURE_TABLE_TEXT_MAX];
        if (!input.empty() && nbt_capture_table_rows(&input[0], input.size(), &rows) == 0 &&
            (!rows.known || rows.count > NBT_CAPTURE_TABLE_ROWS_MAX ||
             nbt_capture_table_format(&rows, line, sizeof(line)) <= 0)) {
            abort();
        }
        const nbt_capture_table_result found =
            nbt_capture_table_hide(table.empty() ? NULL : &table[0], table.size(), conn, 0, 1);
        if (found == NBT_CAPTURE_TABLE_REWRITTEN &&
            nbt_capture_table_hide(&table[0], table.size(), conn, 0, 1) != NBT_CAPTURE_TABLE_NONE) {
            abort();
        }
        // What iDrive is told of it, then of it again: the text names the
        // hidden connection only where iDrive knew it.
        nbt_capture_told told;
        memset(&told, 0, sizeof(told));
        uint16_t instead = 0;
        for (size_t at = 0; at + 1 < input.size() && at < 64; at += 2) {
            nbt_capture_table some;
            memset(&some, 0, sizeof(some));
            some.known = 1;
            some.count = input[at] % (NBT_CAPTURE_TABLE_ROWS_MAX + 1);
            for (uint32_t r = 0; r < some.count; ++r) {
                some.rows[r] = input[(at + 1 + r) % input.size()];
            }
            const uint16_t hidden = input[at + 1] & 1 ? static_cast<uint16_t>(input[0]) : 0;
            (void)nbt_capture_table_tell(&some, hidden, &told, &instead);
            if (told.shown.count > NBT_CAPTURE_TABLE_ROWS_MAX ||
                told.taken_count > NBT_CAPTURE_TABLE_ROWS_MAX) {
                abort();
            }
        }
        int32_t pid = 0;
        uint16_t noted = 0;
        char note[48];
        if (!input.empty() && !nbt_capture_route_parse(reinterpret_cast<const char *>(&input[0]),
                                                       input.size(), &pid, &noted)) {
            const int length = nbt_capture_route_format(pid, noted, note, sizeof(note));
            if (length != static_cast<int>(input.size()) || memcmp(note, &input[0], input.size())) {
                abort();
            }
        }
        break;
    }
    case StarterConfigTarget: {
        const char *data = input.empty() ? "" : reinterpret_cast<const char *>(&input[0]);
        const nbt::storage::StarterConfigState st =
            nbt::storage::StarterConfig::inspect(data, input.size(), NULL);
        if (st != nbt::storage::StarterInvalid) {
            std::vector<char> out(input.size() + 128);
            size_t outLen = 0;
            if (nbt::storage::StarterConfig::buildModified(data, input.size(), true, &out[0],
                                                           out.size(), &outLen)) {
                (void)nbt::storage::StarterConfig::matchesOriginOutsidePreload(&out[0], outLen,
                                                                               data, input.size());
            }
            (void)nbt::storage::StarterConfig::buildModified(data, input.size(), false, &out[0],
                                                             out.size(), &outLen);
        }
        break;
    }
    case LanguageTarget: {
        // iDrive's value, the setting, and texts cut into buffers of every size.
        copyText(input, text);
        unsigned value = 0;
        int choice = 0;
        (void)nbt::gui::carLanguageParse(text, value);
        (void)nbt::model::languageSettingParse(text, choice);
        const size_t size = input.empty() ? 1u : 1u + static_cast<size_t>(input[0]) % 160u;
        char out[160];
        const nbt::model::Language language =
            static_cast<nbt::model::Language>(input.size() % nbt::model::kLanguageCount);
        nbt::gui::setCurrentLanguage(language);
        nbt::gui::workerText(out, size, text);
        if (strlen(out) >= size) {
            abort();
        }
        nbt::gui::textf(out, size,
                        static_cast<nbt::gui::TextId>(input.size() % nbt::gui::kTextCount), text,
                        text + strlen(text) / 2);
        (void)nbt::gui::utf8Fit(out, sizeof(out), size);
        nbt::gui::utf8TrimEnd(text);
        nbt::gui::setCurrentLanguage(nbt::model::LangEn);
        break;
    }
    }
}

uint64_t monotonicMs() {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now)) {
        return 0;
    }
    return static_cast<uint64_t>(now.tv_sec) * 1000 + static_cast<uint64_t>(now.tv_nsec) / 1000000;
}

bool writeAll(int fd, const std::vector<uint8_t> &input) {
    size_t written = 0;
    while (written < input.size()) {
        const ssize_t count = write(fd, &input[written], input.size() - written);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return false;
        }
        written += static_cast<size_t>(count);
    }
    return true;
}

bool failurePath(const char *target, char *path, size_t size) {
    const char *root = getenv("NBT_FUZZ_CORPUS_DIR");
    if (!root) {
        root = "tests/corpus";
    }
    char directory[1024];
    if (snprintf(directory, sizeof(directory), "%s/%s", root, target) >=
            static_cast<int>(sizeof(directory)) ||
        (mkdir(root, 0700) && errno != EEXIST) || (mkdir(directory, 0700) && errno != EEXIST) ||
        snprintf(path, size, "%s/failure.bin", directory) >= static_cast<int>(size)) {
        return false;
    }
    return true;
}

bool saveFailure(const char *target, const std::vector<uint8_t> &input) {
    char path[1088];
    if (!failurePath(target, path, sizeof(path))) {
        return false;
    }
    nbt::core::UniqueFd fd(open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600));
    return fd.valid() && writeAll(fd.get(), input);
}

void clearFailure(const char *target) {
    char path[1088];
    if (failurePath(target, path, sizeof(path)) && unlink(path) && errno != ENOENT) {
        fprintf(stderr, "cannot clear fuzz failure file: %s\n", path);
        exit(1);
    }
}

/* Targets that read a file. (Until 0.58.1 zstd-stream had none, and tried nothing.) */
bool readsFile(Target target) {
    return target == PackageHeader || target == ZstdStream || target == PatchHeader ||
           target == PatchSegments;
}

bool replay(const char *target, const char *path) {
    nbt::core::UniqueFd fd(open(path, O_RDONLY));
    std::vector<uint8_t> input;
    uint8_t buffer[4096];
    if (!fd.valid()) {
        return false;
    }
    for (;;) {
        const ssize_t count = read(fd.get(), buffer, sizeof(buffer));
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count < 0 || input.size() + static_cast<size_t>(count) > kInputMax) {
            return false;
        }
        input.insert(input.end(), buffer, buffer + count);
        if (!count) {
            break;
        }
    }
    FILE *scratch = tmpfile();
    nbt_most_joiner joiner;
    nbt_ccs ccs;
    nbt_most_join_init(&joiner);
    nbt_ccs_init(&ccs, NULL);
    const Target found = kTargets[0].target;
    Target selected = found;
    bool matched = false;
    for (size_t i = 0; i < sizeof(kTargets) / sizeof(kTargets[0]); ++i) {
        if (!strcmp(target, kTargets[i].name)) {
            selected = kTargets[i].target;
            matched = true;
        }
    }
    if (!matched || (readsFile(selected) && !scratch)) {
        return false;
    }
    runOne(selected, input, scratch, &joiner, &ccs);
    if (scratch) {
        fclose(scratch);
    }
    return true;
}

} // namespace

int main(int argc, char **argv) {
    if (argc == 4 && !strcmp(argv[1], "--replay")) {
        return replay(argv[2], argv[3]) ? 0 : 2;
    }
    if (argc < 2 || argc > 3) {
        fprintf(stderr, "usage: fuzz-test <target> [seconds] | --replay <target> <input>\n");
        return 2;
    }
    Target selected = Http;
    bool matched = false;
    for (size_t i = 0; i < sizeof(kTargets) / sizeof(kTargets[0]); ++i) {
        if (!strcmp(argv[1], kTargets[i].name)) {
            selected = kTargets[i].target;
            matched = true;
        }
    }
    if (!matched) {
        return 2;
    }
    unsigned seconds = 1;
    if (argc == 3) {
        char *end = NULL;
        const unsigned long value = strtoul(argv[2], &end, 10);
        if (!end || *end || !value || value > 3600) {
            return 2;
        }
        seconds = static_cast<unsigned>(value);
    }
    FILE *scratch = readsFile(selected) ? tmpfile() : NULL;
    if (readsFile(selected) && !scratch) {
        return 1;
    }
    std::vector<std::vector<uint8_t>> corpus = seeds(selected);
    if (corpus.empty()) {
        return 1;
    }
    Mutator mutator(0x9e3779b9u ^ static_cast<uint32_t>(selected * 7919));
    nbt_most_joiner joiner;
    nbt_ccs ccs;
    nbt_most_join_init(&joiner);
    nbt_ccs_init(&ccs, NULL);
    const uint64_t started = monotonicMs();
    unsigned long iterations = 0;
    do {
        std::vector<uint8_t> input = corpus[iterations % corpus.size()];
        mutator.mutate(&input);
        if (!saveFailure(argv[1], input)) {
            return 1;
        }
        runOne(selected, input, scratch, &joiner, &ccs);
        clearFailure(argv[1]);
        ++iterations;
        if (iterations % 256 == 0) {
            nbt_most_join_init(&joiner);
            nbt_ccs_reset(&ccs);
        }
    } while (monotonicMs() - started < static_cast<uint64_t>(seconds) * 1000);
    if (scratch) {
        fclose(scratch);
    }
    printf("%s: %lu iterations\n", argv[1], iterations);
    return 0;
}
