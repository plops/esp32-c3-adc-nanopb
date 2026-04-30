#include <array>
#include <span>
#include <cmath>
#include <atomic>
#include <cstring>
#include <algorithm>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_adc/adc_continuous.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "lwip/sockets.h"
#include "pb_encode.h"
#include "pb_decode.h"
#include "instrument.pb.h"

#include "config.h"
#include "stream_stats.h"
#include "framing.h"
#include "wifi.h"

static constexpr const char *TAG = "main";
static constexpr uint32_t ADC_READ_LEN = ADC_CHUNK_SIZE * sizeof(adc_digi_output_data_t);

static std::atomic<bool> snapshot_requested{false};
static std::atomic<float> pending_clock_divisor{0.0f};
static QueueHandle_t telemetry_queue;

static TaskHandle_t adc_task_handle = nullptr;
static TaskHandle_t tcp_task_handle = nullptr;

// ---------------------------------------------------------------------------
// ADC Task
// ---------------------------------------------------------------------------

static void adc_task(void *pvParameters) {
    adc_continuous_handle_t handle = nullptr;
    adc_continuous_handle_cfg_t adc_config = {
        .max_store_buf_size = 4096,
        .conv_frame_size = ADC_READ_LEN,
        .flags = {},
    };
    esp_err_t err = adc_continuous_new_handle(&adc_config, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create ADC handle: %s", esp_err_to_name(err));
        vTaskDelete(nullptr);
        return;
    }

    adc_continuous_config_t dig_cfg = {
        .pattern_num = 1,
        .adc_pattern = nullptr,
        .sample_freq_hz = ADC_SAMPLE_FREQ_HZ,
        .conv_mode = ADC_CONV_SINGLE_UNIT_1,
        .format = ADC_DIGI_OUTPUT_FORMAT_TYPE2,
    };
    adc_digi_pattern_config_t pattern = {
        .atten = ADC_ATTEN_DB_12,
        .channel = ADC_CHANNEL_0,
        .unit = ADC_UNIT_1,
        .bit_width = SOC_ADC_DIGI_MAX_BITWIDTH,
    };
    dig_cfg.adc_pattern = &pattern;

    ESP_ERROR_CHECK(adc_continuous_config(handle, &dig_cfg));
    ESP_ERROR_CHECK(adc_continuous_start(handle));

    StreamStats stats;
    int chunks_processed = 0;
    uint8_t result[ADC_READ_LEN] = {0};
    uint32_t ret_num = 0;
    std::array<uint16_t, ADC_CHUNK_SIZE> samples{};

    while (true) {
        // Apply clock divisor change if requested
        float new_div = pending_clock_divisor.exchange(0.0f);
        if (new_div > 0.0f) {
            adc_continuous_stop(handle);
            dig_cfg.sample_freq_hz = static_cast<uint32_t>(new_div);
            adc_continuous_config(handle, &dig_cfg);
            adc_continuous_start(handle);
            ESP_LOGI(TAG, "ADC sample freq changed to %lu Hz",
                     static_cast<unsigned long>(dig_cfg.sample_freq_hz));
        }

        err = adc_continuous_read(handle, result, ADC_READ_LEN, &ret_num, portMAX_DELAY);
        if (err != ESP_OK) {
            continue;
        }

        size_t sample_count = ret_num / sizeof(adc_digi_output_data_t);
        for (size_t i = 0; i < sample_count; i++) {
            auto *p = reinterpret_cast<adc_digi_output_data_t *>(
                &result[i * sizeof(adc_digi_output_data_t)]);
            samples[i] = p->type2.data;
        }

        stats.update(std::span<const uint16_t>(samples.data(), sample_count));
        chunks_processed++;

        if (chunks_processed >= ADC_CHUNKS_PER_TELEMETRY) {
            auto *t_msg = new Telemetry(Telemetry_init_default);
            t_msg->mean = static_cast<float>(stats.mean);
            t_msg->stddev = static_cast<float>(std::sqrt(stats.variance()));
            t_msg->histogram_count = HISTOGRAM_BINS;
            std::copy(stats.histogram.begin(), stats.histogram.end(), t_msg->histogram);

            if (snapshot_requested.exchange(false)) {
                // Copy raw sample bytes — size is in bytes, capped to max
                size_t bytes_available = sample_count * sizeof(uint16_t);
                t_msg->snapshot.size = std::min(bytes_available, SNAPSHOT_MAX_BYTES);
                std::memcpy(t_msg->snapshot.bytes, samples.data(), t_msg->snapshot.size);
            }

            if (xQueueSend(telemetry_queue, &t_msg, 0) != pdTRUE) {
                delete t_msg;
            }

            stats.reset();
            chunks_processed = 0;
        }
    }
}

// ---------------------------------------------------------------------------
// TCP Task — length-prefixed framing, error logging, keepalive
// ---------------------------------------------------------------------------

