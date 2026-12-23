// SPDX-License-Identifier: MPL-2.0
#include "nbt/log/head_unit.hpp"
#include "nbt/package/manifest_scanner.hpp"
#include "nbt/package/package_manifest.hpp"
#include "nbt/package/release_manifest.hpp"
#include "nbt/platform/unit.hpp"
#include "nbt/target.h"
#include "nbt/worker/iptables.hpp"
#include <arpa/inet.h>
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <string>

using nbt::platform::kEntryNav2;
using nbt::platform::kEvo;
using nbt::platform::kOriginalNbt;
using nbt::platform::selectUnit;
using nbt::platform::unit;

namespace {

bool releaseAccepted(const char *platform) {
    static const char *const names[] = {
        "launcher",        "gui",        "worker",      "plugin_lib",
        "plugin_manifest", "plugin_xml", "plugin_text", "plugin_images"};
    std::string text =
        std::string("version=v1\nsequence=1\nplatform=") + platform + "\ncompat=demo-1\n";
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        text += std::string(names[i]) + "_size=52\n" + names[i] +
                "_sha256=" + std::string(64, '0') + "\n";
    }
    nbt_release out;
    memset(&out, 0, sizeof(out));
    uint64_t total = 0;
    unsigned char stored[32];
    return nbt::package::parseManifest(&text[0], 1, &out, &total, stored).ok();
}

bool packageAccepted(const char *platform, bool runner = false) {
    std::string text = std::string("app=test\npackage=00112233445566778899aabbccddeeff\n"
                                   "version=v1\nsequence=1\nplatform=") +
                       platform + "\ncompat=demo-1\nsize=52\nsha256=" + std::string(64, '0') +
                       "\n" + (runner ? "bridge=1.7\nbridge-uses=runner\nbridge-optional=\n" : "");
    const nbt::package::PackageHead head = {1, static_cast<uint32_t>(text.size()), 52};
    return nbt::package::parsePackageManifest(&text[0], head).ok();
}

bool elfAccepted(uint8_t machine, uint32_t flags = 0, bool payload = false) {
    uint8_t elf[52] = {0x7f, 'E', 'L', 'F', 1, 1, 1};
    elf[16] = 2; // ET_EXEC
    elf[18] = machine;
    for (unsigned i = 0; i < 4; ++i) {
        elf[36 + i] = static_cast<uint8_t>(flags >> (8 * i));
    }
    return nbt::package::PackageStream::validElf(nbt::core::Span<const uint8_t>(elf, sizeof(elf)),
                                                 false, payload);
}

void testUnits() {
    assert(&unit() == &kEvo); // host builds act as NBT Evo
    assert(!strcmp(kEvo.platform, "qnx6.5-armv7le") && kEvo.elfMachine == 40);
    assert(!strcmp(kEvo.hmiRoot, "/opt/hmi/ID5/data/ro") && !strcmp(kEvo.hmiPartition, "/fs/sda0"));
    assert(!strcmp(kEvo.starterCfg, "/opt/sys/etc/starter.cfg"));
    assert(!strcmp(kOriginalNbt.platform, "qnx6.5-x86") && kOriginalNbt.elfMachine == 3);
    assert(!strcmp(kOriginalNbt.hmiRoot, "/var/opt/hmi/data/rw"));
    assert(!kOriginalNbt.hmiPartition && !kOriginalNbt.starterCfg);
    assert(nbt::platform::unitOf("qnx6.5-armv7le") == &kEvo);
    assert(nbt::platform::unitOf("qnx6.5-x86") == &kOriginalNbt);
    assert(!nbt::platform::unitOf("qnx6.5-armv7") && !nbt::platform::unitOf(NULL));
    assert(nbt::platform::unitOf("linux3.12-armv7hf") == &kEntryNav2);
    assert(kEntryNav2.elfMachine == kEvo.elfMachine &&
           !strcmp(kEntryNav2.alsoPlatform, kEvo.platform));
    assert(!strcmp(kEntryNav2.hmiRoot, "/opt/hmi/data/ro") && !kEntryNav2.starterCfg);
    assert(kEntryNav2.mostClient == nbt::platform::kVmost && kEntryNav2.mostLibraries[0]);

    char name[] = "verify", option[] = "--platform", x86[] = "qnx6.5-x86", file[] = "file",
         other[] = "qnx6.6-x86";
    char *args[] = {name, option, x86, file, NULL};
    int argc = 4;
    char **argv = args;
    assert(nbt::platform::selectUnitOption(argc, argv) && argc == 2 && argv[0] == name &&
           argv[1] == file && &unit() == &kOriginalNbt);
    selectUnit(kEvo);
    char *plain[] = {name, file, NULL};
    argc = 2;
    argv = plain;
    assert(nbt::platform::selectUnitOption(argc, argv) && argc == 2 && &unit() == &kEvo);
    char *unknown[] = {name, option, other, file, NULL};
    argc = 4;
    argv = unknown;
    assert(!nbt::platform::selectUnitOption(argc, argv) && &unit() == &kEvo);
}

