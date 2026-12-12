/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

/*
 * Waveshare ESP32-S3-Touch-LCD-1.85B: round 360 px ST77916 QSPI panel with
 * CST816 touch, direct GPIO3/GPIO1 resets, ES8311 + ES7210 audio,
 * GPIO9 amplifier enable and BQ27220 gauge. Muse voice remains mono MIC1;
 * packed MIC1/MIC2/MIC3 capture is available for the AEC mapper and future AFE.
 */
#include <stdio.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "sdkconfig.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "esp_vfs_fat.h"
#include "diskio_impl.h"
#include "diskio_sdmmc.h"
#include "ff.h"
#include "driver/sdmmc_host.h"
#include "sdmmc_cmd.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "es8311_codec.h"
#include "es7210_adc.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "driver/usb_serial_jtag.h"
#include "esp_check.h"
#include "esp_codec_dev_defaults.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "esp_lv_adapter.h"
#include "esp_rom_sys.h"
#include "esp_rom_gpio.h"
#include "soc/gpio_sig_map.h"
#include "esp_sleep.h"
#include "nvs.h"
#include "esp_rtc_time.h"
#include "esp_pm.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "muse_aec.h"
#include "muse_audio.h"
#include "muse_board.h"
#include "muse_ui.h"
#include "muse_lcd_bands.h"
#include "muse_mem.h"
#include "muse_power_off.h"
#include "muse_gauge_restore.h"
#include "muse_state.h"
#include "muse_wifi.h"
#include "muse_rtc_time.h"

#include "esp_lcd_st77916.h"
#include "esp_lcd_touch_cst816s.h"
#include "waveshare_s3_185b/st77916_init_185b.h"

static const char *TAG = "board";

/* Pins (board schematic / vendor demo). */
#define LCD_SCLK GPIO_NUM_40
#define LCD_D0 GPIO_NUM_46
#define LCD_D1 GPIO_NUM_45
#define LCD_D2 GPIO_NUM_42
#define LCD_D3 GPIO_NUM_41
#define LCD_CS GPIO_NUM_21
#define LCD_TE GPIO_NUM_18   /* torn-effect output; read by the panel driver */
#define LCD_BL GPIO_NUM_5
#define LCD_RES 360

#define I2C_SDA GPIO_NUM_11
#define I2C_SCL GPIO_NUM_10
#define TOUCH_INT GPIO_NUM_4

#define LCD_RST GPIO_NUM_3
#define TOUCH_RST GPIO_NUM_1

#define I2S_MCLK GPIO_NUM_2
#define I2S_BCLK GPIO_NUM_48
#define I2S_WS GPIO_NUM_38
#define I2S_DOUT GPIO_NUM_47   /* to the ES8311 DAC */
#define I2S_DIN GPIO_NUM_39    /* from the mic */
#define PA_EN GPIO_NUM_9


#define DRAW_BUF_LINES 72      /* five bands to the screen (muse_lcd_bands.h) */
#define LCD_CHUNK_BYTES (LCD_RES * 8 * 2)

static i2c_master_bus_handle_t s_i2c;
static i2c_master_dev_handle_t s_gauge;
static i2c_master_dev_handle_t s_rtc;
static esp_lcd_panel_io_handle_t s_tp_io;   /* CST816 touch, for the T-5856 sweep */
static esp_lcd_panel_handle_t s_panel;
static esp_lcd_panel_io_handle_t s_io;
static esp_lcd_touch_handle_t s_tp;
static lv_indev_t *s_touch_indev;
static muse_gpio_button_t s_boot;
/* The ST77916 needs even-aligned update windows over the QSPI command path. */
static void round_area(lv_event_t *e)
{
    lv_area_t *a = lv_event_get_param(e);
    a->x1 &= ~1;
    a->y1 &= ~1;
    a->x2 |= 1;
    a->y2 |= 1;
}

static void sd_mount_task(void *arg);

static esp_err_t rtc_read(muse_rtc_fields_t *out)
{
    if (!s_rtc) return ESP_ERR_INVALID_STATE;
    uint8_t reg = 0x04, raw[7];
    esp_err_t err = i2c_master_transmit_receive(s_rtc, &reg, 1, raw, sizeof(raw), 100);
    if (err != ESP_OK) return err;
    return muse_rtc_decode(raw, out) ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

static void rtc_set_system(const muse_rtc_fields_t *f)
{
    struct timeval tv = { .tv_sec = (time_t)muse_rtc_epoch(f) };
    if (settimeofday(&tv, NULL) == 0) {
        ESP_LOGI(TAG, "RTC restored UTC %04d-%02d-%02dT%02d:%02d:%02dZ",
                 f->year, f->month, f->day, f->hour, f->minute, f->second);
    } else {
        ESP_LOGW(TAG, "RTC could not set system time");
    }
}

static void rtc_init(void)
{
    const i2c_device_config_t cfg = { .device_address = 0x51, .scl_speed_hz = 400000 };
    esp_err_t err = i2c_master_bus_add_device(s_i2c, &cfg, &s_rtc);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "PCF85063 handle: %s", esp_err_to_name(err));
        s_rtc = NULL;
        return;
    }
    muse_rtc_fields_t f;
    err = rtc_read(&f);
    if (err == ESP_OK) rtc_set_system(&f);
    else ESP_LOGW(TAG, "PCF85063 has no valid retained time: %s", esp_err_to_name(err));
}

void muse_185b_rtc_dump(void)
{
    muse_rtc_fields_t f;
    esp_err_t err = rtc_read(&f);
    if (err != ESP_OK) {
        printf("@rtc {\"valid\":false,\"error\":\"%s\"}\n", esp_err_to_name(err));
    } else {
        printf("@rtc {\"valid\":true,\"utc\":\"%04d-%02d-%02dT%02d:%02d:%02dZ\",\"epoch\":%lld}\n",
               f.year, f.month, f.day, f.hour, f.minute, f.second,
               (long long)muse_rtc_epoch(&f));
    }
    fflush(stdout);
}

void muse_185b_rtc_set(const char *iso)
{
    muse_rtc_fields_t want, got;
    if (!s_rtc || !muse_rtc_parse_iso(iso, &want)) {
        printf("@rtc.set error: use YYYY-MM-DDTHH:MM:SSZ (2000-2099)\n");
        fflush(stdout);
        return;
    }
    uint8_t raw[7], ctrl_reg = 0x00, ctrl = 0;
    muse_rtc_encode(raw, &want);
    esp_err_t err = i2c_master_transmit_receive(s_rtc, &ctrl_reg, 1, &ctrl, 1, 100);
    uint8_t stop[2] = { 0x00, (uint8_t)(ctrl | 0x20) };
    if (err == ESP_OK) err = i2c_master_transmit(s_rtc, stop, sizeof(stop), 100);
    bool stopped = err == ESP_OK;
    uint8_t write[8] = { 0x04 };
    memcpy(write + 1, raw, sizeof(raw));
    if (err == ESP_OK) err = i2c_master_transmit(s_rtc, write, sizeof(write), 100);
    uint8_t run[2] = { 0x00, (uint8_t)(ctrl & ~0x20) };
    esp_err_t run_err = stopped ? i2c_master_transmit(s_rtc, run, sizeof(run), 100) : ESP_OK;
    if (err == ESP_OK) err = run_err;
    if (err == ESP_OK) err = rtc_read(&got);
    int64_t drift = err == ESP_OK ? muse_rtc_epoch(&got) - muse_rtc_epoch(&want) : -1;
    if (err == ESP_OK && drift >= 0 && drift <= 1) {
        rtc_set_system(&got);
        printf("@rtc.set ok %04d-%02d-%02dT%02d:%02d:%02dZ\n",
               got.year, got.month, got.day, got.hour, got.minute, got.second);
    } else {
        printf("@rtc.set error: %s\n", esp_err_to_name(err == ESP_OK ? ESP_ERR_INVALID_RESPONSE : err));
    }
    fflush(stdout);
}

static esp_err_t init(void)
{
    const i2c_master_bus_config_t i2c_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = I2C_SDA,
        .scl_io_num = I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&i2c_cfg, &s_i2c), TAG, "i2c");

    const gpio_config_t reset_cfg = {
        .pin_bit_mask = (1ULL << LCD_RST) | (1ULL << TOUCH_RST),
        .mode = GPIO_MODE_OUTPUT,
    };
    /* T-5782 deep-sleep tests hold these low through deep sleep; let go first. */
    gpio_hold_dis(LCD_RST);
    gpio_hold_dis(TOUCH_RST);
    gpio_hold_dis(LCD_BL);
    gpio_hold_dis(PA_EN);
    gpio_deep_sleep_hold_dis();
    ESP_RETURN_ON_ERROR(gpio_config(&reset_cfg), TAG, "reset GPIOs");
    ESP_RETURN_ON_ERROR(gpio_set_level(LCD_RST, 0), TAG, "lcd reset low");
    ESP_RETURN_ON_ERROR(gpio_set_level(TOUCH_RST, 0), TAG, "touch reset low");
    vTaskDelay(pdMS_TO_TICKS(20));
    ESP_RETURN_ON_ERROR(gpio_set_level(LCD_RST, 1), TAG, "lcd reset high");
    ESP_RETURN_ON_ERROR(gpio_set_level(TOUCH_RST, 1), TAG, "touch reset high");
    vTaskDelay(pdMS_TO_TICKS(120));
    const i2c_device_config_t gauge_cfg = {
        .device_address = 0x55, .scl_speed_hz = 400000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(s_i2c, &gauge_cfg, &s_gauge), TAG, "BQ27220 handle");
    rtc_init();

    ESP_RETURN_ON_ERROR(muse_gpio_button_init(&s_boot, GPIO_NUM_0), TAG, "boot button");
    /* BOOT is held at flashing time; don't count a held button as a press. */
    s_boot.pressed = gpio_get_level(GPIO_NUM_0) == 0;

    const gpio_config_t pa = {
        .pin_bit_mask = 1ULL << PA_EN,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&pa), TAG, "pa en");
    ESP_RETURN_ON_ERROR(gpio_set_level(PA_EN, 1), TAG, "pa on");

    /* microSD off the boot path; a PSRAM stack spares internal RAM. */
    if (xTaskCreatePinnedToCoreWithCaps(sd_mount_task, "sd_mount", 4096, NULL, 2, NULL, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGW(TAG, "sd: mount task not started");
    }
    return ESP_OK;
}

/* muse_lcd_bands_register takes over the panel IO's color-done callback and,
 * with the bands, needs the bus set up on the same core as the UI task. */
void muse_185b_ui_watchdog_start(void);   /* T-6108, defined below */
static void perf_start(lv_display_t *disp);   /* display perf probe, below */
void muse_185b_te(bool on);

static lv_display_t *display_start(lv_indev_t **touch)
{
    const ledc_timer_config_t bl_timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 20000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    const ledc_channel_config_t bl_ch = {
        .gpio_num = LCD_BL,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0,
    };
    if (ledc_timer_config(&bl_timer) != ESP_OK || ledc_channel_config(&bl_ch) != ESP_OK) {
        ESP_LOGE(TAG, "backlight pwm");
        return NULL;
    }

    const spi_bus_config_t bus = {
        .sclk_io_num = LCD_SCLK,
        .data0_io_num = LCD_D0,
        .data1_io_num = LCD_D1,
        .data2_io_num = LCD_D2,
        .data3_io_num = LCD_D3,
        .max_transfer_sz = LCD_CHUNK_BYTES,
    };
    if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) {
        ESP_LOGE(TAG, "spi bus");
        return NULL;
    }
    esp_lcd_panel_io_spi_config_t io_cfg = ST77916_PANEL_IO_QSPI_CONFIG(LCD_CS, NULL, NULL);
    const uint32_t display_clock_hz = io_cfg.pclk_hz;
    io_cfg.pclk_hz = 8000000;  /* vendor's conservative panel-ID probe clock */
    if (esp_lcd_new_panel_io_spi(SPI2_HOST, &io_cfg, &s_io) != ESP_OK) {
        ESP_LOGE(TAG, "panel io");
        return NULL;
    }
    uint8_t id[4] = {0};
    esp_err_t id_err = esp_lcd_panel_io_rx_param(s_io, (0x0B << 24) | (0x04 << 8), id, sizeof(id));
    if (esp_lcd_panel_io_del(s_io) != ESP_OK) { return NULL; }
    s_io = NULL;
    io_cfg.pclk_hz = display_clock_hz;
    if (esp_lcd_new_panel_io_spi(SPI2_HOST, &io_cfg, &s_io) != ESP_OK) { return NULL; }
    st77916_vendor_config_t vendor_cfg = { .flags = { .use_qspi_interface = 1 } };
    if (id_err == ESP_OK && id[0] == 0 && id[1] == 0x7f && id[2] == 0x7f && id[3] == 0x7f) {
        vendor_cfg.init_cmds = vendor_specific_init_version_1;
        vendor_cfg.init_cmds_size = sizeof(vendor_specific_init_version_1) / sizeof(st77916_lcd_init_cmd_t);
    } else if (id_err == ESP_OK && id[0] == 0 && id[1] == 2 && id[2] == 0x7f && id[3] == 0x7f) {
        vendor_cfg.init_cmds = vendor_specific_init_version_2;
        vendor_cfg.init_cmds_size = sizeof(vendor_specific_init_version_2) / sizeof(st77916_lcd_init_cmd_t);
    } else {
        ESP_LOGW(TAG, "panel ID %02x %02x %02x %02x (%s): driver default table", id[0], id[1], id[2], id[3], esp_err_to_name(id_err));
    }
    const esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
        .vendor_config = &vendor_cfg,
    };
    if (esp_lcd_new_panel_st77916(s_io, &panel_cfg, &s_panel) != ESP_OK) {
        ESP_LOGE(TAG, "st77916");
        return NULL;
    }
    esp_lcd_panel_reset(s_panel);
    esp_lcd_panel_init(s_panel);
    esp_lcd_panel_disp_on_off(s_panel, true);

    esp_lv_adapter_config_t adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    adapter_cfg.task_core_id = MUSE_UI_CORE;
    adapter_cfg.task_priority = MUSE_UI_PRIORITY;
    if (esp_lv_adapter_init(&adapter_cfg) != ESP_OK) {
        return NULL;
    }
    const esp_lv_adapter_display_config_t disp_cfg = {
        .panel = s_panel,
        .panel_io = s_io,
        .profile = {
            .interface = ESP_LV_ADAPTER_PANEL_IF_OTHER,
            .rotation = ESP_LV_ADAPTER_ROTATE_0,
            .hor_res = LCD_RES,
            .ver_res = LCD_RES,
        },
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE,
    };
    lv_display_t *disp = muse_lcd_bands_register(disp_cfg, DRAW_BUF_LINES, LCD_CHUNK_BYTES);
    if (!disp) {
        return NULL;
    }
    lv_display_add_event_cb(disp, round_area, LV_EVENT_INVALIDATE_AREA, NULL);
    perf_start(disp);
    muse_185b_te(true);   /* T-6108: TE scan avoidance, as the other bands boards do */

    esp_lcd_panel_io_handle_t tp_io;
    const esp_lcd_panel_io_i2c_config_t tp_io_cfg = ESP_LCD_TOUCH_IO_I2C_CST816S_CONFIG();
    if (esp_lcd_new_panel_io_i2c(s_i2c, &tp_io_cfg, &tp_io) != ESP_OK) {
        ESP_LOGE(TAG, "touch io");
        return NULL;
    }
    s_tp_io = tp_io;
    const esp_lcd_touch_config_t tp_cfg = {
        .x_max = LCD_RES,
        .y_max = LCD_RES,
        .rst_gpio_num = TOUCH_RST,
        .int_gpio_num = TOUCH_INT,
        .flags = {
            .swap_xy = 0,
            .mirror_x = 0,
            .mirror_y = 0,
        },
    };
    if (esp_lcd_touch_new_i2c_cst816s(tp_io, &tp_cfg, &s_tp) != ESP_OK) {
        ESP_LOGE(TAG, "cst816");
        return NULL;
    }
    const esp_lv_adapter_touch_config_t tp_lvgl_cfg = ESP_LV_ADAPTER_TOUCH_DEFAULT_CONFIG(disp, s_tp);
    *touch = esp_lv_adapter_register_touch(&tp_lvgl_cfg);
    if (!*touch || esp_lv_adapter_start() != ESP_OK) {
        return NULL;
    }
    s_touch_indev = *touch;
    muse_185b_ui_watchdog_start();
    return disp;
}

