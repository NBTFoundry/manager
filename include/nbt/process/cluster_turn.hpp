// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_CLUSTER_TURN_HPP
#define NBT_PROCESS_CLUSTER_TURN_HPP

/* Who draws on the cluster and the HUD: an application that writes to them
 * itself (Android Auto's guidance), or the manager's own output (RPM and
 * gear, process/display.hpp). The application has them from its first drawing
 * until it takes its picture off; its first drawing waits for the manager's
 * to be gone (docs/hud-bridge.md). */

#include "nbt/core/mutex.hpp"
#include "nbt/most/send_gate.hpp"

#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace process {

enum ClusterWrite { ClusterOther, ClusterDraws, ClusterEnds };

/* One command to the HUD terminal (82/00, 82/02) or to the KOMBI's route
 * guidance (SOME/IP b006): its picture, the end of it, or neither. */
ClusterWrite clusterMostWrite(uint8_t fblock, uint8_t inst, uint16_t fkt, const uint8_t *data,
                              size_t size);
ClusterWrite clusterIpWrite(uint16_t service, uint16_t method, const uint8_t *body, size_t size);

class ClusterTurn : public most::SendGate {
public:
    ClusterTurn();
    virtual ~ClusterTurn();
    bool open(const char *dir, const char *app, const char *suffix);
    void stop();
    /* Before the command goes out, from any thread: false, not yet; ask again. */
    bool take(ClusterWrite write, uint64_t now);
    bool may(const nbt_most_wire_message &message, uint64_t now) override;
    /* Not the manager's own output's messages: the application would take them
     * for iDrive's navigation, and stay away from the cluster. */
    bool shows(uint8_t fblock, uint16_t src, uint16_t dst) override;
    void poll(uint64_t now);

    /* The output's side: where it says that its picture is on the car. */
    static bool drawingPath(const char *dir, char *out, size_t size);
    static bool writeDrawing(const char *path, uint64_t now, unsigned address);

private:
    ClusterTurn(const ClusterTurn &);
    ClusterTurn &operator=(const ClusterTurn &);
    bool drawing(uint64_t now);
    void put(const char *path, unsigned kind, uint64_t now);
    void release(const char *why);

    core::Mutex lock_;
    const char *app_;
    char hold_[256], ask_[256], drawing_[256];
    bool open_, held_;
    uint64_t last_, end_, asked_, seen_;
    unsigned address_, notes_;
};

} // namespace process
} // namespace nbt

#endif