/// Send a complete length-prefixed frame. Returns true on success.
static bool send_framed(int sock, const uint8_t *payload, size_t payload_len) {
    uint8_t frame_buf[FRAME_HEADER_SIZE + PROTO_ENCODE_BUF_SIZE];
    size_t frame_len = frame_encode(frame_buf, sizeof(frame_buf), payload, payload_len);
    if (frame_len == 0) {
        ESP_LOGE(TAG, "Frame encode failed, payload too large");
        return false;
    }

    size_t sent = 0;
    while (sent < frame_len) {
        int n = send(sock, frame_buf + sent, frame_len - sent, 0);
        if (n < 0) {
            ESP_LOGE(TAG, "send() failed: errno %d", errno);
            return false;
        }
        sent += static_cast<size_t>(n);
    }
    return true;
}

/// Process a decoded Command message.
static void handle_command(const Command &cmd) {
    if (cmd.request_snapshot) {
        snapshot_requested.store(true);
        ESP_LOGI(TAG, "Snapshot requested");
    }
    if (cmd.set_clock_divisor > 0.0f) {
        pending_clock_divisor.store(cmd.set_clock_divisor);
        ESP_LOGI(TAG, "Clock divisor set to %.1f", cmd.set_clock_divisor);
    }
}

static void enable_keepalive(int sock) {
    int yes = 1;
    setsockopt(sock, SOL_SOCKET, SO_KEEPALIVE, &yes, sizeof(yes));
    int idle = 10;   // seconds before first probe
    int interval = 5; // seconds between probes
    int count = 3;    // probes before declaring dead
    setsockopt(sock, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
    setsockopt(sock, IPPROTO_TCP, TCP_KEEPINTVL, &interval, sizeof(interval));
    setsockopt(sock, IPPROTO_TCP, TCP_KEEPCNT, &count, sizeof(count));
}

static void tcp_task(void *pvParameters) {
    int listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (listen_sock < 0) {
        ESP_LOGE(TAG, "Failed to create socket: errno %d", errno);
        vTaskDelete(nullptr);
        return;
    }

    int opt = 1;
    setsockopt(listen_sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in dest_addr{};
    dest_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    dest_addr.sin_family = AF_INET;
    dest_addr.sin_port = htons(TCP_PORT);

    if (bind(listen_sock, reinterpret_cast<struct sockaddr *>(&dest_addr),
             sizeof(dest_addr)) < 0) {
        ESP_LOGE(TAG, "bind() failed: errno %d", errno);
        close(listen_sock);
        vTaskDelete(nullptr);
        return;
    }

    // Single-client policy: only one TCP client is served at a time.
    // Backlog of 1 allows one pending connection to queue while we service
    // the active client. Additional connections arriving during an active
    // session are accepted and immediately closed inside the session loop,
    // giving the remote peer a clear rejection (TCP RST/FIN) rather than
    // an ambiguous timeout.
    if (::listen(listen_sock, 1) < 0) {
        ESP_LOGE(TAG, "listen() failed: errno %d", errno);
        close(listen_sock);
        vTaskDelete(nullptr);
        return;
    }

    ESP_LOGI(TAG, "TCP server listening on port %d", TCP_PORT);

    while (true) {
        struct sockaddr_storage source_addr{};
        socklen_t addr_len = sizeof(source_addr);
        int sock = accept(listen_sock, reinterpret_cast<struct sockaddr *>(&source_addr),
                          &addr_len);

        if (sock < 0) {
            ESP_LOGE(TAG, "accept() failed: errno %d", errno);
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }

        ESP_LOGI(TAG, "Client connected");
        enable_keepalive(sock);

        // Set listen socket to non-blocking for rejection polling during
        // the active session. This allows us to drain pending connections
        // from the backlog without blocking the telemetry/command loop.
        int flags = fcntl(listen_sock, F_GETFL, 0);
        fcntl(listen_sock, F_SETFL, flags | O_NONBLOCK);

        // Receive buffer for accumulating framed command data
        uint8_t recv_buf[PROTO_RECV_BUF_SIZE];
        size_t recv_buf_len = 0;

        bool connected = true;
        while (connected) {
            // Send any pending telemetry
            Telemetry *t_msg = nullptr;
            if (xQueueReceive(telemetry_queue, &t_msg, pdMS_TO_TICKS(50)) == pdTRUE) {
                uint8_t encode_buf[PROTO_ENCODE_BUF_SIZE];
                pb_ostream_t ostream = pb_ostream_from_buffer(encode_buf, sizeof(encode_buf));
                if (pb_encode(&ostream, Telemetry_fields, t_msg)) {
                    if (!send_framed(sock, encode_buf, ostream.bytes_written)) {
                        delete t_msg;
                        connected = false;
                        break;
                    }
                } else {
                    ESP_LOGE(TAG, "pb_encode failed: %s", PB_GET_ERROR(&ostream));
                }
                delete t_msg;
            }

            // Receive commands (non-blocking)
            int len = recv(sock, recv_buf + recv_buf_len,
                           sizeof(recv_buf) - recv_buf_len, MSG_DONTWAIT);
            if (len > 0) {
                recv_buf_len += static_cast<size_t>(len);

                // Process all complete frames in the buffer
                while (recv_buf_len > 0) {
                    const uint8_t *payload = nullptr;
                    size_t payload_len = 0;
                    size_t consumed = frame_decode(recv_buf, recv_buf_len,
                                                  &payload, &payload_len);
                    if (consumed == 0) {
                        break;  // incomplete frame
                    }

                    if (payload != nullptr && payload_len > 0) {
                        Command cmd = Command_init_default;
                        pb_istream_t stream = pb_istream_from_buffer(payload, payload_len);
                        if (pb_decode(&stream, Command_fields, &cmd)) {
                            handle_command(cmd);
                        } else {
                            ESP_LOGW(TAG, "pb_decode failed: %s", PB_GET_ERROR(&stream));
                        }
                    }

                    // Shift remaining data forward
                    recv_buf_len -= consumed;
                    if (recv_buf_len > 0) {
                        std::memmove(recv_buf, recv_buf + consumed, recv_buf_len);
                    }
                }
            } else if (len == 0) {
                ESP_LOGI(TAG, "Client disconnected");
                connected = false;
            } else if (errno != EAGAIN && errno != EWOULDBLOCK) {
                ESP_LOGE(TAG, "recv() error: errno %d", errno);
                connected = false;
            }

            // Reject any additional connections queued in the backlog.
            // The listen socket is non-blocking during the active session,
            // so accept() returns immediately with EAGAIN if no one is waiting.
            struct sockaddr_storage rejected_addr{};
            socklen_t rejected_addr_len = sizeof(rejected_addr);
            int extra_sock = accept(listen_sock,
                                    reinterpret_cast<struct sockaddr *>(&rejected_addr),
                                    &rejected_addr_len);
            if (extra_sock >= 0) {
                close(extra_sock);
                ESP_LOGW(TAG, "Rejected connection: single-client policy");
            } else if (errno != EAGAIN && errno != EWOULDBLOCK) {
                ESP_LOGE(TAG, "accept() error during rejection poll: errno %d", errno);
            }
        }

        // Restore listen socket to blocking mode so the outer accept()
        // blocks normally while waiting for the next client.
        // No additional delay or state reset is needed — closing the
        // client socket and looping back to accept() is sufficient for
        // clean reconnection within one iteration of the task loop.
        fcntl(listen_sock, F_SETFL, flags & ~O_NONBLOCK);

        close(sock);
        ESP_LOGI(TAG, "Connection closed, ready for new client");
    }
}

// ---------------------------------------------------------------------------
// Stack Monitor Task
// ---------------------------------------------------------------------------

static void stack_monitor_task(void *pvParameters) {
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(STACK_MONITOR_INTERVAL_MS));

        if (adc_task_handle != nullptr) {
            UBaseType_t adc_hwm = uxTaskGetStackHighWaterMark(adc_task_handle);
            if (adc_hwm < STACK_MONITOR_WARNING_THRESHOLD) {
                ESP_LOGW(TAG, "Stack low: adc_task has %u bytes remaining", adc_hwm);
            } else {
                ESP_LOGI(TAG, "Stack HWM: adc_task has %u bytes remaining", adc_hwm);
            }
        }

        if (tcp_task_handle != nullptr) {
            UBaseType_t tcp_hwm = uxTaskGetStackHighWaterMark(tcp_task_handle);
            if (tcp_hwm < STACK_MONITOR_WARNING_THRESHOLD) {
                ESP_LOGW(TAG, "Stack low: tcp_task has %u bytes remaining", tcp_hwm);
            } else {
                ESP_LOGI(TAG, "Stack HWM: tcp_task has %u bytes remaining", tcp_hwm);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Entry point
// ---------------------------------------------------------------------------

extern "C" void app_main() {
    // Initialize NVS (required for Wi-Fi)
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    // Connect to Wi-Fi
    ESP_ERROR_CHECK(wifi_init_sta());

    // Create inter-task queue
    telemetry_queue = xQueueCreate(5, sizeof(Telemetry *));

    // Launch tasks
    xTaskCreate(adc_task, "adc_task", ADC_TASK_STACK_SIZE, nullptr, 5, &adc_task_handle);
    xTaskCreate(tcp_task, "tcp_task", TCP_TASK_STACK_SIZE, nullptr, 4, &tcp_task_handle);
    xTaskCreate(stack_monitor_task, "stack_mon", STACK_MONITOR_TASK_STACK_SIZE, nullptr, 1, nullptr);
}