static bool display_lock(int timeout_ms)
{
    return esp_lv_adapter_lock(timeout_ms) == ESP_OK;
}

static void set_brightness(int pct)
{
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, pct * 1023 / 100);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

/* QSPI write-command opcode for the ST77916 (the driver's own encoding). */
static esp_err_t lcd_cmd(uint8_t cmd)
{
    return esp_lcd_panel_io_tx_param(s_io, (0x02 << 24) | (cmd << 8), NULL, 0);
}

/* T-5856: the st77916 driver rejects esp_lcd_panel_disp_sleep ("not
 * supported by this panel"), so the panel stayed powered with only the
 * backlight off. Send DISPOFF+SLPIN / SLPOUT+DISPON directly; GRAM is kept. */
/*
 * T-6108 root cause (core dump 2026-11-03): this used to run on the LVGL task
 * and call into the panel IO while the band sender still had a piece on the
 * wire. That is the ESP-IDF 6.0.1 spi_bus_lock lost hand-over muse_lcd_bands.c
 * documents at wire_idle(): the LVGL task and lcd_send both waited to acquire
 * the SPI bus forever, the screen stayed black and BOOT woke nothing. Run it
 * on the send task through muse_lcd_bands_run(), which waits for the wire to
 * go idle first, as every other panel IO call there does.
 */
static void panel_sleep_job(void *arg)
{
    bool sleep = (bool)(intptr_t)arg;
    if (sleep) {
        lcd_cmd(0x28);                       /* DISPOFF */
        lcd_cmd(0x10);                       /* SLPIN */
        vTaskDelay(pdMS_TO_TICKS(120));      /* no SLPOUT within 120 ms of SLPIN */
    } else {
        lcd_cmd(0x11);                       /* SLPOUT */
        vTaskDelay(pdMS_TO_TICKS(120));      /* the panel needs 120 ms before commands */
        lcd_cmd(0x29);                       /* DISPON */
    }
}

static void panel_sleep(bool sleep)
{
    muse_lcd_bands_run(panel_sleep_job, (void *)(intptr_t)sleep);
}

/*
 * T-5856: esp_lvgl_adapter's esp_lv_adapter_pause() sets paused=true before it
 * clears its ack semaphore. If the LVGL worker on the other core acks in that
 * gap, the clear eats the ack; with a -1 timeout the caller waits forever, and
 * the worker parks on ulTaskNotifyTake for good, so the UI never redraws and
 * the screen can't wake (seen after ~2 h of capture: button and state woke,
 * screen stayed dark). Pause with a timeout instead: on a timeout the adapter
 * resets paused=false, and a notify un-parks the worker. Resume kicks it too;
 * a spare notify is harmless.
 */
/*
 * Display performance probe (the operator): ">fps=on" prints,
 * once a second, the frames LVGL rendered, the time from render start to the
 * frame being handed off (avg/max) and the pixels pushed. ">fps.stress=N"
 * invalidates the whole screen every LVGL tick for N seconds: the ceiling.
 * ">te=on|off" toggles the tearing-effect scan avoidance in muse_lcd_bands
 * (TE on GPIO18; the panel init already sends TEON). With the ISR removed the
 * band code sees no recent TE and writes unsynchronized, as before.
 */
extern void muse_lcd_bands_set_te(int gpio);
extern void muse_board_iomux_guard(bool take);
static volatile uint32_t s_perf_frames, s_perf_px, s_perf_sum_us, s_perf_max_us;
static int64_t s_perf_start;
static bool s_fps_log, s_te_enabled;
static lv_timer_t *s_stress_timer;
static int64_t s_stress_until;
static lv_display_t *s_perf_disp;

static void perf_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_RENDER_START) {
        s_perf_start = esp_timer_get_time();
    } else if (code == LV_EVENT_RENDER_READY) {
        if (s_perf_start) {
            uint32_t us = (uint32_t)(esp_timer_get_time() - s_perf_start);
            s_perf_sum_us += us;
            if (us > s_perf_max_us) s_perf_max_us = us;
            s_perf_start = 0;
        }
        s_perf_frames++;
    } else if (code == LV_EVENT_FLUSH_START) {
        const lv_area_t *a = lv_event_get_param(e);
        if (a) s_perf_px += (uint32_t)lv_area_get_size(a);
    }
}

static void perf_report_cb(void *arg)
{
    (void)arg;
    uint32_t f = s_perf_frames, px = s_perf_px, sum = s_perf_sum_us, mx = s_perf_max_us;
    s_perf_frames = s_perf_px = s_perf_sum_us = s_perf_max_us = 0;
    if (!s_fps_log) return;
    printf("@fps %lu frames, frame %lu/%lu ms avg/max, %lu kpx (%.1f screens), te %s%s\n",
           (unsigned long)f, (unsigned long)(f ? sum / f / 1000 : 0), (unsigned long)(mx / 1000),
           (unsigned long)(px / 1000), px / (double)(LCD_RES * LCD_RES), s_te_enabled ? "on" : "off",
           s_stress_timer ? ", stress" : "");
}

static void stress_cb(lv_timer_t *t)
{
    if (esp_timer_get_time() >= s_stress_until) {
        lv_timer_delete(t);
        s_stress_timer = NULL;
        printf("@fps.stress done\n");
        return;
    }
    lv_obj_invalidate(lv_screen_active());
}

void muse_185b_fps(bool on)
{
    s_fps_log = on;
    printf("@fps %s\n", on ? "on" : "off");
}

/* T-5782 ">pm": who holds the power-management locks, and (with
 * CONFIG_PM_PROFILING) cumulative time in each PM mode since boot. Run it
 * after a battery stretch: the per-mode totals include the unplugged time,
 * so a near-zero light-sleep share means the chip never actually slept. */
/* T-5782: light-sleep census from the PM exit callback: how many sleeps,
 * total time asleep, and a duration histogram (<1, <5, <10, <50, <200 ms,
 * longer). Thousands of sub-ms sleeps a second mean something keeps waking
 * the chip; long ones mean it's really resting. */
static volatile uint32_t s_ls_count, s_ls_hist[6];
static volatile int64_t s_ls_us;

static esp_err_t IRAM_ATTR ls_exit(int64_t slept_us, void *arg)
{
    (void)arg;
    if (slept_us <= 0) return ESP_OK;
    s_ls_count++;
    s_ls_us += slept_us;
    int b = slept_us < 1000 ? 0 : slept_us < 5000 ? 1 : slept_us < 10000 ? 2
          : slept_us < 50000 ? 3 : slept_us < 200000 ? 4 : 5;
    s_ls_hist[b]++;
    return ESP_OK;
}

void muse_185b_sleep_stats_init(void)
{
#if CONFIG_PM_LIGHT_SLEEP_CALLBACKS
    static bool done;
    if (done) return;
    done = true;
    esp_pm_sleep_cbs_register_config_t c = { .exit_cb = ls_exit, .exit_cb_prior = 1 };
    esp_err_t err = esp_pm_light_sleep_register_cbs(&c);
    if (err != ESP_OK) ESP_LOGW(TAG, "sleep stats: %s", esp_err_to_name(err));
#endif
}

void muse_185b_sleep_stats_str(char *buf, size_t n)
{
    snprintf(buf, n, "ls n=%lu ms=%lld h=%lu/%lu/%lu/%lu/%lu/%lu", (unsigned long)s_ls_count,
             (long long)(s_ls_us / 1000), (unsigned long)s_ls_hist[0], (unsigned long)s_ls_hist[1],
             (unsigned long)s_ls_hist[2], (unsigned long)s_ls_hist[3], (unsigned long)s_ls_hist[4],
             (unsigned long)s_ls_hist[5]);
}

void muse_185b_pm_dump(void)
{
    char ls[96];
    muse_185b_sleep_stats_str(ls, sizeof(ls));
    printf("@pm uptime %lld ms %s\n", (long long)(esp_timer_get_time() / 1000), ls);
    esp_pm_dump_locks(stdout);
    fflush(stdout);
}

/* T-5782 ">tasks": per-task CPU runtime since boot (take one before and one
 * after a battery stretch and diff). ">timers": every esp_timer with its
 * period and fire count, to find what wakes the chip ~1000 times a second. */
