// SPDX-License-Identifier: MPL-2.0
#include "nbt/log/head_unit.hpp"
#include "nbt/package/manifest_scanner.hpp"
#include "nbt/package/package_manifest.hpp"
#include "nbt/package/release_manifest.hpp"
#include "nbt/platform/unit.hpp"
#include "nbt/target.h"
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <string>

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

bool packageAccepted(const char *platform) {
    std::string text = std::string("app=test\npackage=00112233445566778899aabbccddeeff\n"
                                   "version=v1\nsequence=1\nplatform=") +
                       platform + "\ncompat=demo-1\nsize=52\nsha256=" + std::string(64, '0') + "\n";
    const nbt::package::PackageHead head = {1, static_cast<uint32_t>(text.size()), 52};
    return nbt::package::parsePackageManifest(&text[0], head).ok();
}

bool elfAccepted(uint8_t machine) {
    uint8_t elf[52] = {0x7f, 'E', 'L', 'F', 1, 1, 1};
    elf[16] = 2; // ET_EXEC
    elf[18] = machine;
    return nbt::package::PackageStream::validElf(nbt::core::Span<const uint8_t>(elf, sizeof(elf)),
                                                 false);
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
    testFirmware();
    puts("target-test: OK");
    return 0;
}
