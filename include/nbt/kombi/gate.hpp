// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_KOMBI_GATE_HPP
#define NBT_KOMBI_GATE_HPP
#include "nbt/kombi/native.hpp"
namespace nbt {
namespace kombi {
class Gate final : public Guard {
public:
    explicit Gate(const char *dir);
    Vehicle read() override;
    static Vehicle parse(const char *line, size_t size, uint64_t now, uint64_t since);

private:
    char path_[160];
    uint64_t since_;
};
} // namespace kombi
} // namespace nbt
#endif