void muse_185b_tasks_dump(void)
{
#if CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS && CONFIG_FREERTOS_USE_TRACE_FACILITY
    /* One short line per task with a flush and a pause: one big printf
     * overruns the USB console buffer and is dropped whole. */
    UBaseType_t n = uxTaskGetNumberOfTasks() + 4;
    TaskStatus_t *st = heap_caps_malloc(n * sizeof(*st), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!st) { printf("@tasks no memory\n"); return; }
    configRUN_TIME_COUNTER_TYPE total = 0;
    n = uxTaskGetSystemState(st, n, &total);
    printf("@tasks uptime %lld ms total %llu n %u\n", (long long)(esp_timer_get_time() / 1000),
           (unsigned long long)total, (unsigned)n);
    for (UBaseType_t k = 0; k < n; k++) {
        printf("@task %s,%llu,%u\n", st[k].pcTaskName, (unsigned long long)st[k].ulRunTimeCounter,
               (unsigned)st[k].uxCurrentPriority);
        fflush(stdout);
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    printf("@tasks end\n");
    free(st);
#else
    printf("@tasks runtime stats not compiled in\n");
#endif
}

void muse_185b_timers_dump(void)
{
    printf("@timers uptime %lld ms\n", (long long)(esp_timer_get_time() / 1000));
    esp_timer_dump(stdout);
    printf("@timers end\n");
    fflush(stdout);
}

void muse_185b_fps_stress(int secs)
{
    if (secs < 1) secs = 1;
    if (secs > 300) secs = 300;
    if (esp_lv_adapter_lock(1000) != ESP_OK) {
        printf("@fps.stress no lvgl lock\n");
        return;
    }
    s_stress_until = esp_timer_get_time() + (int64_t)secs * 1000000;
    if (!s_stress_timer) s_stress_timer = lv_timer_create(stress_cb, 1, NULL);
    esp_lv_adapter_unlock();
    s_fps_log = true;
    printf("@fps.stress %d s (full-screen redraw every tick)\n", secs);
}

void muse_185b_te(bool on)
{
    muse_board_iomux_guard(true);   /* gpio_config on an RTC pad: the T-5856 lock path */
    if (on && !s_te_enabled) {
        muse_lcd_bands_set_te(LCD_TE);
        s_te_enabled = true;
    } else if (!on && s_te_enabled) {
        gpio_isr_handler_remove(LCD_TE);
        s_te_enabled = false;
    }
    muse_board_iomux_guard(false);
    printf("@te %s\n", s_te_enabled ? "on" : "off");
}

static void perf_start(lv_display_t *disp)
{
    s_perf_disp = disp;
    lv_display_add_event_cb(disp, perf_event_cb, LV_EVENT_RENDER_START, NULL);
    lv_display_add_event_cb(disp, perf_event_cb, LV_EVENT_RENDER_READY, NULL);
    lv_display_add_event_cb(disp, perf_event_cb, LV_EVENT_FLUSH_START, NULL);
    const esp_timer_create_args_t args = { .callback = perf_report_cb, .name = "fps" };
    esp_timer_handle_t h;
    if (esp_timer_create(&args, &h) == ESP_OK) esp_timer_start_periodic(h, 1000 * 1000);
}

/*
 * UI liveness watchdog (T-6108). On 2026-11-03 the screen went black for good
 * on battery while everything else ran: the BOOT taps woke and slept the
 * state, recording kept writing, but nothing drew, and the backlight and panel
 * sleep both run from the LVGL task. An LVGL timer bumps a counter each second;
 * if it stops for UI_STALL_S while the display is meant to be running, abort:
 * the panic writes a core dump of every task's stack to the coredump partition
 * (read back over USB) and the reboot brings the screen back.
 */
#define UI_STALL_S 15
static volatile uint32_t s_ui_ticks;
static volatile bool s_ui_paused;   /* only when the pause really got its ack */
static bool s_ui_watch_on;

static void ui_tick_cb(lv_timer_t *t)
{
    (void)t;
    s_ui_ticks++;
}

static void ui_watchdog_cb(void *arg)
{
    (void)arg;
    static uint32_t last;
    static int stalled;
    uint32_t now = s_ui_ticks;
    if (s_ui_paused || now != last) {
        last = now;
        stalled = 0;
        return;
    }
    if (++stalled >= UI_STALL_S) {
        esp_rom_printf("\nui watchdog: LVGL stalled %d s; aborting for a core dump\n", stalled);
        abort();
    }
}

void muse_185b_ui_watchdog_start(void)
{
    if (s_ui_watch_on || esp_lv_adapter_lock(1000) != ESP_OK) return;
    lv_timer_create(ui_tick_cb, 1000, NULL);
    esp_lv_adapter_unlock();
    const esp_timer_create_args_t args = { .callback = ui_watchdog_cb, .name = "ui_wdog" };
    esp_timer_handle_t h;
    if (esp_timer_create(&args, &h) == ESP_OK && esp_timer_start_periodic(h, 1000 * 1000) == ESP_OK) {
        s_ui_watch_on = true;
        ESP_LOGI(TAG, "ui watchdog on (%d s stall aborts to a core dump)", UI_STALL_S);
    }
}

static void lvgl_worker_kick(void)
{
    TaskHandle_t worker = xTaskGetHandle("lvgl");
    if (worker) xTaskNotifyGive(worker);
}

static void display_pause(bool pause)
{
    if (pause) {
        esp_err_t err = esp_lv_adapter_pause(500);
        if (err == ESP_ERR_TIMEOUT) {
            ESP_LOGW(TAG, "lvgl pause lost its ack; kicking the worker and staying awake");
            lvgl_worker_kick();
        }
        s_ui_paused = err == ESP_OK;
    } else {
        s_ui_paused = false;
        esp_lv_adapter_resume();
        lvgl_worker_kick();
    }
}

/*
 * B Rev1.1 schematic/vendor BSP: ES8311 @ 0x18 for speaker
 * (DAC) + ES7210 @ 0x40 for mic (ADC). I2S_NUM_1, MCLK=2, BCLK=48, WS=38,
 * DOUT=47 (to ES8311), DIN=39 (from ES7210). Follows Waveshare vendor demo:
 * separate I2S data interfaces for play/record.
 * NOTE: audio_codec_new_i2c_ctrl expects the 8-bit shifted address, so use
 * ES7210_CODEC_DEFAULT_ADDR (0x80), NOT literal 0x40.
 */
static esp_err_t audio_init(esp_codec_dev_handle_t *spk, esp_codec_dev_handle_t *mic)
{
    i2s_chan_handle_t tx, rx;
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    /* The IDF defaults (6 x 240 frames) need about 23 KiB for 16-bit TX +
     * packed 32-bit RX, which can exhaust DMA-capable SRAM once ESP-SR is
     * linked and the UI is running. 2 x 80 frames (10 ms) fit but lost input:
     * any >5 ms preemption of the codec reader overran RX, and the AFE saw
     * only 9-13 kHz of the 16 kHz stream (T-5800). Four 10 ms descriptors
     * (40 ms per direction, about 10 KiB) ride out that scheduling jitter. */
    chan_cfg.dma_desc_num = 4;
    chan_cfg.dma_frame_num = 160;
    chan_cfg.auto_clear = true;
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan_cfg, &tx, &rx), TAG, "i2s chan");
    const i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(MUSE_AUDIO_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = I2S_MCLK,
            .bclk = I2S_BCLK,
            .ws = I2S_WS,
            .dout = I2S_DOUT,
            .din = I2S_DIN,
        },
    };
    i2s_std_config_t rx_cfg = std_cfg;
    /* ES7210 TDM packs four 16-bit ADC words into two 32-bit Philips slots.
     * This is deliberately STD 2x32 on the wire, not IDF's 4x16 TDM mode. */
    rx_cfg.slot_cfg = (i2s_std_slot_config_t)I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
        I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO);
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(tx, &std_cfg), TAG, "i2s tx");
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(rx, &rx_cfg), TAG, "i2s rx packed tdm");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(tx), TAG, "i2s tx on");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(rx), TAG, "i2s rx on");

    const audio_codec_data_if_t *spk_data = audio_codec_new_i2s_data(&(audio_codec_i2s_cfg_t){
        .port = I2S_NUM_1, .rx_handle = NULL, .tx_handle = tx });
    ESP_RETURN_ON_FALSE(spk_data, ESP_ERR_NO_MEM, TAG, "spk data if");
    const audio_codec_ctrl_if_t *spk_ctrl = audio_codec_new_i2c_ctrl(&(audio_codec_i2c_cfg_t){
        .port = I2C_NUM_0, .addr = ES8311_CODEC_DEFAULT_ADDR, .bus_handle = s_i2c });
    const audio_codec_gpio_if_t *spk_gpio = audio_codec_new_gpio();
    ESP_RETURN_ON_FALSE(spk_ctrl && spk_gpio, ESP_ERR_NO_MEM, TAG, "spk ctrl");
    const audio_codec_if_t *spk_codec = es8311_codec_new(&(es8311_codec_cfg_t){
        .ctrl_if = spk_ctrl,
        .gpio_if = spk_gpio,
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,
        .pa_pin = PA_EN,
        .use_mclk = true,
    });
    ESP_RETURN_ON_FALSE(spk_codec, ESP_FAIL, TAG, "ES8311 not responding");
    *spk = esp_codec_dev_new(&(esp_codec_dev_cfg_t){
        .dev_type = ESP_CODEC_DEV_TYPE_OUT, .codec_if = spk_codec, .data_if = spk_data });
    ESP_RETURN_ON_FALSE(*spk, ESP_FAIL, TAG, "spk dev");

    const audio_codec_data_if_t *mic_data = audio_codec_new_i2s_data(&(audio_codec_i2s_cfg_t){
        .port = I2S_NUM_1, .rx_handle = rx, .tx_handle = NULL });
    ESP_RETURN_ON_FALSE(mic_data, ESP_ERR_NO_MEM, TAG, "mic data if");
    const audio_codec_ctrl_if_t *mic_ctrl = audio_codec_new_i2c_ctrl(&(audio_codec_i2c_cfg_t){
        .port = I2C_NUM_0, .addr = ES7210_CODEC_DEFAULT_ADDR, .bus_handle = s_i2c });
    ESP_RETURN_ON_FALSE(mic_ctrl, ESP_ERR_NO_MEM, TAG, "mic ctrl");
    const audio_codec_if_t *mic_codec = es7210_codec_new(&(es7210_codec_cfg_t){
        .ctrl_if = mic_ctrl,
        .mic_selected = ES7210_SEL_MIC1 | ES7210_SEL_MIC2 | ES7210_SEL_MIC3,
    });
    ESP_RETURN_ON_FALSE(mic_codec, ESP_FAIL, TAG, "ES7210 not responding");
    *mic = esp_codec_dev_new(&(esp_codec_dev_cfg_t){
        .dev_type = ESP_CODEC_DEV_TYPE_IN, .codec_if = mic_codec, .data_if = mic_data });
    ESP_RETURN_ON_FALSE(*mic, ESP_FAIL, TAG, "mic dev");

    ESP_LOGI(TAG, "audio: ES8311 2x16 logical TX + ES7210 MIC1/2/3 4x16 logical RX on I2S1");
    return ESP_OK;
}

static void set_mic_gain(esp_codec_dev_handle_t mic, int db)
{
    /* MIC1/MIC2 are acoustic. MIC3 is the line-level DAC reference and clips
     * badly at the generic 30 dB microphone setting used by Muse, so it stays
     * at 0 dB there. Up to the AFE's gain it tracks the mics, keeping the
     * mic/reference ratio the AEC was characterized at. */
    esp_codec_dev_set_in_channel_gain(
        mic, ESP_CODEC_DEV_MAKE_CHANNEL_MASK(0) | ESP_CODEC_DEV_MAKE_CHANNEL_MASK(1), db);
    esp_codec_dev_set_in_channel_gain(mic, ESP_CODEC_DEV_MAKE_CHANNEL_MASK(2),
                                      db <= MUSE_AEC_MIC_GAIN_DB ? (float)db : 0.0f);
}

/* Hold-to-talk on the face tile: a finger held on the avatar for
 * TOUCH_HOLD_MS acts as the talk button. Taps and touches on other tiles
 * (e.g. settings) never trigger talk. Touch state comes from LVGL's input
 * device, which owns the CST816 driver handle; reading the driver here
 * would race LVGL's own reads. */
#define TOUCH_HOLD_MS 500

/* T-5855: in SSEED mode BOOT is the only talk input. A face-tile hold would
 * post a talk press that a quick release reads as a tap (sleep), so the touch
 * hold is off there. Restore it by setting this to 0. */
#if CONFIG_MUSE_SSEED_VOICE
#define TOUCH_TALK_DISABLED 1
#else
#define TOUCH_TALK_DISABLED 0
#endif

static unsigned poll_buttons(void)
{
    unsigned ev = muse_gpio_button_poll(&s_boot);

    static bool tp_down = false;          /* finger currently on screen */
    static bool tp_talking = false;       /* hold threshold reached */
    static TickType_t tp_press_tick = 0;  /* when the current press began */
    static bool tp_on_face = false;       /* press started on the face tile */

    bool pressed = false;
    if (s_touch_indev) {
        pressed = (lv_indev_get_state(s_touch_indev) == LV_INDEV_STATE_PRESSED);
    }

    if (pressed && !tp_down) {
        /* New press: only a hold that starts on the face tile can talk. */
        tp_down = true;
        tp_on_face = muse_ui_face_active();
        tp_press_tick = xTaskGetTickCount();
        tp_talking = false;
    } else if (!pressed && tp_down) {
        /* Release: end the talk if one started. */
        if (tp_talking) {
            ev |= MUSE_BTN_TALK_RELEASE;
        }
        tp_down = false;
        tp_talking = false;
    } else if (pressed && tp_down && tp_on_face && !tp_talking && !TOUCH_TALK_DISABLED) {
        /* Still held on the face: start talking once the hold threshold passes. */
        if ((xTaskGetTickCount() - tp_press_tick) >= pdMS_TO_TICKS(TOUCH_HOLD_MS)) {
            tp_talking = true;
            ev |= MUSE_BTN_TALK_PRESS;
        }
    }
    return ev;
}

static void wait_buttons(int timeout_ms)
{
    muse_gpio_buttons_wait((muse_gpio_button_t *const[]){ &s_boot }, 1, timeout_ms);
}

/* Read-only gauge access: never rewrite the factory calibration/profile. */
static esp_err_t gauge_word(uint8_t reg, uint16_t *value)
{
    uint8_t bytes[2];
    ESP_RETURN_ON_ERROR(i2c_master_transmit_receive(s_gauge, &reg, 1, bytes, 2, 100), TAG, "gauge read");
    *value = (uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8);
    return ESP_OK;
}

/*
 * Power-budget logger (T-5856). Every GAUGE_PERIOD_US the gauge's current,
 * 1 s average current and capacities go into a PSRAM ring with the device
 * state, so draw on battery (no USB console) can be read back later with
 * ">gauge" over USB. Read-only gauge commands only.
 */
#define GAUGE_PERIOD_US (10 * 1000 * 1000)
#define GAUGE_RING 4096   /* 10 s samples: about 11 h */
#define GAUGE_USB 0x01
#define GAUGE_ASLEEP 0x02
#define GAUGE_WIFI 0x04

typedef struct {
    uint32_t t_s;
    int16_t cur_ma, avg_ma;
    uint16_t mv, rem_mah, full_mah;
    uint8_t soc, flags, cfg;
} gauge_sample_t;

/* Power-sweep step (T-5856), set by muse_sseed_voice.c; 255 = no sweep. */
volatile uint8_t g_mote_power_cfg = 255;

static gauge_sample_t *s_gring;
static size_t s_ghead, s_gcount;
static int64_t s_glast_us = -GAUGE_PERIOD_US;
static uint16_t s_design_mah;
static portMUX_TYPE s_gmux = portMUX_INITIALIZER_UNLOCKED;

/*
 * Crash-safe copy of every gauge sample on microSD (the operator): a sweep
 * that hangs the device no longer loses its data. Each sample is appended to
 * /sdcard/GAUGE.CSV and the file closed again, so FAT stays consistent. Each
 * boot starts with a '# boot' line carrying esp_reset_reason(), which also
 * says how the previous run ended.
 */
static sdmmc_card_t *s_sd;

/*
 * T-5856: serializes SD card access with the button wait's GPIO wakeup
 * toggling (muse_board.c), working around an ESP-IDF 6.0.1 lock-order deadlock
 * between rtc_gpio_deinit() (rtc_spinlock, then s_io_mux_spinlock; reached from
 * the SDMMC driver's per-transaction bus-width setup on GPIO 12/13) and
 * io_mux_enable_lp_io_clock() (s_io_mux_spinlock, then rtc_spinlock; reached
 * from gpio_wakeup_disable). A mutex blocks instead of spinning, so the two
 * paths can no longer interleave across cores. Recursive, so nested SD helpers
 * are safe.
 */
static StaticSemaphore_t s_iomux_guard_buf;
static SemaphoreHandle_t s_iomux_guard;

static void __attribute__((constructor)) iomux_guard_init(void)
{
    s_iomux_guard = xSemaphoreCreateRecursiveMutexStatic(&s_iomux_guard_buf);
}

void muse_board_iomux_guard(bool take)
{
    if (!s_iomux_guard) return;
    if (take) {
        xSemaphoreTakeRecursive(s_iomux_guard, portMAX_DELAY);
    } else {
        xSemaphoreGiveRecursive(s_iomux_guard);
    }
}
static uint32_t s_boot_id;

static void muse_185b_sd_note_locked(const char *note);

/* T-6187: >ls, >rm.raw, >sd and >sd.format hold the SD on purpose; the
 * recorder's stall watchdog skips while this is non-zero (set by the console). */
volatile int g_muse_sd_maint;

void muse_185b_sd_note(const char *note)
{
    muse_board_iomux_guard(true);
    muse_185b_sd_note_locked(note);
    muse_board_iomux_guard(false);
}

