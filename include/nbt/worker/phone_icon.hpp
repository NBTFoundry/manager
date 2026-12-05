// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_WORKER_PHONE_ICON_HPP
#define NBT_WORKER_PHONE_ICON_HPP
#include "nbt/worker/phone_logs.hpp"
namespace nbt {
namespace worker {
class Worker;
int phoneAppIcon(Worker &worker, const char *body, LogReply &reply);
} // namespace worker
} // namespace nbt
#endif
