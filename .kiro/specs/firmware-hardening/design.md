# Design Document: Firmware Hardening

## Overview

This design covers three hardening improvements to the ESP32-C3 DAQ firmware:

1. **CI Native Test Execution** — Add a CMake build-and-test step to the GitHub Actions workflow that runs before the PlatformIO firmware build, gating the pipeline on test success.
2. **Stack High-Water Mark Monitoring** — Introduce a periodic monitoring loop that queries FreeRTOS stack usage for `adc_task` and `tcp_task`, logging warnings when remaining stack drops below a threshold.
3. **Single-Client TCP Connection Policy** — Modify `tcp_task` to explicitly accept-and-close additional connections while a client is active, replacing the implicit blocking behavior.

All three changes are additive and non-breaking. The CI change is purely infrastructure (YAML). The firmware changes add a new monitoring task and modify the existing TCP accept loop.

## Architecture

```mermaid
graph TD
    subgraph "GitHub Actions Pipeline"
        A[Checkout] --> B[Install CMake + Build Tools]
        B --> C[CMake Configure & Build tests]
        C --> D[CTest Run]
        D -->|pass| E[Install PlatformIO]
        D -->|fail| F[Workflow Fails]
        E --> G[pio run — Firmware Build]
        G --> H[Upload Artifacts & Release]
    end

    subgraph "ESP32-C3 Runtime (FreeRTOS)"
        ADC[adc_task prio 5]
        TCP[tcp_task prio 4]
        MON[stack_monitor_task prio 1]
        MON -->|uxTaskGetStackHighWaterMark| ADC
        MON -->|uxTaskGetStackHighWaterMark| TCP
    end
```

### Key Architectural Decisions

| Decision | Rationale |
|----------|-----------|
| Separate `stack_monitor_task` instead of inline checks | Keeps monitoring decoupled from real-time ADC and TCP paths; runs at lowest priority so it never preempts data flow. |
| Store task handles via `xTaskCreate` out-param | Required by `uxTaskGetStackHighWaterMark` to query a specific task. |
| CI test step uses system CMake (not PlatformIO native test) | The existing `test/CMakeLists.txt` already works standalone; avoids adding PlatformIO test runner complexity for header-only tests. |
| Accept-then-close for rejected connections | Prevents client-side ambiguity (connection refused vs. timeout); the client gets a clean TCP RST/FIN immediately. |

## Components and Interfaces

### 1. CI Pipeline Changes (`.github/workflows/build.yml`)

A new job step sequence inserted before the PlatformIO build:

| Step | Action |
|------|--------|
| `Build native tests` | `cmake -B test/build -S test && cmake --build test/build` |
| `Run native tests` | `ctest --test-dir test/build --output-on-failure` |

If CTest returns non-zero, the workflow fails and the firmware build step is skipped (standard GitHub Actions step dependency).

### 2. Stack Monitor Component (`src/main.cpp`)

**New constants** in `include/config.h`:

```cpp
constexpr TickType_t STACK_MONITOR_INTERVAL_MS = 30000;  // 30 seconds
constexpr size_t STACK_MONITOR_WARNING_THRESHOLD = 256;  // bytes
constexpr size_t STACK_MONITOR_TASK_STACK_SIZE = 2048;
```

**New function** in `src/main.cpp`:

```cpp
static void stack_monitor_task(void *pvParameters);
```

- Runs an infinite loop with `vTaskDelay(pdMS_TO_TICKS(STACK_MONITOR_INTERVAL_MS))`
- Calls `uxTaskGetStackHighWaterMark(handle)` for each monitored task
- Logs via `ESP_LOGI` normally, `ESP_LOGW` when below threshold
- No heap allocation — all data is on stack or in static handles

**Modified `app_main()`:**
- `xTaskCreate` calls for `adc_task` and `tcp_task` now capture `TaskHandle_t` out-params
- A third `xTaskCreate` launches `stack_monitor_task` at priority 1

### 3. Single-Client TCP Policy (`src/main.cpp`)

**Modified `tcp_task` accept loop:**

```
┌─────────────────────────────────────────┐
│ listen(listen_sock, 1)                  │  ← backlog=1, comment explains policy
│                                         │
│ while (true):                           │
│   sock = accept(...)                    │
│   if (sock < 0) continue               │
│                                         │
│   // --- client session ---             │
│   while (connected):                    │
│     // send telemetry, recv commands    │
│     // also: poll for extra connections │
│     int extra = accept(listen_sock,     │
│                        ..., NONBLOCK)   │
│     if (extra >= 0):                    │
│       close(extra)                      │
│       ESP_LOGW("rejected connection")   │
│   // --- end session ---                │
│                                         │
│   close(sock)                           │
│   // immediately loops back to accept   │
└─────────────────────────────────────────┘
```