static void muse_185b_sd_note_locked(const char *note)
{
    if (!s_sd) return;
    FILE *f = fopen("/sdcard/GAUGE.CSV", "a");
    if (!f) return;
    if (!s_boot_id) {
        s_boot_id = esp_random() | 1;
        fprintf(f, "# boot %08lx reset_reason %d\n", (unsigned long)s_boot_id, (int)esp_reset_reason());
    }
    fprintf(f, "# %08lx t=%lld %s\n", (unsigned long)s_boot_id,
            (long long)(esp_timer_get_time() / 1000000), note);
    fflush(f);
    fsync(fileno(f));
    fclose(f);
}

/* ">gauge.sd": print the last ~24 KB of /sdcard/GAUGE.CSV, prefixed "@gsd ". */
static void muse_185b_gauge_sd_dump_locked(void);

void muse_185b_gauge_sd_dump(void)
{
    muse_board_iomux_guard(true);
    muse_185b_gauge_sd_dump_locked();
    muse_board_iomux_guard(false);
}

static void muse_185b_gauge_sd_dump_locked(void)
{
    FILE *f = s_sd ? fopen("/sdcard/GAUGE.CSV", "r") : NULL;
    if (!f) {
        printf("@gsd none\n");
        return;
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, size > 24000 ? size - 24000 : 0, SEEK_SET);
    char line[128];
    if (size > 24000) fgets(line, sizeof(line), f);   /* skip the partial first line */
    int n = 0;
    while (fgets(line, sizeof(line), f)) {
        printf("@gsd %s", line);
        if ((++n & 63) == 0) vTaskDelay(pdMS_TO_TICKS(5));
    }
    fclose(f);
    printf("@gsd end %ld bytes\n", size);
}

/* ">gauge.notes": every '#' note line in the whole GAUGE.CSV (boot markers,
 * sweep steps, dsfloor results), which >gauge.sd's 24 KB tail can miss. */
void muse_185b_gauge_sd_notes(void)
{
    muse_board_iomux_guard(true);
    FILE *f = s_sd ? fopen("/sdcard/GAUGE.CSV", "r") : NULL;
    if (!f) {
        muse_board_iomux_guard(false);
        printf("@gsn none\n");
        return;
    }
    char line[160];
    int n = 0;
    while (fgets(line, sizeof(line), f)) {
        if (line[0] != '#') continue;
        printf("@gsn %s", line);
        if ((++n & 31) == 0) vTaskDelay(pdMS_TO_TICKS(5));
    }
    fclose(f);
    muse_board_iomux_guard(false);
    printf("@gsn end %d notes\n", n);
}

/* ">gauge.boot=<id>": the first 12 rows of one boot's samples in GAUGE.CSV,
 * then every 60th, to read the start of a run the 24 KB tail has lost. */
void muse_185b_gauge_sd_boot(const char *id)
{
    muse_board_iomux_guard(true);
    FILE *f = s_sd ? fopen("/sdcard/GAUGE.CSV", "r") : NULL;
    if (!f) {
        muse_board_iomux_guard(false);
        printf("@gsb none\n");
        return;
    }
    size_t idlen = strlen(id);
    char line[160];
    int n = 0, shown = 0;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, id, idlen) != 0 || line[idlen] != ',') continue;
        if (n < 12 || n % 60 == 0) {
            printf("@gsb %s", line);
            if ((++shown & 15) == 0) vTaskDelay(pdMS_TO_TICKS(5));
        }
        n++;
    }
    fclose(f);
    muse_board_iomux_guard(false);
    printf("@gsb end %d rows\n", n);
}

static void gauge_sd_append_locked(const char *line);

static void gauge_sd_append(const char *line)
{
    if (!s_sd) return;
    muse_board_iomux_guard(true);
    gauge_sd_append_locked(line);
    muse_board_iomux_guard(false);
}

static void gauge_sd_append_locked(const char *line)
{
    FILE *f = fopen("/sdcard/GAUGE.CSV", "a");
    if (!f) return;
    if (!s_boot_id) {
        s_boot_id = esp_random() | 1;
        fprintf(f, "# boot %08lx reset_reason %d sd_khz %d\n", (unsigned long)s_boot_id,
                (int)esp_reset_reason(), s_sd ? (int)s_sd->max_freq_khz : 0);
    }
    fprintf(f, "%08lx,%s\n", (unsigned long)s_boot_id, line);
    fflush(f);
    fsync(fileno(f));
    fclose(f);
}

#if CONFIG_ESP_TASK_WDT_EN
/*
 * T-5856 hang diagnostic (sdkconfig.hangdiag only: upstream ships both
 * watchdogs off, so the battery-capture hang never resets). An RTC watchdog,
 * which keeps counting when every CPU and interrupt is stuck, is fed from the
 * gauge path (the input task's power poll, about every second). If that poll
 * stops for ~60 s the chip resets and GAUGE.CSV's next '# boot' line carries
 * reset_reason 7 (WDT); 5 / 6 mean the interrupt / task watchdog fired first.
 * 9e6 RTC slow ticks is ~66 s at the S3's ~136 kHz RC_SLOW clock.
 */
#include "hal/wdt_hal.h"
static wdt_hal_context_t s_rwdt = RWDT_HAL_CONTEXT_DEFAULT();
static bool s_rwdt_on;

static void hang_rwdt_feed(void)
{
    wdt_hal_write_protect_disable(&s_rwdt);
    if (!s_rwdt_on) {
        wdt_hal_init(&s_rwdt, WDT_RWDT, 0, false);
        wdt_hal_config_stage(&s_rwdt, WDT_STAGE0, 9000000, WDT_STAGE_ACTION_RESET_SYSTEM);
        wdt_hal_enable(&s_rwdt);
        s_rwdt_on = true;
    }
    wdt_hal_feed(&s_rwdt);
    wdt_hal_write_protect_enable(&s_rwdt);
}
#endif

/*
 * RTC boot log (T-5856 hang bisect). One record per boot, updated on every
 * gauge sample, kept in RTC memory across software and watchdog resets (reset
 * on power-on). ">glog=off" stops the gauge's SD appends (also kept in RTC
 * memory), so a run can test whether that second SD writer matters while the
 * boot log still records each reboot's reason and how long the boot lasted.
 * ">gauge.rtc" prints it.
 */
#define RTCLOG_MAGIC 0x6A0C1000u
#define GLOG_OFF_MAGIC 0x6106FF00u
#define RTCLOG_N 48
typedef struct {
    uint32_t boot_id, last_t;
    int16_t last_ma;
    uint16_t samples, sd_khz;
    uint8_t reason, flags;
} rtc_boot_t;
static RTC_NOINIT_ATTR uint32_t s_rtclog_magic, s_rtclog_head, s_glog_off_magic;
static RTC_NOINIT_ATTR rtc_boot_t s_rtclog[RTCLOG_N];
static int s_rtclog_cur = -1;

static bool glog_off(void)
{
    return s_glog_off_magic == GLOG_OFF_MAGIC;
}

static void rtclog_note(uint32_t t, int16_t ma, uint8_t flags)
{
    if (s_rtclog_magic != RTCLOG_MAGIC) {
        memset(s_rtclog, 0, sizeof(s_rtclog));
        s_rtclog_head = 0;
        s_rtclog_magic = RTCLOG_MAGIC;
    }
    if (!s_boot_id) s_boot_id = esp_random() | 1;
    if (s_rtclog_cur < 0) {
        s_rtclog_cur = (int)(s_rtclog_head % RTCLOG_N);
        s_rtclog_head++;
        rtc_boot_t *b = &s_rtclog[s_rtclog_cur];
        memset(b, 0, sizeof(*b));
        b->boot_id = s_boot_id;
        b->reason = (uint8_t)esp_reset_reason();
    }
    rtc_boot_t *b = &s_rtclog[s_rtclog_cur];
    b->last_t = t;
    b->last_ma = ma;
    b->flags = flags | (glog_off() ? 0x80 : 0);
    b->sd_khz = s_sd ? (uint16_t)s_sd->max_freq_khz : 0;
    b->samples++;
}

void muse_185b_glog_set(bool off)
{
    s_glog_off_magic = off ? GLOG_OFF_MAGIC : 0;
    printf("@glog %s\n", off ? "off" : "on");
}

void muse_185b_gauge_rtc_dump(void)
{
    if (s_rtclog_magic != RTCLOG_MAGIC) {
        printf("@grtc empty\n");
        return;
    }
    uint32_t n = s_rtclog_head < RTCLOG_N ? s_rtclog_head : RTCLOG_N;
    printf("@grtc boots=%lu glog=%s (boot,reason,sd_khz,samples,last_t,last_ma,flags)\n",
           (unsigned long)s_rtclog_head, glog_off() ? "off" : "on");
    for (uint32_t i = s_rtclog_head - n; i < s_rtclog_head; i++) {
        const rtc_boot_t *b = &s_rtclog[i % RTCLOG_N];
        printf("@grtc %08lx,%u,%u,%u,%lu,%d,%02x\n", (unsigned long)b->boot_id, b->reason,
               b->sd_khz, b->samples, (unsigned long)b->last_t, b->last_ma, b->flags);
    }
}

/* T-5782 deep-sleep floor test (">dsfloor=<secs>"): once on battery for 30 s,
 * note the gauge's remaining capacity and voltage in RTC memory, hold the
 * backlight, amp and resets low, and deep-sleep the S3 (~10 uA) for <secs>.
 * On the next boot the drop in remaining mAh over the RTC-timed sleep gives
 * the average current of everything that is NOT the chip: regulators, the
 * panel in SLPIN, codecs in standby, mics, gauge, SD card. ">dsfloor" alone
 * prints the last result. The BQ27220 keeps integrating while the S3 sleeps;
 * its 1 mAh resolution means a 20 min sleep resolves about +-3 mA. */
#define DSFLOOR_MAGIC 0x05F1004Eu
static RTC_NOINIT_ATTR uint32_t s_ds_magic, s_ds_done_magic;
static RTC_NOINIT_ATTR uint64_t s_ds_t0_us;
static RTC_NOINIT_ATTR uint32_t s_ds_secs;
static RTC_NOINIT_ATTR uint16_t s_ds_rem0, s_ds_mv0, s_ds_rem1, s_ds_mv1;
static RTC_NOINIT_ATTR uint64_t s_ds_dt_us;
static int s_ds_arm_secs;
static bool s_ds_note_pending;
static int64_t s_ds_batt_since;

void muse_185b_dsfloor(int secs)
{
    if (secs > 0) {
        s_ds_arm_secs = secs;
        s_ds_batt_since = 0;
        printf("@dsfloor armed %d s: unplug USB; it sleeps 30 s after\n", secs);
        return;
    }
    if (s_ds_done_magic != DSFLOOR_MAGIC) {
        printf("@dsfloor no result\n");
        return;
    }
    double h = (double)s_ds_dt_us / 3.6e9;
    int drop = (int)s_ds_rem0 - (int)s_ds_rem1;
    printf("@dsfloor slept %.0f s (asked %lu) rem %u->%u mAh (%d) mV %u->%u avg %.1f mA\n",
           (double)s_ds_dt_us / 1e6, (unsigned long)s_ds_secs, s_ds_rem0, s_ds_rem1, drop,
           s_ds_mv0, s_ds_mv1, h > 0 ? drop / h : 0.0);
}

static void dsfloor_wake_check(void)
{
    if (s_ds_magic != DSFLOOR_MAGIC) return;
    s_ds_magic = 0;
    uint16_t rem = 0, mv = 0;
    gauge_word(0x10, &rem);
    gauge_word(0x08, &mv);
    s_ds_rem1 = rem;
    s_ds_mv1 = mv;
    s_ds_dt_us = esp_rtc_get_time_us() - s_ds_t0_us;
    s_ds_done_magic = DSFLOOR_MAGIC;
    gpio_hold_dis(LCD_BL);
    gpio_hold_dis(PA_EN);
    gpio_deep_sleep_hold_dis();
    char note[128];
    double h = (double)s_ds_dt_us / 3.6e9;
    int drop = (int)s_ds_rem0 - (int)rem;
    snprintf(note, sizeof(note), "dsfloor slept %.0f s rem %u->%u mV %u->%u avg %.1f mA",
             (double)s_ds_dt_us / 1e6, s_ds_rem0, rem, s_ds_mv0, mv, h > 0 ? drop / h : 0.0);
    ESP_LOGI(TAG, "%s", note);
    s_ds_note_pending = true;   /* the SD usually isn't mounted this early */
}

static void dsfloor_note_flush(void)
{
    if (!s_ds_note_pending || !s_sd || s_ds_done_magic != DSFLOOR_MAGIC) return;
    s_ds_note_pending = false;
    char note[128];
    double h = (double)s_ds_dt_us / 3.6e9;
    int drop = (int)s_ds_rem0 - (int)s_ds_rem1;
    snprintf(note, sizeof(note), "dsfloor slept %.0f s rem %u->%u mV %u->%u avg %.1f mA",
             (double)s_ds_dt_us / 1e6, s_ds_rem0, s_ds_rem1, s_ds_mv0, s_ds_mv1, h > 0 ? drop / h : 0.0);
    muse_185b_sd_note(note);
}

static void dssweep_poll(bool usb);
static void dssweep_wake_check(void);
static void gauge_cap_restore_tick(int64_t now_us);

static void dsfloor_poll(bool usb)
{
    dsfloor_note_flush();
    dssweep_poll(usb);
    if (s_ds_arm_secs <= 0) return;
    if (usb) { s_ds_batt_since = 0; return; }
    int64_t now = esp_timer_get_time();
    if (!s_ds_batt_since) { s_ds_batt_since = now; return; }
    if (now - s_ds_batt_since < 30LL * 1000000) return;
    uint16_t rem = 0, mv = 0;
    if (gauge_word(0x10, &rem) != ESP_OK || gauge_word(0x08, &mv) != ESP_OK) return;
    s_ds_rem0 = rem;
    s_ds_mv0 = mv;
    s_ds_secs = (uint32_t)s_ds_arm_secs;
    s_ds_arm_secs = 0;
    char note[96];
    snprintf(note, sizeof(note), "dsfloor sleeping %lu s rem %u mV %u", (unsigned long)s_ds_secs, rem, mv);
    muse_185b_sd_note(note);
    /* Backlight and amp off and held through deep sleep; panel already in SLPIN. */
    /* LCD_BL is routed to LEDC: take it back as a plain GPIO output first. */
    esp_rom_gpio_connect_out_signal(LCD_BL, SIG_GPIO_OUT_IDX, false, false);
    gpio_set_direction(LCD_BL, GPIO_MODE_OUTPUT);
    gpio_set_level(LCD_BL, 0);
    gpio_set_level(PA_EN, 0);
    gpio_hold_en(LCD_BL);
    gpio_hold_en(PA_EN);
    gpio_deep_sleep_hold_en();
    s_ds_t0_us = esp_rtc_get_time_us();
    s_ds_magic = DSFLOOR_MAGIC;
    esp_sleep_enable_timer_wakeup((uint64_t)s_ds_secs * 1000000ULL);
    esp_deep_sleep_start();
}

