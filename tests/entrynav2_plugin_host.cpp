// SPDX-License-Identifier: MPL-2.0
// Starts and stops the plugin on the EntryNav2 inside BMW's own framework libraries, in the order
// iDrive does (create, start, activate, deactivate, stop, destroy), without iDrive: run in the
// unit's Linux system under an emulator (docs/entrynav2.md).
//   plugin-host PLUGIN_DIR [ROUNDS]
// PLUGIN_DIR holds NbtManager.xml and libNbtManager.so. Prints "plugin-host: PASS".
// NBT_HOST_CRASH in the environment: ends right after the start, as an iDrive that crashes.
#include <dlfcn.h>
#include <new>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include <unistd.h>

#include "../plugin/framework.hpp"

namespace {

// iDrive's own empty Bundle: a map of no entries, 17 buckets, ten entries a block.
struct EmptyBundle {
    void *table;
    uint32_t buckets;
    uint32_t count;
    void *free;
    void *blocks;
    uint32_t blockSize;
};
const EmptyBundle kEmpty = {NULL, 17, 0, NULL, NULL, 10};

// IPluginApp's vtable, as iDrive calls it.
enum { kStart = 2, kStop = 3, kActivate = 4, kDeactivate = 5, kInit = 6, kFinalize = 7 };
enum { kInvokeCommand = 16 };

bool call(void *app, unsigned slot) {
    void **table = *reinterpret_cast<void ***>(app);
    return reinterpret_cast<bool (*)(void *)>(table[slot])(app);
}

void *symbol(const char *name) {
    void *found = dlsym(RTLD_DEFAULT, name);
    if (!found) {
        printf("plugin-host: FAIL no %s\n", name);
        exit(1);
    }
    return found;
}

void crashed(int signal, siginfo_t *info, void *context) {
    const mcontext_t &at = static_cast<ucontext_t *>(context)->uc_mcontext;
    const unsigned long places[] = {at.arm_pc, at.arm_lr};
    printf("plugin-host: FAIL signal %d, address %p\n", signal, info->si_addr);
    for (unsigned i = 0; i < 2; ++i) {
        Dl_info where = {};
        (void)dladdr(reinterpret_cast<void *>(places[i]), &where);
        printf("  %s %08lx %s+0x%lx %s\n", i ? "lr" : "pc", places[i],
               where.dli_fname ? where.dli_fname : "?",
               places[i] - reinterpret_cast<unsigned long>(where.dli_fbase),
               where.dli_sname ? where.dli_sname : "");
    }
    _exit(3);
}

int fail(const char *what) {
    printf("plugin-host: FAIL %s\n", what);
    return 1;
}

// A value of a Bundle: a pointer to one of these, whose type() the framework reads.
template <typename T, unsigned kType> struct Value {
    explicit Value(const T &given) : value(given) {
    }
    virtual ~Value() {
    }
    virtual unsigned type() const {
        return kType;
    }
    // Heap storage the framework's own delete frees.
    static Value *make(const T &given) {
        return new (::operator new(sizeof(Value))) Value(given);
    }
    virtual Value *clone() const {
        return make(value);
    }
    T value;
};
typedef Value<bmw::BasicString<char>, 34> TextValue;
typedef Value<void *, 62> ConnectorValue;

void put(EmptyBundle &bundle, const char *key, void *value) {
    const bmw::BasicString<char> name(key);
    void **slot = reinterpret_cast<void **(*)(void *, const bmw::BasicString<char> &)>(
        symbol("_ZN3bmw6BundleixERKNS_11BasicStringIcEE"))(&bundle, name);
    *slot = value;
}

// iDrive's side of the plugin (IPluginAppConnector): what the plugin asks of it is counted by its
// place in the vtable, and granted.
const unsigned kConnectorSlots = 54;
void *connectorTable[kConnectorSlots];
unsigned asked[kConnectorSlots];
struct Connector {
    void **table;
} connector = {connectorTable};

template <unsigned kSlot> int grant(void *, void *app) {
    __sync_fetch_and_add(&asked[kSlot], 1u);
    if (kSlot == 2) { // start(app): iDrive reads the plugin's files, then calls its init()
        return call(app, kInit);
    }
    return 1;
}
template <unsigned kSlot> struct Fill {
    static void in() {
        connectorTable[kSlot] = reinterpret_cast<void *>(&grant<kSlot>);
        Fill<kSlot - 1>::in();
    }
};
template <> struct Fill<0> {
    static void in() {
        connectorTable[0] = reinterpret_cast<void *>(&grant<0>);
    }
};

} // namespace

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc < 2) {
        return fail("no plugin folder");
    }
    const int rounds = argc > 2 ? atoi(argv[2]) : 2;
    struct sigaction action = {};
    action.sa_sigaction = &crashed;
    action.sa_flags = SA_SIGINFO;
    (void)sigaction(SIGSEGV, &action, NULL);
    (void)sigaction(SIGBUS, &action, NULL);
    (void)sigaction(SIGABRT, &action, NULL);
    // iDrive links both libraries: their symbols are global.
    if (!dlopen("libCoreFramework.A.so", RTLD_NOW | RTLD_GLOBAL) ||
        !dlopen("libAppFramework.A.so", RTLD_NOW | RTLD_GLOBAL)) {
        return fail(dlerror());
    }
    // iDrive's AppManager: one Dispatcher of four threads for every plugin.
    alignas(8) static unsigned char dispatcher[512];
    reinterpret_cast<void (*)(void *, unsigned, unsigned)>(symbol("_ZN3bmw10DispatcherC1Ejj"))(
        dispatcher, 4, 4);
    Fill<kConnectorSlots - 1>::in();
    for (int round = 1; round <= rounds; ++round) {
        char path[512];
        snprintf(path, sizeof(path), "%s/libNbtManager.so", argv[1]);
        void *library = dlopen(path, RTLD_NOW);
        if (!library) {
            return fail(dlerror());
        }
        bmw::PluginAppInfo *info =
            static_cast<bmw::PluginAppInfo *>(dlsym(library, "pluginAppInfo"));
        if (!info || info->interfaceVersion != 1 || !info->create || !info->destroy) {
            return fail("pluginAppInfo");
        }
        EmptyBundle params = kEmpty, config = kEmpty;
        static const char *const kFiles[][2] = {{"DescFile", "NbtManager.xml"},
                                                {"TextDBFile", "NbtManager_ALL_Texts.zip"},
                                                {"ImageDBFile", "NbtManager_ALL_Images.zip"}};
        put(params, "pluginAppConnector", ConnectorValue::make(&connector));
        for (unsigned i = 0; i < 3; ++i) {
            snprintf(path, sizeof(path), "%s/%s", argv[1], kFiles[i][1]);
            put(config, kFiles[i][0], TextValue::make(bmw::BasicString<char>(path)));
        }
        void *app = info->create(*reinterpret_cast<bmw::IDispatcher *>(dispatcher), "NbtManager",
                                 *reinterpret_cast<bmw::Bundle *>(&params),
                                 *reinterpret_cast<bmw::Bundle *>(&config));
        if (!app) {
            return fail("create");
        }
        printf("round %d: created \"%s\"\n", round, info->name);
        if (!call(app, kStart)) {
            return fail("start");
        }
        printf("started\n");
        if (getenv("NBT_HOST_CRASH")) { // iDrive ends without stopping its plugins
            _exit(1);
        }
        printf("activate %d\n", call(app, kActivate));
        sleep(3); // its polls run, on the dispatcher's threads
        {
            // The driver selects the entry: action 2, as iDrive sends it.
            bmw::Parcel none(false);
            void **table = *reinterpret_cast<void ***>(app);
            const bool taken = reinterpret_cast<bool (*)(void *, unsigned, const bmw::Parcel &)>(
                table[kInvokeCommand])(app, 2, none);
            printf("entry selected: %d\n", taken);
        }
        usleep(2000000 + round * 13000); // each round stops it at another point of its polls
        (void)call(app, kDeactivate);
        printf("deactivated\n");
        (void)call(app, kFinalize);
        (void)call(app, kStop);
        printf("stopped\n");
        usleep(50000); // BMW's dispatcher may still be taking the app's last timer from its queue
        info->destroy(app);
        printf("destroyed\n");
        if (dlclose(library)) {
            return fail(dlerror());
        }
        printf("asked of iDrive:");
        for (unsigned i = 0; i < kConnectorSlots; ++i) {
            if (asked[i]) {
                printf(" %u:%u", i, asked[i]);
                asked[i] = 0;
            }
        }
        printf("\n");
    }
    printf("plugin-host: PASS %d rounds\n", rounds);
    _exit(0); // iDrive never ends its dispatcher either
}
