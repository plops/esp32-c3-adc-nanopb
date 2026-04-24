# ESP32-C3 DAQ with Nanopb and FreeRTOS

## Rationale
This project is an evolution of a dual-core Raspberry Pi Pico 2W Data Acquisition (DAQ) system, ported to the highly capable ESP32-C3 microcontroller. The ESP32-C3 offers powerful native Wi-Fi/Bluetooth capabilities and a full Real-Time Operating System (FreeRTOS) environment, making it an excellent platform for IoT data acquisition. 

By migrating to the ESP32-C3, we gain:
- A professional, robust networking stack (ESP-IDF's lwIP).
- Simplified single-chip wireless connectivity.
- A highly integrated development environment via PlatformIO.

## Approach
Because the ESP32-C3 is a single-core processor (unlike the dual-core RP2040/RP2350), the previous architecture relying on hardware multicore FIFOs was redesigned.

Key architectural shifts include:
1. **FreeRTOS Task Management**: We separated the real-time ADC sampling and the asynchronous TCP/IP Nanopb communication into dedicated FreeRTOS tasks.
2. **High-Speed ADC DMA**: We leverage the `esp_adc_continuous` API (using `ADC_DIGI_OUTPUT_FORMAT_TYPE2`) to perform hardware-driven DMA ADC sampling without blocking the CPU.
3. **Thread-Safe Queues**: Inter-task communication is handled via FreeRTOS `xQueueSend` and `xQueueReceive`, replacing the `pico_multicore` FIFO.
4. **Lightweight Serialization**: `nanopb` is used to encode/decode telemetry data (Mean, Standard Deviation, and histograms) into highly compact Protocol Buffers for efficient transmission over Wi-Fi.

## How to Install the Artifact

This project is built automatically using GitHub Actions, and the compiled `.bin` firmware is attached to every push to the `main` branch.

### 1. Download the Firmware
1. Go to the **Releases** section on the right side of the GitHub repository page.
2. Click on the **Latest Build** release.
3. Download the attached `firmware.bin` file.

### 2. Flashing the Firmware to your ESP32-C3
You can flash the `.bin` file to your ESP32-C3 using the official **esptool.py** or via a web flasher.

#### Using esptool.py
Make sure you have Python installed, then install the tool:
```bash
pip install esptool
```

Put your ESP32-C3 into download mode (often automatic, or by holding the BOOT button while plugging it in), and run:
```bash
esptool.py --chip esp32c3 -b 460800 --before default_reset --after hard_reset write_flash --flash_mode dio --flash_size detect --flash_freq 80m 0x10000 firmware.bin
```
*(Note: If you are flashing a completely blank chip, you may also need to compile the bootloader and partition table using `pio run` locally, or download the full release zip if we decide to package the bootloader as well).*

#### Local Development
If you prefer to build the code yourself:
1. Install [PlatformIO](https://platformio.org/).
2. Clone this repository.
3. Run `pio run -t upload` to build and flash the firmware automatically.
