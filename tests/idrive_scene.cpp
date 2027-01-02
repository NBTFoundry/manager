// SPDX-License-Identifier: MPL-2.0
#include "idrive_scene.hpp"

#include "../plugin/focus_events.hpp"
#include "../plugin/framework.hpp"
#include "../plugin/plugin_spawn.hpp"
#include "car_files.hpp"
#include "nbt/capture/control.h"
#include "nbt/gui/app_return.hpp"
#include "nbt/gui/focus_sender.hpp"
#include "nbt/gui/hmi_hold.hpp"
#include "nbt/gui/phone_wake.hpp"
#include "nbt/gui/shortcut_record.hpp"
#include "nbt/log.h"
#include "nbt/platform/unit.hpp"

#include <deque>
#include <dlfcn.h>
#include <fcntl.h>
#include <map>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

extern "C" {
extern bmw::PluginAppInfo pluginAppInfo;
void DSIClientDataResponse(void *client, void *stream);
uint32_t nbt_fake_dsi_base_count(void);
}

using namespace nbt;

namespace {

const unsigned kTick = 10;         // the scene moves in steps of this
const unsigned kEventMs = 40;      // iDrive takes an event this long after it was sent
unsigned popupMs = kEventMs;       // the popup's
unsigned ignored = 0;              // one it takes only from our popup
const unsigned kMenuStartMs = 600; // the menu's process, until it runs
const int kOwnContext = 523, kCallContext = 731, kCameraContext = 692;
const char kFolders[][40] = {"/dev",
                             "/dev/shmem",
                             "/var",
                             "/var/opt",
                             "/var/opt/nbt-manager",
                             "/var/opt/nbt-manager/manager",
                             "/var/opt/nbt-manager/state",
                             "/var/opt/nbt-manager/state/manager"};
const char kLock[] = "/var/opt/nbt-manager/manager/gui.lock";

uint64_t clockMs = 1000000;
char root[64];

struct Application {
    std::string name;
    bool runs, shown;
    uint64_t sequence, relayMs;
};
struct Timer {
    uint64_t when;
    void *runnable;
};
struct Event {
    uint64_t when;
    unsigned id;
};

// iDrive.
std::map<std::pair<unsigned, unsigned>, bmw::ActionDelegate> handlers;
std::map<unsigned, bmw::ActionDelegate> actions;
std::map<std::string, std::vector<bmw::CdsDelegate>> watchers;
std::deque<Timer> timers;
std::deque<Event> events;
scene::Place place = scene::Own, before = scene::Own;
int context = kOwnContext;
bool stopped = false, returns = true, gearReverse = false, parkAssist = false, onCall = false;
bmw::PluginApp *nbtManager = NULL;

// The focus sender's side of it (nbt/gui/focus_sender.hpp has its own test).
gui::FocusFire fire = NULL;
void *fireContext = NULL;

// The menu: a process that holds its lock and shows that it lives.
pid_t menu = -1;
uint64_t menuAt = 0, menuBeat = 0, menuOrder = 0, menuGeneration = 0;
bool menuShown = false;
uint64_t menuTakes = kMenuStartMs;   // its start
std::string inMenu;                  // the application it shows on its panel
uint64_t noteTakes = 50, noteAt = 0; // to note that application once iDrive has the screen
std::string noteApp;
unsigned opens = 0, problems = 0;

std::vector<Application> apps;
std::string journal, last;
uint64_t lastMs = 0;

void fail(const char *what) {
    fprintf(stderr, "scene: %s (%llu ms, panel %s)\n", what,
            static_cast<unsigned long long>(clockMs), last.c_str());
    scene::showLog();
    exit(1);
}

Application &application(const std::string &name) {
    for (size_t i = 0; i < apps.size(); ++i) {
        if (apps[i].name == name) {
            return apps[i];
        }
    }
    const Application fresh = {name, false, false, 0, 0};
    apps.push_back(fresh);
    return apps.back();
}

// What this iDrive does is the unit's own, not what the plugin's table says of it.
bool isNbt() {
    return !strcmp(platform::unit().platform, "qnx6.5-x86");
}
bool hasShim() {
    return !strcmp(platform::unit().platform, "qnx6.5-armv7le");
}

const char *placeName() {
    return place == scene::Camera ? "camera"
           : place == scene::Call ? "call"
           : place == scene::Own  ? "idrive"
                                  : "empty";
}

std::string onPanel() {
    if (menu > 0 && menuShown) { // an application's host leaves the panel to it
        return inMenu.empty() ? "menu" : inMenu;
    }
    for (size_t i = 0; i < apps.size(); ++i) {
        if (apps[i].shown) {
            return apps[i].name;
        }
    }
    return placeName();
}

void note() {
    const std::string shows = onPanel();
    if (shows != last) {
        last = shows;
        lastMs = clockMs;
        journal += (journal.empty() ? "" : " ") + shows;
    }
}

void focus(scene::Place where, bool on) {
    const unsigned state = where == scene::Blank    ? 14
                           : where == scene::Parent ? 15
                           : where == scene::Popup  ? 18
                                                    : 0;
    if (state) {
        const bmw::ActionDelegate &to = handlers[std::make_pair(state, 1u)];
        to.stub(to.object, bmw::Parcel(on));
    }
}

void send(const char *name, const bmw::CdsDelegate *to);
void tellAll(const char *name) {
    for (size_t i = 0; i < watchers[name].size(); ++i) {
        send(name, &watchers[name][i]);
    }
}

void go(scene::Place to) {
    if (to == place) {
        return;
    }
    const scene::Place from = place;
    place = to;
    focus(from, false);
    focus(to, true);
    context = to == scene::Camera ? kCameraContext : to == scene::Call ? kCallContext : kOwnContext;
    tellAll("hmi.graphicalContext");
    note();
}

void carScreen(scene::Place which, bool on) {
    if (on) {
        before = place == scene::Camera || place == scene::Call ? before : place;
        go(which);
    } else if (place == which) {
        go(returns ? before : scene::Own);
    }
}

// An event of the plugin's reaches iDrive.
void take(unsigned id) {
    if (place == scene::Camera || place == scene::Call) {
        return; // it stays on the car's screen
    }
    if (isNbt() && id >= 50 && id < 0x10000u) {
        static std::map<unsigned, unsigned> uses;
        if (++uses[id] > 10) {
            return; // refused until it restarts
        }
        id = id % plugin::kFocusTurnStep;
    }
    if (id == ignored && place == scene::Own) {
        return;
    }
    if (id == 52) {
        go(scene::Parent);
    } else if (id == 50 && (place == scene::Parent || place == scene::Blank)) {
        go(scene::Blank);
    } else if (id == 51) {
        go(scene::Own);
    } else if (id == 53 && place == scene::Own) {
        go(scene::Popup);
    } else if (id == (53 | 0x10000u) && place == scene::Popup) {
        go(scene::Own);
    }
}

void send(const char *name, const bmw::CdsDelegate *to) {
    char text[128];
    const std::string what = name;
    if (what == "driving.speedActual") {
        snprintf(text, sizeof(text), "{\"speedActual\":0}");
    } else if (what == "hmi.graphicalContext" && !isNbt()) {
        snprintf(text, sizeof(text), "{\"graphicalContext\":{\"visibleContext\":%d%s}}", context,
                 place == scene::Camera ? ",\"widgetType\":\"Camera\"" : "");
    } else if (what == "driving.gear") {
        snprintf(text, sizeof(text), "{\"gear\":%d}", gearReverse ? 2 : 1);
    } else if (what == "sensors.PDCStatus") {
        snprintf(text, sizeof(text), "{\"PDCStatus\":%d}", parkAssist ? 1 : 0);
    } else if (what == "communication.callStatus0") {
        snprintf(text, sizeof(text), "{\"callStatus\":{\"id\":0,\"state\":%d}}", onCall ? 1 : 0);
    } else {
        return;
    }
    unsigned short wide[128];
    for (size_t i = 0; i <= strlen(text); ++i) {
        wide[i] = static_cast<unsigned char>(text[i]);
    }
    to->stub(to->object, bmw::BasicString<unsigned short>(wide));
}

// The menu's process.
void menuStarts() {
    int ready[2];
    if (menu > 0 || pipe(ready)) {
        return;
    }
    menu = fork();
    if (!menu) {
        (void)prctl(PR_SET_PDEATHSIG, SIGKILL);
        struct flock lock;
        memset(&lock, 0, sizeof(lock));
        lock.l_type = F_WRLCK;
        lock.l_whence = SEEK_SET;
        const int fd = open(kLock, O_RDWR | O_CREAT, 0600);
        const char got = fd >= 0 && !fcntl(fd, F_SETLK, &lock) ? 'y' : 'n';
        if (write(ready[1], &got, 1) == 1) {
            pause();
        }
        _exit(0);
    }
    char got = 0;
    if (menu < 0 || read(ready[0], &got, 1) != 1 || got != 'y') {
        fail("the menu has no lock");
    }
    close(ready[0]);
    close(ready[1]);
    menuShown = false;
    menuBeat = 0;
    uint64_t sequence = 0;
    gui::HoldSignal signal;
    menuOrder = gui::holdSignalRead(gui::kHoldSignalPath, sequence, signal) == gui::HoldReadOk
                    ? sequence
                    : 0;
}

void menuEnds() {
    if (menu > 0) {
        kill(menu, SIGKILL);
        (void)waitpid(menu, NULL, 0);
    }
    menu = -1;
    menuShown = false;
    inMenu.clear();
}

// As the menu notes the application it paused, and starts the one it is opened for.
void menuNotes() {
    gui::ShortcutRecord record;
    if (noteAt && clockMs >= noteAt) {
        noteAt = 0;
        memset(&record, 0, sizeof(record));
        record.ms = clockMs;
        record.word = gui::ShortcutStart;
        snprintf(record.app, sizeof(record.app), "%s", noteApp.c_str());
        (void)gui::shortcutRecordWrite(gui::kAppReturnPath, record);
    }
    if (menuShown && gui::shortcutRecordRead(gui::kShortcutRecordPath, record) &&
        record.word == gui::ShortcutStart && clockMs - record.ms < 20000) {
        inMenu = record.app;
        record.word = gui::ShortcutTaken;
        (void)gui::shortcutRecordWrite(gui::kShortcutRecordPath, record);
    }
}

void menuCaptures(bool on) {
    nbt_capture_control control;
    nbt_capture_control_init(&control, menu, 11u, ++menuGeneration, NULL);
    control.state = on ? NBT_CAPTURE_ON : NBT_CAPTURE_OFF;
    if (nbt_capture_control_write(NBT_CAPTURE_CONTROL_PATH, &control)) {
        fail("the menu cannot write what it captures");
    }
}

void menuMoves() {
    if (menuAt && clockMs >= menuAt) {
        menuAt = 0;
        menuStarts();
    }
    menuNotes();
    if (menu <= 0) {
        return;
    }
    if (clockMs - menuBeat >= 500) {
        menuBeat = clockMs;
        (void)gui::holdLivenessWrite(gui::kHoldLivenessPath, menu, clockMs);
    }
    uint64_t sequence = 0;
    gui::HoldSignal signal;
    if (gui::holdSignalRead(gui::kHoldSignalPath, sequence, signal) == gui::HoldReadOk &&
        sequence != menuOrder) {
        menuOrder = sequence;
        const bool show = signal == gui::SignalShow || signal == gui::SignalFront;
        if (show != menuShown) {
            menuShown = show;
            menuCaptures(show);
            if (!show && !inMenu.empty()) {
                noteApp = inMenu;
                noteAt = clockMs + noteTakes;
            }
        }
        if (signal == gui::SignalAside) { // iDrive left the menu: it ends
            menuEnds();
        }
    }
}

bool answered(const Application &app, std::string &word) {
    char path[160], text[64];
    if (gui::appHoldAnswerPath(gui::kAppHoldAnswerDir, app.name.c_str(), path, sizeof(path))) {
        fail("no name for an application");
    }
    const int n = gui::shmemReadLine(path, text, sizeof(text) - 1);
    if (n <= 0) {
        return false;
    }
    text[n] = 0;
    unsigned long long at = 0;
    char said[16] = "";
    if (sscanf(text, "%llu %15s", &at, said) != 2 || at < app.sequence) {
        return false; // from before it asked
    }
    word = said;
    return true;
}

void hide(Application &app) {
    if (app.shown) {
        app.shown = false;
        (void)gui::appHoldRelayWrite(gui::kAppHoldRelayPath, clockMs, ++app.sequence,
                                     app.name.c_str(), NBT_HOLD_RELEASE);
    }
}

// Each host refreshes its application's request; one told aside hides and lets iDrive go.
void appsMove() {
    for (size_t i = 0; i < apps.size(); ++i) {
        Application &app = apps[i];
        if (!app.shown) {
            continue;
        }
        if (clockMs - app.relayMs >= 1000) {
            app.relayMs = clockMs;
            (void)gui::appHoldRelayWrite(gui::kAppHoldRelayPath, clockMs, app.sequence,
                                         app.name.c_str(), NBT_HOLD_HOLD);
        }
        std::string word;
        if (answered(app, word) && word == "aside") {
            hide(app);
        }
    }
}

bool message(unsigned instance, unsigned function, const unsigned char (&data)[7]) {
    static unsigned char client[0xE0];
    memcpy(client + 0x20, "MOSTSubSystem.DSYSMOSTServer", 29);
    unsigned char bytes[64] = {};
    bytes[8] = 0x01;
    bytes[11] = 0x80; // DSI information 0x80000001
    unsigned char *most = bytes + 16;
    most[4] = 2;
    most[8] = 1;
    most[16] = 0xE5;
    most[17] = static_cast<unsigned char>(instance);
    most[18] = static_cast<unsigned char>(function);
    most[19] = static_cast<unsigned char>(function >> 8);
    most[20] = 0x0C;
    most[28] = sizeof(data);
    memcpy(most + 32, data, sizeof(data));
    nbt_dsi_c_stream stream;
    memset(&stream, 0, sizeof(stream));
    stream.capacity = sizeof(bytes);
    stream.populated = 48 + sizeof(data);
    stream.buffer = bytes;
    const uint32_t had = nbt_fake_dsi_base_count();
    if (!hasShim()) {
        return true;
    }
    DSIClientDataResponse(client, &stream);
    return nbt_fake_dsi_base_count() != had;
}

void cleared() { // after a failure too
    menuEnds();
    char command[128];
    snprintf(command, sizeof(command), "rm -rf '%s'", root);
    if (system(command)) {
        fputs("scene: the folder stays\n", stderr);
    }
}

void pause100() {
    scene::run(100);
}

void nothing(void *) {
}

} // namespace

