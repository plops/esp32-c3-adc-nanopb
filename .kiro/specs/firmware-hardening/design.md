# Design Document: Firmware Hardening

## Overview

This design covers three hardening improvements to the ESP32-C3 DAQ firmware:

1. **CI Native Test Execution** — Add a CMake build-and-test step to the GitHub Actions workflow that runs before the PlatformIO firmware build, gating the pipeline on test success.
2. **Stack High-Water Mark Monitoring** — A lightweight periodic monitor that logs FreeRTOS task stack usage and warns when remaining stack drops below a threshold.
3. **Single-Client TCP Connection Policy** — Modify `tcp_task` to explicitly accept-and-close additional connections while a client is active, with logging.

All three changes are additive and low-risk: the CI change is workflow-only, the stack monitor is a new FreeRTOS task with no heap allocation, and the TCP policy change restructures the existing accept loop without altering the protocol.

## Architecture

```mermaid
flowchart TD
    subgraph CI["GitHub Actions Workflow"]
        A[Checkout] --> B[Install deps]
        B --> C[CMake Configure & Build tests]
        C --> D[CTest Run]
        D -->|pass| E[PlatformIO Build]
        D -->|fail| F[Workflow Fails]
        E --> G[Upload Artifacts / Release]
    end

    subgraph Firmware["ESP32-C3 Runtime"]
        H[app_main]
        H --> I[adc_task prio 5]
        H --> J[tcp_task prio 4]
        H --> K[stack_monitor_task prio 1]
        K -->|ESP_LOGI / ESP_LOGW| L[Serial Log]
        J -->|accept loop| M{client connected?}
        M -->|yes, new conn| N[close immediately + log]
        M -->|no| O[accept and serve]
    end
```

### Component Placement

| Change | Files Modified | Files Created |
|--------|---------------|---------------|
| CI Tests | `.github/workflows/build.yml` | — |
| Stack Monitor | `src/main.cpp`, `include/config.h` | — |
| TCP Policy | `src/main.cpp` | — |

## Components and Interfaces

### 1. CI Native Test Step

The existing workflow gains two new steps inserted before "Build with PlatformIO":

- **Configure & Build Tests**: Runs `cmake -B test/build -S test` then `cmake --build test/build` with C++20 enabled.
- **Run Tests**: Runs `ctest --test-dir test/build --output-on-failure`. If any test fails, the step exits non-zero and GitHub Actions skips subsequent steps.

No new files are created. The existing `test/CMakeLists.txt` already registers CTest targets.

### 2. Stack Monitor

A new static function `stack_monitor_task(void*)` is added to `src/main.cpp`. It:

1. Sleeps for `STACK_MONITOR_INTERVAL_MS` milliseconds (configurable constant).
2. Calls `uxTaskGetStackHighWaterMark()` on stored task handles for `adc_task` and `tcp_task`.
3. Logs remaining bytes via `ESP_LOGI`.
4. If remaining bytes < `STACK_MONITOR_WARN_THRESHOLD_BYTES`, logs via `ESP_LOGW`.
5. Repeats indefinitely.

**Interface with existing code:**
- `xTaskCreate` calls for `adc_task` and `tcp_task` must capture `TaskHandle_t` outputs.
- The monitor task receives both handles via a small static struct (no heap allocation).

**New constants in `include/config.h`:**
```cpp
constexpr uint32_t STACK_MONITOR_INTERVAL_MS = 10000;       // 10 seconds
constexpr size_t   STACK_MONITOR_WARN_THRESHOLD_BYTES = 256; // warn below this
constexpr size_t   STACK_MONITOR_TASK_STACK_SIZE = 2048;     // monitor's own stack
```

### 3. Single-Client TCP Connection Policy

The `tcp_task` restructure:

1. After `listen()`, set the listen socket to non-blocking (`fcntl` with `O_NONBLOCK`).
2. Outer loop: blocking `accept()` waits for the first client (listen socket reverts to blocking for this phase, or use `select`/`poll`).
3. Once a client is connected, enter the inner serve loop. Within this loop, after each telemetry send/recv cycle, call `accept()` on the listen socket (non-blocking). If it returns a valid fd, immediately `close()` it and log via `ESP_LOGW`.
4. When the active client disconnects, return to the outer accept.

**Design rationale (code comment at `listen()` site):**
> The ESP32-C3 DAQ serves a single client at a time. The listen backlog is 1.
> While a client is connected, any additional connection is accepted and
> immediately closed to provide a clear rejection rather than leaving the
> peer hanging in the TCP backlog until timeout.

## Data Models

### New Constants (config.h additions)

```cpp
// Stack monitoring
constexpr uint32_t STACK_MONITOR_INTERVAL_MS = 10000;
constexpr size_t   STACK_MONITOR_WARN_THRESHOLD_BYTES = 256;
constexpr size_t   STACK_MONITOR_TASK_STACK_SIZE = 2048;
```

### Task Handle Storage (main.cpp static)

```cpp
struct TaskHandles {
    TaskHandle_t adc;
    TaskHandle_t tcp;
};
static TaskHandles task_handles{};
```

No new protobuf messages, no new files, no heap allocations in the monitoring path.

