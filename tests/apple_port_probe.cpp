// SPDX-License-Identifier: MPL-2.0
#include "nbt/usb/accessory_port.hpp"
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv) {
    if (argc != 3) {
        return 2;
    }
    nbt::usb::AccessoryPort port;
    if (!port.start("test", -1, !strcmp(argv[1], "phones"))) {
        return 3;
    }
    nbt::usb::AccessoryInfo info[8];
    const size_t count = port.accessories(info, 8);
    const char *fields[] = {"test", "test", "test", "1", "https://example.invalid", "test"};
    (void)port.switchPhones(fields, 0);
    if (!strcmp(argv[1], "accessory")) {
        return count == 0 ? 0 : 4;
    }
    if (count != 1 || info[0].vendor != 0x05ac || !info[0].presentAtStart) {
        return 5;
    }
    const uint8_t opened = port.open(0, info[0].key);
    const bool expected = !strcmp(argv[2], "mux");
    if ((opened == NBT_ACCESSORY_OK) != expected) {
        return 6;
    }
    port.close(0);
    port.stop();
    puts("Apple interface selection: OK");
    return 0;
}
