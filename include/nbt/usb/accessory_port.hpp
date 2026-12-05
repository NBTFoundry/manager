// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_USB_ACCESSORY_PORT_HPP
#define NBT_USB_ACCESSORY_PORT_HPP

/* Android phones on the head unit's USB, for capability `accessory` (bridge
 * 1.19, docs/accessory-bridge.md): io-usb's devices, the switch of a phone to
 * Android Open Accessory (AOA) mode, and the bulk pair of each accessory
 * (Google 18d1:2d00-2d05) as a link. Only accessories are ever opened; other
 * devices are only asked the AOA questions. Manager phone mode additionally
 * discovers Apple mux interfaces in the current configuration. One per process: libusbdi's
 * callbacks carry no user pointer. */

#include "nbt/accessory_wire.h"

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace usb {

struct AccessoryInfo {
    char key[NBT_ACCESSORY_KEY_MAX + 1];
    uint16_t vendor, product;
    bool presentAtStart; // in accessory mode before start(): a session may run on it
};

class AccessoryPort {
public:
    struct Device;
    struct Link;
    struct Slot;
    struct Claim;
    AccessoryPort();
    ~AccessoryPort();
    /* Connects to io-usb and keeps iDrive's accessory driver away (its path
     * claimed, else the driver stopped once an accessory is plugged in).
     * `wake` gets a byte when a device or a transfer changed. False: no
     * io-usb here (logged). `phones`: Manager's phone link, which may also
     * open an iPhone's mux interface once allowApple(true). */
    bool start(const char *app, int wake, bool phones = false);
    /* Apple devices are listed and opened only while allowed (the driver asked
     * for an iPhone on USB): opening one selects the configuration that holds
     * its mux interface when the current one has none, which takes the phone
     * from iDrive's own iPod connection until it is replugged. No device
     * reset, no Apple control request, no driver stopped. */
    void allowApple(bool allow);
    /* Closes the links first. */
    void stop();
    /* The application starts over (a new session): its links are closed and
     * the accessories plugged in now count as present at start, as a session
     * of the earlier one may still run on them. */
    void restart();
    bool driverClaimed() const {
        return claim_ != NULL;
    }
    /* Accessories ready to open: io-usb reported them and no driver runs. */
    size_t accessories(AccessoryInfo *out, size_t max);
    /* Devices plugged in for at least `minAgeMs` that may be phones, asked for
     * AOA and switched with `fields` (NBT_ACCESSORY_FIELDS strings). Blocks
     * for the control transfers; how many were switched. */
    unsigned switchPhones(const char *const *fields, uint32_t minAgeMs);
    /* USB reset of an accessory not open (NBT_ACCESSORY_*). Blocks. */
    uint8_t reset(const char *key);

    uint8_t open(unsigned link, const char *key);
    /* Queues the reads; their data comes through received(). */
    bool receive(unsigned link);
    /* One bulk-out transfer (a zero-length one after it when needed),
     * queued: written() tells. NBT_ACCESSORY_BUSY while one runs. */
    uint8_t write(unsigned link, const uint8_t *data, size_t size);
    /* Ends receiving and a write in progress; ended() follows. */
    void abort(unsigned link);
    /* Waits for its transfers, detaches. */
    void close(unsigned link);
    /* The next completed read, in order; release() it once passed on. */
    bool received(unsigned link, const uint8_t *&data, size_t &size, uint32_t &sequence);
    void release(unsigned link);
    /* A finished write's NBT_ACCESSORY_*, once; -1 while it runs or none. */
    int written(unsigned link);
    /* Receiving ended (and what was read before is passed on): true once. */
    bool ended(unsigned link, uint8_t &reason, char *why, size_t size);
    /* About once a second: stops a running accessory driver while an
     * accessory is plugged in and the driver's path is not claimed. */
    void tick();

    /* io-usb's callbacks (libusbdi threads). */
    void inserted(const void *instance);
    void removed(const void *instance);
    static void rxDone(void *urb, void *slot);
    static void txDone(void *urb, void *link);

private:
    AccessoryPort(const AccessoryPort &);
    AccessoryPort &operator=(const AccessoryPort &);
    Device *device(const char *key);
    Link *linkOf(unsigned link);
    void signal();
    bool submit(Link &l, Slot &s);
    void finish(Link &l, uint8_t reason, const char *why);
    void freeLink(Link &l);
    int stopDriver();

    char app_[49];
    pthread_mutex_t mutex_;
    pthread_cond_t idle_;
    void *connection_;
    const void *table_;
    int wake_;
    uint64_t connectedMs_;
    Device *devices_;
    Link *links_;
    Claim *claim_;
    int drivers_; // accessory driver processes at the last tick
    bool phones_; // Manager's phone link: Apple mux devices too, while allowed
    bool appleAllowed_;
    bool switchSent_; // an accessory after it is one we switched
    long signalled_[4];
    uint64_t termAt_[4];
};

} // namespace usb
} // namespace nbt

#endif
