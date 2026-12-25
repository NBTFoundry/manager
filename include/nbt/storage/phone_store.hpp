// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_STORAGE_PHONE_STORE_HPP
#define NBT_STORAGE_PHONE_STORE_HPP
#include "nbt/package.h"
#include "nbt/storage/managed_root.hpp"
namespace nbt {
namespace storage {
struct Phone {
    char id[65];
    char name[33];
    unsigned char key[65];
    uint64_t paired;
};
/* A paired phone's second key, which reads one application's page and nothing else. */
struct PhoneReader {
    char id[65];    // of the reader key
    char phone[65]; // the paired phone's key id
    char app[NBT_ID_MAX + 1];
    unsigned char key[65];
};
/* Which phone transports the manager (worker and door) may use. Auto is
 * both, as before; Wifi never claims USB (a standalone wired Android Auto
 * keeps the cable), Usb never listens on Wi-Fi, Off runs no phone listener
 * at all. Persisted in state/manager/phone-connection; absent or
 * unreadable is Auto, so existing cars keep today's behaviour. */
enum class ConnectionMode { Auto, Wifi, Usb, Off };
inline bool connectionAllowsWifi(ConnectionMode mode) {
    return mode == ConnectionMode::Auto || mode == ConnectionMode::Wifi;
}
inline bool connectionAllowsUsb(ConnectionMode mode) {
    return mode == ConnectionMode::Auto || mode == ConnectionMode::Usb;
}
const char *connectionModeCode(ConnectionMode mode); // "auto", "wifi", "usb", "off"
bool connectionModeParse(const char *code, ConnectionMode &mode);
class PhoneStore {
public:
    explicit PhoneStore(ManagedRoot &root) : root_(root) {
    }
    bool initialize();
    int list(Phone output[4]);
    bool find(const char *id, Phone &output);
    bool add(const Phone &phone, bool usb = false);
    int wifiCount(); // legacy pairings count as Wi-Fi; -1 when metadata cannot be read
    bool rememberWifi(const char *id);
    bool remove(const char *id);
    /* The reader with this key id, its phone still paired. */
    bool findReader(const char *id, PhoneReader &output);
    /* This phone's one reader key, replacing the last; without a key, none. */
    bool setReader(const char *phone, const char *app, const unsigned char key[65]);
    ConnectionMode connectionMode();
    bool setConnectionMode(ConnectionMode mode);
    bool setConnectionModeCode(const char *code); // initialize() first
    bool usbEnabled();
    bool setUsbEnabled(bool enabled);
    /* An iPhone running the phone app connected over USB once: only then (or
     * while Add Phone USB is open) are Apple devices opened at all. */
    bool usbApple();
    bool setUsbApple(bool enabled);
    bool openEnabled();
    bool setOpenEnabled(bool enabled);
    static bool nameValid(const char *name);

private:
    bool read(const char *id, Phone &output);
    int usbOnly(char ids[4][65]);
    bool setWifi(const char *id, bool wifi);                        // caller holds phones lock
    int readers(PhoneReader output[4]);                             // -1: unreadable
    bool storeReader(const char *phone, const PhoneReader *reader); // caller holds phones lock
    bool sync();
    bool replace(PathKind next, PathKind target, const char *id, const char *text);
    ManagedRoot &root_;
};
} // namespace storage
} // namespace nbt
#endif
