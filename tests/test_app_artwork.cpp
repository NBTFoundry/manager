// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/app_icons.hpp"
#include "nbt/storage/presentation.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
using namespace nbt;
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            fprintf(stderr, "%d: %s\n", __LINE__, #x);                                             \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)
static bool writeFile(const std::string &path, const void *data, size_t count) {
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) {
        return false;
    }
    const bool ok = fwrite(data, 1, count, f) == count;
    return !fclose(f) && !chmod(path.c_str(), 0600) && ok;
}
int main() {
    char temp[] = "/tmp/nbt-artwork-XXXXXX";
    CHECK(mkdtemp(temp));
    const std::string root(temp);
    FILE *png = fopen("tests/fixtures/app-icon.png", "rb");
    CHECK(png);
    std::vector<unsigned char> bytes;
    int c;
    while ((c = fgetc(png)) != EOF) {
        bytes.push_back(static_cast<unsigned char>(c));
    }
    CHECK(!fclose(png));
    const char *dirs[] = {"apps", "state", "state/manager", "manager"};
    for (const char *dir : dirs) {
        CHECK(!mkdir((root + "/" + dir).c_str(), 0700));
    }
    for (unsigned i = 0; i < 17; ++i) {
        char id[16];
        snprintf(id, sizeof(id), "app%u", i);
        const std::string app = root + "/apps/" + id;
        CHECK(!mkdir(app.c_str(), 0700));
        CHECK(!mkdir((app + "/assets").c_str(), 0700));
        CHECK(!mkdir((app + "/assets/nbt").c_str(), 0700));
        CHECK(!mkdir((root + "/state/" + id).c_str(), 0700));
        const char record[] =
            "NBTSTATE1\nsequence=00000000000000000001\nhighwater=00000000000000000001\nversion="
            "v1\nsha256=0000000000000000000000000000000000000000000000000000000000000000\n";
        CHECK(writeFile(root + "/state/" + id + "/installed", record, sizeof(record) - 1));
        CHECK(writeFile(app + "/assets/nbt/icon.png", bytes.data(), bytes.size()));
        CHECK(writeFile(app + "/assets/nbt/name.txt", "Example\n", 8));
    }
    for (unsigned cycle = 0; cycle < 10; ++cycle) {
        gui::appIconsStart(root.c_str());
        for (unsigned i = 0; i < 16; ++i) {
            char id[16];
            snprintf(id, sizeof(id), "app%u", i);
            const unsigned char index = gui::appIcon(id);
            const lv_image_dsc_t *image = gui::appIconPreview(index);
            CHECK(index && image && !strcmp(gui::appIconName(index), "Example"));
            CHECK(image->data[0] == 200 && image->data[1] == 150 && image->data[2] == 100 &&
                  image->data[3] == 255);
        }
    }
    // A record is read again only after a refresh; a changed one brings its new name.
    CHECK(writeFile(root + "/apps/app1/assets/nbt/name.txt", "Renamed\n", 8));
    const char updated[] =
        "NBTSTATE1\nsequence=00000000000000000002\nhighwater=00000000000000000002\nversion="
        "v2\nsha256=0000000000000000000000000000000000000000000000000000000000000000\n"
        "assets=1111111111111111111111111111111111111111111111111111111111111111\n";
    CHECK(writeFile(root + "/state/app1/installed", updated, sizeof(updated) - 1));
    CHECK(!strcmp(gui::appDisplayName("app1"), "Example"));
    gui::appIconsRefresh();
    CHECK(!strcmp(gui::appDisplayName("app1"), "Renamed") &&
          gui::appIconPreview(gui::appIcon("app1")));
    // A picture is decoded when first shown, or ahead of it in a quiet moment.
    gui::appIconsStart(root.c_str());
    const unsigned char early = gui::appIcon("app2"), late = gui::appIcon("app3");
    gui::appIconsPrepare();
    CHECK(!unlink((root + "/apps/app2/assets/nbt/icon.png").c_str()));
    CHECK(!unlink((root + "/apps/app3/assets/nbt/icon.png").c_str()));
    CHECK(gui::appIconPreview(early) && !gui::appIconPreview(late));
    CHECK(!unlink((root + "/state/app0/installed").c_str()));
    const unsigned char replacement = gui::appIcon("app16");
    CHECK(replacement && gui::appIconPreview(replacement));
    nbt_fs fs;
    CHECK(!nbt_fs_init(&fs, temp, NULL, 0));
    std::vector<unsigned char> preview(105 + bytes.size(), 0);
    memcpy(preview.data(), "NBTPRES1", 8);
    memcpy(preview.data() + 40, "Review", 6);
    memcpy(preview.data() + 105, bytes.data(), bytes.size());
    CHECK(!nbt_fs_replace_text(&fs, NBT_FS_REVIEW_PRESENTATION_NEXT, NBT_FS_REVIEW_PRESENTATION,
                               "manager", reinterpret_cast<const char *>(preview.data()),
                               preview.size()));
    const char digest[] = "0000000000000000000000000000000000000000000000000000000000000000";
    const unsigned char review = gui::reviewIcon(digest);
    CHECK(review && gui::appIconPreview(review) && !strcmp(gui::appIconName(review), "Review"));
    CHECK(!gui::reviewIcon("1000000000000000000000000000000000000000000000000000000000000000"));
    const std::string cleanup = "rm -rf " + root;
    CHECK(!system(cleanup.c_str()));
    puts("app-artwork-test: OK");
}
