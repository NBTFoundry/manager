// SPDX-License-Identifier: MPL-2.0
/* plugin-texts <output.zip> [<app1> <app2> <app3>]: the iDrive plugin's text
 * database (nbt/model/plugin_texts.hpp) as the manager writes it; "-" leaves an
 * entry unset. plugin-texts --check <file>: 0 when it passes the manager's
 * check. For the tests. */
#include "nbt/model/plugin_texts.hpp"

#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "--check")) { // the manager's check before a swap
        static unsigned char data[nbt::model::kPluginTextsMax + 1];
        FILE *in = fopen(argv[2], "rb");
        const size_t size = in ? fread(data, 1, sizeof(data), in) : 0;
        if (in) {
            fclose(in);
        }
        return nbt::model::pluginTextsValid(data, size) ? 0 : 1;
    }
    if (argc != 2 && argc != 2 + NBT_SHORTCUTS) {
        fprintf(stderr, "usage: plugin-texts <output.zip> [<app1> <app2> <app3>]\n");
        return 2;
    }
    char apps[NBT_SHORTCUTS][NBT_ID_MAX + 1];
    memset(apps, 0, sizeof(apps));
    for (int i = 2; i < argc; ++i) {
        if (strcmp(argv[i], "-") && strlen(argv[i]) <= NBT_ID_MAX) {
            strcpy(apps[i - 2], argv[i]);
        }
    }
    unsigned char data[nbt::model::kPluginTextsMax];
    const size_t size = nbt::model::pluginTexts(apps, data, sizeof(data));
    FILE *out = size && nbt::model::pluginTextsValid(data, size) ? fopen(argv[1], "wb") : NULL;
    if (!out || fwrite(data, 1, size, out) != size || fclose(out)) {
        fprintf(stderr, "plugin-texts: cannot write %s\n", argv[1]);
        return 1;
    }
    return 0;
}
