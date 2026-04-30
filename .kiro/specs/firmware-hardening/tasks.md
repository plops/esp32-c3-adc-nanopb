# Tasks

## Task 1: CI Native Test Execution

- [x] 1.1 Add CMake build step to GitHub Actions workflow
  - Add a step after "Set up Python" that runs `cmake -B test/build -S test` to configure the native test build
  - Add a step that runs `cmake --build test/build` to compile the test executables
- [x] 1.2 Add CTest execution step to GitHub Actions workflow
  - Add a step that runs `ctest --test-dir test/build --output-on-failure --no-tests=error`
  - This step must appear before the "Install PlatformIO" step so failures gate the firmware build
- [x] 1.3 Verify CI pipeline ordering
  - Confirm the step sequence is: Checkout → Python → CMake build tests → CTest run → Install PlatformIO → Build firmware → Upload/Release
  - Ensure no `if: always()` or `continue-on-error` on the test steps (default fail-fast behavior)

## Task 2: Stack High-Water Mark Monitoring

- [x] 2.1 Add stack monitor constants to config.h
  - Add `STACK_MONITOR_INTERVAL_MS` (30000 ms)
  - Add `STACK_MONITOR_WARNING_THRESHOLD` (256 bytes)
  - Add `STACK_MONITOR_TASK_STACK_SIZE` (2048 bytes)
- [x] 2.2 Store task handles in main.cpp
  - Add `static TaskHandle_t adc_task_handle = nullptr;` and `static TaskHandle_t tcp_task_handle = nullptr;` at module scope
  - Modify the `xTaskCreate` calls in `app_main()` to pass the handle out-parameter
- [x] 2.3 Implement stack_monitor_task function
  - Create `static void stack_monitor_task(void *pvParameters)` in main.cpp
  - Loop with `vTaskDelay(pdMS_TO_TICKS(STACK_MONITOR_INTERVAL_MS))`
  - Call `uxTaskGetStackHighWaterMark()` for each task handle
  - Log with `ESP_LOGI` showing task name and remaining bytes
  - Log with `ESP_LOGW` when remaining bytes < `STACK_MONITOR_WARNING_THRESHOLD`
  - No heap allocation in the monitoring loop
- [x] 2.4 Launch stack monitor task from app_main
  - Add `xTaskCreate(stack_monitor_task, "stack_mon", STACK_MONITOR_TASK_STACK_SIZE, nullptr, 1, nullptr)` after the other task creations

## Task 3: Single-Client TCP Connection Policy

- [x] 3.1 Add design rationale comment at listen() call site
  - Add a code comment above the `listen(listen_sock, 1)` call explaining the single-client policy and why backlog is 1
- [x] 3.2 Set listen socket to non-blocking for rejection polling
  - Use `fcntl()` or `lwip_fcntl()` to set `O_NONBLOCK` on `listen_sock` only when needed, OR use a non-blocking `accept()` variant inside the session loop
  - Alternatively, keep listen_sock blocking for the outer accept and use `select()`/`poll()` with zero timeout inside the session loop to check for pending connections
- [x] 3.3 Implement connection rejection in the session loop
  - Inside the `while (connected)` loop, after processing telemetry/commands, attempt a non-blocking accept on `listen_sock`
  - If a new socket is returned, immediately `close()` it and log with `ESP_LOGW` indicating rejection due to single-client policy
  - If `accept()` returns -1 with `EAGAIN`/`EWOULDBLOCK`, continue normally
- [x] 3.4 Ensure clean reconnection after client disconnect
  - Verify that after the active client disconnects and the inner loop exits, the outer `accept()` call resumes accepting new connections within one iteration
  - No additional delay or state reset needed beyond closing the old socket
