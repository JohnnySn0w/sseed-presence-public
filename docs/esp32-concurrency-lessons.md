# ESP32 firmware concurrency: one owner per peripheral, no unbounded waits

**Source:** three hard hangs on the Mote (Waveshare 1.85B, ESP-IDF 6.0.1) between 2026-11-02 and 11-03, each written up as a sseed-config bug (T-6492, from knowledge sweep T-6477 item B9).

## The shape

All three hangs had the same structure. A second task entered a driver or adapter that another task was already using, and one side waited with no bound (`portMAX_DELAY` or `-1`). The device then froze with no error, no log line and no reset, while unrelated tasks kept running. Upstream's Muse SDK ships with both watchdogs off, so nothing recovered it.

- **SD card vs GPIO wakeup** (`bugs/esp-idf-sdmmc-transaction-vs-gpio-wakeup-rtcio-iomux-spinlock-deadlock-int-wdt.md`): an SD write and a `gpio_wakeup_enable/disable` call on another task took two ESP-IDF spinlocks in opposite orders. That is an AB-BA deadlock inside the IDF, and only the interrupt watchdog notices it.
- **SPI panel IO from a second task** (`bugs/esp-idf-spi-bus-lock-lost-handover-panel-io-from-second-task-display-hangs.md`): the LVGL task sent a panel sleep/wake command while the pixel-streaming task had a queued transfer on the bus. The core dump showed both tasks in `spi_device_acquire_bus(portMAX_DELAY)` with nobody holding the bus.
- **LVGL adapter pause** (`bugs/esp-lvgl-adapter-pause-lost-ack-race-strands-ui-worker-screen-never-wakes.md`): `esp_lv_adapter_pause(-1)` raced the worker's acknowledgement across cores, leaving the worker parked on a notification that never came.

## The rules

Give every peripheral one owning task, and route other tasks' requests to it through a queue or notification instead of calling the driver directly. The SPI fix funnels panel commands through the sender task, and that is the general form. Where an owner task isn't practical, serialize every entry point, including the IDF calls that touch shared hardware indirectly (GPIO wakeup touches the same RTC IO mux as SDMMC), with one application mutex.

Bound every wait. A blocking call that can wait forever turns a race into a silent permanent hang. Pause, acquire and take calls get a timeout, and the timeout path recovers: the LVGL fix pauses with 500 ms and kicks the worker on timeout and after every resume.

Make hangs loud. Turn the interrupt and task watchdogs on, enable the flash core dump, and add a UI-liveness watchdog: an LVGL timer bumps a counter each second, and an `esp_timer` aborts if it stalls for 15 s while the display isn't paused. That abort writes the core dump, and the task stacks in it name the two tasks and the lock. That is how the SPI hang was found. The readback recipe is in the Mote session handoff linked from the README.

## When this applies

Use it when adding any task that touches a peripheral another task already drives (SD, display, codec, radio), when calling any ESP-IDF or adapter API with `portMAX_DELAY`/`-1`, and before taking an upstream SDK's watchdog-off defaults onto battery hardware.
