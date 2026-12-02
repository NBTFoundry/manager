// SPDX-License-Identifier: MPL-2.0
/* One controller key handed to iDrive by the capture shim: a MENU press when
 * the manager opens over iDrive's welcome screen, which iDrive keeps until it
 * gets a key (Bluetooth waits for it). The plugin, loaded into iDrive like the
 * shim, asks for it by the shim's exported NBT_CAPTURE_KEY_SYMBOL; the shim
 * hands iDrive the press after the next message for iDrive's MOST client and
 * the release 100 ms later (docs/input-capture.md, "A key for iDrive"). Pure
 * builders here; host-tested. */
#ifndef NBT_CAPTURE_KEY_H
#define NBT_CAPTURE_KEY_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NBT_CAPTURE_KEY_SYMBOL "nbt_capture_press_key"
/* The knob's instance (FBlock 0xE5) and the key's slot (0 to 6, nbt/ccs.h);
 * 0, or -1 when a key is already on its way or the arguments are bad. */
typedef int (*nbt_capture_press_key_fn)(unsigned instance, unsigned slot);

#define NBT_CAPTURE_KEY_ENVELOPE 48u /* the DSI header and the MOST message's */
#define NBT_CAPTURE_KEY_MESSAGE_MAX (NBT_CAPTURE_KEY_ENVELOPE + 8u)
/* After the press; a request no envelope came for in this long is dropped. */
#define NBT_CAPTURE_KEY_RELEASE_MS 100u
#define NBT_CAPTURE_KEY_EXPIRY_MS 3000u

enum {
    NBT_CAPTURE_KEY_NONE = 0,
    NBT_CAPTURE_KEY_OTHER = 1,     /* another FBlock's status message */
    NBT_CAPTURE_KEY_CONTROLLER = 2 /* the controller's own (0xE5, 0xC46/0xC47/0xC4F) */
};

/* The envelope a key goes in: the headers of a status message on its way to
 * iDrive, the controller's own once one went by (its addresses are the
 * controller's), another FBlock's until then. */
typedef struct {
    unsigned char envelope[NBT_CAPTURE_KEY_ENVELOPE];
    uint8_t kind;
} nbt_capture_key_template;

/* Keeps the message's headers when it is a whole status message and no worse
 * than the one kept; 1 when kept. */
int nbt_capture_key_learn(nbt_capture_key_template *t, const unsigned char *bytes, size_t length);
/* One status message of the knob's hard keys with `slot` down or up: 0xC47
 * (7 bytes) or 0xC4F (8, the last 0x07), as the controller sends them. Its
 * length, or 0. */
size_t nbt_capture_key_message(const nbt_capture_key_template *t, unsigned instance, unsigned fkt,
                               unsigned slot, int down, unsigned char *out, size_t size);

#ifdef __cplusplus
}
#endif
#endif
