// SPDX-License-Identifier: MPL-2.0
// The phone opens the manager: what the plugin asks LayerManager first (plugin/phone_display.hpp).
#include "../plugin/phone_display.hpp"
#include "../plugin/plugin_spawn.hpp"
#include "nbt/platform/unit.hpp"

#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <unistd.h>

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition);          \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

namespace {
struct Panel {
    std::string order;   // LayerManager's render order
    std::string visible; // the surfaces it shows, " 1283 1291 "
    std::string asked;   // every question, one a line
    std::string windows; // the launcher's --screen-check
    std::string tool;    // the program asked
};
Panel &panel() {
    static Panel it;
    return it;
}
} // namespace

namespace nbt {
namespace plugin {
// LayerManagerControl, as the units answer it.
pid_t pluginSpawn(const char *path, const int fds[3], char *const argv[], char *const[], bool) {
    std::string answer, question;
    for (int i = 1; argv[i]; ++i) {
        question += std::string(i > 1 ? " " : "") + argv[i];
    }
    panel().asked += question + "\n";
    panel().tool = path;
    if (question == "--screen-check") {
        answer = panel().windows;
    } else if (question == "get layer 0x80000000") {
        answer =
            "layer 0x80000000\n  - opacity: 1\n  - surface render order: " + panel().order + "\n";
    } else {
        const std::string id = std::string(" ") + argv[3] + " ";
        answer = std::string("surface\n  - visibility:         ") +
                 (panel().visible.find(id) != std::string::npos ? "1" : "0") + "\n";
    }
    const pid_t child = fork();
    if (!child) {
        const ssize_t written = write(fds[1], answer.data(), answer.size());
        _exit(written == static_cast<ssize_t>(answer.size()) ? 0 : 1);
    }
    return child;
}
} // namespace plugin
} // namespace nbt

namespace {

int probe(const char *renderOrder, const char *shown, int *blocking = NULL) {
    nbt::plugin::PhoneDisplayProbe display = nbt::plugin::PhoneDisplayProbe();
    display.fd = -1;
    panel().order = renderOrder;
    panel().visible = shown;
    panel().asked.clear();
    CHECK(display.start(1000));
    int free = -1;
    for (int i = 0; i < 500 && free < 0; ++i) {
        free = display.poll(1001);
        usleep(2000);
    }
    if (blocking) {
        *blocking = display.blocking;
    }
    display.stop();
    return free;
}

} // namespace

int main() {
    using namespace nbt::platform;
    clearenv(); // iDrive's is short
    int blocking = 0;
    // NBT EVO: a hidden surface is no obstacle, a shown one is.
    CHECK(probe("256(0x100),", "") == 1);
    CHECK(probe("1283(0x503), 256(0x100),", " ") == 1);
    CHECK(panel().asked == "get layer 0x80000000\nget surface 1283\n");
    CHECK(probe("1283(0x503), 256(0x100),", " 1283 ", &blocking) == 0 && blocking == 1283);
    // EntryNav2: `get surface` about a window that is closing ends iDrive, so never asked.
    selectUnit(kEntryNav2);
    CHECK(probe("1291(0x50b), 256(0x100),", "") == 1);
    CHECK(panel().asked == "get layer 0x80000000\n");
    CHECK(probe("1291(0x50b), 1283(0x503), 256(0x100),", "", &blocking) == 0 && blocking == 1283);
    CHECK(panel().asked == "get layer 0x80000000\n");
    CHECK(panel().tool == "/usr/bin/LayerManagerControl");
    // NBT has no LayerManager: the launcher reads WalServer's windows, and is asked once.
    selectUnit(kOriginalNbt);
    panel().windows = "SCREEN free\n";
    CHECK(probe("", "") == 1 && panel().asked == "--screen-check\n");
    CHECK(panel().tool == "/var/opt/nbt-manager/manager/nbt-manager-launcher");
    panel().windows = "SCREEN busy 0x400\n";
    CHECK(probe("", "", &blocking) == 0 && blocking == 1024);
    panel().windows = "SCREEN unknown no table\n"; // the manager's own show() decides
    CHECK(probe("", "") == 1);
    puts("phone display: OK");
    return 0;
}
