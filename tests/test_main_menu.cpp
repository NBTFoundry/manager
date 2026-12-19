// SPDX-License-Identifier: MPL-2.0
/* App Manager in iDrive's main menu (nbt/model/main_menu.hpp): the rewrite of
 * the release's NbtManager.xml and the plugin's start guard. */
#include "nbt/model/main_menu.hpp"

#include <stdio.h>
#include <string.h>

using nbt::model::kMainMenuGuardStops;
using nbt::model::kPluginXmlMax;
using nbt::model::MainMenuGuard;
using nbt::model::mainMenuGuardFormat;
using nbt::model::mainMenuGuardParse;
using nbt::model::mainMenuGuardStart;
using nbt::model::mainMenuGuardSurvived;
using nbt::model::pluginXmlMainMenu;

namespace {

int failures = 0;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);                        \
            ++failures;                                                                            \
        }                                                                                          \
    } while (0)

char xml[kPluginXmlMax];
char out[kPluginXmlMax];

size_t readXml(const char *path) {
    FILE *file = fopen(path, "rb");
    if (!file) {
        return 0;
    }
    const size_t n = fread(xml, 1, sizeof(xml) - 1, file);
    fclose(file);
    xml[n] = 0;
    return n;
}

size_t count(const char *text, const char *what) {
    size_t n = 0;
    for (const char *at = strstr(text, what); at; at = strstr(at + 1, what)) {
        ++n;
    }
    return n;
}

void testRelease() {
    const size_t length = readXml("plugin/NbtManager.xml");
    CHECK(length > 0 && length < sizeof(xml) - 1);
    const size_t n = pluginXmlMainMenu(xml, length, out, sizeof(out));
    CHECK(n > 0 && n < sizeof(out));
    out[n < sizeof(out) ? n : sizeof(out) - 1] = 0;
    // App Manager: state 1 after its last native entry; event 51 goes back there.
    CHECK(count(out, "insertAfterFocusID=\"1058\" insertStateID=\"1\" text=\"App Manager\"") == 1);
    CHECK(count(out, "modelType=\"NativeStateID\" value=\"1\"/>") == 1);
    CHECK(count(out, "modelType=\"NativeStateID\" value=\"20\"/>") == 0);
    // App shortcut 1 takes App Manager's place in the Media list; 2 and 3 follow it.
    CHECK(count(out, "insertAfterFocusID=\"2270\" insertStateID=\"20\" text=\"App shortcut 1\"") ==
          1);
    CHECK(count(out, "insertAfterFocusID=\"32756\" insertStateID=\"20\" text=\"App shortcut 2\"") ==
          1);
    CHECK(count(out, "insertAfterFocusID=\"32757\" insertStateID=\"20\" text=\"App shortcut 3\"") ==
          1);
    CHECK(count(out, "insertStateID=\"20\" text=\"App Manager\"") == 0);
    // Nothing else changes: "20" -> "1" twice and "32755" -> "2270".
    CHECK(n == length - 3);
    // Applied twice: the main-menu file is no release file.
    char again[kPluginXmlMax];
    CHECK(pluginXmlMainMenu(out, n, again, sizeof(again)) == 0);
}

