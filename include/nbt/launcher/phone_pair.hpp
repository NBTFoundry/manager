// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_LAUNCHER_PHONE_PAIR_HPP
#define NBT_LAUNCHER_PHONE_PAIR_HPP

#include "nbt/gui/worker_client.hpp"

#include <stdint.h>
#include <stdio.h>

namespace nbt {
namespace launcher {

/* Pairing a phone from the desktop installer, for a head unit whose screen the manager
 * cannot use yet (the original NBT; docs/original-nbt.md, "Pairing from the installer"):
 * the installer shows what the car's Pair a phone screen would, and its owner answers
 * in its place. Its SSH session is the head unit's root already.
 *
 *   --pair-phone usb|wifi [--timeout S]      the session, its lines on `out`
 *   --pair-phone-answer <id> yes|no          the owner's answer to proposal <id>
 *
 * Both take the arguments after the verb. */
int pairPhoneMain(int argc, char **argv, FILE *out);
int pairPhoneAnswer(int argc, char **argv, FILE *out);

struct PairOptions {
    bool usb;
    unsigned timeoutS;
    const char *iface; // the car's Wi-Fi a phone joins (platform::Unit::phoneWifi)
    unsigned port;
};

/* The session on a worker this process started: SESSION and PHONE OPEN, proposals as
 * they come, the owner's answers from pairAnswerPath(), PHONE CLOSE at the end; the
 * RESULT line's exit status. `stop` is set by a signal. */
int pairPhoneSession(gui::WorkerClient &worker, const PairOptions &options,
                     volatile const int *stop, FILE *out);

/* The answer record: "<id> yes|no\n", private (tests: NBT_TEST_PAIR_ANSWER). */
const char *pairAnswerPath();

/* Exit statuses, with the RESULT line's word. */
enum PairExit {
    kPairPaired = 0,      // PAIRED
    kPairNotPaired = 1,   // REFUSED, TIMEOUT, STOPPED, FAILED
    kPairUnavailable = 2, // UNAVAILABLE
    kPairBusy = 3,        // BUSY
    kPairUsage = 64       // USAGE
};

} // namespace launcher
} // namespace nbt

#endif
