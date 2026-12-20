// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_VOLUME_OSD_HPP
#define NBT_GUI_VOLUME_OSD_HPP

#include "nbt/display/placement.hpp"
#include "nbt/gui/screen_window.hpp"
#include "nbt/gui/volume_pill.hpp"
#include "nbt/most_input.h"

#include <stdint.h>

namespace nbt {
namespace gui {

/* Which volume levels the bar shows: the driver's, not iDrive's own around a
 * navigation announcement, a call or an application's sound (crash-intake #38;
 * the facts in nbt/most/volume.hpp, VolumeWatch). A level is the driver's when
 * a volume key was pressed just before; it is iDrive's when its floor changed
 * (another source's volume), when it repeats the level before, or when the
 * audio connections changed within kSourceMs of it. The connections change
 * about 70 ms after the level, so a first level waits up to kSourceMs; once the
 * bar shows, the next levels show at once. Pure: tests/test_redraw.cpp. */
class VolumeIntent {
public:
    enum Verdict { Wait, Show, Ignore };
    static const uint64_t kKeyMs = 1500u, kSourceMs = 200u;

    VolumeIntent() : pending_(false), sinceMs_(0), percent_(0), why_("") {
    }
    /* A new level (its sequence moved on); `shown`: the bar is up. */
    Verdict level(const nbt_most_volume &v, bool shown);
    /* The level waiting, with the facts now: Show or Ignore once known. */
    Verdict poll(const nbt_most_volume &v, uint64_t nowMs);
    bool waiting() const {
        return pending_;
    }
    /* Milliseconds until poll() decides at the latest (0: nothing waits). */
    uint64_t wakeMs(uint64_t nowMs) const;
    int percent() const {
        return percent_;
    }
    /* Why the last level was ignored, for the log. */
    const char *why() const {
        return why_;
    }
    void reset() {
        pending_ = false;
    }

private:
    Verdict ignore(const char *why) {
        pending_ = false;
        why_ = why;
        return Ignore;
    }

    bool pending_;
    uint64_t sinceMs_; // the first level waiting came then
    int percent_;
    const char *why_;
};

/* Transparent full-panel QNX Screen volume bar overlay on LayerManager surface
 * 1292 (above both the manager GUI 1290 and any foreground app 1291), driven
 * by MOST AudioMaster 0x20 / 0x0C08 notifications. The bar is the kit's
 * (volume_pill.hpp), in the theme shown; it comes in, and fades after the
 * last volume step. On the original NBT no window of ours carries
 * transparency: startOver() draws it over the manager's own frames instead
 * (volume_osd_wal.cpp), while its menu is on the screen. */
class VolumeOsd {
public:
    VolumeOsd();
    ~VolumeOsd();

    bool start(int panelWidth, int panelHeight);
#if NBT_WAL_DISPLAY
    void startOver(ScreenWindow &menu);
#endif
    void attachInput();
    void stop();

    /* The theme the manager's screen shows (a ui::Theme): the bar's too. */
    void setTheme(int theme) {
        theme_ = theme;
    }
    void onVolume(int pct, uint64_t nowMs);
    void service(uint64_t nowMs, display::Placement &panel);

    int volumeFd() const {
        return volumeFd_;
    }
    uint64_t nextWakeMs(uint64_t nowMs) const;
    unsigned level(uint64_t nowMs) const;

private:
    VolumeOsd(const VolumeOsd &);
    VolumeOsd &operator=(const VolumeOsd &);

    void clearSurface();
    void showPill(unsigned shown);
    void readVolume(uint64_t nowMs);
#if NBT_WAL_DISPLAY
    void serviceOver(uint64_t nowMs, display::Placement &panel);
    void showOver(unsigned shown);
    void hideOver(bool post);
    static bool drawOver(void *self, Frame &frame);
    ScreenWindow *menu_ = NULL; // startOver()'s
    size_t overX_ = 0, overY_ = 0;
#endif

    ScreenWindow window_;
    int volumeFd_;
    bool started_;
    bool overlayReady_;
    bool overlayFailed_;
    bool shown_;
    bool pending_;
    int pct_;
    int drawnPct_;
    int theme_, drawnTheme_;
    unsigned drawnLevel_; // 0..256 of the bar shown
    uint32_t lastSeq_;
    unsigned probeCount_;
    uint64_t nextProbeMs_;
    uint64_t shownAtMs_;
    uint64_t hideAtMs_;
    VolumeIntent intent_;
    VolumePill pill_;
};

} // namespace gui
} // namespace nbt

#endif
