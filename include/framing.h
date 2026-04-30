#pragma once

#include <cstdint>
#include <cstddef>
#include <cstring>
#include <span>
#include "config.h"

/// Encode a length-prefixed frame: [4-byte LE length][payload]
/// Returns total frame size, or 0 if buffer is too small.
inline size_t frame_encode(uint8_t *dest, size_t dest_size,
                           const uint8_t *payload, size_t payload_len) {
    if (payload_len + FRAME_HEADER_SIZE > dest_size) {
        return 0;
    }
    uint32_t len_le = static_cast<uint32_t>(payload_len);
    std::memcpy(dest, &len_le, FRAME_HEADER_SIZE);
    std::memcpy(dest + FRAME_HEADER_SIZE, payload, payload_len);
    return FRAME_HEADER_SIZE + payload_len;
}

/// Read a complete framed message from a receive buffer.
/// Returns the number of bytes consumed from `buf`, or 0 if incomplete.
/// On success, `out_payload` and `out_len` point into `buf`.
inline size_t frame_decode(const uint8_t *buf, size_t buf_len,
                           const uint8_t **out_payload, size_t *out_len) {
    if (buf_len < FRAME_HEADER_SIZE) {
        return 0;
    }
    uint32_t payload_len = 0;
    std::memcpy(&payload_len, buf, FRAME_HEADER_SIZE);

    if (payload_len > PROTO_RECV_BUF_SIZE) {
        // Invalid frame — skip the header to resync
        *out_payload = nullptr;
        *out_len = 0;
        return FRAME_HEADER_SIZE;
    }

    size_t total = FRAME_HEADER_SIZE + payload_len;
    if (buf_len < total) {
        return 0;  // incomplete, need more data
    }

    *out_payload = buf + FRAME_HEADER_SIZE;
    *out_len = payload_len;
    return total;
}