static void gauge_sample(uint16_t mv, uint16_t soc, uint16_t current, bool usb)
{
#if CONFIG_ESP_TASK_WDT_EN
    hang_rwdt_feed();
#endif
    dsfloor_poll(usb);
    int64_t now = esp_timer_get_time();
    if (now - s_glast_us < GAUGE_PERIOD_US) return;
    s_glast_us = now;
    gauge_cap_restore_tick(now);   /* T-6232: every sample, gated on INITCOMP, retried */
    if (!s_gring) {
        s_gring = heap_caps_calloc(GAUGE_RING, sizeof(*s_gring), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        muse_185b_sleep_stats_init();
        dsfloor_wake_check();
        dssweep_wake_check();
        if (!s_gring) return;
        if (gauge_word(0x3c, &s_design_mah) == ESP_OK) {
            ESP_LOGI(TAG, "gauge: design capacity %u mAh", s_design_mah);
        }
    }
    uint16_t avg = 0, rem = 0, full = 0;
    if (gauge_word(0x14, &avg) != ESP_OK || gauge_word(0x10, &rem) != ESP_OK ||
        gauge_word(0x12, &full) != ESP_OK) {
        return;
    }
    gauge_sample_t g = {
        .t_s = (uint32_t)(now / 1000000),
        .cur_ma = (int16_t)current,
        .avg_ma = (int16_t)avg,
        .mv = mv,
        .rem_mah = rem,
        .full_mah = full,
        .soc = soc > 100 ? 100 : (uint8_t)soc,
        .flags = (usb ? GAUGE_USB : 0) | (muse_state_asleep() ? GAUGE_ASLEEP : 0) |
                 (muse_wifi_connected() ? GAUGE_WIFI : 0),
        .cfg = g_mote_power_cfg,
    };
    char line[96];
    snprintf(line, sizeof(line), "%lu,%d,%d,%u,%u,%u,%u,%d,%d,%d,%d", (unsigned long)g.t_s,
             g.cur_ma, g.avg_ma, g.mv, g.soc, g.rem_mah, g.full_mah, !!(g.flags & GAUGE_USB),
             !!(g.flags & GAUGE_ASLEEP), !!(g.flags & GAUGE_WIFI), g.cfg == 255 ? -1 : g.cfg);
    rtclog_note(g.t_s, g.cur_ma, g.flags);
    if (!glog_off()) gauge_sd_append(line);
    portENTER_CRITICAL(&s_gmux);
    s_gring[(s_ghead + s_gcount) % GAUGE_RING] = g;
    if (s_gcount < GAUGE_RING) s_gcount++;
    else s_ghead = (s_ghead + 1) % GAUGE_RING;
    portEXIT_CRITICAL(&s_gmux);
}

/* ">gauge": print the ring as CSV, oldest first (">gauge.reset" also clears). */
void muse_185b_gauge_dump(bool reset)
{
    size_t n = 0;
    portENTER_CRITICAL(&s_gmux);
    n = s_gcount;
    portEXIT_CRITICAL(&s_gmux);
    printf("@gauge design_mah=%u samples=%u period_s=%d\n", s_design_mah, (unsigned)n,
           GAUGE_PERIOD_US / 1000000);
    printf("@gauge t_s,cur_ma,avg_ma,mv,soc,rem_mah,full_mah,usb,asleep,wifi,cfg\n");
    for (size_t i = 0; i < n && s_gring; i++) {
        gauge_sample_t g;
        portENTER_CRITICAL(&s_gmux);
        g = s_gring[(s_ghead + i) % GAUGE_RING];
        portEXIT_CRITICAL(&s_gmux);
        printf("@gauge %lu,%d,%d,%u,%u,%u,%u,%d,%d,%d,%d\n", (unsigned long)g.t_s, g.cur_ma, g.avg_ma,
               g.mv, g.soc, g.rem_mah, g.full_mah, !!(g.flags & GAUGE_USB),
               !!(g.flags & GAUGE_ASLEEP), !!(g.flags & GAUGE_WIFI), g.cfg == 255 ? -1 : g.cfg);
        if ((i & 63) == 63) vTaskDelay(pdMS_TO_TICKS(5));   /* let the USB FIFO drain */
    }
    printf("@gauge end\n");
    if (reset) {
        portENTER_CRITICAL(&s_gmux);
        s_ghead = s_gcount = 0;
        portEXIT_CRITICAL(&s_gmux);
    }
}

/*
 * microSD (T-5856 step 1): 4-bit SDMMC on CLK 15, CMD 14, D0 16, D1 17, D2 12,
 * D3 13. Mounted read-write at /sdcard from a one-shot task after boot, never
 * formatted (a card that won't mount is left alone). ">sd" reports the card
 * and runs a 1 MiB write/read check in a temporary file it deletes.
 */
#define SD_MOUNT "/sdcard"
#define SD_BENCH_FILE SD_MOUNT "/motebnch.bin"
#define SD_BENCH_BYTES (1024 * 1024)
#define SD_BLOCK 4096

/*
 * ">sdclk=<kHz>" (T-5856 hang bisect): the SDMMC clock used at the next mount,
 * kept in RTC memory across software and watchdog resets (not power-on).
 * ">sdclk=0" returns to the driver default. Applying it reboots the Mote.
 */
#define SDCLK_MAGIC 0x5DC1C000u
static RTC_NOINIT_ATTR uint32_t s_sdclk_magic, s_sdclk_khz;

static bool sdclk_override(uint32_t *khz)
{
    if (s_sdclk_magic != SDCLK_MAGIC || s_sdclk_khz < 400 || s_sdclk_khz > 40000) return false;
    *khz = s_sdclk_khz;
    return true;
}

void muse_185b_sdclk_set(const char *arg)
{
    unsigned long khz = strtoul(arg, NULL, 10);
    if (khz == 0) {
        s_sdclk_magic = 0;
        printf("@sdclk default (rebooting)\n");
    } else if (khz < 400 || khz > 40000) {
        printf("@sdclk refused: %lu kHz is outside 400-40000\n", khz);
        return;
    } else {
        s_sdclk_khz = (uint32_t)khz;
        s_sdclk_magic = SDCLK_MAGIC;
        printf("@sdclk %lu kHz (rebooting)\n", khz);
    }
    fflush(stdout);
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
}

static void sd_mount_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(3000));   /* let Wi-Fi and audio claim RAM first */
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    slot.clk = GPIO_NUM_15;
    slot.cmd = GPIO_NUM_14;
    slot.d0 = GPIO_NUM_16;
    slot.d1 = GPIO_NUM_17;
    slot.d2 = GPIO_NUM_12;
    slot.d3 = GPIO_NUM_13;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    uint32_t sdclk_khz;
    if (sdclk_override(&sdclk_khz)) host.max_freq_khz = (int)sdclk_khz;
    const esp_vfs_fat_mount_config_t mount = {
        .format_if_mount_failed = false,
        .max_files = 2,
        .allocation_unit_size = 16 * 1024,
    };
    /* T-6187: the mount used to be one attempt at boot. A card left
     * mid-transaction by a reset (it is not power-cycled by EN) can fail that
     * attempt, and the Mote then recorded nothing until the next reboot.
     * Retry: every 30 s for the first 10 minutes, then every 5 minutes. */
    esp_err_t first_err = ESP_OK;
    int64_t first_fail_us = 0;
    for (unsigned attempt = 1;; attempt++) {
        muse_board_iomux_guard(true);   /* T-5856: mount runs SD transactions too */
        esp_err_t err = esp_vfs_fat_sdmmc_mount(SD_MOUNT, &host, &slot, &mount, &s_sd);
        muse_board_iomux_guard(false);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "sd: mounted %s, %llu MB, %s, %u kHz (attempt %u)", s_sd->cid.name,
                     (unsigned long long)s_sd->csd.capacity * s_sd->csd.sector_size / (1024 * 1024),
                     s_sd->is_mmc ? "MMC" : (s_sd->ocr & (1 << 30)) ? "SDHC/SDXC" : "SDSC",
                     (unsigned)s_sd->max_freq_khz, attempt);
            if (attempt > 1) {
                /* T-6890: the failed attempts had no card to write to; record them now. */
                char note[96];
                snprintf(note, sizeof(note), "sd mounted on attempt %u after %lld s of failures (first: %s)",
                         attempt, (long long)((esp_timer_get_time() - first_fail_us) / 1000000),
                         esp_err_to_name(first_err));
                muse_185b_sd_note(note);
            }
            break;
        }
        s_sd = NULL;
        if (attempt == 1) {
            first_err = err;
            first_fail_us = esp_timer_get_time();
        }
        ESP_LOGW(TAG, "sd: not mounted (%s), attempt %u; no card, or not FAT; retrying",
                 esp_err_to_name(err), attempt);
        printf("@sdmount fail attempt=%u err=%s\n", attempt, esp_err_to_name(err));
        vTaskDelay(pdMS_TO_TICKS(attempt < 20 ? 30000 : 300000));
    }
    /* A caps-allocated task can't free its own stack; park (4 KiB of PSRAM). */
    for (;;) vTaskDelay(portMAX_DELAY);
}

/* T-5856 power sweep helpers (experiment only; nothing restores them until reboot). */
/* DO NOT USE on the 1.85B: CST816 deep sleep wedged the shared I2C bus
 * (gauge, codecs) and hung the device (sweep 4b, 2026-11-02). Kept so the
 * finding stays next to the code. */
void muse_185b_touch_deep_sleep(void)
{
    uint8_t v = 0x03;   /* CST816S register 0xE5: enter deep sleep (reset wakes it) */
    esp_err_t err = s_tp_io ? esp_lcd_panel_io_tx_param(s_tp_io, 0xE5, &v, 1) : ESP_ERR_INVALID_STATE;
    ESP_LOGI(TAG, "touch deep sleep: %s", esp_err_to_name(err));
}

/* Raw register write to an I2C codec (7-bit address) on the shared bus. */
static esp_err_t codec_reg(uint8_t addr7, uint8_t reg, uint8_t val)
{
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr7,
        .scl_speed_hz = 100000,
    };
    i2c_master_dev_handle_t dev;
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(s_i2c, &cfg, &dev), TAG, "codec dev");
    uint8_t buf[2] = {reg, val};
    esp_err_t err = i2c_master_transmit(dev, buf, sizeof(buf), 100);
    i2c_master_bus_rm_device(dev);
    return err;
}

/*
 * T-5856 power bisect: power down ES7210 MIC2/MIC3/MIC4 (PGA, ADC and the
 * MIC3/4 pair; MIC1 keeps its pair register 0x4B on), the per-channel and pair
 * registers the esp_codec_dev es7210 driver itself uses (0x08 on, 0xff off).
 * Capture only records MIC1; MIC3 is the AEC reference, which capture skips.
 */
esp_err_t muse_185b_es7210_mic1_only(void)
{
    esp_err_t err = codec_reg(0x40, 0x48, 0xff);    /* MIC2 power */
    err |= codec_reg(0x40, 0x49, 0xff);             /* MIC3 power */
    err |= codec_reg(0x40, 0x4A, 0xff);             /* MIC4 power */
    err |= codec_reg(0x40, 0x4C, 0xff);             /* MIC3/4 pair */
    return err;
}

/*
 * T-5856 power bisect (the operator: isolate the mic's own cost): power the
 * whole ES7210 down, all four channels, both pair registers and the chip
 * power-down register, the driver's own close sequence. I2S, the CPU and the
 * recorder keep running (on silence), so the drop at this step is the mic
 * chip itself. A reboot restores it.
 */
esp_err_t muse_185b_es7210_off(void)
{
    static const uint8_t regs[] = {0x47, 0x48, 0x49, 0x4A, 0x4B, 0x4C};
    esp_err_t err = ESP_OK;
    for (size_t i = 0; i < sizeof(regs); i++) err |= codec_reg(0x40, regs[i], 0xff);
    err |= codec_reg(0x40, 0x06, 0x07);
    return err;
}

/*
 * T-5856 power bisect: amp off, then the ES8311 suspend sequence from the
 * esp_codec_dev es8311 driver (DAC/ADC off, analog and clocks down). Nothing
 * plays while capturing asleep; a reboot (or a codec reopen) restores it.
 */
esp_err_t muse_185b_es8311_suspend(void)
{
    gpio_set_level(PA_EN, 0);
    static const uint8_t seq[][2] = {
        {0x32, 0x00}, {0x17, 0x00}, {0x0E, 0xFF}, {0x12, 0x02}, {0x14, 0x00},
        {0x0D, 0xFA}, {0x15, 0x00}, {0x02, 0x10}, {0x00, 0x00}, {0x00, 0x1F},
        {0x01, 0x30}, {0x01, 0x00}, {0x45, 0x00}, {0x0D, 0xFC}, {0x02, 0x00},
    };
    esp_err_t err = ESP_OK;
    for (size_t i = 0; i < sizeof(seq) / sizeof(seq[0]); i++) err |= codec_reg(0x18, seq[i][0], seq[i][1]);
    return err;
}

/* Raw register read from an I2C codec (7-bit address) on the shared bus. */
static esp_err_t codec_rd(uint8_t addr7, uint8_t reg, uint8_t *val)
{
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr7,
        .scl_speed_hz = 100000,
    };
    i2c_master_dev_handle_t dev;
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(s_i2c, &cfg, &dev), TAG, "codec dev");
    esp_err_t err = i2c_master_transmit_receive(dev, &reg, 1, val, 1, 100);
    i2c_master_bus_rm_device(dev);
    return err;
}

/*
 * T-5856 slim capture path. Sweep 6 (2026-11-03) put about 22 mA on the three
 * unused ES7210 channels and about 35 mA on the idle ES8311 + amp, so capture
 * keeps only MIC1 and MIC2 powered and the speaker side suspended while
 * nothing plays.
 * muse_audio.c drives these under its own lock: every speaker write wakes the
 * full path first, and capture re-slims after a quiet spell.
 *
 * The ES8311 suspend sequence (the driver's own) also zeroes the DAC volume
 * (0x32) and rewrites the clock registers (0x01/0x02) that the driver only
 * sets on open, so slim snapshots every register it touches and wake writes
 * them back in the driver's es8311_start order, amp last.
 */
