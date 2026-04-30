#pragma once

#include <cstddef>
#include <cstdint>

// ADC configuration
constexpr size_t ADC_CHUNK_SIZE = 1000;
constexpr uint32_t ADC_SAMPLE_FREQ_HZ = 100000;
constexpr int ADC_CHUNKS_PER_TELEMETRY = 100;
constexpr size_t HISTOGRAM_BINS = 16;

// Network configuration
constexpr uint16_t TCP_PORT = 1234;
constexpr size_t TCP_TASK_STACK_SIZE = 8192;
constexpr size_t ADC_TASK_STACK_SIZE = 4096;

// Protocol framing
constexpr size_t FRAME_HEADER_SIZE = 4;  // uint32_t little-endian length prefix
constexpr size_t PROTO_ENCODE_BUF_SIZE = 1024;
constexpr size_t PROTO_RECV_BUF_SIZE = 256;

// Snapshot
constexpr size_t SNAPSHOT_MAX_BYTES = 512;

// Stack monitor
constexpr uint32_t STACK_MONITOR_INTERVAL_MS = 30000;       // 30 seconds
constexpr size_t STACK_MONITOR_WARNING_THRESHOLD = 256;     // bytes remaining before warning
constexpr size_t STACK_MONITOR_TASK_STACK_SIZE = 2048;

// Wi-Fi credentials (override via menuconfig or sdkconfig)
#ifndef WIFI_SSID
#define WIFI_SSID "changeme"
#endif
#ifndef WIFI_PASS
#define WIFI_PASS "changeme"
#endif