// What the plugin uses of iDrive's framework.
template <typename T> static T *copied(const T *text) {
    size_t n = 0;
    while (text && text[n]) {
        ++n;
    }
    T *out = static_cast<T *>(calloc(n + 1, sizeof(T)));
    if (!out) {
        abort();
    }
    for (size_t i = 0; i < n; ++i) {
        out[i] = text[i];
    }
    return out;
}
namespace bmw {
template <typename T> BasicString<T>::BasicString(const T *text) : data_(copied(text)) {
}
template <typename T>
BasicString<T>::BasicString(const BasicString &other) : data_(copied(other.data_)) {
}
template <typename T> BasicString<T>::~BasicString() {
    free(data_);
}
template class BasicString<char>;
template class BasicString<unsigned short>;

Parcel::Parcel(bool value) {
    storage_[0] = value;
}
Parcel::~Parcel() {
}
void Parcel::readBool(bool &value) const {
    value = storage_[0] != 0;
}

static void *frameworkTable[kPluginAppEntries + 2];

PluginApp::PluginApp(IDispatcher &, BasicString<char>, unsigned, unsigned, RHMIInterfaceVersion,
                     const Bundle &, const Bundle &) {
    for (unsigned i = 0; i < kPluginAppEntries; ++i) {
        frameworkTable[2 + i] = reinterpret_cast<void *>(&nothing);
    }
    void **table = frameworkTable + 2;
    void *self = this; // the object starts with its table of functions
    memcpy(self, &table, sizeof(table));
}
void PluginApp::addHandler(unsigned id, const ActionDelegate &to) {
    actions[id] = to;
}
void PluginApp::addHandler(unsigned id, unsigned type, const ActionDelegate &to) {
    handlers[std::make_pair(id, type)] = to;
}
void PluginApp::setProperty(unsigned, unsigned, const Parcel &) {
}
void PluginApp::triggerEvent(unsigned id) {
    take(id);
}
void PluginApp::triggerEvent(unsigned id, const Parcel &) {
    take(id | 0x10000u);
}
void PluginApp::post(Runnable *what, unsigned ms) {
    const Timer timer = {clockMs + ms, what};
    timers.push_back(timer);
}
void PluginApp::cdsAddPropertyChangedEventHandler(BasicString<char> &name, unsigned,
                                                  const CdsDelegate &to) {
    watchers[name.data()].push_back(to);
}
void PluginApp::cdsGetPropertyAsync(BasicString<char> &name, const CdsDelegate &to) {
    send(name.data(), &to);
}
void PluginApp::cdsRemovePropertyChangedEventHandler(BasicString<char> &name) {
    watchers.erase(name.data());
}
bool PluginApp::onInit() {
    return true;
}
void PluginApp::onFinalize() {
}
} // namespace bmw