/* A release or package is accepted only for the running build's unit; its
 * programs only for that unit's CPU. */
void testPlatforms() {
    const nbt::platform::Unit *const units[] = {&kEvo, &kOriginalNbt};
    for (size_t i = 0; i < 2; ++i) {
        const nbt::platform::Unit &self = *units[i], &other = *units[1 - i];
        selectUnit(self);
        assert(releaseAccepted(self.platform) && !releaseAccepted(other.platform));
        assert(packageAccepted(self.platform) && !packageAccepted(other.platform));
        assert(!releaseAccepted("qnx6.5-armv7") && !packageAccepted("x86"));
        assert(elfAccepted(static_cast<uint8_t>(self.elfMachine)));
        assert(!elfAccepted(static_cast<uint8_t>(other.elfMachine)));
    }
    selectUnit(kEvo);
}

/* EntryNav2 also takes the NBT EVO's packages, but only those nbt-runner runs. */
void testEntryNav2() {
    selectUnit(kEntryNav2);
    assert(releaseAccepted(kEntryNav2.platform) && packageAccepted(kEntryNav2.platform));
    assert(!releaseAccepted(kEvo.platform) && !releaseAccepted(kOriginalNbt.platform));
    assert(!packageAccepted(kEvo.platform) && packageAccepted(kEvo.platform, true));
    assert(!packageAccepted(kOriginalNbt.platform) &&
           !packageAccepted(kOriginalNbt.platform, true));
    assert(elfAccepted(40, 0x05000400) && !elfAccepted(40, 0x05000200) && !elfAccepted(3, 0));
    assert(elfAccepted(40, 0x05000200, true)); // a module or guest
    assert(nbt_target_compatible("Linux", "3.12.25-FR21.0", 1));
    assert(!nbt_target_compatible("Linux", "3.120", 1) &&
           !nbt_target_compatible("Linux", "3.12.25", 0));
    assert(!nbt_target_compatible("QNX", "6.5.0", 1));
    assert(nbt::log::firmwareOfThisUnit("202306092158"));
    assert(!nbt::log::firmwareOfThisUnit("NBTevo_Y21432J") && !nbt::log::firmwareOfThisUnit(""));
    selectUnit(kEvo);
    assert(!packageAccepted(kEntryNav2.platform) && !packageAccepted(kEntryNav2.platform, true));
}

