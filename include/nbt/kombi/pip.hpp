// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_KOMBI_PIP_HPP
#define NBT_KOMBI_PIP_HPP
#include "nbt/core/unique_fd.hpp"
#include "nbt/kombi/native.hpp"
#include "nbt/kombi/picture_end.hpp"
#include "nbt/kombi/ric.hpp"

namespace nbt {
namespace kombi {
// Host configuration. Endpoints are never populated by the bridge wire.
struct Endpoints {
    const char *source, *receiver;
    uint16_t guidance, display, discovery;
};
enum class Response { Accepted, InvalidHandle, Failed };
struct Packet {
    uint8_t data[512];
    size_t size;
    bool valid() const;
    uint8_t sink() const;
    Response response(uint16_t method, uint32_t request) const;
};
class Network {
public:
    explicit Network(Endpoints endpoint) : ep_(endpoint) {
    }
    bool hasSource() const;
    uint8_t attach(uint64_t deadline);
    bool acknowledge(uint8_t target, uint64_t deadline);
    bool monitor(uint8_t target);
    bool connectGuide(uint64_t deadline);
    Response call(const Command &command, Packet &reply, uint64_t deadline);
    bool detach();

private:
    bool subscribe(bool enable);
    Endpoints ep_;
    core::UniqueFd sink_, sd_, guide_;
    uint16_t sequence_ = 0, discovery_ = 0;
    uint64_t renewal_ = 0;
};
class Pip final : public Receiver {
public:
    Pip(Guard &state, Surface &surface, Endpoints endpoint, bool j29, const char *dir)
        : state_(state), surface_(surface), net_(endpoint), j29_(j29), end_(dir, j29) {
    }
    bool ready() override;
    bool pending() const override {
        return !target_ && end_.target();
    }
    void recover() override;
    uint8_t discover() override;
    bool start(uint8_t target) override;
    bool service() override;
    bool write(const uint8_t *pixels, size_t size) override;
    bool close(Finish reason) override;

private:
    bool owns(bool cleanup);
    bool check(uint64_t deadline);
    bool resume(uint64_t deadline);
    bool change(bool stop, uint64_t deadline);
    Guard &state_;
    Surface &surface_;
    Network net_;
    const bool j29_;
    PictureEnd end_;
    uint64_t checked_ = 0, retry_ = 0;
    bool available_ = false;
    uint8_t target_ = 0;
    uint32_t handle_ = 0;
    bool lost_ = false, shown_ = false, fault_ = false;
};
} // namespace kombi
} // namespace nbt
#endif