static const uint8_t s_es8311_saved_regs[] = {
    0x00, 0x01, 0x02, 0x17, 0x0E, 0x12, 0x14, 0x0D, 0x15, 0x45, 0x32,
};
static uint8_t s_es8311_saved[sizeof(s_es8311_saved_regs)];
static bool s_codec_slim;
/* The amp measured quiet at 50 ms and full at 100 ms after its enable
 * (2026-11-03); 150 ms leaves margin. Only the first sound after 3 s quiet
 * in Capture pays it. */
static uint32_t s_wake_settle_ms = 150;   /* >wake.ms=N (T-5856 bench) */

void muse_185b_codec_wake_settle(uint32_t ms)
{
    s_wake_settle_ms = ms > 2000 ? 2000 : ms;
    printf("@wake.ms %lu\n", (unsigned long)s_wake_settle_ms);
}

bool muse_185b_codec_is_slim(void)
{
    return s_codec_slim;
}

/* The driver reopened (or closed) the codecs: its init owns them again. */
void muse_185b_codec_slim_forget(void)
{
    s_codec_slim = false;
}

esp_err_t muse_185b_codec_slim(void)
{
    if (s_codec_slim) return ESP_OK;
    esp_err_t err = ESP_OK;
    for (size_t i = 0; i < sizeof(s_es8311_saved_regs) && err == ESP_OK; i++) {
        err = codec_rd(0x18, s_es8311_saved_regs[i], &s_es8311_saved[i]);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "slim: es8311 snapshot failed (%s); staying full", esp_err_to_name(err));
        return err;
    }
    /* MIC3 (the AEC reference) and MIC4 down, and their pair register; MIC4
     * was never selected but the driver powers its channel anyway. MIC1 and
     * MIC2 stay on: capture records both, for beamforming (the operator). */
    err = codec_reg(0x40, 0x49, 0xff);    /* MIC3 */
    err |= codec_reg(0x40, 0x4A, 0xff);   /* MIC4 */
    err |= codec_reg(0x40, 0x4C, 0xff);   /* MIC3/4 pair */
    err |= muse_185b_es8311_suspend();   /* amp off first, then the codec */
    s_codec_slim = true;                 /* partly applied still needs a wake */
    if (err != ESP_OK) ESP_LOGW(TAG, "slim: codec writes reported an error");
    ESP_LOGI(TAG, "slim capture: MIC1+MIC2 only, speaker codec suspended");
    return err;
}

esp_err_t muse_185b_codec_wake(void)
{
    if (!s_codec_slim) return ESP_OK;
    esp_err_t err = ESP_OK;
    for (size_t i = 0; i < sizeof(s_es8311_saved_regs); i++) {
        err |= codec_reg(0x18, s_es8311_saved_regs[i], s_es8311_saved[i]);
    }
    /* Driver power-on values (es7210 open): channel 0x08, pair 0x00. */
    err |= codec_reg(0x40, 0x49, 0x08);   /* MIC3, the AEC reference */
    err |= codec_reg(0x40, 0x4C, 0x00);   /* MIC3/4 pair */
    /* The amp needs time to start after its enable: a chirp played straight
     * after a wake measured ~18 dB quieter than an immediate second one, and
     * holding the writer with the amp still off did not help (2026-11-03).
     * Amp on after the codec (the driver's order), then hold the writer. */
    gpio_set_level(PA_EN, 1);
    if (s_wake_settle_ms) vTaskDelay(pdMS_TO_TICKS(s_wake_settle_ms));
    s_codec_slim = false;
    if (err != ESP_OK) ESP_LOGW(TAG, "slim wake: codec writes reported an error");
    ESP_LOGI(TAG, "slim capture: full codec path restored");
    return err;
}

/*
 * ">gpioscan=N" (the operator): is the physical PWR button visible to the
 * MCU at all? For N seconds, sample every unused pad (6, 7, 8, 43, 44) under a
 * pull-up and then a pull-down, alternating every 20 ms: a floating pad follows
 * the pull, a pad some circuit drives does not, so a press shows up as a pad
 * changing between "floating" and "driven high/low". Every pad the firmware
 * already reads as an input is diffed passively too. Runs in its own task;
 * pad reconfiguration is under the io-mux guard (gpio_reset_pin on RTC pads
 * is the T-5856 deadlock path). Prints events, then a summary.
 */
#include "soc/gpio_reg.h"
static const int s_scan_pins[] = { 6, 7, 8, 43, 44 };
#define SCAN_N (sizeof(s_scan_pins) / sizeof(s_scan_pins[0]))

static char scan_state(int up, int down)   /* level under pull-up / pull-down */
{
    return up && !down ? 'f' : up ? 'H' : !down ? 'L' : '?';
}

static void gpioscan_task(void *arg)
{
    int secs = (int)(intptr_t)arg;
    uint64_t mask = 0;
    for (size_t i = 0; i < SCAN_N; i++) mask |= 1ULL << s_scan_pins[i];
    muse_board_iomux_guard(true);
    gpio_config_t cfg = { .pin_bit_mask = mask, .mode = GPIO_MODE_INPUT };
    gpio_config(&cfg);
    muse_board_iomux_guard(false);
    char prev[SCAN_N], base[SCAN_N];
    unsigned changes[SCAN_N] = { 0 };
    uint64_t in_prev = 0, in_toggled = 0;
    unsigned in_events = 0;
    int64_t end = esp_timer_get_time() + (int64_t)secs * 1000000;
    bool first = true;
    printf("@gpioscan start %d s: pads 6 7 8 43 44 (f floating, H/L driven), plus passive input diff\n", secs);
    while (esp_timer_get_time() < end) {
        int up[SCAN_N], down[SCAN_N];
        for (size_t i = 0; i < SCAN_N; i++) { gpio_pullup_en(s_scan_pins[i]); gpio_pulldown_dis(s_scan_pins[i]); }
        vTaskDelay(pdMS_TO_TICKS(10));
        for (size_t i = 0; i < SCAN_N; i++) up[i] = gpio_get_level(s_scan_pins[i]);
        for (size_t i = 0; i < SCAN_N; i++) { gpio_pullup_dis(s_scan_pins[i]); gpio_pulldown_en(s_scan_pins[i]); }
        vTaskDelay(pdMS_TO_TICKS(10));
        for (size_t i = 0; i < SCAN_N; i++) down[i] = gpio_get_level(s_scan_pins[i]);
        uint64_t in = (uint64_t)REG_READ(GPIO_IN_REG) | ((uint64_t)REG_READ(GPIO_IN1_REG) << 32);
        in &= ~mask;
        int64_t ms = esp_timer_get_time() / 1000;
        for (size_t i = 0; i < SCAN_N; i++) {
            char st = scan_state(up[i], down[i]);
            if (first) base[i] = prev[i] = st;
            else if (st != prev[i]) {
                changes[i]++;
                printf("@gpioscan t=%lld pad %d %c -> %c\n", ms, s_scan_pins[i], prev[i], st);
                prev[i] = st;
            }
        }
        if (!first && in != in_prev) {
            uint64_t d = in ^ in_prev;
            in_toggled |= d;
            if (in_events++ < 40) {
                for (int b = 0; b < 49; b++) {
                    if (d >> b & 1) printf("@gpioscan t=%lld in %d -> %d\n", ms, b, (int)(in >> b & 1));
                }
            }
        }
        in_prev = in;
        first = false;
    }
    muse_board_iomux_guard(true);
    for (size_t i = 0; i < SCAN_N; i++) gpio_reset_pin(s_scan_pins[i]);
    muse_board_iomux_guard(false);
    printf("@gpioscan done:");
    for (size_t i = 0; i < SCAN_N; i++) printf(" %d:%c/%u", s_scan_pins[i], base[i], changes[i]);
    printf(" | inputs toggled:");
    for (int b = 0; b < 49; b++) if (in_toggled >> b & 1) printf(" %d", b);
    printf(" (%u events)\n", in_events);
    vTaskDelete(NULL);
}

void muse_185b_gpioscan(int secs)
{
    if (secs < 1) secs = 1;
    if (secs > 120) secs = 120;
    if (xTaskCreate(gpioscan_task, "gpioscan", 4096, (void *)(intptr_t)secs, 3, NULL) != pdPASS) {
        printf("@gpioscan no task\n");
    }
}

void muse_185b_imu_power_down(void)
{
    i2c_master_dev_handle_t imu;
    const i2c_device_config_t cfg = { .device_address = 0x6B, .scl_speed_hz = 400000 };
    if (i2c_master_bus_add_device(s_i2c, &cfg, &imu) != ESP_OK) {
        ESP_LOGW(TAG, "imu: no device handle");
        return;
    }
    uint8_t reg = 0x00, who = 0, ctrl1 = 0, ctrl7 = 0;
    esp_err_t err = i2c_master_transmit_receive(imu, &reg, 1, &who, 1, 100);
    reg = 0x02;
    if (err == ESP_OK) err = i2c_master_transmit_receive(imu, &reg, 1, &ctrl1, 1, 100);
    reg = 0x08;
    if (err == ESP_OK) err = i2c_master_transmit_receive(imu, &reg, 1, &ctrl7, 1, 100);
    ESP_LOGI(TAG, "imu QMI8658: who 0x%02x (want 0x05), CTRL1 0x%02x, CTRL7 0x%02x (%s)",
             who, ctrl1, ctrl7, esp_err_to_name(err));
    if (err == ESP_OK && who == 0x05) {
        const uint8_t off7[2] = { 0x08, 0x00 };                   /* accel + gyro disabled */
        const uint8_t off1[2] = { 0x02, (uint8_t)(ctrl1 | 0x01) }; /* sensorDisable: osc off */
        err = i2c_master_transmit(imu, off7, 2, 100);
        if (err == ESP_OK) err = i2c_master_transmit(imu, off1, 2, 100);
        ESP_LOGI(TAG, "imu power down: %s", esp_err_to_name(err));
    }
    i2c_master_bus_rm_device(imu);
}

/* T-5782 bench: hold the CST816 in reset (on) or let it boot again (off).
 * Experiment only: touch, and any touch-to-wake, is dead while held. The
 * deep-sleep command wedged the shared I2C bus (sweep 4b); reset needs no
 * I2C at all, so it is the safer way to measure what the touch chip costs. */
void muse_185b_touch_reset_hold(bool hold)
{
    esp_err_t err = gpio_set_level(TOUCH_RST, hold ? 0 : 1);
    printf("@touch.rst %s (%s)\n", hold ? "held" : "released", esp_err_to_name(err));
}

bool muse_185b_sd_mounted(void)
{
    return s_sd != NULL;
}

static void muse_185b_sd_bench_locked(void);

/* Free bytes on the card's FAT volume, 0 if unknown (the recorder's floor check). */
uint64_t muse_185b_sd_free_bytes(void)
{
    uint64_t total = 0, freeb = 0;
    if (!s_sd) return 0;
    muse_board_iomux_guard(true);
    esp_err_t err = esp_vfs_fat_info(SD_MOUNT, &total, &freeb);
    muse_board_iomux_guard(false);
    return err == ESP_OK ? freeb : 0;
}

/* T-6187: the same query, but the error is reported instead of folded into 0,
 * so the recorder can tell "card full" from "free space unknown". */
esp_err_t muse_185b_sd_free_bytes_ex(uint64_t *out)
{
    uint64_t total = 0, freeb = 0;
    if (!s_sd) return ESP_ERR_INVALID_STATE;
    muse_board_iomux_guard(true);
    esp_err_t err = esp_vfs_fat_info(SD_MOUNT, &total, &freeb);
    muse_board_iomux_guard(false);
    if (err == ESP_OK && out) *out = freeb;
    return err;
}

/*
 * ">sd.format=wipe" (the operator's OK): repartition the whole card as a
 * single FAT partition and format it, so the Mote gets all of it rather than an
 * old 504 MB Raspberry Pi boot partition. Destroys everything on the card.
 * esp_vfs_fat_format_drive() alone only reformats the existing partition
 * (FF_MULTI_PARTITION), hence the explicit fdisk first.
 */
typedef LBA_t mote_drive_divide_t[4];
extern esp_err_t esp_vfs_fat_partition_drive(uint8_t pdrv, const mote_drive_divide_t drive_divide);

void muse_185b_sd_format_wipe(void)
{
    if (!s_sd) {
        printf("@format not mounted\n");
        return;
    }
    muse_board_iomux_guard(true);
    BYTE pdrv = ff_diskio_get_pdrv_card(s_sd);
    char drv[3] = {(char)('0' + pdrv), ':', 0};
    esp_err_t err = ESP_FAIL;
    if (pdrv != 0xff && f_mount(NULL, drv, 0) == FR_OK) {
        const mote_drive_divide_t whole = {100, 0, 0, 0};
        err = esp_vfs_fat_partition_drive(pdrv, whole);
        if (err == ESP_OK) err = esp_vfs_fat_sdcard_format(SD_MOUNT, s_sd);
    }
    uint64_t total = 0, freeb = 0;
    if (err == ESP_OK) esp_vfs_fat_info(SD_MOUNT, &total, &freeb);
    muse_board_iomux_guard(false);
    printf("@format %s total_kb=%llu free_kb=%llu\n", err == ESP_OK ? "ok" : esp_err_to_name(err),
           (unsigned long long)(total / 1024), (unsigned long long)(freeb / 1024));
}

/* ">rm.raw": delete every capture recording (S*.RAW stereo, C*.RAW older mono), keeping GAUGE.CSV. */
void muse_185b_sd_rm_raw(void)
{
    if (!s_sd) {
        printf("@rm not mounted\n");
        return;
    }
    unsigned n = 0, failed = 0;
    muse_board_iomux_guard(true);
    DIR *d = opendir(SD_MOUNT);
    if (d) {
        struct dirent *e;
        char path[300];
        while ((e = readdir(d)) != NULL) {
            size_t len = strlen(e->d_name);
            if ((e->d_name[0] != 'C' && e->d_name[0] != 'S') || len < 5 || strcasecmp(e->d_name + len - 4, ".RAW") != 0) continue;
            snprintf(path, sizeof(path), SD_MOUNT "/%s", e->d_name);
            if (remove(path) == 0) n++;
            else failed++;
        }
        closedir(d);
    }
    muse_board_iomux_guard(false);
    printf("@rm removed %u recordings, %u failed\n", n, failed);
}

