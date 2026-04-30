# ESP32-C3 DAQ Firmware — Project Steering

## Overview

This is an embedded firmware project for the ESP32-C3 (RISC-V, single-core) that performs high-speed ADC data acquisition, computes streaming statistics (mean, stddev, histogram), and transmits telemetry over TCP using Protocol Buffers (nanopb). It was ported from a dual-core Raspberry Pi Pico 2W design.

## Architecture

### Hardware Target
- **MCU:** ESP32-C3 (single-core RISC-V, 160 MHz)
- **Board:** esp32-c3-devkitm-1
- **ADC:** 12-bit SAR ADC, continuous DMA mode at 100 kS/s
- **Connectivity:** Native Wi-Fi (802.11 b/g/n)
- **Flash:** 4 MB (typical)

### Software Stack
- **Framework:** ESP-IDF (via PlatformIO)
- **RTOS:** FreeRTOS (integrated in ESP-IDF)
- **Serialization:** nanopb (Protocol Buffers for embedded)
- **Language:** C++20 (gnu++20)
- **Build System:** PlatformIO

### Task Architecture (FreeRTOS)
The firmware uses two FreeRTOS tasks on the single core:

1. **adc_task (priority 5):** Reads ADC via `adc_continuous` DMA, computes Welford's online statistics over 100 chunks (~100k samples), then enqueues a `Telemetry` message.
2. **tcp_task (priority 4):** Listens on TCP port 1234, sends protobuf-encoded telemetry to connected clients, and receives `Command` messages (e.g., snapshot requests).

Inter-task communication uses a FreeRTOS queue (`xQueueSend`/`xQueueReceive`) passing heap-allocated `Telemetry*` pointers.

### Protocol (nanopb)
Defined in `src/instrument.proto` with options in `src/instrument.options`:

- **Telemetry** (device → client): mean, stddev, 16-bin histogram, optional raw snapshot (max 512 bytes)
- **Command** (client → device): request_snapshot flag, set_clock_divisor

## Build & CI

### Local Build
```bash
pio run                  # compile
pio run -t upload        # compile and flash
```

### CI/CD
GitHub Actions workflow (`.github/workflows/build.yml`):
- Triggers on push to `main` and `workflow_dispatch`
- Builds with PlatformIO on ubuntu-latest
- Uploads firmware artifact (`.bin` and `.elf`)
- Creates a GitHub Release tagged `latest` with the `.bin`

### Debugging (CI)
An `action-tmate` step is available (commented out) for interactive SSH into the runner.

## Coding Standards

### Language & Style
- Use **C++20** features: `std::span`, `std::array`, `constexpr`, structured bindings, `std::atomic`
- Prefer stack allocation and fixed-size containers over dynamic allocation in hot paths
- Use `new`/`delete` only for inter-task message passing (queue items)
- Keep ISR-safe and DMA-safe patterns — no heap allocation in interrupt context

### Memory Constraints
- Task stack sizes are 4096 bytes — keep local variables small
- Queue depth is 5 — producer must handle `xQueueSend` failure gracefully (drop message)
- Protobuf encode buffer is 1024 bytes on stack — messages must fit within this

### Naming Conventions
- `snake_case` for functions and variables
- `PascalCase` for struct/class types and protobuf message names
- `UPPER_CASE` for constants and macros
- Task entry functions: `<name>_task(void *pvParameters)`

### Error Handling
- Check return values from ESP-IDF APIs (`esp_err_t`)
- On socket errors, close and re-accept (never crash)
- On queue-full, drop the message and free memory (never block the ADC task)

### Protobuf Changes
- Edit `src/instrument.proto` for message structure
- Edit `src/instrument.options` for nanopb size constraints (max_count, max_size)
- PlatformIO + nanopb library handles code generation automatically via `custom_nanopb_protos`

## Dependencies

Managed in `platformio.ini`:
- `nanopb/Nanopb @ ^0.4.8` — protobuf serialization
- ESP-IDF components (bundled): FreeRTOS, esp_adc, esp_wifi, nvs_flash, lwIP

## File Layout
```
├── .github/workflows/build.yml   # CI pipeline
├── include/                       # Project headers (currently empty)
├── src/
│   ├── main.cpp                   # Firmware entry point and task implementations
│   ├── instrument.proto           # Protobuf message definitions
│   └── instrument.options         # Nanopb size constraints
├── platformio.ini                 # Build configuration
├── plan.md                        # Design notes and porting rationale
└── README.md                      # User-facing documentation
```

## Key Design Decisions

1. **Single file (`main.cpp`):** Acceptable for this firmware size. If the project grows, split into `adc.cpp`, `tcp.cpp`, and a shared `telemetry.h`.
2. **Heap-allocated queue messages:** Necessary because the `Telemetry` struct is too large for value-copy in a FreeRTOS queue. The consumer (`tcp_task`) owns and frees the pointer.
3. **Non-blocking recv:** The TCP task uses `MSG_DONTWAIT` on `recv()` so it can interleave sending telemetry and checking for commands without blocking.
4. **No Wi-Fi init in code:** The current `main.cpp` calls `nvs_flash_init()` but does not configure Wi-Fi. This likely relies on pre-provisioned NVS or needs a Wi-Fi setup step added.

## Known Gaps / TODOs

- Wi-Fi STA initialization is missing from `app_main()` — needs `esp_wifi_init`, `esp_wifi_set_config`, `esp_wifi_start`, `esp_wifi_connect`
- No message framing on TCP — protobuf messages are sent raw without length prefix, which will cause decode failures if messages span TCP segments
- `set_clock_divisor` in the `Command` proto is defined but not handled in firmware
- No ADC calibration (`adc_cali_*` APIs) — raw values may drift with temperature
- No watchdog or health monitoring
- Stack sizes (4096) may be tight for the TCP task with socket operations — monitor with `uxTaskGetStackHighWaterMark`
