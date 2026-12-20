// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PLUGIN_FRAMEWORK_HPP
#define NBT_PLUGIN_FRAMEWORK_HPP
// The plugin builds for two head units, told apart by the CPU: NBT Evo (ARM, HU_NBT2) and the
// original NBT (x86, HU_NBT: docs/original-nbt.md). Their framework differs only where marked.
#if defined(__X86__)
#define NBT_PLUGIN_ORIGINAL_NBT 1
#include <string.h>
#endif
namespace bmw {
class IDispatcher;
class Bundle;
class Runnable;
#if defined(NBT_PLUGIN_ORIGINAL_NBT)
void bmw_free(void *); // _ZN3bmw8bmw_freeEPv (libCoreFramework)
#endif
class Parcel {
public:
    explicit Parcel(bool value); // _ZN3bmw6ParcelC1Eb (libCoreFramework), 0x14 bytes
#if defined(NBT_PLUGIN_ORIGINAL_NBT)
    // Not exported there: BMW's plugins carry it inline, freeing the buffer at offset 0.
    ~Parcel() {
        void *data;
        memcpy(&data, storage_, sizeof(data));
        if (data) {
            bmw_free(data);
        }
    }
#else
    ~Parcel(); // _ZN3bmw6ParcelD1Ev (libAppFramework)
#endif
    void readBool(bool &value) const; // _ZNK3bmw6Parcel8readBoolERb

private:
    Parcel(const Parcel &);
    Parcel &operator=(const Parcel &);
    unsigned char storage_[32]; // more than the framework's object
};
enum RHMIInterfaceVersion { RHMI_INTERFACE_VERSION_1 = 1 };
template <typename T> class BasicString {
public:
    explicit BasicString(const T *text);
    BasicString(const BasicString &other);
    ~BasicString();
    const T *data() const {
        return data_;
    }

private:
    T *data_;
};
template <typename R, typename A1, typename A2, typename A3, typename A4> struct Delegate {
    void *object;
    R (*stub)(void *, A1);
};
typedef Delegate<bool, const Parcel &, void, void, void> ActionDelegate;
typedef Delegate<bool, const BasicString<unsigned short> &, void, void, void> CdsDelegate;

class PluginApp {
public:
    PluginApp(IDispatcher &, BasicString<char>,
#if !defined(NBT_PLUGIN_ORIGINAL_NBT)
              unsigned, unsigned, RHMIInterfaceVersion,
#endif
              const Bundle &, const Bundle &);
    void addHandler(unsigned, const ActionDelegate &);
    void addHandler(unsigned, unsigned, const ActionDelegate &);
    void setProperty(unsigned component, unsigned property, const Parcel &value);
    void triggerEvent(unsigned);
    void triggerEvent(unsigned, const Parcel &); // a popup event: Parcel(false) closes it
    void post(Runnable *, unsigned);
    void cdsAddPropertyChangedEventHandler(BasicString<char> &, unsigned, const CdsDelegate &);
    void cdsGetPropertyAsync(BasicString<char> &, const CdsDelegate &);
    void cdsRemovePropertyChangedEventHandler(BasicString<char> &);
    bool onInit();
    void onFinalize();
};
// PluginApp's vtable: its entries, and the slots of onInit and onFinalize the plugin replaces.
#if defined(NBT_PLUGIN_ORIGINAL_NBT)
const unsigned kPluginAppEntries = 28; // no getVersion, getRhmiVersion or AppManager/SDS slots
const unsigned kOnInitSlot = 20, kOnFinalizeSlot = 21;
#else
const unsigned kPluginAppEntries = 34;
const unsigned kOnInitSlot = 22, kOnFinalizeSlot = 23;
#endif
// What a plugin exports as `pluginAppInfo`: 24 bytes on Evo, 20 on the original NBT.
struct PluginAppInfo {
    unsigned short major, minor;
    const char *name, *vendor;
#if !defined(NBT_PLUGIN_ORIGINAL_NBT)
    unsigned interfaceVersion;
#endif
    PluginApp *(*create)(IDispatcher &, const char *, const Bundle &, const Bundle &);
    void (*destroy)(void *);
};
} // namespace bmw
#endif
