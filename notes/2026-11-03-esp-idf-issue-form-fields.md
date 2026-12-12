TITLE
ESP32-S3: AB-BA spinlock deadlock between rtc_gpio_deinit() and io_mux_enable_lp_io_clock() (SDMMC transaction vs gpio_wakeup_disable), INT_WDT

CHECKLIST: tick all three (docs read; the lock order is still present on master, checked in source 2026-11-03; tracker searched, nothing similar).

IDF VERSION
v6.0.1

ESPRESSIF SOC REVISION
ESP32-S3 (QFN56) (revision v0.2)

OPERATING SYSTEM
Linux

HOW DID YOU BUILD
Command line with idf.py (pick the closest option; we build in the espressif/idf:v6.0.1 Docker image)

COMMAND LINE TYPE
None

DEVELOPMENT KIT
Waveshare ESP32-S3-Touch-LCD-1.85B (octal PSRAM, SD card on SDMMC slot 1)

POWER SUPPLY
Battery

EXPECTED BEHAVIOR
SDMMC transactions and gpio_wakeup_enable()/gpio_wakeup_disable() running on different cores can run concurrently without deadlocking.

ACTUAL BEHAVIOR
Both cores spin forever and the interrupt watchdog fires (INT_WDT). Two code paths take the same two spinlocks in opposite order:
- rtc_gpio_deinit() (components/esp_driver_gpio/src/rtc_io.c) enters RTCIO_ENTER_CRITICAL() (rtc_spinlock) and, on the SOC_LP_IO_CLOCK_IS_INDEPENDENT path, calls io_mux_force_disable_lp_io_clock(), which takes s_io_mux_spinlock (components/esp_hw_support/port/esp32s3/io_mux.c).
- io_mux_enable_lp_io_clock() takes s_io_mux_spinlock and then rtc_spinlock inside RTCIO_RCC_ATOMIC().
The SDMMC host reaches the first path on every transaction: sd_host_slot_sdmmc_do_transaction() -> sd_host_slot_set_bus_width() -> configure_pin() -> gpio_reset_pin() on RTC-capable data pins -> rtc_gpio_deinit(). gpio_wakeup_disable() on an RTC-capable pin reaches the second path.

STEPS TO REPRODUCE
1. ESP32-S3, SDMMC 4-bit on slot 1 through the GPIO matrix (GPIO 15/14/16/17/12/13), FAT mounted.
2. Task A (core 0): continuous SD writes (we write a 16 kHz audio stream in 4 KB blocks).
3. Task B (core 1): a button task that calls gpio_wakeup_enable(GPIO_NUM_0, ...) / gpio_wakeup_disable(GPIO_NUM_0) around light sleep.
4. Run on battery with light sleep allowed. It hangs with INT_WDT after minutes to about 2 hours.

DEBUG LOGS
CPU0, SD recorder task:
spinlock_acquire(s_io_mux_spinlock)
io_mux_force_disable_lp_io_clock(GPIO_NUM_13)   io_mux.c:63
rtc_gpio_deinit(GPIO_NUM_13)                     rtc_io.c:71
gpio_reset_pin(GPIO_NUM_13)                      gpio.c:481
configure_pin_gpio_matrix(...)                   sd_host_sdmmc.c:1096
sd_host_slot_set_bus_width(...)                  sd_host_sdmmc.c:579
sd_host_slot_sdmmc_do_transaction(...)           sd_trans_sdmmc.c:505
sdmmc_send_cmd(...)

CPU1, input task (a second dump, the same deadlock from the other side):
spinlock_acquire(rtc_spinlock)
io_mux_enable_lp_io_clock(...)                   io_mux.c:49
gpio_wakeup_disable(GPIO_NUM_0)                  gpio.c:695

DIAGNOSTIC REPORT ARCHIVE
(leave empty)

MORE INFORMATION
Workaround: serialize SD access and GPIO wakeup enable/disable with an application mutex. With that in place: zero hangs over 18 min and 2 h 34 min battery soaks and several further battery runs.
Suggestion: besides a consistent lock order, SDMMC could skip gpio_reset_pin() when the bus width has not changed.
Search: no existing issue found; the closest is #18967 (unrelated ESP32-C5 gpio_config() latency in the same LP IO clock path).