The non-blocking accept inside the session loop drains any pending connections from the backlog. When the active client disconnects, the outer `accept()` resumes blocking normally — no delay beyond one loop iteration.

## Data Models

### New Constants (`include/config.h`)

| Constant | Type | Value | Purpose |
|----------|------|-------|---------|
| `STACK_MONITOR_INTERVAL_MS` | `TickType_t` | `30000` | Polling period for HWM checks |
| `STACK_MONITOR_WARNING_THRESHOLD` | `size_t` | `256` | Bytes remaining before warning |
| `STACK_MONITOR_TASK_STACK_SIZE` | `size_t` | `2048` | Stack for the monitor task itself |

### Task Handle Storage

```cpp
static TaskHandle_t adc_task_handle = nullptr;
static TaskHandle_t tcp_task_handle = nullptr;
```

These are module-level statics in `main.cpp`, written once in `app_main()` and read by `stack_monitor_task`. No synchronization needed — handles are set before the monitor task starts.

### CI Workflow Structure

No new data models. The workflow YAML gains two steps between "Install PlatformIO" and "Build with PlatformIO". Step ordering provides the gate: if `ctest` exits non-zero, subsequent steps are skipped by default.


## Error Handling

### CI Pipeline Errors

| Scenario | Handling |
|----------|----------|
| CMake configure fails (missing compiler) | Step fails → workflow fails → no firmware build |
| Test compilation error | `cmake --build` returns non-zero → step fails |
| Test assertion failure | CTest returns non-zero → step fails, `--output-on-failure` shows details |
| PlatformIO not yet installed when tests run | Tests use system CMake only; PlatformIO install happens after tests pass |

### Stack Monitor Errors

| Scenario | Handling |
|----------|----------|
| Task handle is `nullptr` | Should not occur (handles set before monitor starts). Defensive: skip query if handle is null. |
| `uxTaskGetStackHighWaterMark` returns 0 | Log as critical warning — task is at stack limit |
| Monitor task itself overflows | Allocated 2048 bytes — sufficient for `ESP_LOG*` calls with small format strings. Monitor monitors itself via its own HWM if desired. |

### TCP Single-Client Policy Errors

| Scenario | Handling |
|----------|----------|
| Non-blocking `accept()` returns `EAGAIN`/`EWOULDBLOCK` | Normal — no pending connections. Continue session loop. |
| Non-blocking `accept()` returns other error | Log with `ESP_LOGE`, continue session (non-fatal) |
| `close()` on rejected socket fails | Ignore — best-effort cleanup |
| Active client disconnects (`recv` returns 0) | Exit inner loop, close socket, outer loop resumes blocking `accept()` |

## Testing Strategy

### Why Property-Based Testing Does Not Apply

This feature set does not include pure functions with meaningful input variation:

- **CI pipeline** — Declarative YAML configuration. Validated by running the workflow itself (integration test).
- **Stack monitor** — Calls FreeRTOS API (`uxTaskGetStackHighWaterMark`) and logs. The logic is a simple threshold comparison with no complex input space. Testing requires mocking FreeRTOS APIs.
- **TCP connection policy** — Socket I/O operations. Behavior is binary (accept/reject) based on connection state, not on varied input data. Testing requires socket mocking or integration tests on hardware.

None of these components benefit from 100+ randomized iterations. The appropriate testing strategies are:

### Unit Tests (Native, CMake)

The existing `test/` infrastructure validates header-only logic. No new native unit tests are needed for this feature set because:
- The stack monitor logic is trivial (threshold comparison) and tightly coupled to FreeRTOS APIs
- The TCP policy is socket I/O with no separable pure logic

### Integration / Manual Verification

| Component | Verification Method |
|-----------|-------------------|
| CI pipeline | Push to a branch, observe workflow run. Verify tests execute before firmware build. Introduce a deliberate test failure and confirm the workflow stops. |
| Stack monitor | Flash firmware, observe serial output. Confirm `ESP_LOGI` messages appear at the configured interval. Temporarily reduce stack size to trigger `ESP_LOGW`. |
| TCP policy | Flash firmware, connect one client, attempt a second connection. Verify second connection is immediately closed. Check serial log for rejection warning. Disconnect first client, verify second client can now connect. |

### CI Pipeline Self-Test

The CI change is self-validating: if the test step is misconfigured, the workflow will either fail (catching the problem) or succeed vacuously (no tests found — CTest reports 0 tests which can be caught with `--no-tests=error` flag).

### Smoke Tests

| Test | What it validates |
|------|-------------------|
| `ctest --test-dir test/build --no-tests=error` | At least one test is registered and discovered |
| Serial log contains "Stack monitor" within 30s of boot | Monitor task started successfully |
| Second TCP connection gets FIN/RST immediately | Single-client policy is active |
