#include "test.h"
#include "framing.h"

#include <array>
#include <vector>

void test_encode_basic() {
    uint8_t payload[] = {0xAA, 0xBB, 0xCC};
    uint8_t buf[64];
    size_t len = frame_encode(buf, sizeof(buf), payload, 3);

    // 4 byte header + 3 byte payload
    ASSERT_EQ(len, 7u);

    // Header should be little-endian 3
    uint32_t header = 0;
    std::memcpy(&header, buf, 4);
    ASSERT_EQ(header, 3u);

    // Payload follows
    ASSERT_EQ(buf[4], 0xAA);
    ASSERT_EQ(buf[5], 0xBB);
    ASSERT_EQ(buf[6], 0xCC);
}

void test_encode_buffer_too_small() {
    uint8_t payload[100];
    uint8_t buf[10];  // too small for header + payload
    size_t len = frame_encode(buf, sizeof(buf), payload, 100);
    ASSERT_EQ(len, 0u);
}

void test_encode_empty_payload() {
    uint8_t buf[64];
    size_t len = frame_encode(buf, sizeof(buf), nullptr, 0);
    ASSERT_EQ(len, 4u);  // just the header

    uint32_t header = 0;
    std::memcpy(&header, buf, 4);
    ASSERT_EQ(header, 0u);
}

void test_decode_complete_frame() {
    // Build a frame manually: [len=5][payload: H E L L O]
    uint8_t frame[9];
    uint32_t payload_len = 5;
    std::memcpy(frame, &payload_len, 4);
    std::memcpy(frame + 4, "HELLO", 5);

    const uint8_t *payload = nullptr;
    size_t plen = 0;
    size_t consumed = frame_decode(frame, 9, &payload, &plen);

    ASSERT_EQ(consumed, 9u);
    ASSERT_EQ(plen, 5u);
    ASSERT_TRUE(payload != nullptr);
    ASSERT_EQ(payload[0], 'H');
    ASSERT_EQ(payload[4], 'O');
}

void test_decode_incomplete_header() {
    uint8_t buf[2] = {0x03, 0x00};  // only 2 bytes, need 4
    const uint8_t *payload = nullptr;
    size_t plen = 0;
    size_t consumed = frame_decode(buf, 2, &payload, &plen);
    ASSERT_EQ(consumed, 0u);  // incomplete
}

void test_decode_incomplete_payload() {
    // Header says 10 bytes, but only 6 bytes total available
    uint8_t buf[6];
    uint32_t len = 10;
    std::memcpy(buf, &len, 4);
    buf[4] = 0xAA;
    buf[5] = 0xBB;

    const uint8_t *payload = nullptr;
    size_t plen = 0;
    size_t consumed = frame_decode(buf, 6, &payload, &plen);
    ASSERT_EQ(consumed, 0u);  // incomplete
}

void test_decode_oversized_frame_skips() {
    // Payload length exceeds PROTO_RECV_BUF_SIZE → skip header
    uint8_t buf[8];
    uint32_t len = PROTO_RECV_BUF_SIZE + 100;  // too large
    std::memcpy(buf, &len, 4);

    const uint8_t *payload = nullptr;
    size_t plen = 0;
    size_t consumed = frame_decode(buf, 8, &payload, &plen);
    ASSERT_EQ(consumed, FRAME_HEADER_SIZE);  // skipped header
    ASSERT_TRUE(payload == nullptr);
}

void test_roundtrip() {
    uint8_t original[] = {1, 2, 3, 4, 5, 6, 7, 8};
    uint8_t wire[64];

    size_t wire_len = frame_encode(wire, sizeof(wire), original, sizeof(original));
    ASSERT_TRUE(wire_len > 0);

    const uint8_t *decoded_payload = nullptr;
    size_t decoded_len = 0;
    size_t consumed = frame_decode(wire, wire_len, &decoded_payload, &decoded_len);

    ASSERT_EQ(consumed, wire_len);
    ASSERT_EQ(decoded_len, sizeof(original));
    for (size_t i = 0; i < sizeof(original); i++) {
        ASSERT_EQ(decoded_payload[i], original[i]);
    }
}

void test_multiple_frames_in_buffer() {
    // Simulate two frames arriving in one TCP read
    uint8_t buf[64];
    uint8_t msg1[] = {0x11, 0x22};
    uint8_t msg2[] = {0x33, 0x44, 0x55};

    size_t off = 0;
    off += frame_encode(buf + off, sizeof(buf) - off, msg1, sizeof(msg1));
    off += frame_encode(buf + off, sizeof(buf) - off, msg2, sizeof(msg2));

    // Decode first frame
    const uint8_t *payload = nullptr;
    size_t plen = 0;
    size_t consumed = frame_decode(buf, off, &payload, &plen);
    ASSERT_EQ(plen, 2u);
    ASSERT_EQ(payload[0], 0x11);
    ASSERT_EQ(payload[1], 0x22);

    // Decode second frame from remaining buffer
    size_t remaining = off - consumed;
    consumed = frame_decode(buf + (off - remaining), remaining, &payload, &plen);
    ASSERT_EQ(plen, 3u);
    ASSERT_EQ(payload[0], 0x33);
    ASSERT_EQ(payload[2], 0x55);
}

int main() {
    std::printf("framing tests:\n");
    RUN_TEST(test_encode_basic);
    RUN_TEST(test_encode_buffer_too_small);
    RUN_TEST(test_encode_empty_payload);
    RUN_TEST(test_decode_complete_frame);
    RUN_TEST(test_decode_incomplete_header);
    RUN_TEST(test_decode_incomplete_payload);
    RUN_TEST(test_decode_oversized_frame_skips);
    RUN_TEST(test_roundtrip);
    RUN_TEST(test_multiple_frames_in_buffer);
    TEST_REPORT();
}
