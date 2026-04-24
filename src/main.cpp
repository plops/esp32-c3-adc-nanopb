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
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "lwip/sockets.h"
#include "pb_encode.h"
#include "pb_decode.h"
#include "instrument.pb.h"

constexpr size_t CHUNK_SIZE = 1000;
constexpr uint32_t ADC_READ_LEN = CHUNK_SIZE * sizeof(adc_digi_output_data_t);

std::atomic<bool> snapshot_requested{false};
QueueHandle_t telemetry_queue;

struct StreamStats {
    size_t count = 0;
    double mean = 0.0;
    double m2 = 0.0;
    std::array<uint32_t, 16> histogram{};

    void update(std::span<const uint16_t> data) {
        for (uint16_t val : data) {
            count++;
            double delta = val - mean;
            mean += delta / count;
            double delta2 = val - mean;
            m2 += delta * delta2;
            histogram[val / 256]++;
        }
    }
    void reset() { *this = StreamStats{}; }
};

void adc_task(void *pvParameters) {
    adc_continuous_handle_t handle = nullptr;
    adc_continuous_handle_cfg_t adc_config = {
        .max_store_buf_size = 4096,
        .conv_frame_size = ADC_READ_LEN,
    };
    adc_continuous_new_handle(&adc_config, &handle);

    adc_continuous_config_t dig_cfg = {
        .pattern_num = 1,
        .sample_freq_hz = 100000,
        .conv_mode = ADC_CONV_SINGLE_UNIT_1,
        .format = ADC_DIGI_OUTPUT_FORMAT_TYPE1,
    };
    adc_digi_pattern_config_t pattern = {
        .atten = ADC_ATTEN_DB_12,
        .channel = ADC_CHANNEL_0,
        .unit = ADC_UNIT_1,
        .bit_width = SOC_ADC_DIGI_MAX_BITWIDTH,
    };
    dig_cfg.adc_pattern = &pattern;

    adc_continuous_config(handle, &dig_cfg);
    adc_continuous_start(handle);

    StreamStats stats;
    int chunks_processed = 0;
    uint8_t result[ADC_READ_LEN] = {0};
    uint32_t ret_num = 0;

    std::array<uint16_t, CHUNK_SIZE> samples;

    while (true) {
        esp_err_t ret = adc_continuous_read(handle, result, ADC_READ_LEN, &ret_num, portMAX_DELAY);
        if (ret == ESP_OK) {
            for (int i = 0; i < ret_num; i += sizeof(adc_digi_output_data_t)) {
                adc_digi_output_data_t *p = (adc_digi_output_data_t*)&result[i];
                samples[i / sizeof(adc_digi_output_data_t)] = p->type1.data;
            }
            stats.update(std::span<const uint16_t>(samples.data(), ret_num / sizeof(adc_digi_output_data_t)));
            chunks_processed++;

            if (chunks_processed >= 100) {
                Telemetry* t_msg = new Telemetry(Telemetry_init_default);
                t_msg->mean = static_cast<float>(stats.mean);
                t_msg->stddev = static_cast<float>(std::sqrt(stats.m2 / stats.count));
                t_msg->histogram_count = 16;
                std::copy(stats.histogram.begin(), stats.histogram.end(), t_msg->histogram);

                if (snapshot_requested.exchange(false)) {
                    t_msg->snapshot.size = std::min((size_t)(ret_num / 2), (size_t)512);
                    std::memcpy(t_msg->snapshot.bytes, samples.data(), t_msg->snapshot.size);
                }

                if (xQueueSend(telemetry_queue, &t_msg, 0) != pdTRUE) {
                    delete t_msg;
                }

                stats.reset();
                chunks_processed = 0;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

void tcp_task(void *pvParameters) {
    int listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    struct sockaddr_in dest_addr;
    dest_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    dest_addr.sin_family = AF_INET;
    dest_addr.sin_port = htons(1234);

    bind(listen_sock, (struct sockaddr *)&dest_addr, sizeof(dest_addr));
    listen(listen_sock, 1);

    while (true) {
        struct sockaddr_storage source_addr;
        socklen_t addr_len = sizeof(source_addr);
        int sock = accept(listen_sock, (struct sockaddr *)&source_addr, &addr_len);

        if (sock < 0) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }

        Telemetry* t_msg;
        while (true) {
            if (xQueueReceive(telemetry_queue, &t_msg, pdMS_TO_TICKS(100)) == pdTRUE) {
                uint8_t buffer[1024];
                pb_ostream_t ostream = pb_ostream_from_buffer(buffer, sizeof(buffer));
                if (pb_encode(&ostream, Telemetry_fields, t_msg)) {
                    int written = send(sock, buffer, ostream.bytes_written, 0);
                    if (written < 0) {
                        delete t_msg;
                        break;
                    }
                }
                delete t_msg;
            }

            char recv_buf[128];
            int len = recv(sock, recv_buf, sizeof(recv_buf), MSG_DONTWAIT);
            if (len > 0) {
                Command cmd = Command_init_default;
                pb_istream_t stream = pb_istream_from_buffer((const pb_byte_t*)recv_buf, len);
                if (pb_decode(&stream, Command_fields, &cmd)) {
                    if (cmd.request_snapshot) snapshot_requested.store(true);
                }
            } else if (len == 0 || (len < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
                break;
            }
        }
        close(sock);
    }
}

extern "C" void app_main() {
    nvs_flash_init();
    telemetry_queue = xQueueCreate(5, sizeof(Telemetry*));

    xTaskCreate(adc_task, "adc_task", 4096, NULL, 5, NULL);
    xTaskCreate(tcp_task, "tcp_task", 4096, NULL, 4, NULL);
}
