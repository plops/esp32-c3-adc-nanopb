# Requirements Document

## Introduction

This document specifies requirements for hardening the ESP32-C3 DAQ firmware project. The improvements cover three areas: integrating native unit tests into the CI pipeline so regressions are caught before firmware builds, adding runtime stack high-water mark monitoring to detect potential stack overflows in FreeRTOS tasks, and documenting the single-client TCP limitation with a clear rejection mechanism for additional connection attempts.

## Glossary

- **CI_Pipeline**: The GitHub Actions workflow (`.github/workflows/build.yml`) that builds and releases firmware on push to `main`.
- **Native_Tests**: The CMake-based C++20 test executables in the `test/` directory that validate header-only logic (stream statistics, framing) without requiring ESP-IDF or target hardware.
- **Stack_Monitor**: A firmware component that periodically queries FreeRTOS stack usage via `uxTaskGetStackHighWaterMark` and reports remaining stack space.
- **TCP_Server**: The `tcp_task` FreeRTOS task that listens on TCP port 1234, accepts client connections, and exchanges protobuf messages.
- **High_Water_Mark**: The minimum amount of remaining stack space (in bytes) that a FreeRTOS task has had since it started, as reported by `uxTaskGetStackHighWaterMark`.
- **Firmware_Build**: The PlatformIO compilation step (`pio run`) that produces the `.bin` and `.elf` artifacts.

## Requirements

### Requirement 1: CI Native Test Execution

**User Story:** As a developer, I want the CI pipeline to build and run native tests before building firmware, so that logic regressions in header-only components are caught automatically.

#### Acceptance Criteria

1. WHEN a push to `main` triggers the CI_Pipeline, THE CI_Pipeline SHALL build the Native_Tests using CMake with C++20 enabled before executing the Firmware_Build step.
2. WHEN the Native_Tests build succeeds, THE CI_Pipeline SHALL execute all registered CTest targets.
3. IF any Native_Test fails, THEN THE CI_Pipeline SHALL fail the workflow run and skip the Firmware_Build step.
4. WHEN all Native_Tests pass, THE CI_Pipeline SHALL proceed to the Firmware_Build step.
5. THE CI_Pipeline SHALL report individual test pass/fail status in the workflow log output.

### Requirement 2: Stack High-Water Mark Monitoring

**User Story:** As a firmware developer, I want runtime monitoring of FreeRTOS task stack usage, so that I can detect when tasks approach their stack limits and adjust stack sizes before overflows occur.

#### Acceptance Criteria

1. THE Stack_Monitor SHALL query the High_Water_Mark for both `adc_task` and `tcp_task` at a configurable interval.
2. THE Stack_Monitor SHALL log the High_Water_Mark values using `ESP_LOGI` with the task name and remaining bytes.
3. WHILE a task's High_Water_Mark falls below a configurable warning threshold, THE Stack_Monitor SHALL log a warning using `ESP_LOGW` indicating the task name and remaining bytes.
4. THE Stack_Monitor SHALL define the monitoring interval and warning threshold as named constants in `config.h`.
5. THE Stack_Monitor SHALL operate without allocating heap memory during monitoring.

### Requirement 3: Single-Client TCP Connection Policy

**User Story:** As a firmware developer, I want the TCP server to explicitly handle multiple simultaneous connection attempts, so that the single-client limitation is enforced predictably rather than silently blocking.

#### Acceptance Criteria

1. WHILE the TCP_Server has an active client connection, THE TCP_Server SHALL accept and immediately close any additional incoming connections.
2. WHEN the TCP_Server closes an additional connection, THE TCP_Server SHALL log a message using `ESP_LOGW` indicating that a connection was rejected due to the single-client policy.
3. THE TCP_Server SHALL document the single-client limitation in a code comment at the `listen()` call site explaining the design rationale.
4. WHEN the active client disconnects, THE TCP_Server SHALL resume accepting new connections within one iteration of the task loop.
