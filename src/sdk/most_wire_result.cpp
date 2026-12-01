// SPDX-License-Identifier: MPL-2.0
// The manager's typed face of the `most` bridge records: the C codec
// (most_wire.cpp, shared with the SDK) with core::Result.
#include "nbt/sdk/most_wire.hpp"

namespace nbt {
namespace sdk {
namespace wire {
namespace {

template <typename T> core::Result<T> decodeFailure() {
    return core::Result<T>::failure(
        core::Status::error(core::kInvalidArgument, "invalid MOST wire record"));
}

core::Result<size_t> encoded(long length) {
    if (length < 0) {
        return core::Result<size_t>::failure(
            core::Status::error(core::kInvalidArgument, "invalid MOST wire value or output size"));
    }
    return core::Result<size_t>::success(static_cast<size_t>(length));
}

} // namespace

core::Result<RecordType> type(core::Span<const uint8_t> record) {
    const int kind = nbt_most_wire_type(record.data(), record.data() ? record.size() : 0);
    return kind < 0 ? decodeFailure<RecordType>()
                    : core::Result<RecordType>::success(static_cast<RecordType>(kind));
}

core::Result<State> decodeState(core::Span<const uint8_t> record) {
    State out;
    if (nbt_most_wire_decode_state(record.data(), record.data() ? record.size() : 0, &out) != 0) {
        return decodeFailure<State>();
    }
    return core::Result<State>::success(out);
}

core::Result<size_t> decodeRegistry(core::Span<const uint8_t> record, core::Span<Entry> entries) {
    const long count = nbt_most_wire_decode_registry(
        record.data(), record.data() ? record.size() : 0, entries.data(), entries.size());
    return count < 0 ? decodeFailure<size_t>()
                     : core::Result<size_t>::success(static_cast<size_t>(count));
}

core::Result<Message> decodeMessage(core::Span<const uint8_t> record) {
    Message out;
    if (nbt_most_wire_decode_message(record.data(), record.data() ? record.size() : 0, &out) != 0) {
        return decodeFailure<Message>();
    }
    return core::Result<Message>::success(out);
}

core::Result<SendResult> decodeResult(core::Span<const uint8_t> record) {
    SendResult out;
    if (nbt_most_wire_decode_result(record.data(), record.data() ? record.size() : 0, &out) != 0) {
        return decodeFailure<SendResult>();
    }
    return core::Result<SendResult>::success(out);
}

core::Result<size_t> encodeState(const State &state, core::Span<uint8_t> output) {
    return encoded(nbt_most_wire_encode_state(&state, output.data(), output.size()));
}

core::Result<size_t> encodeRegistry(core::Span<const Entry> entries, core::Span<uint8_t> output) {
    return encoded(nbt_most_wire_encode_registry(entries.data(), entries.size(), output.data(),
                                                 output.size()));
}

core::Result<size_t> encodeMessage(int recordType, const Message &message,
                                   core::Span<uint8_t> output) {
    return encoded(
        nbt_most_wire_encode_message(recordType, &message, output.data(), output.size()));
}

core::Result<size_t> encodeResult(const SendResult &result, core::Span<uint8_t> output) {
    return encoded(nbt_most_wire_encode_result(&result, output.data(), output.size()));
}

} // namespace wire
} // namespace sdk
} // namespace nbt