// The sender, without its threads: an event reaches iDrive a little later, in order, and one
// iDrive does not return from is stuck as the real one's is.
namespace nbt {
namespace gui {
FocusSender::FocusSender() {
}
bool FocusSender::start(FocusFire to, FocusStuck, FocusClock, void *with, unsigned, unsigned) {
    fire = to;
    fireContext = with;
    return true;
}
void FocusSender::stop() {
    events.clear();
}
bool FocusSender::send(unsigned event) {
    if (stuck() || events.size() > kFocusQueue) {
        return false;
    }
    for (size_t i = 1; i < events.size(); ++i) {
        if (events[i].id == event) {
            return true;
        }
    }
    const Event next = {clockMs, event};
    events.push_back(next);
    return true;
}
bool FocusSender::queued(unsigned event) {
    for (size_t i = 1; i < events.size(); ++i) {
        if (events[i].id == event) {
            return true;
        }
    }
    return false;
}
bool FocusSender::stuck() {
    return !events.empty() && clockMs - events.front().when >= kFocusStuckMs;
}
unsigned FocusSender::current(uint64_t &sinceMs) {
    sinceMs = events.empty() ? 0 : events.front().when;
    return events.empty() ? 0 : events.front().id;
}
} // namespace gui
namespace plugin {
// The launcher, as far as its modes show on the panel.
pid_t pluginSpawn(const char *, const int *fds, char *const argv[], char *const *, bool) {
    const std::string mode = argv[1];
    if (mode == "--screen-check" || mode == "get") { // nothing beside iDrive on the panel
        const char *const answer =
            mode == "get" ? "  - surface render order: 256(0x100),\n" : "SCREEN free\n";
        const pid_t child = fork();
        if (!child) {
            _exit(write(fds[1], answer, strlen(answer)) > 0 ? 0 : 1);
        }
        (void)usleep(20000); // the scene's clock does not wait for it
        return child;
    }
    if (mode == "--open") {
        ++opens;
        if (menu <= 0) {
            menuAt = clockMs + menuTakes;
        }
    } else if (mode == "--return-app") {
        char name[64] = "";
        const int fd = open("/dev/shmem/nbt-manager.return-app", O_RDONLY);
        if (fd < 0 || read(fd, name, sizeof(name) - 1) <= 0) {
            fail("no application named to come back");
        }
        close(fd);
        Application &app = application(name);
        if (app.runs) { // its host shows it again, and asks for iDrive
            for (size_t i = 0; i < apps.size(); ++i) {
                apps[i].shown = false;
            }
            app.shown = true;
            app.sequence = clockMs;
            app.relayMs = 0;
        }
    }
    return 4242;
}
} // namespace plugin
} // namespace nbt

