// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_ACCESSORY_SERVICE_HPP
#define NBT_PROCESS_ACCESSORY_SERVICE_HPP

/* A host's part of capability `accessory` (bridge 1.19,
 * docs/accessory-bridge.md): frames on the application's stream
 * (include/nbt/accessory_wire.h) to and from the head unit's USB
 * (nbt::usb::AccessoryPort): Android phones switched to accessory mode, their
 * accessories' bulk pairs as links. Two threads: one reads the application's
 * requests, one passes on what USB did (devices, reads, finished writes). */

#include "nbt/accessory_wire.h"
#include "nbt/usb/accessory_port.hpp"
#include "nbt/usb/ownership.hpp"

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace process {

class AccessoryService {
public:
    AccessoryService();
    ~AccessoryService();
    /* Takes `fd`, the host's end of the application's stream. USB itself
     * (the lease shared with NBT Manager's phone link) is taken now when the
     * application requires it, otherwise at its first HELLO: an application
     * that only may use USB (Android Auto, wireless) leaves the cable to the
     * phone app until it asks for it. */
    bool start(const char *app, int fd, bool required);
    void stop();

private:
    AccessoryService(const AccessoryService &);
    AccessoryService &operator=(const AccessoryService &);
    static void *readMain(void *self);
    static void *pumpMain(void *self);
    void readLoop();
    void pumpLoop();
    void handle(const nbt_accessory_frame &f);
    void hello(const nbt_accessory_frame &f);
    void devices();
    void links();
    bool acquire();
    bool tell(uint8_t kind, uint8_t link, uint8_t argument, uint32_t value = 0,
              const uint8_t *body = NULL, size_t size = 0);
    bool readAll(uint8_t *data, size_t size);

    char app_[49];
    int fd_, wake_[2];
    pthread_t reader_, pump_;
    bool readerRunning_, pumpRunning_;
    volatile bool stopping_, ready_;
    bool leased_;               // ownership_ held by this application's host
    volatile unsigned session_; // HELLOs answered: the pump tells the accessories again
    pthread_mutex_t send_;      // one frame at a time on fd_
    pthread_mutex_t links_;     // CLOSE waits while the pump passes a read on
    usb::AccessoryPort port_;
    usb::Ownership ownership_;
    char identity_[NBT_ACCESSORY_FIELDS][NBT_ACCESSORY_FIELD_MAX + 1];
    const char *fields_[NBT_ACCESSORY_FIELDS];
    usb::AccessoryInfo told_[8];
    size_t toldCount_;
    unsigned toldSession_;
    uint8_t *frame_; // NBT_ACCESSORY_FRAME_MAX: the reader's
    uint8_t *out_;   // NBT_ACCESSORY_FRAME_MAX: under send_
};

} // namespace process
} // namespace nbt

#endif