/* ">ls": every file on the card with its size, under the io-mux guard (T-5856). */
void muse_185b_sd_ls(void)
{
    if (!s_sd) {
        printf("@ls not mounted\n");
        return;
    }
    muse_board_iomux_guard(true);
    DIR *d = opendir(SD_MOUNT);
    unsigned long long total = 0;
    unsigned n = 0;
    if (d) {
        struct dirent *e;
        char path[300];
        while ((e = readdir(d)) != NULL) {
            struct stat st;
            snprintf(path, sizeof(path), SD_MOUNT "/%s", e->d_name);
            if (stat(path, &st) == 0) {
                printf("@ls %s %ld\n", e->d_name, (long)st.st_size);
                total += (unsigned long long)st.st_size;
                n++;
            }
        }
        closedir(d);
    }
    muse_board_iomux_guard(false);
    printf("@ls end %u files %llu bytes\n", n, total);
}

/* ">records": read back the small RTC metadata index without removing the card. */
void muse_185b_records_dump(void)
{
    if (!s_sd) {
        printf("@records not mounted\n");
        return;
    }
    muse_board_iomux_guard(true);
    FILE *f = fopen(SD_MOUNT "/RECORDS.CSV", "r");
    if (!f) {
        muse_board_iomux_guard(false);
        printf("@records missing\n");
        return;
    }
    char line[96];
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = 0;
        printf("@records %s\n", line);
    }
    fclose(f);
    muse_board_iomux_guard(false);
    printf("@records end\n");
}

void muse_185b_sd_bench(void)
{
    muse_board_iomux_guard(true);
    muse_185b_sd_bench_locked();
    muse_board_iomux_guard(false);
}

static void muse_185b_sd_bench_locked(void)
{
    if (!s_sd) {
        printf("@sd {\"mounted\":false}\n");
        return;
    }
    uint8_t *buf = heap_caps_malloc(SD_BLOCK, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!buf) {
        printf("@sd {\"mounted\":true,\"error\":\"no DMA buffer\"}\n");
        return;
    }
    for (int i = 0; i < SD_BLOCK; i++) buf[i] = (uint8_t)(i * 7 + 3);
    uint64_t free_kb = 0, total_kb = 0;
    uint64_t total = 0, freeb = 0;
    if (esp_vfs_fat_info(SD_MOUNT, &total, &freeb) == ESP_OK) {
        total_kb = total / 1024;
        free_kb = freeb / 1024;
    }
    int64_t t0 = esp_timer_get_time();
    FILE *f = fopen(SD_BENCH_FILE, "wb");
    size_t wrote = 0;
    if (f) {
        while (wrote < SD_BENCH_BYTES && fwrite(buf, 1, SD_BLOCK, f) == SD_BLOCK) wrote += SD_BLOCK;
        fclose(f);
    }
    int64_t t1 = esp_timer_get_time();
    size_t read = 0, bad = 0;
    f = fopen(SD_BENCH_FILE, "rb");
    if (f) {
        while (fread(buf, 1, SD_BLOCK, f) == SD_BLOCK) {
            for (int i = 0; i < SD_BLOCK; i++) bad += buf[i] != (uint8_t)(i * 7 + 3);
            read += SD_BLOCK;
        }
        fclose(f);
    }
    int64_t t2 = esp_timer_get_time();
    remove(SD_BENCH_FILE);
    free(buf);
    printf("@sd {\"mounted\":true,\"name\":\"%s\",\"total_kb\":%llu,\"free_kb\":%llu,"
           "\"wrote\":%u,\"write_kbps\":%.0f,\"read\":%u,\"read_kbps\":%.0f,\"bad\":%u}\n",
           s_sd->cid.name, (unsigned long long)total_kb, (unsigned long long)free_kb,
           (unsigned)wrote, wrote ? wrote / 1024.0 / ((t1 - t0) / 1e6) : 0.0,
           (unsigned)read, read ? read / 1024.0 / ((t2 - t1) / 1e6) : 0.0, (unsigned)bad);
}

/*
 * T-6396: external power without a VBUS-sense net. usb_serial_jtag only sees
 * a USB data host, so a wall charger read as battery: the Mote stayed in
 * Capture (recording) on the charger and the nightly upload never ran. The
 * gauge tells them apart: this board has a power path, so on USB power the
 * cell sits at 0 mA (charging: positive), while on battery it discharges
 * tens of mA. Three consecutive readings switch the state, so a single
 * noisy sample cannot flip Live/Capture. ">usbsense=gauge" (bench, RAM-only)
 * ignores the data-host signal to exercise this path on a laptop.
 */
#define VBUS_IDLE_MIN_MA (-10)
#define VBUS_DEBOUNCE 3
static bool s_vbus, s_vbus_known, s_usbsense_gauge_only;
static int s_vbus_flip;

static bool vbus_from_gauge(uint16_t mv, int16_t current_ma)
{
    bool now = mv >= 2500 && current_ma >= VBUS_IDLE_MIN_MA;
    if (!s_vbus_known) {   /* first reading sets it: no Capture blip at boot on a charger */
        s_vbus_known = true;
        s_vbus = now;
    } else if (now == s_vbus) {
        s_vbus_flip = 0;
    } else if (++s_vbus_flip >= VBUS_DEBOUNCE) {
        s_vbus = now;
        s_vbus_flip = 0;
        ESP_LOGI(TAG, "external power %s (gauge %d mA)", now ? "on" : "off", current_ma);
    }
    return s_vbus;
}

void muse_185b_usbsense(const char *mode)
{
    if (mode && !strcmp(mode, "gauge")) s_usbsense_gauge_only = true;
    else if (mode && !strcmp(mode, "auto")) s_usbsense_gauge_only = false;
    printf("@usbsense %s host=%d gauge_vbus=%d\n", s_usbsense_gauge_only ? "gauge" : "auto",
           (int)usb_serial_jtag_is_connected(), (int)s_vbus);
    fflush(stdout);
}

static esp_err_t read_power(muse_power_t *out)
{
    uint16_t mv, soc, current;
    ESP_RETURN_ON_ERROR(gauge_word(0x08, &mv), TAG, "battery voltage");
    ESP_RETURN_ON_ERROR(gauge_word(0x2c, &soc), TAG, "battery SOC");
    ESP_RETURN_ON_ERROR(gauge_word(0x0c, &current), TAG, "battery current");
    out->battery_mv = mv;
    out->battery_pct = mv < 2500 ? -1 : (soc > 100 ? 100 : soc);
    out->charging = mv >= 2500 && (int16_t)current > 0;
    /* A USB data host, or USB power seen by the gauge (see vbus_from_gauge). */
    bool host = usb_serial_jtag_is_connected() && !s_usbsense_gauge_only;
    bool vbus = vbus_from_gauge(mv, (int16_t)current);
    out->usb = host || vbus;
    if (mv >= 2500) gauge_sample(mv, soc, current, out->usb);
    return ESP_OK;
}

static int power_off_es8311(void *ctx)
{
    (void)ctx;
    return muse_185b_es8311_suspend();
}

static int power_off_es7210(void *ctx)
{
    (void)ctx;
    return muse_185b_es7210_off();
}

static int power_off_display(void *ctx)
{
    (void)ctx;
    set_brightness(0);
    panel_sleep(true);   /* raw DISPOFF + SLPIN, serialized after LCD traffic */
    /* Keep the two proven high-current outputs low through deep sleep. LCD
     * reset is deliberately untouched: it measured 31.2 mA (T-5782). */
    esp_rom_gpio_connect_out_signal(LCD_BL, SIG_GPIO_OUT_IDX, false, false);
    ESP_RETURN_ON_ERROR(gpio_set_direction(LCD_BL, GPIO_MODE_OUTPUT), TAG, "backlight output");
    ESP_RETURN_ON_ERROR(gpio_set_level(LCD_BL, 0), TAG, "backlight off");
    ESP_RETURN_ON_ERROR(gpio_set_level(PA_EN, 0), TAG, "amp off");
    ESP_RETURN_ON_ERROR(gpio_hold_en(LCD_BL), TAG, "hold backlight off");
    ESP_RETURN_ON_ERROR(gpio_hold_en(PA_EN), TAG, "hold amp off");
    gpio_deep_sleep_hold_en();
    return ESP_OK;
}

static void power_off_settle(void *ctx)
{
    (void)ctx;
    /* The physically verified deep-sleep sweep used this exact interval. */
    vTaskDelay(pdMS_TO_TICKS(200));
}

static int power_off_arm_boot_wake(void *ctx)
{
    (void)ctx;
    return esp_sleep_enable_ext0_wakeup(GPIO_NUM_0, 0);
}

static void power_off_enter_sleep(void *ctx)
{
    (void)ctx;
    esp_deep_sleep_start();
}

static esp_err_t power_off(void)
{
    static const muse_power_off_ops_t ops = {
        .es8311_off = power_off_es8311,
        .es7210_off = power_off_es7210,
        .display_off = power_off_display,
        .settle = power_off_settle,
        .arm_boot_wake = power_off_arm_boot_wake,
        .enter_sleep = power_off_enter_sleep,
    };

    /* Firmware off means deep sleep; the separate physical PWR latch is not
     * under MCU control. Keep the display visible until codec shutdown and
     * BOOT wake arming pass: those aborts must not masquerade as Power Off. */
    esp_err_t err = (esp_err_t)muse_power_off_run(&ops, NULL);
    if (err != ESP_OK) ESP_LOGE(TAG, "power off aborted: %s", esp_err_to_name(err));
    return err;
}

static const muse_board_t s_board = {
    .name = "Waveshare ESP32-S3-Touch-LCD-1.85B",
    .width = LCD_RES,
    .height = LCD_RES,
    .round = true,
    .touch = true,
    .diagonal_in = 1.85f,
    .talk_button = "BOOT",
    /* BOOT is on the side edge, toward the top of the puck. */
    .talk_hint = { LV_ALIGN_TOP_LEFT, 20, 16 },
    .frame_ms = 40,
    .init = init,
    .display_start = display_start,
    .display_lock = display_lock,
    .display_unlock = esp_lv_adapter_unlock,
    .set_brightness = set_brightness,
    .panel_sleep = panel_sleep,
    .display_pause = display_pause,
    .audio_init = audio_init,
    .mic_slot = 1,   /* packed order is reference, MIC1, unused, MIC2 */
    .set_mic_gain = set_mic_gain,
    .poll_buttons = poll_buttons,
    .wait_buttons = wait_buttons,
    .read_power = read_power,
    .power_off = power_off,
};

/* Home Link's app_main starts Muse with this board (main/main.c). */
const muse_board_t *muse_board_get(void)
{
    return &s_board;
}

/*
 * T-5782 deep-sleep floor sweep (">dssweep=<secs>", default 1500). The 2 h
 * >dsfloor run put the board at ~36 mA with the S3 in deep sleep. This finds
 * which part draws it: once on battery for 30 s, each step re-applies its
 * cumulative cuts (a timer wake reboots, which re-inits every chip), notes
 * the gauge's remaining mAh, and deep-sleeps <secs>; the next boot records
 * the drop and moves on. Steps: 0 baseline (backlight + amp held off, panel
 * in SLPIN), 1 + ES8311 and ES7210 powered down, 2 + touch held in reset and
 * IMU off, 3 + panel held in reset. Results land in RTC (">dssweep" prints
 * them) and as GAUGE.CSV notes. USB during a step aborts the sweep. At 1500 s
 * the gauge's 1 mAh step resolves about 2.4 mA.
 */
#define DSS_MAGIC 0xD5517E4Au
#define DSS_STEPS 4
static RTC_NOINIT_ATTR uint32_t s_dss_magic;
static RTC_NOINIT_ATTR uint32_t s_dss_step, s_dss_secs, s_dss_sleeping, s_dss_done;
static RTC_NOINIT_ATTR uint16_t s_dss_rem0[DSS_STEPS], s_dss_rem1[DSS_STEPS], s_dss_mv0[DSS_STEPS];
static RTC_NOINIT_ATTR uint64_t s_dss_t0[DSS_STEPS], s_dss_dt[DSS_STEPS];
static int s_dss_arm_secs;
static int64_t s_dss_ready_since;
static bool s_dss_notes_pending;

static void dss_line(int i, char *buf, size_t n)
{
    double h = (double)s_dss_dt[i] / 3.6e9;
    int drop = (int)s_dss_rem0[i] - (int)s_dss_rem1[i];
    snprintf(buf, n, "dssweep step %d slept %.0f s rem %u->%u (%d) mV %u avg %.1f mA", i,
             (double)s_dss_dt[i] / 1e6, s_dss_rem0[i], s_dss_rem1[i], drop, s_dss_mv0[i],
             h > 0 ? drop / h : 0.0);
}

void muse_185b_dssweep(int secs)
{
    if (secs > 0) {
        s_dss_arm_secs = secs;
        s_dss_ready_since = 0;
        printf("@dssweep armed %d steps x %d s: unplug USB; it starts 30 s later\n", DSS_STEPS, secs);
        return;
    }
    if (s_dss_magic != DSS_MAGIC) {
        printf("@dssweep no result\n");
        return;
    }
    char line[128];
    printf("@dssweep step %lu of %d%s\n", (unsigned long)s_dss_step, DSS_STEPS, s_dss_done ? " (done)" : "");
    for (int i = 0; i < DSS_STEPS && i < (int)s_dss_step; i++) {
        dss_line(i, line, sizeof(line));
        printf("@%s\n", line);
    }
}

static void dssweep_wake_check(void)
{
    if (s_dss_magic != DSS_MAGIC || !s_dss_sleeping) return;
    int i = (int)s_dss_step;
    if (i < 0 || i >= DSS_STEPS) { s_dss_magic = 0; return; }
    uint16_t rem = 0;
    gauge_word(0x10, &rem);
    s_dss_rem1[i] = rem;
    s_dss_dt[i] = esp_rtc_get_time_us() - s_dss_t0[i];
    s_dss_sleeping = 0;
    s_dss_step = (uint32_t)(i + 1);
    if (s_dss_step >= DSS_STEPS) {
        s_dss_done = 1;
        s_dss_notes_pending = true;
    }
    s_dss_ready_since = 0;
}

