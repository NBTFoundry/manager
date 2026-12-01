// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PLUGIN_FRAMEWORK_HPP
#define NBT_PLUGIN_FRAMEWORK_HPP
namespace bmw {
class IDispatcher;
class Bundle;
class Runnable;
class Parcel {
public:
    explicit Parcel(bool value);      // _ZN3bmw6ParcelC1Eb (libCoreFramework), 0x14 bytes
    ~Parcel();                        // _ZN3bmw6ParcelD1Ev (libAppFramework)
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
    PluginApp(IDispatcher &, BasicString<char>, unsigned, unsigned, RHMIInterfaceVersion,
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
} // namespace bmw
#endif