extern "C" int clock_gettime(clockid_t, struct timespec *ts) noexcept {
    ts->tv_sec = static_cast<time_t>(clockMs / 1000);
    ts->tv_nsec = static_cast<long>(clockMs % 1000) * 1000000;
    return 0;
}
extern "C" void syslog(int, const char *format, ...) {
    va_list list;
    va_start(list, format);
    vfprintf(stderr, format, list);
    va_end(list);
    fputc('\n', stderr);
    ++problems;
}

namespace scene {

uint64_t now() {
    return clockMs;
}

void run(unsigned ms) {
    for (const uint64_t until = clockMs + ms; clockMs < until;) {
        clockMs += kTick;
        while (!stopped && !events.empty() &&
               clockMs >= events.front().when + (events.front().id == 53 ? popupMs : kEventMs)) {
            const unsigned id = events.front().id;
            fire(fireContext, id);
            if (!events.empty()) {
                events.pop_front();
            }
            if (!events.empty()) {
                events.front().when = clockMs; // the next one's turn
            }
        }
        for (size_t i = 0; i < timers.size();) {
            if (clockMs < timers[i].when) {
                ++i;
                continue;
            }
            void *const what = timers[i].runnable;
            timers.erase(timers.begin() + static_cast<long>(i));
            (*static_cast<void (***)(void *)>(what))[2](what);
        }
        menuMoves();
        appsMove();
        note();
    }
}

void start() {
    snprintf(root, sizeof(root), "/var/tmp/nbt-idrive-XXXXXX");
    if (!mkdtemp(root)) {
        fail("no folder");
    }
    (void)atexit(&cleared);
    carFiles(root);
    for (size_t i = 0; i < sizeof(kFolders) / sizeof(kFolders[0]); ++i) {
        if (mkdir((std::string(root) + kFolders[i]).c_str(), 0700)) {
            fail("no folder of the car's");
        }
    }
    close(::open(NBT_LOG_PATH, O_WRONLY | O_CREAT, 0600)); // the debug log is on
    char none[1] = {};
    nbtManager = pluginAppInfo.create(*reinterpret_cast<bmw::IDispatcher *>(none), "NbtManager",
                                      *reinterpret_cast<bmw::Bundle *>(none),
                                      *reinterpret_cast<bmw::Bundle *>(none));
    void **table = *reinterpret_cast<void ***>(nbtManager);
    if (!reinterpret_cast<bool (*)(bmw::PluginApp *)>(table[bmw::kOnInitSlot])(nbtManager)) {
        fail("the plugin did not start");
    }
    note();
    run(10000);
}

void end() {
    void **table = *reinterpret_cast<void ***>(nbtManager);
    reinterpret_cast<void (*)(bmw::PluginApp *)>(table[bmw::kOnFinalizeSlot])(nbtManager);
    pluginAppInfo.destroy(nbtManager);
}

std::string panel() {
    return last;
}
uint64_t since() {
    return lastMs;
}
std::string seen() {
    const std::string all = journal;
    journal = last;
    return all;
}

void reverse(bool on) {
    gearReverse = on;
    tellAll("driving.gear");
    carScreen(Camera, on);
}
void sensors(bool on) {
    parkAssist = on;
    tellAll("sensors.PDCStatus");
}
void parkingView(bool on) {
    sensors(on);
    carScreen(Camera, on);
}
void call(bool on) {
    onCall = on;
    tellAll("communication.callStatus0");
    carScreen(Call, on);
}
void comesBackToOurs(bool on) {
    returns = on;
}
void frozen(bool on) {
    stopped = on;
}
void ignores(unsigned event) {
    ignored = event;
}
void popupTakes(unsigned ms) {
    popupMs = ms;
}
void slips() {
    go(Parent);
}
bool key(Key which, bool down) {
    unsigned char state[7] = {};
    state[which] = down;
    const bool got = message(0x03, 0x0C47, state);
    if (got && down && !stopped && place != Camera) { // in reverse the camera stays
        if (which == Menu) {
            before = Own;
            go(Own);
        } else if (place == Blank || place == Popup) {
            go(place == Blank ? Parent : Own); // BACK leaves the state
        } else if (place == Parent) {
            go(Own);
        }
    }
    return got;
}
bool push() {
    const unsigned char down[7] = {0, 0, 0, 1, 0, 0x1E, 1}, up[7] = {0, 0, 0, 0, 0, 0x1E, 1};
    const bool got = message(0x01, 0x0C20, down);
    pause100();
    return message(0x01, 0x0C20, up) && got;
}
void phone() {
    gui::PhoneWake wake;
    memset(&wake, 0, sizeof(wake));
    wake.when = clockMs;
    wake.state = gui::WakeOpening;
    snprintf(wake.id, sizeof(wake.id), "%032x", 1);
    if (!gui::phoneWakeWrite(gui::kPhoneWakePath, wake)) {
        fail("the phone's wish not written");
    }
}
void entry() {
    const bmw::ActionDelegate &to = actions[2];
    to.stub(to.object, bmw::Parcel(true));
}
void closeMenu() {
    menuEnds();
    note();
}
void menuStartsIn(unsigned ms) {
    menuTakes = ms;
}
void play(const char *name) {
    inMenu = name;
    note();
}
void stopPlaying() {
    inMenu.clear();
    note();
}
void notesIn(unsigned ms) {
    noteTakes = ms;
}

void open(const char *name) {
    for (size_t i = 0; i < apps.size(); ++i) {
        apps[i].shown = false;
    }
    Application &app = application(name);
    app.runs = app.shown = true;
    app.sequence = clockMs;
    app.relayMs = 0;
    note();
}
void letGo(const char *name) {
    hide(application(name));
    note();
}
bool told(const char *name, const char *word) {
    std::string said;
    return answered(application(name), said) && said == word;
}
void showLog() {
    FILE *log = fdopen(::open(NBT_LOG_PATH, O_RDONLY), "r");
    char line[512];
    while (log && fgets(line, sizeof(line), log)) {
        fputs(line, stderr);
    }
}
unsigned opened() {
    return opens;
}
unsigned errors() {
    return problems;
}

} // namespace scene