static void dss_apply_cuts(int step)
{
    if (step >= 1) {
        muse_185b_es8311_suspend();
        muse_185b_es7210_off();
    }
    if (step >= 2) {
        gpio_set_level(TOUCH_RST, 0);
        muse_185b_imu_power_down();
    }
    if (step >= 3) {
        gpio_set_level(LCD_RST, 0);
    }
}

static void dssweep_poll(bool usb)
{
    if (s_dss_notes_pending && s_sd) {
        s_dss_notes_pending = false;
        char line[128];
        for (int i = 0; i < DSS_STEPS; i++) {
            dss_line(i, line, sizeof(line));
            muse_185b_sd_note(line);
        }
    }
    bool running = s_dss_magic == DSS_MAGIC && !s_dss_done && !s_dss_sleeping;
    if (!running && s_dss_arm_secs <= 0) return;
    if (usb) {
        if (running) {
            s_dss_magic = 0;
            if (s_sd) muse_185b_sd_note("dssweep aborted: USB");
        }
        s_dss_ready_since = 0;
        return;
    }
    int64_t now = esp_timer_get_time();
    if (!s_dss_ready_since) { s_dss_ready_since = now; return; }
    if (now - s_dss_ready_since < 30LL * 1000000) return;
    if (!s_sd) return;   /* wait for the SD so the notes land */
    if (s_dss_arm_secs > 0) {   /* a fresh start */
        memset((void *)s_dss_rem0, 0, sizeof(s_dss_rem0));
        memset((void *)s_dss_rem1, 0, sizeof(s_dss_rem1));
        memset((void *)s_dss_dt, 0, sizeof(s_dss_dt));
        s_dss_secs = (uint32_t)s_dss_arm_secs;
        s_dss_arm_secs = 0;
        s_dss_step = 0;
        s_dss_done = 0;
        s_dss_magic = DSS_MAGIC;
    }
    int i = (int)s_dss_step;
    dss_apply_cuts(i);
    vTaskDelay(pdMS_TO_TICKS(200));
    uint16_t rem = 0, mv = 0;
    if (gauge_word(0x10, &rem) != ESP_OK || gauge_word(0x08, &mv) != ESP_OK) return;
    s_dss_rem0[i] = rem;
    s_dss_mv0[i] = mv;
    char note[96];
    snprintf(note, sizeof(note), "dssweep step %d sleeping %lu s rem %u mV %u", i, (unsigned long)s_dss_secs, rem, mv);
    muse_185b_sd_note(note);
    esp_rom_gpio_connect_out_signal(LCD_BL, SIG_GPIO_OUT_IDX, false, false);
    gpio_set_direction(LCD_BL, GPIO_MODE_OUTPUT);
    gpio_set_level(LCD_BL, 0);
    gpio_set_level(PA_EN, 0);
    gpio_hold_en(LCD_BL);
    gpio_hold_en(PA_EN);
    if (i >= 2) gpio_hold_en(TOUCH_RST);
    if (i >= 3) gpio_hold_en(LCD_RST);
    gpio_deep_sleep_hold_en();
    s_dss_t0[i] = esp_rtc_get_time_us();
    s_dss_sleeping = 1;
    esp_sleep_enable_timer_wakeup((uint64_t)s_dss_secs * 1000000ULL);
    esp_deep_sleep_start();
}

/*
 * Cell capacity, settable and never hardcoded (the operator). The BQ27220's
 * data memory is RAM: a power-on reset (a fully flat cell, a battery swap)
 * drops it to the ROM defaults, Design Capacity and Full Charge Capacity
 * 3000 mAh (TRM SLUUBD4A Table 3-2, 0x929F and 0x929D), and SoC goes wrong.
 * ">gauge.cap=<mAh>" stores the nominal in NVS and writes it to the gauge;
 * at boot, if the gauge reports a different Full Charge Capacity (a POR), the
 * stored value is written again. Nothing is written when no value is
 * stored, so the gauge can still learn Full Charge Capacity on its own. This
 * physical unit accepts FCC but keeps Design Capacity metadata at 3000 mAh;
 * FCC drives SoC, so success/boot restore gate on FCC and warn on that mismatch.
 * Sequence (TRM 2.2.21/2.30/2.31 and 6.1): the gauge comes up UNSEALED but
 * not in FULL ACCESS, so try the default full-access keys first. If it remains
 * UNSEALED, the TRM also permits data-memory transfers in that mode (section
 * 3.1), which is the safe fallback. Then
 * send ENTER_CFG_UPDATE 0x0090, wait the mandated 2 s, and confirm
 * OperationStatus CFGUPDATE. Each word uses the compact address+data transfer
 * shown in TRM 4.6, with the matching checksum and payload length. Finally send
 * EXIT_CFG_UPDATE_REINIT 0x0091 and verify the direct-command readback, so an
 * ignored write can never report success.
 */
static esp_err_t gauge_ctl(uint16_t sub)
{
    uint8_t b[3] = { 0x00, (uint8_t)(sub & 0xff), (uint8_t)(sub >> 8) };
    return i2c_master_transmit(s_gauge, b, 3, 100);
}

static esp_err_t gauge_full_access(void)
{
    uint16_t op = 0;
    ESP_RETURN_ON_ERROR(gauge_word(0x3A, &op), TAG, "operation status");
    uint16_t sec = op & 0x0006;   /* OperationStatus SEC1:SEC0 */
    if (sec == 0x0002) return ESP_OK;   /* full access */
    if (sec != 0x0004) {               /* unsealed */
        ESP_LOGE(TAG, "gauge is sealed or has invalid SEC state: op=0x%04x", op);
        return ESP_ERR_INVALID_STATE;
    }

    /* TRM 6.1: two consecutive 0xFFFF words promote UNSEALED -> FULL ACCESS. */
    ESP_RETURN_ON_ERROR(gauge_ctl(0xFFFF), TAG, "full access key 1");
    vTaskDelay(pdMS_TO_TICKS(100));
    ESP_RETURN_ON_ERROR(gauge_ctl(0xFFFF), TAG, "full access key 2");
    for (int i = 0; i < 20; i++) {
        vTaskDelay(pdMS_TO_TICKS(50));
        if (gauge_word(0x3A, &op) == ESP_OK && (op & 0x0006) == 0x0002) return ESP_OK;
    }
    if ((op & 0x0006) == 0x0004) {
        ESP_LOGW(TAG, "gauge kept UNSEALED access after default full-access key: op=0x%04x", op);
        return ESP_OK;   /* TRM 3.1 permits block transfers while UNSEALED. */
    }
    ESP_LOGE(TAG, "gauge left a usable access state: op=0x%04x", op);
    return ESP_ERR_INVALID_STATE;
}

static esp_err_t gauge_dm_write_word(uint16_t addr, uint16_t value)
{
    uint8_t data[5] = { 0x3E, (uint8_t)(addr & 0xff), (uint8_t)(addr >> 8),
                        (uint8_t)(value >> 8), (uint8_t)value };
    ESP_RETURN_ON_ERROR(i2c_master_transmit(s_gauge, data, sizeof(data), 100), TAG, "dm address+data");
    uint8_t sum = (uint8_t)(data[1] + data[2] + data[3] + data[4]);
    uint8_t commit[3] = { 0x60, (uint8_t)(0xff - sum), 6 };
    ESP_RETURN_ON_ERROR(i2c_master_transmit(s_gauge, commit, sizeof(commit), 100), TAG, "dm commit");
    vTaskDelay(pdMS_TO_TICKS(80));
    return ESP_OK;
}

static esp_err_t gauge_cap_apply(uint16_t mah)
{
    esp_err_t err = gauge_full_access();
    if (err == ESP_OK) err = gauge_ctl(0x0090);   /* ENTER_CFG_UPDATE */
    uint16_t op = 0;
    if (err == ESP_OK) vTaskDelay(pdMS_TO_TICKS(2000));   /* TRM 2.2.21 */
    for (int i = 0; err == ESP_OK && i < 20; i++) {
        if (gauge_word(0x3A, &op) == ESP_OK && (op & 0x0400)) break;   /* CFGUPDATE */
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    if (err == ESP_OK && !(op & 0x0400)) err = ESP_ERR_TIMEOUT;
    /* These fields are adjacent. Write Full first so the final compact update
     * is Design and cannot be restored from a stale neighboring block image. */
    if (err == ESP_OK) err = gauge_dm_write_word(0x929D, mah);   /* Full Charge Capacity */
    if (err == ESP_OK) err = gauge_dm_write_word(0x929F, mah);   /* Design Capacity */
    esp_err_t ex = gauge_ctl(0x0091);   /* EXIT_CFG_UPDATE_REINIT, always */
    if (err == ESP_OK) err = ex;
    vTaskDelay(pdMS_TO_TICKS(1100));
    uint16_t dc = 0, fcc = 0;
    esp_err_t dc_err = gauge_word(0x3C, &dc);
    esp_err_t fcc_err = gauge_word(0x12, &fcc);
    if (err == ESP_OK && (dc_err != ESP_OK || fcc_err != ESP_OK || fcc != mah)) {
        err = ESP_ERR_INVALID_RESPONSE;
    }
    if (err == ESP_OK && dc != mah) {
        ESP_LOGW(TAG, "gauge kept Design Capacity metadata at %u mAh; FCC/SoC capacity is %u mAh", dc, fcc);
    }
    ESP_LOGI(TAG, "gauge capacity -> %u mAh: %s (design %u, full %u)", mah, esp_err_to_name(err), dc, fcc);
    if (err == ESP_OK) s_design_mah = dc;
    return err;
}

static uint16_t gauge_cap_stored(void)
{
    nvs_handle_t h;
    uint16_t v = 0;
    if (nvs_open("mote", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u16(h, "batt_mah", &v);
        nvs_close(h);
    }
    return v;
}

static muse_gauge_restore_t s_gres;
static char s_gres_note[112];   /* outcome waiting for the SD to mount */

static void gauge_cap_restore_note(const char *note)
{
    ESP_LOGW(TAG, "%s", note);
    if (s_sd) {
        muse_185b_sd_note(note);
        s_gres_note[0] = '\0';
    } else {
        snprintf(s_gres_note, sizeof(s_gres_note), "%s", note);
    }
}

/*
 * T-6232: restore the stored cell capacity after a gauge POR. Runs every gauge
 * sample; muse_gauge_restore.h decides when to write (after INITCOMP, spaced
 * retries, bounded attempts) and every attempt is noted to GAUGE.CSV.
 */
static void gauge_cap_restore_tick(int64_t now_us)
{
    if (s_gres_note[0] && s_sd) gauge_cap_restore_note(s_gres_note);
    muse_gauge_restore_state_t before = s_gres.state;
    if (before == MUSE_GAUGE_RESTORE_DONE || before == MUSE_GAUGE_RESTORE_GAVE_UP) return;
    uint16_t want = gauge_cap_stored(), fcc = 0, op = 0;
    bool ok = gauge_word(0x12, &fcc) == ESP_OK && gauge_word(0x3A, &op) == ESP_OK;
    muse_gauge_restore_state_t st = muse_gauge_restore_tick(&s_gres, want, ok, fcc, op, now_us);
    char note[112];
    if (st == MUSE_GAUGE_RESTORE_APPLY) {
        esp_err_t err = gauge_cap_apply(want);
        muse_gauge_restore_result(&s_gres, err == ESP_OK ? 0 : (int)err, now_us);
        snprintf(note, sizeof(note), "gauge restore attempt %u: full %u -> %u mAh (%s, op 0x%04x)",
                 s_gres.attempts, fcc, want, esp_err_to_name(err), op);
        gauge_cap_restore_note(note);
    } else if (st == MUSE_GAUGE_RESTORE_DONE && s_gres.attempts > 0) {
        snprintf(note, sizeof(note), "gauge restore ok after %u attempt(s): full %u mAh", s_gres.attempts, fcc);
        gauge_cap_restore_note(note);
    } else if (st == MUSE_GAUGE_RESTORE_GAVE_UP) {
        snprintf(note, sizeof(note), "gauge restore GAVE UP after %u attempts: full %u, want %u (last %s)",
                 s_gres.attempts, fcc, want, esp_err_to_name((esp_err_t)s_gres.last_err));
        gauge_cap_restore_note(note);
    }
}

/*
 * T-6232 bench: reproduce a gauge POR without draining the cell. Control
 * RESET 0x0041 drops data memory to the ROM defaults (FCC 3000 mAh), then
 * the restore is re-armed so the normal per-sample path has to notice it,
 * wait for INITCOMP and write the stored value back.
 */
void muse_185b_gauge_por(void)
{
    esp_err_t err = gauge_ctl(0x0041);
    memset(&s_gres, 0, sizeof(s_gres));
    printf("@gauge.por RESET 0x0041 sent (%s), restore re-armed\n", esp_err_to_name(err));
}

void muse_185b_gauge_cap(int mah)
{
    if (mah > 0) {
        if (mah < 50 || mah > 10000) {
            printf("@gauge.cap %d out of range (50-10000)\n", mah);
            return;
        }
        nvs_handle_t h;
        esp_err_t err = nvs_open("mote", NVS_READWRITE, &h);
        if (err == ESP_OK) {
            err = nvs_set_u16(h, "batt_mah", (uint16_t)mah);
            if (err == ESP_OK) err = nvs_commit(h);
            nvs_close(h);
        }
        memset(&s_gres, 0, sizeof(s_gres));   /* re-arm the T-6232 restore for the new value */
        esp_err_t gerr = gauge_cap_apply((uint16_t)mah);
        printf("@gauge.cap stored %d (%s), gauge write %s\n", mah, esp_err_to_name(err), esp_err_to_name(gerr));
    }
    uint16_t dc = 0, fcc = 0, rem = 0, soc = 0;
    gauge_word(0x3C, &dc);
    gauge_word(0x12, &fcc);
    gauge_word(0x10, &rem);
    gauge_word(0x2C, &soc);
    printf("@gauge.cap stored %u, gauge design %u full %u rem %u soc %u%%, restore %s (%u attempt(s))\n",
           gauge_cap_stored(), dc, fcc, rem, soc, muse_gauge_restore_name(s_gres.state), s_gres.attempts);
}
