// SPDX-License-Identifier: MPL-2.0
#include "nbt/usb/accessory_port.hpp"
#include <stdio.h>
#include <string.h>
// apple-port-probe phones|accessory|denied open|refuse
int main(int argc, char **argv) {
    if (argc != 3) {
        return 2;
    }
    const bool phones = strcmp(argv[1], "accessory") != 0;
    nbt::usb::AccessoryPort port;
    if (!port.start("test", -1, phones)) {
        return 3;
    }
    port.allowApple(!strcmp(argv[1], "phones"));
    nbt::usb::AccessoryInfo info[8];
    const size_t count = port.accessories(info, 8);
    const char *fields[] = {"test", "test", "test", "1", "https://example.invalid", "test"};
    (void)port.switchPhones(fields, 0);
    if (strcmp(argv[1], "phones")) {
        // An application's port, or Manager's without the allowance: no iPhone at all.
        return count == 0 ? 0 : 4;
    }
    if (count != 1 || info[0].vendor != 0x05ac) {
        return 5;
    }
    const bool expected = !strcmp(argv[2], "open");
    for (int round = 0; round < 5; ++round) { // refusals stay refusals; selections are bounded
        const uint8_t opened = port.open(0, info[0].key);
        if ((opened == NBT_ACCESSORY_OK) != expected) {
            return 6;
        }
        port.close(0);
    }
    port.stop();
    puts("Apple interface selection: OK");
    return 0;
}
