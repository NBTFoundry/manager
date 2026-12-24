// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_AUDIO_MIXER_HPP
#define NBT_PROCESS_AUDIO_MIXER_HPP

/* NBT Manager's audio mixer (docs/audio-mixer.md): the release's nbt-runner
 * in its `--mixer` mode owns the head unit's audio output and plays every
 * application's and service's sound at once. A host starts it, unless it
 * runs, and names it to its application in NBT_AUDIO_MIXER. */

#include "nbt/app_settings.h"

#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace process {

/* "127.0.0.1:<port>"; NBT_TEST_MIXER_ADDRESS in host tests. */
const char *mixerAddress();
/* Starts the mixer with `environment` (the application's: the HMI's
 * libraries, the native audio setting) unless it answers, then adds
 * NBT_AUDIO_MIXER to the environment. False without a runner, or when the
 * environment is full: the application then opens the output itself. */
bool grantMixer(nbt_app_environment *environment);
/* Ends a mixer nobody plays through (it would after 30 s). True when none is left. */
bool endIdleMixer();

/* A host's hold on the mixer while its application runs ("NBTMIXH", the
 * SDK's audio_mix.hpp): the mixer ends 30 s after its last client, so without
 * it an application that plays later (Android Auto, once a phone plays) finds
 * none. A hold opens no output. Taken again when the mixer went away (another
 * one started for a changed native audio setting); a mixer of an older
 * release, which refuses holds, is asked again every 30 s. */
class MixerHold {
public:
    MixerHold() : fd_(-1), app_(NULL), nextTryMs_(0), held_(false) {
    }
    ~MixerHold() {
        release();
    }
    /* After grantMixer: hold it for `app` from the next poll on. */
    void want(const char *app);
    /* From the host's loop: takes the hold, or again when the mixer ended. */
    void poll(uint64_t nowMs);
    void release();
    bool holding() const {
        return fd_ >= 0;
    }

private:
    MixerHold(const MixerHold &);
    MixerHold &operator=(const MixerHold &);
    int fd_;
    const char *app_;
    uint64_t nextTryMs_;
    bool held_; // held once since want(): a later loss is logged
};

/* What the mixer keeps in its state file (the SDK's `mix_state_path`): its
 * output's level, the gaps the output has played and the times a client's
 * queue was made longer, all since the head unit started. */
struct MixerState {
    int level;
    unsigned gaps, grown;
};
/* False without the file: no mixer has run since the head unit started (or
 * this is not a head unit; NBT_TEST_MIXER_STATE names a file in host tests). */
bool mixerState(MixerState *out);

/* The native audio setting the running (or last) mixer plays through, as the
 * host noted it: "media" or "interrupt" into `out`. False when none was noted
 * since the head unit started. */
bool mixerRoute(char *out, size_t size);

} // namespace process
} // namespace nbt

#endif
