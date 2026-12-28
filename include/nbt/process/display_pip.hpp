// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "nbt/kombi/native.hpp"
#include "nbt/process/display.hpp"

namespace nbt {
namespace process {
// The shared driver owns the existing guidance driver. The platform supplies
// the guard and receiver for the lifetime of the display process.
std::unique_ptr<Display> pipDisplay(std::unique_ptr<Display> guidance, kombi::Guard &guard,
                                    kombi::Receiver &receiver, bool j29);
} // namespace process
} // namespace nbt
