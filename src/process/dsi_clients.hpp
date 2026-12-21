// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_DSI_CLIENTS_HPP
#define NBT_PROCESS_DSI_CLIENTS_HPP

/* The host process's clients of DSI services for capability `dsi`
 * (process/dsi_service.hpp): one per service name, kept until the process
 * ends, as the library calls its clients back for as long as it runs. */

#include "nbt/core/mutex.hpp"
#include "nbt/dsi.h"
#include "nbt/dsi_policy.h"
#include "nbt/process/dsi_service.hpp"

namespace nbt {
namespace most {
class DsiClient;
}
namespace process {

struct DsiService::Service {
    char name[NBT_DSI_NAME_MAX + 1];
    most::DsiClient *client; // NULL until one started
    DsiService *owner;       // the service whose application has it open, or NULL
    unsigned slot;           // that application's client number
    bool attached;
    bool translateGap23; // original NBT BSS_GAP.SGBluetoothGap 23.1 for 35.0
    unsigned tries;      // failed starts
};

namespace dsi {

/* Guards every Service and keeps their owners' sockets open while held. */
extern core::StaticMutex servicesLock;
/* The record of `name`, made on first use; NULL when NBT_DSI_RULES exist.
 * Under servicesLock. */
DsiService::Service *serviceNamed(const char *name);
/* Handlers passing the client's events to its owner, if any. */
nbt_dsi_handlers handlers(DsiService::Service *service);

} // namespace dsi
} // namespace process
} // namespace nbt

#endif
