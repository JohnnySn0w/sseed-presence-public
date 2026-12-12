**Title:** ESP32-S3: AB-BA spinlock deadlock between `rtc_gpio_deinit()` and `io_mux_enable_lp_io_clock()` (SDMMC transaction vs `gpio_wakeup_disable`), INT_WDT

### Environment

- ESP-IDF v6.0.1 (lock order unchanged on master as of 2026-11-03)
- ESP32-S3 (rev v0.2), dual core, octal PSRAM
- SDMMC 4-bit, slot 1, on GPIO 15/14/16/17/12/13 through the GPIO matrix

### Problem

Two code paths take the same two spinlocks in opposite order:

- `rtc_gpio_deinit()` (`components/esp_driver_gpio/src/rtc_io.c`) enters `RTCIO_ENTER_CRITICAL()` (`rtc_spinlock`) and, on the `SOC_LP_IO_CLOCK_IS_INDEPENDENT` path, calls `io_mux_force_disable_lp_io_clock()`, which takes `s_io_mux_spinlock` (`components/esp_hw_support/port/esp32s3/io_mux.c`).
- `io_mux_enable_lp_io_clock()` takes `s_io_mux_spinlock` and then `rtc_spinlock` inside `RTCIO_RCC_ATOMIC()`.

The SDMMC host reaches the first path on every transaction: `sd_host_slot_sdmmc_do_transaction()` calls `sd_host_slot_set_bus_width()`, whose `configure_pin()` calls `gpio_reset_pin()` on RTC-capable data pins, which calls `rtc_gpio_deinit()`. `gpio_wakeup_disable()` on an RTC-capable pin reaches the second path.

With an SD write on one core and another task toggling a GPIO wakeup on the other, both cores spin forever and the interrupt watchdog fires. In our application (SD audio recording plus a button task that enables and disables a GPIO wakeup around light sleep) it hung after minutes to about two hours of battery runtime.

### Backtraces (core dump, abbreviated)

CPU0, SD recorder task:
```
spinlock_acquire(s_io_mux_spinlock)
io_mux_force_disable_lp_io_clock(GPIO_NUM_13)   io_mux.c:63
rtc_gpio_deinit(GPIO_NUM_13)                     rtc_io.c:71
gpio_reset_pin(GPIO_NUM_13)                      gpio.c:481
configure_pin_gpio_matrix(...)                   sd_host_sdmmc.c:1096
sd_host_slot_set_bus_width(...)                  sd_host_sdmmc.c:579
sd_host_slot_sdmmc_do_transaction(...)           sd_trans_sdmmc.c:505
sdmmc_send_cmd(...)
```

CPU1, input task (a second dump, the same deadlock seen from the other side):
```
spinlock_acquire(rtc_spinlock)
io_mux_enable_lp_io_clock(...)                   io_mux.c:49
gpio_wakeup_disable(GPIO_NUM_0)                  gpio.c:695
```

### Expected

A consistent lock order in both paths. Separately, it would help if SDMMC did not call `gpio_reset_pin()` on every transaction when the bus width has not changed.

### Workaround

Serialize SD access and GPIO wakeup enable/disable with an application mutex. With that in place: zero hangs over 18 min and 2 h 34 min battery soaks and several further battery runs.

### Search

I found no existing issue for this. The closest is #18967, an unrelated ESP32-C5 `gpio_config()` latency regression in the same LP IO clock code path.