void testRefused() {
    const size_t length = readXml("plugin/NbtManager.xml");
    // Too small an output.
    CHECK(pluginXmlMainMenu(xml, length, out, length / 2) == 0);
    CHECK(pluginXmlMainMenu(xml, length, out, 0) == 0);
    // An edit's text missing.
    char changed[kPluginXmlMax];
    memcpy(changed, xml, length + 1);
    char *at = strstr(changed, "insertAfterFocusID=\"32755\"");
    CHECK(at != NULL);
    if (at) {
        at[strlen("insertAfterFocusID=\"3275")] = '9';
        CHECK(pluginXmlMainMenu(changed, length, out, sizeof(out)) == 0);
    }
    // An edit's text twice.
    static const char kTwice[] = "<a insertAfterFocusID=\"2270\" insertStateID=\"20\" "
                                 "text=\"App Manager\"><raIntModel id=\"40\" "
                                 "modelType=\"NativeStateID\" value=\"20\"/></a>"
                                 "<a insertAfterFocusID=\"2270\" insertStateID=\"20\" "
                                 "text=\"App Manager\"><b insertAfterFocusID=\"32755\" "
                                 "insertStateID=\"20\" text=\"App shortcut 1\"></a>";
    CHECK(pluginXmlMainMenu(kTwice, sizeof(kTwice) - 1, out, sizeof(out)) == 0);
    // Out of order: the shortcut before App Manager.
    static const char kOrder[] = "<b insertAfterFocusID=\"32755\" insertStateID=\"20\" "
                                 "text=\"App shortcut 1\"><a insertAfterFocusID=\"2270\" "
                                 "insertStateID=\"20\" text=\"App Manager\"><raIntModel "
                                 "id=\"40\" modelType=\"NativeStateID\" value=\"20\"/>";
    CHECK(pluginXmlMainMenu(kOrder, sizeof(kOrder) - 1, out, sizeof(out)) == 0);
    // In order, the smallest document.
    static const char kSmall[] = "<a insertAfterFocusID=\"2270\" insertStateID=\"20\" "
                                 "text=\"App Manager\"><raIntModel id=\"40\" "
                                 "modelType=\"NativeStateID\" value=\"20\"/><b "
                                 "insertAfterFocusID=\"32755\" insertStateID=\"20\" "
                                 "text=\"App shortcut 1\">";
    static const char kSmallOut[] = "<a insertAfterFocusID=\"1058\" insertStateID=\"1\" "
                                    "text=\"App Manager\"><raIntModel id=\"40\" "
                                    "modelType=\"NativeStateID\" value=\"1\"/><b "
                                    "insertAfterFocusID=\"2270\" insertStateID=\"20\" "
                                    "text=\"App shortcut 1\">";
    const size_t n = pluginXmlMainMenu(kSmall, sizeof(kSmall) - 1, out, sizeof(out));
    CHECK(n == sizeof(kSmallOut) - 1 && !memcmp(out, kSmallOut, n));
    CHECK(pluginXmlMainMenu(kSmall, sizeof(kSmall) - 1, out, sizeof(kSmallOut) - 2) == 0);
}

void testGuard() {
    MainMenuGuard record = {0, false};
    // A start opens the window; one lasting a minute closes it.
    CHECK(mainMenuGuardStart(record) && record.open && record.stops == 0);
    mainMenuGuardSurvived(record);
    CHECK(!record.open && record.stops == 0);
    CHECK(mainMenuGuardStart(record) && record.stops == 0);
    // Starts that end inside it: the second in a row gives up.
    CHECK(mainMenuGuardStart(record) && record.open && record.stops == 1);
    CHECK(!mainMenuGuardStart(record) && !record.open && record.stops == 0);
    CHECK(kMainMenuGuardStops == 2);
    // One that lasts between them starts the count again.
    record.stops = 0;
    record.open = false;
    CHECK(mainMenuGuardStart(record));
    CHECK(mainMenuGuardStart(record) && record.stops == 1);
    mainMenuGuardSurvived(record);
    CHECK(record.stops == 0 && !record.open);
    CHECK(mainMenuGuardStart(record) && record.stops == 0);
}

void testGuardFile() {
    char text[32];
    MainMenuGuard record = {1, true};
    const size_t n = mainMenuGuardFormat(record, text, sizeof(text));
    CHECK(n == 4 && !memcmp(text, "1 1\n", 4));
    MainMenuGuard read = {0, false};
    CHECK(mainMenuGuardParse(text, n, read) && read.stops == 1 && read.open);
    CHECK(mainMenuGuardParse("0 0\n", 4, read) && read.stops == 0 && !read.open);
    CHECK(!mainMenuGuardParse("1 1", 3, read));    // no newline
    CHECK(!mainMenuGuardParse("1 1\nx", 5, read)); // more after it
    CHECK(!mainMenuGuardParse("x 1\n", 4, read));  // not a number
    CHECK(!mainMenuGuardParse("1\n", 2, read));    // one field
    CHECK(!mainMenuGuardParse("1 2\n", 4, read));  // open is 0 or 1
    CHECK(!mainMenuGuardParse("", 0, read));
    CHECK(mainMenuGuardFormat(record, text, 3) == 0);
}

} // namespace

int main() {
    testRelease();
    testRefused();
    testGuard();
    testGuardFile();
    if (failures) {
        fprintf(stderr, "main-menu-test: %d failure(s)\n", failures);
        return 1;
    }
    printf("main-menu-test: PASS\n");
    return 0;
}