/* EntryNav2's packet filter (nbt/worker/iptables.hpp), from `iptables -S`. */
void testIptables() {
    using namespace nbt::worker::iptables;
    char out[2048], chain[kChainMax + 1];
    const Rule rule = {"wlan0", inet_addr("192.168.1.1"), 8080};
    const char empty[] = "-P INPUT DROP\n-P OUTPUT DROP\n-A INPUT -i lo -j ACCEPT\n";
    assert(replaceRule(empty, "nbt-door", rule, out, sizeof(out)) > 0);
    assert(!strcmp(out, "*filter\n:nbt-door - [0:0]\n-A nbt-door -d 192.168.1.1/32 -i wlan0 -p tcp "
                        "-m tcp --dport 8080 -j ACCEPT\n-I INPUT 1 -j nbt-door\nCOMMIT\n"));
    const char open[] =
        "-P INPUT DROP\n-N nbt-door\n-N nbt-door-uap0\n-N nbt-doors\n"
        "-A INPUT -j nbt-door\n-A INPUT -i lo -j ACCEPT\n"
        "-A nbt-door -d 192.168.1.1/32 -i wlan0 -p tcp -m tcp --dport 8080 -j ACCEPT\n";
    assert(!replaceRule(open, "nbt-door", rule, out, sizeof(out)) && !out[0]); // there already
    unsigned index = 9, count = 9, removed = 0;
    assert(findRule(open, "nbt-door", rule, &index, &count) == 1 && !index && count == 1);
    const Rule moved = {"wlan0", inet_addr("192.168.1.2"), 8080};
    assert(!findRule(open, "nbt-door", moved, &index, &count) && count == 1);
    assert(replaceRule(open, "nbt-door", moved, out, sizeof(out)) > 0);
    assert(strstr(out, ":nbt-door - [0:0]\n") && strstr(out, "192.168.1.2/32") &&
           !strstr(out, "-I INPUT"));
    // An application's second port joins its first.
    const Rule any = {"wlan0", 0, 9000};
    assert(addRule(open, "nbt-door", any, out, sizeof(out)) > 0);
    assert(!strcmp(out,
                   "*filter\n-A nbt-door -i wlan0 -p tcp -m tcp --dport 9000 -j ACCEPT\nCOMMIT\n"));
    assert(removeRules(open, "nbt-door", false, out, sizeof(out), &removed) > 0 && removed == 1);
    assert(!strcmp(out, "*filter\n-D INPUT -j nbt-door\n-F nbt-door\n-X nbt-door\nCOMMIT\n"));
    assert(removeRules(open, "nbt-door", true, out, sizeof(out), &removed) > 0 && removed == 1);
    assert(strstr(out, "-X nbt-door-uap0\n") && strstr(out, "-X nbt-doors\n"));
    assert(!removeRules(empty, "nbt-", true, out, sizeof(out), &removed) && !removed);
    assert(replaceRule(empty, "nbt-door", rule, out, 40) < 0); // does not fit
    chainOf("nbt-app-snes9x", chain);
    assert(!strcmp(chain, "nbt-app-snes9x"));
    chainOf("nbt-app-a-very-long-application-name", chain);
    assert(strlen(chain) == kChainMax && !strncmp(chain, "nbt-app-a-very-long-", 19));
}

void testFirmware() {
    assert(nbt::log::firmwareOfThisUnit("NBTevo_Y21432J"));
    assert(!nbt::log::firmwareOfThisUnit("NBT_I13072A") && !nbt::log::firmwareOfThisUnit("NBT_"));
    selectUnit(kOriginalNbt);
    assert(nbt::log::firmwareOfThisUnit("NBT_I13072A"));
    assert(!nbt::log::firmwareOfThisUnit("NBTevo_Y21432J"));
    selectUnit(kEvo);
}

} // namespace

int main(void) {
    assert(nbt_target_compatible("QNX", "6.5.0", 1));
    assert(nbt_target_compatible("QNX", "6.5", 1));
    assert(!nbt_target_compatible("QNX", "6.5.0", 0));
    assert(!nbt_target_compatible("QNX", "6.5.0", 2));
    assert(!nbt_target_compatible("QNX", "6.6.0", 1));
    assert(!nbt_target_compatible("QNX", "6.50", 1));
    assert(!nbt_target_compatible("Linux", "6.5.0", 1));
    assert(!nbt_target_compatible(NULL, "6.5.0", 1));
    assert(!nbt_target_compatible("QNX", NULL, 1));
    testUnits();
    testPlatforms();
    testEntryNav2();
    testIptables();
    testFirmware();
    puts("target-test: OK");
    return 0;
}
