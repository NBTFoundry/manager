// SPDX-License-Identifier: MPL-2.0
/* EntryNav2: no phone over USB yet (docs/entrynav2.md): start() says so, and
 * nothing else is called then. The other units use libusbdi. */
#include "nbt/usb/accessory_port.hpp"

#ifdef NBT_ENTRYNAV2

#include <string.h>

namespace nbt {
namespace usb {

AccessoryPort::AccessoryPort()
    : connection_(NULL), table_(NULL), wake_(-1), connectedMs_(0), devices_(NULL), links_(NULL),
      claim_(NULL), drivers_(0), phones_(false), appleAllowed_(false), switchSent_(false) {
    memset(app_, 0, sizeof(app_));
    memset(signalled_, 0, sizeof(signalled_));
    memset(termAt_, 0, sizeof(termAt_));
    pthread_mutex_init(&mutex_, NULL);
    pthread_cond_init(&idle_, NULL);
}
AccessoryPort::~AccessoryPort() {
    pthread_cond_destroy(&idle_);
    pthread_mutex_destroy(&mutex_);
}
bool AccessoryPort::start(const char *, int, bool) {
    return false;
}
void AccessoryPort::allowApple(bool) {
}
void AccessoryPort::stop() {
}
void AccessoryPort::restart() {
}
size_t AccessoryPort::accessories(AccessoryInfo *, size_t) {
    return 0;
}
unsigned AccessoryPort::switchPhones(const char *const *, uint32_t) {
    return 0;
}
uint8_t AccessoryPort::reset(const char *) {
    return NBT_ACCESSORY_UNAVAILABLE;
}
uint8_t AccessoryPort::open(unsigned, const char *) {
    return NBT_ACCESSORY_UNAVAILABLE;
}
bool AccessoryPort::receive(unsigned) {
    return false;
}
uint8_t AccessoryPort::write(unsigned, const uint8_t *, size_t) {
    return NBT_ACCESSORY_UNAVAILABLE;
}
void AccessoryPort::abort(unsigned) {
}
void AccessoryPort::close(unsigned) {
}
bool AccessoryPort::received(unsigned, const uint8_t *&, size_t &, uint32_t &) {
    return false;
}
void AccessoryPort::release(unsigned) {
}
int AccessoryPort::written(unsigned) {
    return -1;
}
bool AccessoryPort::ended(unsigned, uint8_t &, char *, size_t) {
    return false;
}
void AccessoryPort::tick() {
}

} // namespace usb
} // namespace nbt

#endif
