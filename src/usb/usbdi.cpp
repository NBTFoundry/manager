// SPDX-License-Identifier: MPL-2.0
/* Chooses the libusbdi the manager talks to io-usb through. */
#include "nbt/usb/usbdi.hpp"
#if defined(__QNX__) || defined(NBT_USB_FAKE)
#include "nbt/log.h"
#include <dlfcn.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
namespace nbt {
namespace usb {
namespace {
#ifdef __QNX__
const char kCarLibrary[] = "/lib/libusbdi.so.2";
#define NBT_USBDI_BUILTIN(name) &::usbd_##name,
const Usbdi kBuiltin = {NBT_USBDI_FUNCTIONS(NBT_USBDI_BUILTIN)};
#undef NBT_USBDI_BUILTIN
const Usbdi *chosen = &kBuiltin;
const char kFallback[] = "the built-in libusbdi";
#else
const Usbdi *chosen = NULL;
const char kFallback[] = "none";
#endif
pthread_once_t chooseOnce = PTHREAD_ONCE_INIT;

#if defined(__QNX__) || defined(NBT_TESTING)
Usbdi loaded;
template <typename Function> bool resolve(void *library, const char *symbol, Function &out) {
    void *address = dlsym(library, symbol);
    if (!address) {
        return false;
    }
    static_assert(sizeof(address) == sizeof(out), "function and data pointers differ");
    memcpy(&out, &address, sizeof(out));
    return true;
}

bool load(const char *path) {
    void *library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!library) {
        const char *why = dlerror();
        nbt_logf("usb: %s did not load (%s); using %s", path, why ? why : "no reason", kFallback);
        return false;
    }
    const char *missing = NULL;
#define NBT_USBDI_RESOLVE(name)                                                                    \
    if (!missing && !resolve(library, "usbd_" #name, loaded.name)) {                               \
        missing = "usbd_" #name;                                                                   \
    }
    NBT_USBDI_FUNCTIONS(NBT_USBDI_RESOLVE)
#undef NBT_USBDI_RESOLVE
    if (missing) {
        nbt_logf("usb: %s has no %s; using %s", path, missing, kFallback);
        (void)dlclose(library);
        return false;
    }
    chosen = &loaded; // kept loaded for the process's life
    nbt_logf("usb: using %s", path);
    return true;
}
#endif

void choose() {
#ifdef NBT_TESTING
    const char *test = getenv("NBT_TEST_USBDI_LIBRARY");
    if (test && *test) {
        (void)load(test);
        return;
    }
#endif
#ifdef __QNX__
    (void)load(kCarLibrary);
#endif
}
} // namespace

const Usbdi *table() {
    if (pthread_once(&chooseOnce, &choose)) {
        return NULL;
    }
    return chosen;
}

#ifdef __QNX__
const Usbdi &usbdi() {
    const Usbdi *t = table();
    return t ? *t : kBuiltin;
}
#endif
} // namespace usb
} // namespace nbt
#endif
