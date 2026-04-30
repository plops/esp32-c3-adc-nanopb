#include "test.h"
#include "stream_stats.h"

#include <array>
#include <numeric>

void test_empty_stats() {
    StreamStats s;
    ASSERT_EQ(s.count, 0u);
    ASSERT_NEAR(s.mean, 0.0, 1e-9);
    ASSERT_NEAR(s.variance(), 0.0, 1e-9);
}

void test_single_value() {
    StreamStats s;
    std::array<uint16_t, 1> data = {1000};
    s.update(data);
    ASSERT_EQ(s.count, 1u);
    ASSERT_NEAR(s.mean, 1000.0, 1e-9);
    ASSERT_NEAR(s.variance(), 0.0, 1e-9);
}

void test_known_sequence() {
    // Values 0..9 → mean=4.5, variance=8.25 (population)
    StreamStats s;
    std::array<uint16_t, 10> data = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    s.update(data);
    ASSERT_EQ(s.count, 10u);
    ASSERT_NEAR(s.mean, 4.5, 1e-9);
    ASSERT_NEAR(s.variance(), 8.25, 1e-9);
}

void test_incremental_matches_batch() {
    // Feed data in two batches, result should match single batch
    StreamStats incremental;
    std::array<uint16_t, 5> a = {10, 20, 30, 40, 50};
    std::array<uint16_t, 5> b = {60, 70, 80, 90, 100};
    incremental.update(a);
    incremental.update(b);

    StreamStats batch;
    std::array<uint16_t, 10> all = {10, 20, 30, 40, 50, 60, 70, 80, 90, 100};
    batch.update(all);

    ASSERT_EQ(incremental.count, batch.count);
    ASSERT_NEAR(incremental.mean, batch.mean, 1e-9);
    ASSERT_NEAR(incremental.variance(), batch.variance(), 1e-9);
}

void test_histogram_bins() {
    StreamStats s;
    // Values 0-255 go to bin 0, 256-511 to bin 1, etc.
    std::array<uint16_t, 4> data = {0, 255, 256, 512};
    s.update(data);
    ASSERT_EQ(s.histogram[0], 2u);  // 0 and 255
    ASSERT_EQ(s.histogram[1], 1u);  // 256
    ASSERT_EQ(s.histogram[2], 1u);  // 512
    for (size_t i = 3; i < HISTOGRAM_BINS; i++) {
        ASSERT_EQ(s.histogram[i], 0u);
    }
}

void test_histogram_max_bin() {
    StreamStats s;
    // 12-bit ADC max = 4095 → bin 15
    std::array<uint16_t, 1> data = {4095};
    s.update(data);
    ASSERT_EQ(s.histogram[15], 1u);
}

void test_reset() {
    StreamStats s;
    std::array<uint16_t, 3> data = {100, 200, 300};
    s.update(data);
    s.reset();
    ASSERT_EQ(s.count, 0u);
    ASSERT_NEAR(s.mean, 0.0, 1e-9);
    ASSERT_NEAR(s.variance(), 0.0, 1e-9);
    for (auto &bin : s.histogram) {
        ASSERT_EQ(bin, 0u);
    }
}

void test_large_dataset() {
    // 4096 samples of constant value → variance should be 0
    StreamStats s;
    std::array<uint16_t, 4096> data;
    data.fill(2048);
    s.update(data);
    ASSERT_EQ(s.count, 4096u);
    ASSERT_NEAR(s.mean, 2048.0, 1e-9);
    ASSERT_NEAR(s.variance(), 0.0, 1e-9);
}

int main() {
    std::printf("stream_stats tests:\n");
    RUN_TEST(test_empty_stats);
    RUN_TEST(test_single_value);
    RUN_TEST(test_known_sequence);
    RUN_TEST(test_incremental_matches_batch);
    RUN_TEST(test_histogram_bins);
    RUN_TEST(test_histogram_max_bin);
    RUN_TEST(test_reset);
    RUN_TEST(test_large_dataset);
    TEST_REPORT();
}
