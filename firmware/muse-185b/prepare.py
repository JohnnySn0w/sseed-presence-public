"""Stage the pinned upstream SDK and apply the separately tracked B overlay."""
import sys
import zipfile
from pathlib import Path

archive, overlay, destination = map(Path, sys.argv[1:])
destination.mkdir(parents=True, exist_ok=True)


def write_if_changed(path, data):
    if not path.exists() or path.read_bytes() != data:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)


modified = {'esp32/components/muse/Kconfig', 'esp32/components/muse/CMakeLists.txt',
            'esp32/components/muse/idf_component.yml', 'esp32/tools/muse/board.sh',
            'esp32/devices/README.md', 'esp32/components/muse/muse_audio.c',
            'esp32/components/muse/muse_audio.h', 'esp32/components/muse/muse_voice.c',
            'esp32/components/muse/muse_voice.h', 'esp32/components/muse/muse_ble.c',
            'esp32/components/muse/boards/muse_lcd_bands.c', 'esp32/main/app.c',
            'esp32/main/ble_server.c',
            'esp32/components/muse/muse_input.c', 'esp32/components/muse/muse_input.h',
            'esp32/components/muse/muse_ui.c',
            'esp32/components/muse/muse_menu.c', 'esp32/components/muse/muse_settings_ui.c',
            'esp32/components/muse/muse_settings.c',
            'esp32/components/muse/muse_board.c', 'esp32/main/muse_glue.c'}
originals = {}
with zipfile.ZipFile(archive) as source:
    for entry in source.infolist():
        if entry.is_dir():
            continue
        data = source.read(entry)
        if entry.filename in modified:
            originals[entry.filename] = data.decode().replace('\r\n', '\n')
        else:
            write_if_changed(destination / entry.filename, data)
esp = destination / 'esp32'
write_if_changed(esp / 'components/muse/avatar/mote_pixel.c', (overlay / 'mote_pixel.c').read_bytes())
write_if_changed(esp / 'components/muse/mote_pixel.h', (overlay / 'mote_pixel.h').read_bytes())
write_if_changed(esp / 'components/muse/mote_face_settings.h', (overlay / 'mote_face_settings.h').read_bytes())
boards = esp / 'components/muse/boards'
(boards / 'waveshare_s3_185b').mkdir(exist_ok=True)
write_if_changed(boards / 'board_waveshare_s3_185b.c', (overlay / 'board_waveshare_s3_185b.c').read_bytes())
write_if_changed(boards / 'waveshare_s3_185b/st77916_init_185b.h', (overlay / 'st77916_init_185b.h').read_bytes())
write_if_changed(esp / 'components/muse/muse_aec.c', (overlay / 'muse_aec.c').read_bytes())
write_if_changed(esp / 'components/muse/muse_aec.h', (overlay / 'muse_aec.h').read_bytes())
write_if_changed(esp / 'components/muse/muse_sseed_voice.c', (overlay / 'muse_sseed_voice.c').read_bytes())
write_if_changed(esp / 'components/muse/muse_sseed_voice.h', (overlay / 'muse_sseed_voice.h').read_bytes())
write_if_changed(esp / 'components/muse/muse_tts_progress.h', (overlay / 'muse_tts_progress.h').read_bytes())
write_if_changed(esp / 'components/muse/muse_voice_diag.h', (overlay / 'muse_voice_diag.h').read_bytes())
write_if_changed(esp / 'components/muse/muse_voice_log.h', (overlay / 'muse_voice_log.h').read_bytes())
write_if_changed(esp / 'components/muse/muse_voice_log_file.h', (overlay / 'muse_voice_log_file.h').read_bytes())
write_if_changed(esp / 'components/muse/muse_voice_log_file.c', (overlay / 'muse_voice_log_file.c').read_bytes())
write_if_changed(esp / 'components/muse/muse_mqtt_route.h', (overlay / 'muse_mqtt_route.h').read_bytes())
write_if_changed(esp / 'components/muse/muse_voice_gate.h', (overlay / 'muse_voice_gate.h').read_bytes())
write_if_changed(esp / 'components/muse/muse_voice_ptt.h', (overlay / 'muse_voice_ptt.h').read_bytes())
write_if_changed(esp / 'components/muse/muse_offline_cue.h', (overlay / 'muse_offline_cue.h').read_bytes())
write_if_changed(esp / 'components/muse/muse_reply_duck.h', (overlay / 'muse_reply_duck.h').read_bytes())   # T-7581
write_if_changed(esp / 'components/muse/muse_epc1.h', (overlay / 'muse_epc1.h').read_bytes())
write_if_changed(esp / 'components/muse/muse_near_lag.h', (overlay / 'muse_near_lag.h').read_bytes())   # T-7223
write_if_changed(esp / 'components/muse/muse_mq_user.h', (overlay / 'muse_mq_user.h').read_bytes())   # T-7362
write_if_changed(esp / 'components/muse/muse_aec_probe.h', (overlay / 'muse_aec_probe.h').read_bytes())   # T-7375
write_if_changed(esp / 'components/muse/muse_caption.h', (overlay / 'muse_caption.h').read_bytes())
write_if_changed(esp / 'components/muse/muse_power_off.h', (overlay / 'muse_power_off.h').read_bytes())
write_if_changed(esp / 'components/muse/muse_gauge_restore.h', (overlay / 'muse_gauge_restore.h').read_bytes())
write_if_changed(esp / 'components/muse/muse_rtc_time.h', (overlay / 'muse_rtc_time.h').read_bytes())
for _f in ('muse_upload.c', 'muse_upload.h', 'muse_upload_api.h'):   # T-6396 nightly upload
    write_if_changed(esp / 'components/muse/' / _f, (overlay / _f).read_bytes())
write_if_changed(esp / 'devices/sdkconfig.muse-waveshare-s3-185b', (overlay / 'sdkconfig.muse-waveshare-s3-185b').read_bytes())
write_if_changed(esp / 'partitions_muse_185b.csv', (overlay / 'partitions_muse_185b.csv').read_bytes())
for _f in ('muse_lv_blend_hooks.h', 'muse_lv_prof.h', 'muse_lv_prof.c', 'lv_macro_memcpy.S',
           'lv_color_blend_to_rgb565_swapped_esp32s3.S', 'lv_rgb565_blend_normal_to_rgb565_esp32s3.S',
           'muse_mix565s_esp32s3.S'):   # T-6114 LVGL hooks + SIMD
    write_if_changed(esp / 'components/muse/lvhooks' / _f, (overlay / _f).read_bytes())
changes = {}


def original(path):
    return originals[path.relative_to(destination).as_posix()]


def replace(path, before, after):
    text = changes.get(path, original(path))
    if text.count(before) != 1:
        raise RuntimeError(f'Upstream integration point changed: {path.name}')
    changes[path] = text.replace(before, after)


def replace_changed(path, before, after):
    text = changes.get(path, original(path))
    if text.count(before) != 1:
        raise RuntimeError(f'Upstream integration point changed: {path.name}')
    changes[path] = text.replace(before, after)


lcd_bands = esp / 'components/muse/boards/muse_lcd_bands.c'
replace(lcd_bands,
        '#include "esp_log.h"\n',
        '#include "esp_log.h"\n#include "esp_system.h"\n')
replace(lcd_bands,
        '''static void wire_idle(int held)
{
    for (int i = held; i < 2; i++) {
        xSemaphoreTake(s_chunk_free, portMAX_DELAY);
    }
    for (int i = held; i < 2; i++) {
        xSemaphoreGive(s_chunk_free);
    }
}''',
        '''static void wire_idle(int held)
{
    enum { WIRE_IDLE_TIMEOUT_MS = 250 };
    for (int i = held; i < 2; i++) {
        if (xSemaphoreTake(s_chunk_free, pdMS_TO_TICKS(WIRE_IDLE_TIMEOUT_MS)) != pdTRUE) {
            /* A missing color-transfer callback otherwise strands lcd_send,
             * LVGL and input forever while networking remains alive. There
             * is no safe way to reconstruct the SPI driver's in-flight
             * ownership here, so make the rare fault self-recovering. */
            ESP_LOGE(TAG, "LCD transfer completion lost; restarting");
            esp_restart();
        }
    }
    for (int i = held; i < 2; i++) {
        xSemaphoreGive(s_chunk_free);
    }
}''')


replace(esp / 'components/muse/Kconfig',
        '        config MUSE_BOARD_WAVESHARE_S3_185C',
        '        config MUSE_BOARD_WAVESHARE_S3_185B\n'
        '            bool "Waveshare ESP32-S3-Touch-LCD-1.85B (experimental)"\n'
        '            depends on IDF_TARGET_ESP32S3\n\n'
        '        config MUSE_BOARD_WAVESHARE_S3_185C')
replace(esp / 'components/muse/Kconfig',
        '        default "waveshare_s3_185c" if MUSE_BOARD_WAVESHARE_S3_185C',
        '        default "waveshare_s3_185b" if MUSE_BOARD_WAVESHARE_S3_185B\n'
        '        default "waveshare_s3_185c" if MUSE_BOARD_WAVESHARE_S3_185C')
replace(esp / 'components/muse/Kconfig',
        '    config MUSE_REALTIME_VOICE\n',
        '''    config MUSE_SSEED_VOICE
        bool "SSEED/Echo full-duplex voice loop"
        depends on MUSE_BOARD_WAVESHARE_S3_185B
        default y
        help
            Send ESP-SR AFE mono/VAD to Echo's MQTT PCM input and play its
            16 kHz tts_raw replies. The broker URI is a LAN bridge; no secret
            or Meta service token is compiled into the image. This mode leaves
            Meta's BLE setup stack off to preserve internal SRAM; turn this
            option off to restore upstream BLE pairing behavior.

if MUSE_SSEED_VOICE

    config MUSE_SSEED_BROKER_URI
        string "SSEED MQTT broker URI"
        default "mqtt://203.0.113.216:1883"

    config MUSE_SSEED_UPLINK_TOPIC
        string "Echo PCM uplink topic"
        default "echo/input/raw_pcm"

    config MUSE_SSEED_TTS_RAW_TOPIC
        string "Echo TTS PCM topic"
        default "echo/home/tap/tts_raw"

    config MUSE_SSEED_TTS_EVENT_TOPIC
        string "Echo TTS lifecycle topic"
        default "echo/home/tap/tts"

    config MUSE_SSEED_DEBUG_TAP
        bool "Bench tap: stream ungated AFE output with VAD/playback flags"
        default n
        help
            Bench-only instrumentation. Instead of the VAD-gated uplink, every
            20 ms AFE output chunk is published to the tap topic with a 4-byte
            header (0xA5, flags, sequence). Flags: bit0 VAD speech, bit1 reply
            playing, bit2 AEC hold active, bit3 the gate would send this chunk.
            Never enable in an Echo-facing image.

    config MUSE_SSEED_DEBUG_TAP_TOPIC
        string "Bench tap topic"
        default "echo/debug/mote/afe"
        depends on MUSE_SSEED_DEBUG_TAP

endif

    config MUSE_REALTIME_VOICE
''')
replace(esp / 'components/muse/CMakeLists.txt',
        '    if(custom_avatar)\n',
        '    if(CONFIG_MUSE_BOARD_WAVESHARE_S3_185B)\n'
        '        list(APPEND srcs "avatar/mote_pixel.c")\n'
        '    elseif(custom_avatar)\n')
replace(esp / 'components/muse/CMakeLists.txt',
        '    elseif(CONFIG_MUSE_BOARD_WAVESHARE_S3_185C)',
        '    elseif(CONFIG_MUSE_BOARD_WAVESHARE_S3_185B)\n'
        '        list(APPEND srcs "boards/board_waveshare_s3_185b.c" "boards/muse_lcd_bands.c"\n'
        '                         "muse_aec.c")\n'
        '        if(CONFIG_MUSE_SSEED_VOICE)\n'
        '            list(APPEND srcs "muse_sseed_voice.c" "muse_voice_log_file.c" "muse_upload.c")\n'
        '        endif()\n'
        '    elseif(CONFIG_MUSE_BOARD_WAVESHARE_S3_185C)')
replace(esp / 'components/muse/CMakeLists.txt',
        '    idf_component_get_property(lvgl_lib lvgl__lvgl COMPONENT_LIB)\n',
        '    idf_component_get_property(lvgl_lib lvgl__lvgl COMPONENT_LIB)\n'
        '    if(CONFIG_MUSE_BOARD_WAVESHARE_S3_185B)\n'
        '        # T-6114: LVGL SW-blend hooks + profiler backend. PUBLIC: lv_profiler.h\n'
        '        # includes the profiler header wherever lvgl.h goes. The .c joins the\n'
        '        # LVGL library so its references resolve inside that archive.\n'
        '        target_include_directories(${lvgl_lib} PUBLIC "${COMPONENT_DIR}/lvhooks")\n'
        '        target_sources(${lvgl_lib} PRIVATE "${COMPONENT_DIR}/lvhooks/muse_lv_prof.c"\n'
        '            "${COMPONENT_DIR}/lvhooks/lv_color_blend_to_rgb565_swapped_esp32s3.S"\n'
        '            "${COMPONENT_DIR}/lvhooks/lv_rgb565_blend_normal_to_rgb565_esp32s3.S"\n'
        '            "${COMPONENT_DIR}/lvhooks/muse_mix565s_esp32s3.S")\n'
        '    endif()\n')
replace(esp / 'components/muse/CMakeLists.txt',
        'list(APPEND muse_priv_requires camera)\n',
        'list(APPEND muse_priv_requires camera esp_driver_tsens esp_driver_sdmmc esp_hal_wdt mbedtls)\n')
manifest = esp / 'components/muse/idf_component.yml'
text = original(manifest)
quote = chr(92) + chr(34)
c_name = quote + 'waveshare_s3_185c' + quote
b_name = quote + 'waveshare_s3_185b' + quote
old = '$CONFIG{MUSE_BOARD_ID} == ' + c_name
new = '$CONFIG{MUSE_BOARD_ID} in [' + c_name + ', ' + b_name + ']'
text = text.replace(old, new)
lines = []
for line in text.splitlines():
    if 'waveshare_s3_185c' in line and 'waveshare_s3_185b' not in line:
        line = line.replace(c_name, c_name + ', ' + b_name)
    lines.append(line)
changes[manifest] = '\n'.join(lines) + '\n'
replace(manifest,
        '  espressif/esp_codec_dev:\n'
        '    version: "~1.5"\n'
        '    public: true\n'
        '    rules:\n'
        '      - if: "$CONFIG{MUSE_BOARD_ID} != \\"none\\""',
        '  espressif/esp_codec_dev:\n'
        '    version: "~1.5"\n'
        '    public: true\n'
        '    rules:\n'
        '      - if: "$CONFIG{MUSE_BOARD_ID} != \\"none\\""\n'
        '  espressif/esp-sr:\n'
        '    version: "2.6.1"\n'
        '    public: true\n'
        '    rules:\n'
        '      - if: "$CONFIG{MUSE_BOARD_ID} == \\"waveshare_s3_185b\\""\n'
        # T-7683: pin esp-sr's esp-dl. On a fresh build the component manager
        # re-solves (the first CMake pass runs before sdkconfig exists, so the
        # $CONFIG rules differ from the lock), and esp-sr's '~3.3.12' floated
        # to esp-dl 3.3.16, which has no cmake/compile_register.cmake.
        '  espressif/esp-dl:\n'
        '    version: "3.3.15"\n'
        '    rules:\n'
        '      - if: "$CONFIG{MUSE_BOARD_ID} == \\"waveshare_s3_185b\\""\n'
        '  espressif/mqtt:\n'
        '    version: "^1.0.0"\n'
        '    public: true\n'
        '    rules:\n'
        '      - if: "$CONFIG{MUSE_BOARD_ID} == \\"waveshare_s3_185b\\""')
replace(esp / 'tools/muse/board.sh',
        '    185c)    profile=waveshare-s3-185c;    target=esp32s3 ;;',
        '    185b)    profile=waveshare-s3-185b;    target=esp32s3 ;;\n'
        '    185c)    profile=waveshare-s3-185c;    target=esp32s3 ;;')
catalogue = esp / 'devices/README.md'
changes[catalogue] = original(catalogue) + ('\n## Waveshare ESP32-S3-Touch-LCD-1.85B (experimental SSEED overlay)\n\n'
                   'S3R8, 16 MB flash / 8 MB octal PSRAM, native USB Serial/JTAG. '
                   'Direct reset GPIO3/1, amplifier GPIO9, BQ27220 battery gauge. '
                   'Build with `tools/muse/board.sh build 185b`. '
                   'ESP-SR AFE consumes MIC1, MIC2 and the wired playback reference. '
                   'SD storage remains follow-up work.\n')

# The B board's third ES7210 input is a wired copy of the DAC output. Preserve
# all four TDM slots for the AEC adapter and raw mapping diagnostic.
audio = esp / 'components/muse/muse_audio.c'
changes[audio] = original(audio)


def replace_audio(before, after):
    text = changes[audio]
    if text.count(before) != 1:
        raise RuntimeError('Upstream muse_audio integration point changed')
    changes[audio] = text.replace(before, after)


def replace_audio_block(start, end, replacement):
    text = changes[audio]
    i = text.find(start)
    j = text.find(end, i)
    if i < 0 or j < 0:
        raise RuntimeError('Upstream muse_audio block changed')
    changes[audio] = text[:i] + replacement + text[j + len(end):]


replace_audio('#include "muse_board.h"\n', '#include "muse_board.h"\n#include "muse_aec.h"\n')
replace_audio('#define CHANNELS 2', '#define IN_CHANNELS 4\n#define OUT_CHANNELS 2')
replace_audio('static int16_t s_in_stereo[MUSE_AUDIO_CHUNK * CHANNELS];\n'
              'static int16_t s_out_stereo[MUSE_AUDIO_CHUNK * CHANNELS];',
              'static int16_t s_in_tdm[MUSE_AUDIO_CHUNK * IN_CHANNELS];\n'
              'static int16_t s_out_stereo[MUSE_AUDIO_CHUNK * OUT_CHANNELS];')
replace_audio('''    esp_codec_dev_sample_info_t fs = {
        .sample_rate = MUSE_AUDIO_RATE,
        .channel = CHANNELS,
        .bits_per_sample = 16,
    };
    ESP_RETURN_ON_FALSE(esp_codec_dev_open(s_spk, &fs) == ESP_CODEC_DEV_OK, ESP_FAIL, TAG, "open speaker");
    if (esp_codec_dev_open(s_mic, &fs) != ESP_CODEC_DEV_OK) {''',
              '''    esp_codec_dev_sample_info_t fs = {
        .sample_rate = MUSE_AUDIO_RATE,
        .channel = OUT_CHANNELS,
        .bits_per_sample = 16,
    };
    ESP_RETURN_ON_FALSE(esp_codec_dev_open(s_spk, &fs) == ESP_CODEC_DEV_OK, ESP_FAIL, TAG, "open speaker");
    /* esp_codec_dev turns this logical 4x16 description into two physical
     * 32-bit Philips slots and widens the paired 2x16 playback slots. */
    fs.channel = IN_CHANNELS;
    fs.bits_per_sample = 16;
    fs.channel_mask = ESP_CODEC_DEV_MAKE_CHANNEL_MASK(0) |
                      ESP_CODEC_DEV_MAKE_CHANNEL_MASK(1);
    if (esp_codec_dev_open(s_mic, &fs) != ESP_CODEC_DEV_OK) {''')
replace_audio('TAG, "audio ready: %d Hz, %d ch, vol %d, mic gain %d dB", MUSE_AUDIO_RATE, CHANNELS, volume, mic_gain_db',
              'TAG, "audio ready: %d Hz, %d input slots, vol %d, mic gain %d dB", MUSE_AUDIO_RATE, IN_CHANNELS, volume, mic_gain_db')
replace_audio('''static void apply_mic_gain(int db)
{
    if (muse_board->mic_init) {''', '''static void apply_mic_gain(int db)
{
#if CONFIG_MUSE_SSEED_VOICE
    /* Raw-mic gain remains a saved setting for upstream mode. The continuous
     * AFE runs at a fixed gain that keeps echo and reference in range. */
    if (muse_aec_ready()) db = MUSE_AEC_MIC_GAIN_DB;
#endif
    if (muse_board->mic_init) {''')
replace_audio('''    s_hpf_a = rc / (rc + dt);

    ESP_LOGI(TAG, "audio ready:''', '''    s_hpf_a = rc / (rc + dt);

    if (muse_aec_init() != ESP_OK) {
        ESP_LOGW(TAG, "AEC unavailable; using raw MIC1 fallback");
    }
    ESP_LOGI(TAG, "audio ready:''')
replace_audio('''void muse_audio_power(bool on)
{
    lock();''', '''void muse_audio_power(bool on)
{
    lock();
    bool aec_paused = muse_aec_pause(500);
    if (aec_paused) muse_aec_reset();''')
replace_audio('''        unlock();
        return;
    }
    if (!s_spk || on == s_open) {
        unlock();
        return;''', '''        if (aec_paused && on) muse_aec_resume();
        unlock();
        return;
    }
    if (!s_spk || on == s_open) {
        if (aec_paused && on) muse_aec_resume();
        unlock();
        return;''')
replace_audio('''    esp_log_level_set("i2s_common", lvl);
    unlock();
}''', '''    esp_log_level_set("i2s_common", lvl);
    if (aec_paused && on) muse_aec_resume();
    unlock();
}''')

replace_audio_block('void muse_audio_selftest(void)\n{',
                    '/* Goertzel power', r'''void muse_audio_selftest(void)
{
    if (muse_board->mic_init) {
        int16_t mono[MUSE_AUDIO_CHUNK];
        if (muse_audio_read(mono, MUSE_AUDIO_CHUNK) == ESP_OK) {
            ESP_LOGI(TAG, "PDM mic capture: %.1f dBFS", muse_audio_dbfs(mono, MUSE_AUDIO_CHUNK));
        }
        return;
    }
    enum { FLUSH = MUSE_AUDIO_RATE / 4, MEASURE = MUSE_AUDIO_RATE / 2 };
    for (int n = 0; n < FLUSH; n += MUSE_AUDIO_CHUNK) {
        esp_codec_dev_read(s_mic, s_in_tdm, sizeof(s_in_tdm));
    }
    double sum[IN_CHANNELS] = {0}, sq[IN_CHANNELS] = {0};
    int peak[IN_CHANNELS] = {0};
    int64_t t0 = esp_timer_get_time();
    for (int n = 0; n < MEASURE; n += MUSE_AUDIO_CHUNK) {
        esp_codec_dev_read(s_mic, s_in_tdm, sizeof(s_in_tdm));
        for (int i = 0; i < MUSE_AUDIO_CHUNK; i++) {
            for (int ch = 0; ch < IN_CHANNELS; ch++) {
                int v = s_in_tdm[IN_CHANNELS * i + ch];
                sum[ch] += v;
                sq[ch] += (double)v * v;
                if (abs(v) > peak[ch]) peak[ch] = abs(v);
            }
        }
    }
    float cap_hz = MEASURE * 1e6f / (float)(esp_timer_get_time() - t0);
    for (int ch = 0; ch < IN_CHANNELS; ch++) {
        double mean = sum[ch] / MEASURE;
        ESP_LOGI(TAG, "self-test slot %d: %.1f dBFS (peak %d, dc %d)", ch,
                 to_db(sq[ch] / MEASURE - mean * mean), peak[ch], (int)mean);
    }
    ESP_LOGI(TAG, "self-test: capture %.0f Hz (expected %d)", cap_hz, MUSE_AUDIO_RATE);
}

/* Goertzel power''')

replace_audio_block('/* Goertzel power', 'void muse_audio_loopback_test',
                    'void muse_audio_loopback_test')

replace_audio_block('void muse_audio_loopback_test(int volume)\n{',
                    'esp_err_t muse_audio_read', r'''static volatile bool s_aec_test_playing;
static int s_aec_test_seconds = 5;
static const int16_t *s_aec_test_pcm;
static size_t s_aec_test_pcm_frames;

static void aec_test_playback(void *arg)
{
    (void)arg;
    int16_t block[MUSE_AUDIO_CHUNK];
    uint32_t lfsr = 0xaec5eedu;
    if (s_aec_test_pcm && s_aec_test_pcm_frames) {
        for (size_t n = 0; n < s_aec_test_pcm_frames; n += MUSE_AUDIO_CHUNK) {
            size_t count = s_aec_test_pcm_frames - n < MUSE_AUDIO_CHUNK
                               ? s_aec_test_pcm_frames - n : MUSE_AUDIO_CHUNK;
            if (muse_audio_write(s_aec_test_pcm + n, count) != ESP_OK) break;
        }
        goto drained;
    }
    for (int n = 0; n < MUSE_AUDIO_RATE * s_aec_test_seconds; n += MUSE_AUDIO_CHUNK) {
        for (int i = 0; i < MUSE_AUDIO_CHUNK; i++) {
            lfsr = (lfsr >> 1) ^ (-(int32_t)(lfsr & 1u) & 0xd0000001u);
            block[i] = (lfsr & 1u) ? 8192 : -8192;
        }
        if (muse_audio_write(block, MUSE_AUDIO_CHUNK) != ESP_OK) break;
    }
drained:
    /* The producer finishing is not the audible end. Let the short DMA ring
     * drain while capture continues before publishing completion. */
    vTaskDelay(pdMS_TO_TICKS(250));
    s_aec_test_playing = false;
    vTaskDelete(NULL);
}

static void run_aec_measurement(const char *label, int seconds, size_t settle_frames,
                                const int16_t *pcm, size_t pcm_frames, bool inject_near)
{
    int16_t processed[MUSE_AUDIO_CHUNK];
    double window_sq = 0;
    size_t window_n = 0;
    int window = 0;
    muse_aec_test_start(settle_frames, inject_near ? pcm : NULL,
                        inject_near ? pcm_frames : 0);
    s_aec_test_seconds = seconds;
    s_aec_test_pcm = pcm;
    s_aec_test_pcm_frames = pcm_frames;
    s_aec_test_playing = true;
    if (xTaskCreate(aec_test_playback, "aec_test_play", 4096, NULL, 5, NULL) != pdPASS) {
        s_aec_test_playing = false;
        ESP_LOGE(TAG, "%s: playback task", label);
    }
    while (s_aec_test_playing) {
        if (muse_audio_read(processed, MUSE_AUDIO_CHUNK) != ESP_OK) break;
        for (int i = 0; i < MUSE_AUDIO_CHUNK; i++) {
            double sample = processed[i];
            window_sq += sample * sample;
        }
        window_n += MUSE_AUDIO_CHUNK;
        if (window_n >= MUSE_AUDIO_RATE / 2) {
            ESP_LOGI(TAG, "%s: processed[%d] %.1f dBFS, VAD %s", label, window++,
                     to_db(window_sq / window_n), muse_aec_vad_speech() ? "speech" : "quiet");
            window_sq = 0;
            window_n = 0;
        }
    }
    s_aec_test_pcm = NULL;
    s_aec_test_pcm_frames = 0;
    float raw_db, processed_db, erle_db, near_corr, near_gain_db;
    int near_lag;
    size_t measured, vad;
    if (muse_aec_test_result(&raw_db, &processed_db, &erle_db, &measured, &vad,
                             &near_corr, &near_gain_db, &near_lag)) {
        ESP_LOGI(TAG, "%s: raw MIC1 %.1f dBFS, processed %.1f dBFS, ERLE %.1f dB, "
                 "VAD %.1f%% over %.2fs",
                 label, raw_db, processed_db, erle_db, 100.0 * vad / measured,
                 (double)measured / MUSE_AUDIO_RATE);
        if (isfinite(near_corr)) {
            ESP_LOGI(TAG, "%s: injected near speech corr %+.3f, gain %+.1f dB, "
                     "lag %.2f ms", label, near_corr, near_gain_db,
                     1000.0 * near_lag / MUSE_AUDIO_RATE);
            int afe_delay = muse_aec_test_afe_delay();
            if (afe_delay != INT_MIN) {
                ESP_LOGI(TAG, "%s: AFE delay D %d samples (%.2f ms)", label, afe_delay,
                         1000.0 * afe_delay / MUSE_AUDIO_RATE);
            }
        }
    } else {
        ESP_LOGE(TAG, "%s: no processed samples", label);
    }
    if (muse_aec_pause(500)) {
        muse_aec_reset();
        muse_aec_resume();
    }
}

void muse_audio_loopback_test(int volume)
{
    if (muse_board->mic_init) {
        ESP_LOGW(TAG, "no speaker for loopback test");
        return;
    }
    enum { FRAMES = MUSE_AUDIO_RATE * 3 / 2, START = MUSE_AUDIO_RATE / 3,
           WINDOW = MUSE_AUDIO_RATE / 4, MAX_LAG = 1024, STEP = 4 };
    int16_t *sent = heap_caps_malloc(FRAMES * sizeof(int16_t), MUSE_BIG_CAPS);
    int16_t *cap = heap_caps_malloc(FRAMES * IN_CHANNELS * sizeof(int16_t), MUSE_BIG_CAPS);
    if (!sent || !cap) {
        free(sent);
        free(cap);
        return;
    }
    if (muse_aec_ready() && !muse_aec_pause(500)) {
        ESP_LOGE(TAG, "aec-map: could not pause feed task");
        free(sent);
        free(cap);
        return;
    }
    int map_volume = volume > 60 ? 60 : volume;
    muse_audio_set_volume(map_volume);
    muse_audio_set_mic_gain(0);
    uint32_t lfsr = 0x5eed1234;
    for (int n = 0; n < FRAMES; n += MUSE_AUDIO_CHUNK) {
        int count = FRAMES - n < MUSE_AUDIO_CHUNK ? FRAMES - n : MUSE_AUDIO_CHUNK;
        for (int i = 0; i < count; i++) {
            lfsr = (lfsr >> 1) ^ (-(int32_t)(lfsr & 1u) & 0xd0000001u);
            int16_t v = (lfsr & 1u) ? 8192 : -8192;
            sent[n + i] = v;
            s_out_stereo[2 * i] = s_out_stereo[2 * i + 1] = v;
        }
        esp_codec_dev_write(s_spk, s_out_stereo, count * OUT_CHANNELS * sizeof(int16_t));
        esp_codec_dev_read(s_mic, s_in_tdm, count * IN_CHANNELS * sizeof(int16_t));
        memcpy(cap + n * IN_CHANNELS, s_in_tdm, count * IN_CHANNELS * sizeof(int16_t));
    }
    ESP_LOGI(TAG, "aec-map: speaker vol %d, PRBS -12 dBFS, all input gains 0 dB, %d slots",
             map_volume, IN_CHANNELS);
    for (int ch = 0; ch < IN_CHANNELS; ch++) {
        double cap_sq = 0;
        int peak = 0;
        for (int i = START; i < START + WINDOW; i += STEP) {
            double v = cap[i * IN_CHANNELS + ch];
            cap_sq += v * v;
            if (abs((int)v) > peak) peak = abs((int)v);
        }
        float best_corr = 0;
        int best_lag = 0;
        for (int lag = 0; lag <= MAX_LAG; lag++) {
            double cross = 0, sent_sq = 0;
            for (int i = START; i < START + WINDOW; i += STEP) {
                double a = sent[i - lag];
                double b = cap[i * IN_CHANNELS + ch];
                cross += a * b;
                sent_sq += a * a;
            }
            float corr = (float)(cross / (sqrt(sent_sq * cap_sq) + 1e-9));
            if (fabsf(corr) > fabsf(best_corr)) {
                best_corr = corr;
                best_lag = lag;
            }
        }
        ESP_LOGI(TAG, "aec-map slot %d: %.1f dBFS, peak %d, lag %d samples (%.2f ms), corr %+.3f",
                 ch, to_db(cap_sq / (WINDOW / STEP)), peak, best_lag,
                 1000.0f * best_lag / MUSE_AUDIO_RATE, best_corr);
    }
    memset(s_out_stereo, 0, sizeof(s_out_stereo));
    esp_codec_dev_write(s_spk, s_out_stereo, sizeof(s_out_stereo));
    free(cap);
    free(sent);
    muse_aec_reset();
    muse_aec_resume();
    if (muse_aec_ready()) {
        run_aec_measurement("aec-test", 5, MUSE_AUDIO_RATE * 2, NULL, 0, false);
    }
    muse_audio_set_mic_gain(muse_settings_mic_gain());
    muse_audio_set_volume(muse_settings_volume());
}

void muse_audio_doubletalk_test(int volume)
{
    if (!muse_aec_ready() || muse_board->mic_init) {
        ESP_LOGE(TAG, "doubletalk-test: AEC unavailable");
        return;
    }
    int test_volume = volume > 60 ? 60 : volume;
    muse_audio_set_volume(test_volume);
    muse_audio_set_mic_gain(0);
    if (muse_aec_pause(500)) {
        muse_aec_reset();
        muse_aec_resume();
    }
    ESP_LOGI(TAG, "doubletalk-test: one 8 second burst; speak throughout");
    run_aec_measurement("doubletalk-test", 8, MUSE_AUDIO_RATE, NULL, 0, false);
    muse_audio_set_mic_gain(muse_settings_mic_gain());
    muse_audio_set_volume(muse_settings_volume());
}

void muse_audio_speech_aec_test(const int16_t *pcm, size_t frames, int volume)
{
    if (!muse_aec_ready() || muse_board->mic_init || !pcm || !frames) {
        ESP_LOGE(TAG, "speech-aec-test: AEC or speech unavailable");
        return;
    }
    int test_volume = volume > 60 ? 60 : volume;
    muse_audio_set_volume(test_volume);
    muse_audio_set_mic_gain(0);
    if (muse_aec_pause(500)) {
        muse_aec_reset();
        muse_aec_resume();
    }
    ESP_LOGI(TAG, "speech-aec-test: %.2fs synthetic reply at volume %d",
             (double)frames / MUSE_AUDIO_RATE, test_volume);
    run_aec_measurement("speech-aec-test", 0, 0, pcm, frames, false);
    ESP_LOGI(TAG, "speech-doubletalk-test: one second quiet gap");
    vTaskDelay(pdMS_TO_TICKS(1000));
    ESP_LOGI(TAG, "speech-doubletalk-test: adding reversed synthetic near-end at -12 dB");
    run_aec_measurement("speech-doubletalk-test", 0, 0, pcm, frames, true);
    muse_audio_set_mic_gain(muse_settings_mic_gain());
    muse_audio_set_volume(muse_settings_volume());
}

/* T-7373: silent AFE delay D with the AEC held bypassed (the between-replies
 * mode). Injects the reversed clip into MIC1/MIC2 digitally; nothing plays.
 * T-7374: mode 1 starts bypassed and turns the AEC on halfway, mode 2 the
 * reverse, with no reset, and reports D before, at and after the switch. */
void muse_audio_afe_delay_test(const int16_t *pcm, size_t frames, int mode)
{
    if (!muse_aec_ready() || muse_board->mic_init || !pcm || !frames) {
        ESP_LOGE(TAG, "afe-delay-test: AEC or speech unavailable");
        return;
    }
    int16_t processed[MUSE_AUDIO_CHUNK];
    muse_audio_set_mic_gain(0);
    if (muse_aec_pause(500)) {
        muse_aec_reset();
        muse_aec_resume();
    }
    static const char *const mode_name[] = {"AEC held bypassed", "AEC bypassed->on halfway",
                                            "AEC on->bypassed halfway"};
    if (mode < 0 || mode > 2) mode = 0;
    ESP_LOGI(TAG, "afe-delay-test: silent, %s, %.2fs reversed near-end at -12 dB",
             mode_name[mode], (double)frames / MUSE_AUDIO_RATE);
    muse_aec_test_hold_bypass(mode != 2);
    muse_aec_test_toggle(mode != 0);
    muse_aec_test_start(0, pcm, frames);
    /* Read past the injection by 0.5 s so the lag search has output to cover. */
    for (size_t got = 0; got < frames + MUSE_AUDIO_RATE / 2; got += MUSE_AUDIO_CHUNK) {
        if (muse_audio_read(processed, MUSE_AUDIO_CHUNK) != ESP_OK) break;
    }
    float raw_db, processed_db, erle_db, near_corr, near_gain_db;
    int near_lag;
    size_t measured, vad;
    size_t aec_on_blocks = muse_aec_test_aec_on_blocks();
    bool got = muse_aec_test_result(&raw_db, &processed_db, &erle_db, &measured, &vad,
                                    &near_corr, &near_gain_db, &near_lag);
    if (mode != 0) {
        int td[3];
        float tc[3];
        size_t on[2];
        if (muse_aec_test_toggle_result(td, tc, on)) {
            static const char *const win[] = {"before switch", "around switch (sliding 2048: max D of windows with |corr| >= 0.5, min corr)", "after switch"};
            for (int k = 0; k < 3; k++) {
                if (td[k] != INT_MIN) {
                    ESP_LOGI(TAG, "afe-toggle-test: %s: D %d samples (%.2f ms), corr %+.3f", win[k],
                             td[k], 1000.0 * td[k] / MUSE_AUDIO_RATE, tc[k]);
                } else {
                    ESP_LOGW(TAG, "afe-toggle-test: %s: no estimate", win[k]);
                }
            }
            ESP_LOGI(TAG, "afe-toggle-test: aec_on_blocks before %u after %u",
                     (unsigned)on[0], (unsigned)on[1]);
            unsigned steps, lifted;
            int64_t step_min, step_max;
            muse_aec_test_stamp_stats(&steps, &step_min, &step_max, &lifted);
            ESP_LOGI(TAG, "afe-toggle-test: source stamps: %u steps, step vs nominal %lld..%lld us, "
                     "EPC1 clock lifted (late) %u", steps, (long long)step_min, (long long)step_max,
                     lifted);
            int64_t rep = muse_aec_test_repeat_at();
            bool cut_on, cfg_ok;
            int cut_feed, cut_fetch;
            unsigned marks, skipped;
            muse_aec_cut_state(&cut_on, &cfg_ok, &cut_feed, &cut_fetch, &marks, &skipped);
            if (rep != INT64_MIN) {
                ESP_LOGI(TAG, "afe-toggle-test: output change point at B%+lld samples (cut %s; "
                         "the cut drops B-512..B)", (long long)rep, cut_on ? "ON" : "off");
            } else {
                ESP_LOGI(TAG, "afe-toggle-test: one alignment before and after (no change point; cut %s)",
                         cut_on ? "ON" : "off");
            }
            ESP_LOGI(TAG, "afe-toggle-test: cut marks %u, skipped (no bypassed output) %u, feed %d fetch %d%s",
                     marks, skipped, cut_feed, cut_fetch, cfg_ok ? "" : " UNMEASURED config");
        } else {
            ESP_LOGW(TAG, "afe-toggle-test: the switch never happened");
        }
    }
    if (got && isfinite(near_corr)) {
        ESP_LOGI(TAG, "afe-delay-test: corr %+.3f, gain %+.1f dB, lag %.2f ms, aec_on_blocks %u",
                 near_corr, near_gain_db, 1000.0 * near_lag / MUSE_AUDIO_RATE,
                 (unsigned)aec_on_blocks);
        int afe_delay = muse_aec_test_afe_delay();
        if (afe_delay != INT_MIN) {
            ESP_LOGI(TAG, "afe-delay-test: AFE delay D %d samples (%.2f ms) over the whole clip, AEC %s",
                     afe_delay, 1000.0 * afe_delay / MUSE_AUDIO_RATE,
                     mode ? "toggled" : aec_on_blocks ? "NOT bypassed" : "bypassed");
        }
    } else {
        ESP_LOGE(TAG, "afe-delay-test: no estimate");
    }
    if (muse_aec_pause(500)) {
        muse_aec_reset();
        muse_aec_resume();
    }
    muse_audio_set_mic_gain(muse_settings_mic_gain());
}

esp_err_t muse_audio_read''')

replace_audio('''        } else if (esp_codec_dev_read(s_mic, s_in_stereo, n * CHANNELS * sizeof(int16_t)) != ESP_CODEC_DEV_OK) {
            return ESP_FAIL;
        }
        for (size_t i = 0; i < n; i++) {
            float x = muse_board->mic_init ? (float)mono[i] * s_mic_scale
                     : muse_board->mic_slot < 0 ? 0.5f * ((float)s_in_stereo[2 * i] + (float)s_in_stereo[2 * i + 1])
                                                : (float)s_in_stereo[2 * i + muse_board->mic_slot];''',
              '''        } else if (esp_codec_dev_read(s_mic, s_in_tdm, n * IN_CHANNELS * sizeof(int16_t)) != ESP_CODEC_DEV_OK) {
            return ESP_FAIL;
        }
        for (size_t i = 0; i < n; i++) {
            float x = muse_board->mic_init ? (float)mono[i] * s_mic_scale
                     : muse_board->mic_slot < 0 ? 0.5f * ((float)s_in_tdm[IN_CHANNELS * i] + (float)s_in_tdm[IN_CHANNELS * i + 1])
                                                : (float)s_in_tdm[IN_CHANNELS * i + muse_board->mic_slot];''')
replace_audio('n * CHANNELS * sizeof(int16_t)) != ESP_CODEC_DEV_OK',
              'n * OUT_CHANNELS * sizeof(int16_t)) != ESP_CODEC_DEV_OK')

replace_audio_block('esp_err_t muse_audio_read(int16_t *mono, size_t frames)\n{',
                    'esp_err_t muse_audio_write', r'''static esp_err_t aec_capture(int16_t *tdm, size_t frames)
{
    return esp_codec_dev_read(s_mic, tdm, frames * IN_CHANNELS * sizeof(*tdm)) == ESP_CODEC_DEV_OK
               ? ESP_OK : ESP_FAIL;
}

esp_err_t muse_audio_read(int16_t *mono, size_t frames)
{
    if (muse_aec_ready() && !muse_board->mic_init) {
        if (muse_aec_start(aec_capture) != ESP_OK) return ESP_FAIL;
        muse_aec_stamp_begin();   /* EPC1: stamp of this chunk's first sample */
        while (frames) {
            size_t ready = muse_aec_take(mono, frames);
            if (!ready) return ESP_FAIL;
            mono += ready;
            frames -= ready;
        }
        return ESP_OK;
    }
    while (frames) {
        size_t n = frames > MUSE_AUDIO_CHUNK ? MUSE_AUDIO_CHUNK : frames;
        if (muse_board->mic_init) {
            if (muse_board->mic_read(mono, n) != ESP_OK) return ESP_FAIL;
        } else if (esp_codec_dev_read(s_mic, s_in_tdm,
                                      n * IN_CHANNELS * sizeof(int16_t)) != ESP_CODEC_DEV_OK) {
            return ESP_FAIL;
        }
        for (size_t i = 0; i < n; i++) {
            float x = muse_board->mic_init ? (float)mono[i] * s_mic_scale
                                           : (float)s_in_tdm[IN_CHANNELS * i + 1];
            float y = s_hpf_a * (s_hpf_y1 + x - s_hpf_x1);
            s_hpf_x1 = x;
            s_hpf_y1 = y;
            mono[i] = (int16_t)(y > 32767 ? 32767 : (y < -32768 ? -32768 : y));
        }
        mono += n;
        frames -= n;
    }
    return ESP_OK;
}

bool muse_audio_aec_ready(void) { return muse_aec_ready(); }
bool muse_audio_vad_speech(void) { return muse_aec_vad_speech(); }

esp_err_t muse_audio_write''')

# Speaker writes can now come from the SSEED playback task while capture stays
# on Muse's voice task. Serialize only writers (and codec power/setters) so a
# blocking 20 ms capture and 20 ms playback can still run concurrently.
replace_audio_block('esp_err_t muse_audio_write(const int16_t *mono, size_t frames)\n{',
                    'float muse_audio_dbfs', r'''esp_err_t muse_audio_write(const int16_t *mono, size_t frames)
{
    if (muse_board->mic_init) {
        (void)mono;
        vTaskDelay(pdMS_TO_TICKS((frames * 1000 + MUSE_AUDIO_RATE - 1) / MUSE_AUDIO_RATE));
        return ESP_OK;
    }
    lock();
    esp_err_t status = ESP_OK;
    /* Speaker off still plays silence at the same pace, so captions timed to
     * the audio scroll as if it were heard. */
    bool mute = !muse_settings_speaker_on();
    while (frames) {
        size_t n = frames > MUSE_AUDIO_CHUNK ? MUSE_AUDIO_CHUNK : frames;
        for (size_t i = 0; i < n; i++) {
            s_out_stereo[2 * i] = mute ? 0 : mono[i];
            s_out_stereo[2 * i + 1] = mute ? 0 : mono[i];
        }
        if (esp_codec_dev_write(s_spk, s_out_stereo,
                                n * OUT_CHANNELS * sizeof(int16_t)) != ESP_CODEC_DEV_OK) {
            status = ESP_FAIL;
            break;
        }
        mono += n;
        frames -= n;
    }
    unlock();
    return status;
}

float muse_audio_dbfs''')

audio_header = esp / 'components/muse/muse_audio.h'
changes[audio_header] = original(audio_header).replace(
    '/* Blocking read of `frames` mono samples (mic pair mixed down). */',
    '/* True when the board-specific AFE is producing echo-cancelled mono. */\n'
    'bool muse_audio_aec_ready(void);\n'
    'bool muse_audio_vad_speech(void);\n\n'
    '/* Blocking read of `frames` echo-cancelled mono samples. */')
changes[audio_header] = changes[audio_header].replace(
    'void muse_audio_loopback_test(int volume);',
    'void muse_audio_loopback_test(int volume);\n'
    '/* One cued AEC burst for physical double-talk validation. */\n'
    'void muse_audio_doubletalk_test(int volume);\n'
    '/* Play decoded synthetic speech while measuring the board AFE. */\n'
    'void muse_audio_speech_aec_test(const int16_t *pcm, size_t frames, int volume);\n'
    '/* T-7373: silent AFE delay D with the AEC held bypassed. */\n'
    'void muse_audio_afe_delay_test(const int16_t *pcm, size_t frames, int mode);')

voice = esp / 'components/muse/muse_voice.c'
changes[voice] = original(voice).replace(
    '''    if (barge_in) {
        /* Pressed during playback: the queued tail of the reply is still sounding. */
        for (int i = 0; i < SETTLE_CHUNKS; i++) {
            muse_audio_read(s_chunk, MUSE_AUDIO_CHUNK);
        }
    } else {''',
    '''    if (barge_in && !muse_audio_aec_ready()) {
        /* Without AEC, discard the queued tail of the reply. With AEC, keep
         * the user's first words so talk-over-playback remains responsive. */
        for (int i = 0; i < SETTLE_CHUNKS; i++) {
            muse_audio_read(s_chunk, MUSE_AUDIO_CHUNK);
        }
    } else if (!barge_in) {''')
replace_changed(voice,
                '#include "muse_state.h"\n',
                '#include "muse_state.h"\n#include "muse_sseed_voice.h"\n')
replace_changed(voice,
                '''/* One 20 ms idle read: feeds the pre-roll ring and the settings mic meter. */
static void idle_capture(void)
{
    if (muse_audio_read(s_chunk, MUSE_AUDIO_CHUNK) != ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(20));
        return;
    }''',
                '''/* One 20 ms idle read: feeds the pre-roll ring, SSEED voice loop and meter. */
static void idle_capture(void)
{
    if (muse_audio_read(s_chunk, MUSE_AUDIO_CHUNK) != ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(20));
        return;
    }
    muse_sseed_voice_capture(s_chunk, MUSE_AUDIO_CHUNK, muse_audio_vad_speech());
''')
replace_changed(voice,
                '''        return ESP_FAIL;
    }
    /* Stack in PSRAM if there is any (this task never writes flash) to spare internal RAM for Wi-Fi/BLE. */''',
                '''        return ESP_FAIL;
    }
#if CONFIG_MUSE_SSEED_VOICE
    if (muse_sseed_voice_start() != ESP_OK) {
        ESP_LOGW(TAG, "SSEED voice bridge unavailable");
    }
#endif
    /* Stack in PSRAM if there is any (this task never writes flash) to spare internal RAM for Wi-Fi/BLE. */''')
replace_changed(voice,
                'static volatile bool s_loopback;\n',
                'static volatile bool s_loopback;\nstatic volatile bool s_doubletalk;\nstatic volatile int s_afedelay;   /* T-7373/T-7374: 0 none, else mode + 1 */\n')
replace_changed(voice,
                'bool rest = asleep && battery && !s_chirp && !s_mp3test && !s_loopback;',
                'bool rest = asleep && battery && !s_chirp && !s_mp3test && !s_loopback && !s_doubletalk && !s_afedelay;\n'
                '#if CONFIG_MUSE_SSEED_VOICE\n'
                '            /* Live stays listening asleep; Capture+SD keeps recording.\n'
                '             * Serial >nap remains an explicit forced exception until wake. */\n'
                '            rest = rest && ((!muse_sseed_voice_effective_live()\n'
                '                            && !muse_sseed_voice_capture_wanted())\n'
                '                           || muse_input_forced_nap());\n'
                '#endif')
replace_changed(voice,
                '''            if (s_loopback) {
                s_loopback = false;
                muse_audio_loopback_test(muse_settings_volume());
                pre_reset();
            }''',
                '''            if (s_loopback) {
                s_loopback = false;
                muse_audio_loopback_test(muse_settings_volume());
                pre_reset();
            }
            if (s_doubletalk) {
                s_doubletalk = false;
                muse_audio_doubletalk_test(muse_settings_volume());
                pre_reset();
            }
            if (s_afedelay) {   /* T-7373/T-7374: silent AFE delay tests */
                int mode = s_afedelay - 1;
                s_afedelay = 0;
                int16_t *pcm = NULL;
                size_t n = muse_hatch_mp3_selftest(&pcm);
                if (muse_audio_aec_ready()) muse_audio_afe_delay_test(pcm, n, mode);
                free(pcm);
                pre_reset();
            }''')
replace_changed(voice,
                '''                for (size_t i = 0; i < n; i += MUSE_AUDIO_CHUNK) {
                    muse_audio_write(pcm + i, n - i < MUSE_AUDIO_CHUNK ? n - i : MUSE_AUDIO_CHUNK);
                }
                free(pcm);''',
                '''                if (muse_audio_aec_ready()) {
                    muse_audio_speech_aec_test(pcm, n, muse_settings_volume());
                } else {
                    for (size_t i = 0; i < n; i += MUSE_AUDIO_CHUNK) {
                        muse_audio_write(pcm + i, n - i < MUSE_AUDIO_CHUNK ? n - i : MUSE_AUDIO_CHUNK);
                    }
                }
                free(pcm);''')
replace_changed(voice,
                '''void muse_voice_request_loopback(void)
{
    s_loopback = true;
    muse_state_nudge();
}
''',
                '''void muse_voice_request_loopback(void)
{
    s_loopback = true;
    muse_state_nudge();
}

void muse_voice_request_doubletalk(void)
{
    s_doubletalk = true;
    muse_state_nudge();
}

void muse_voice_request_afedelay(int mode)
{
    s_afedelay = mode + 1;
    muse_state_nudge();
}
''')

voice_header = esp / 'components/muse/muse_voice.h'
replace(voice_header,
        'void muse_voice_request_loopback(void);',
        'void muse_voice_request_loopback(void);\n'
        'void muse_voice_request_doubletalk(void);\n'
        'void muse_voice_request_afedelay(int mode);')

ble = esp / 'components/muse/muse_ble.c'
replace(ble,
        '''    } else if (!strcmp(cmd, "test.loopback")) {
        muse_voice_request_loopback();''',
        '''    } else if (!strcmp(cmd, "test.loopback")) {
        if (!strcmp(v, "talk")) muse_voice_request_doubletalk();
        else if (!strcmp(v, "voice")) muse_voice_request_mp3test();
        else muse_voice_request_loopback();''')

# The unpaired upstream Muse brings up Meta's BLE setup service at every boot,
# retaining about 42 KiB of internal SRAM.  The SSEED image already has its
# Wi-Fi list in NVS and cannot use Meta pairing without a service token, so
# leave that stack off while the Echo bridge is enabled.  Disabling the bridge
# restores upstream BLE behavior without changing stored credentials.
app = esp / 'main/app.c'
replace(app,
        '''    if (!setup_complete) {
        // Unpaired devices advertise automatically — no button press is needed''',
        '''#if CONFIG_MUSE_SSEED_VOICE
    ui_set_ble("off");
    ESP_LOGI(TAG, "SSEED voice mode: BLE setup disabled for internal-RAM headroom");
#else
    if (!setup_complete) {
        // Unpaired devices advertise automatically — no button press is needed''')
replace(app,
        '''#endif
    }

    // Dev override: CONFIG_HOMEHUB_WIFI_SSID lets us skip BLE provisioning''',
        '''#endif
    }
#endif

    // Dev override: CONFIG_HOMEHUB_WIFI_SSID lets us skip BLE provisioning''')
replace(app,
        'static void start_ble_setup_server_if_needed(void) {\n    if (s_ble_started) return;\n',
        'static bool start_ble_setup_server_if_needed(void) {\n    if (ble_server_is_started()) return true;\n')
replace(app,
        '''    ble_server_start(identity_ble_name(), &cb);
    s_ble_started = true;
    heap_snapshot("after ble_start");
}''',
        '''    ble_server_start(identity_ble_name(), &cb);
    if (!ble_server_is_started()) return false;
    heap_snapshot("after ble_start");
    return true;
}''')
replace(app, 'static bool s_ble_started = false;\n', '')
replace(app, '    if (!s_ble_started) return true;\n    ESP_LOGI',
        '    if (!ble_server_is_started()) return true;\n    ESP_LOGI')
replace(app,
        '''        if (!s_ble_started) return true;
        if (!ble_server_power_off()) return false;
        s_ble_started = false;''',
        '''        if (!ble_server_is_started()) return true;
        if (!ble_server_power_off()) return false;''')
replace(app,
        '''    if (!s_ble_started) start_ble_setup_server_if_needed();
    if (!ble_server_is_started()) return false;''',
        '''    if (!start_ble_setup_server_if_needed()) return false;''')
replace(app, '    return s_ble_started && ble_server_is_started();',
        '    return ble_server_is_started();')
replace(app, '                if (s_ble_started) {', '                if (ble_server_is_started()) {')
replace(app,
        '''    start_ble_setup_server_if_needed();
    enter_advertising_state(reason);''',
        '''    if (!start_ble_setup_server_if_needed()) {
        ui_set_ble("off");
        return;
    }
    enter_advertising_state(reason);''')
replace(app,
        '    if (advertise) start_ble_setup_server_if_needed();\n',
        '''    if (advertise && !start_ble_setup_server_if_needed()) {
        ui_set_ble("off");
        return;
    }
''')
replace(app,
        '''        start_ble_setup_server_if_needed();
        ble_server_set_companion_advertising(true);
        ble_coex_set_active(true);
        ui_set_ble("companion");''',
        '''        if (start_ble_setup_server_if_needed()) {
            ble_server_set_companion_advertising(true);
            ble_coex_set_active(true);
            ui_set_ble("companion");
        }''')
replace(app,
        '        ESP_LOGI(TAG, "BLE advertising; press the button to confirm pairing");',
        '''        if (ble_server_is_started()) {
            ESP_LOGI(TAG, "BLE advertising; press the button to confirm pairing");
        }''')

ble_server = esp / 'main/ble_server.c'
replace(ble_server,
        'static void start_advertising(void) {\n    if (s_shutting_down) return;\n',
        'static void start_advertising(void) {\n    if (s_shutting_down || !s_device_name) return;\n')
replace(ble_server,
        '    nimble_port_freertos_deinit();\n',
        '    vTaskDelete(NULL);\n')
replace(ble_server,
        '''void ble_server_start(const char *device_name, const ble_callbacks_t *cb) {
    if (s_started) return;''',
        '''void ble_server_start(const char *device_name, const ble_callbacks_t *cb) {
#if CONFIG_MUSE_SSEED_VOICE
    /* Enforce the memory budget for every caller, including saved settings. */
    return;
#endif
    static atomic_flag starting = ATOMIC_FLAG_INIT;
    if (atomic_flag_test_and_set(&starting)) return;
    if (s_started || s_shutting_down) goto done;''')
replace(ble_server,
        '''    if (!s_rx_mutex) {
        ESP_LOGE(TAG, "failed to create RX mutex");
        return;
    }
    s_tx_mutex = xSemaphoreCreateMutex();''',
        '''    if (!s_tx_mutex) s_tx_mutex = xSemaphoreCreateMutex();
    if (!s_rx_mutex || !s_tx_mutex) {
        ESP_LOGE(TAG, "failed to create BLE mutexes");
        goto done;
    }''')
replace(ble_server,
        '''        ESP_LOGE(TAG, "coprocessor BT controller: %s", esp_err_to_name(hosted_err));
        return;''',
        '''        ESP_LOGE(TAG, "coprocessor BT controller: %s", esp_err_to_name(hosted_err));
        goto done;''')
replace(ble_server,
        '    nimble_port_init();\n',
        '''    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NimBLE startup failed: %s", esp_err_to_name(err));
        goto done;   /* The port unwinds its own failed initialization. */
    }
''')
for registration in ('gatts_count_cfg', 'gatts_add_svcs', 'ft gatts_count_cfg', 'ft gatts_add_svcs',
                     'companion gatts_count_cfg', 'companion gatts_add_svcs'):
    indent = '        ' if registration.startswith('companion') else '    '
    replace(ble_server,
            f'{indent}if (rc != 0) ESP_LOGE(TAG, "{registration} rc=%d", rc);',
            f'{indent}if (rc != 0) {{\n'
            f'{indent}    ESP_LOGE(TAG, "{registration} rc=%d", rc);\n'
            f'{indent}    goto deinit;\n'
            f'{indent}}}')
replace(ble_server,
        '    ble_svc_gap_device_name_set(device_name);\n',
        '''    rc = ble_svc_gap_device_name_set(device_name);
    if (rc != 0) {
        ESP_LOGE(TAG, "GAP device name failed: %d", rc);
        goto deinit;
    }
''')
replace(ble_server,
        '''    nimble_port_freertos_init(host_task);
    s_started = true;
}''',
        '''    /* The SDK's FreeRTOS wrapper discards task-creation failure. */
    if (xTaskCreatePinnedToCore(host_task, "nimble_host", NIMBLE_HS_STACK_SIZE, NULL,
                                configMAX_PRIORITIES - 4, NULL, NIMBLE_CORE) != pdPASS) {
        ESP_LOGE(TAG, "NimBLE host task allocation failed");
        goto deinit;
    }
    s_started = true;
    goto done;

deinit:
    err = nimble_port_deinit();
    if (err != ESP_OK) {
        /* A partially deinitialized stack cannot safely start again. */
        s_shutting_down = true;
        ESP_LOGE(TAG, "NimBLE startup cleanup failed: %s", esp_err_to_name(err));
    }
done:
    atomic_flag_clear(&starting);
}''')
# T-5855 buttons. In SSEED mode BOOT is tap = sleep toggle, hold = push-to-talk
# to Echo (never Meta PTT); asleep, a press only wakes. Touch never wakes.
muse_input = esp / 'components/muse/muse_input.c'
muse_input_h = esp / 'components/muse/muse_input.h'
replace(muse_input_h,
        '/* PTT events are posted to `queue` (items are muse_input_event_t). */\n',
        '/* True only while the serial >nap exception is held; screen wake clears it. */\n'
        'bool muse_input_forced_nap(void);\n\n'
        '/* PTT events are posted to `queue` (items are muse_input_event_t). */\n')
replace(muse_input,
        '#include "muse_state.h"\n',
        '#include "muse_state.h"\n#if CONFIG_MUSE_SSEED_VOICE\n#include "muse_sseed_voice.h"\n#endif\n')
replace(muse_input,
        'static volatile bool s_nap_now;   /* ">nap": asleep, as if on battery, nap without waiting WIFI_NAP_MS */\n',
        'static volatile bool s_nap_now;   /* ">nap": asleep, as if on battery, nap without waiting WIFI_NAP_MS */\n'
        'bool muse_input_forced_nap(void) { return s_nap_now; }\n')
replace(muse_input,
        '''static void talk_button(unsigned ev)
{
    bool talk_down = s_talk_down;''',
        '''#if CONFIG_MUSE_SSEED_VOICE
static void sseed_talk_up(void)
{
    if (muse_sseed_voice_ptt_up()) set_asleep(true, "BOOT tap");
}

/* SSEED (T-5855): BOOT tap sleeps, BOOT hold is push-to-talk to Echo. */
static void sseed_talk_button(unsigned ev)
{
    static bool swallow;
    bool down = s_talk_down;
    bool released = ev & MUSE_BTN_TALK_RELEASE;
    if ((down || swallow) && released) {
        if (down) sseed_talk_up();
        down = swallow = false;
        released = false;
    }
    if (!down && !swallow && (ev & MUSE_BTN_TALK_PRESS)) {
        muse_state_poke();
        if (muse_state_asleep()) {
            set_asleep(false, muse_board->talk_button);   /* wake only, no talk */
            swallow = true;
        } else if (muse_menu_is_open()) {
            if (!muse_board->keyboard) muse_menu_key(MUSE_MENU_SELECT);
            swallow = true;
        } else {
            muse_sseed_voice_ptt_down();
            down = true;
        }
    }
    if ((down || swallow) && released) {
        if (down) sseed_talk_up();
        down = swallow = false;
    }
    s_talk_down = down;
}
#endif

static void talk_button(unsigned ev)
{
#if CONFIG_MUSE_SSEED_VOICE
    sseed_talk_button(ev);
    return;
#endif
    bool talk_down = s_talk_down;''')

# SSEED console is '>'-prefixed only (the operator heard the built-in voice test
# play on a USB replug: echoed log text fed bare 'm' keys back in). Bare
# single-key bench actions (m, a, s, p, z, w, d, u) are ignored; bench PTT
# moves to '>ptt=down' / '>ptt=up'.
replace(muse_input,
        '''        if (c == 'm') {
            muse_voice_request_mp3test();''',
        '''#if CONFIG_MUSE_SSEED_VOICE
        if (c != '>') {
            continue;   /* bare keys are noise here; commands start with '>' */
        }
#endif
        if (c == 'm') {
            muse_voice_request_mp3test();''')
# T-5856: capture keeps the voice task out of rest (the mic must run), and
# upstream only pauses the display and lowers the CPU when voice is resting,
# so LVGL kept rendering into a sleeping panel at full CPU (sweep 2: 192 mA).
replace(muse_input,
        '''    bool pause = muse_board->display_pause && muse_state_on_battery() && muse_state_asleep()
                 && muse_ui_dark() && muse_voice_resting();''',
        '''    bool pause = muse_board->display_pause && muse_state_on_battery() && muse_state_asleep()
                 && muse_ui_dark()
#if CONFIG_MUSE_SSEED_VOICE
                 && (muse_input_forced_nap()
                     || (!muse_sseed_voice_effective_live()
                         && (muse_voice_resting() || muse_sseed_voice_capture_wanted())))
#else
                 && muse_voice_resting()
#endif
                 ;''')
# T-5856: 1f5256b once kept set_cpu_low() out of capture while chasing the
# battery-capture hang; the real cause was the io-mux lock-order deadlock
# (muse_board_iomux_guard), so capture may drop the CPU again while asleep.
# T-5856 power-budget logger readout (board_waveshare_s3_185b.c).
replace(muse_input,
        '''    if (!strncmp(line, "face=", 5)) {''',
        '''#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
    if (!strcmp(line, "gauge") || !strcmp(line, "gauge.reset")) {
        extern void muse_185b_gauge_dump(bool reset);
        muse_185b_gauge_dump(!strcmp(line, "gauge.reset"));
        return true;
    }
    if (!strncmp(line, "gauge.boot=", 11)) {   /* T-5782: one boot's rows */
        extern void muse_185b_gauge_sd_boot(const char *id);
        muse_185b_gauge_sd_boot(line + 11);
        return true;
    }
    if (!strcmp(line, "gauge.notes")) {   /* T-5782: all note lines in GAUGE.CSV */
        extern void muse_185b_gauge_sd_notes(void);
        muse_185b_gauge_sd_notes();
        return true;
    }
    if (!strcmp(line, "gauge.sd")) {
        extern void muse_185b_gauge_sd_dump(void);
        muse_185b_gauge_sd_dump();
        return true;
    }
#if CONFIG_ESP_TASK_WDT_EN
    /* T-5856: prove the panic and core-dump path on this board (hangdiag only). */
    if (!strcmp(line, "crash=intwdt")) {
        printf("@crash intwdt: interrupts off, spinning\\n");
        fflush(stdout);
        vTaskDelay(pdMS_TO_TICKS(100));
        portDISABLE_INTERRUPTS();
        for (;;) {
        }
    }
    if (!strcmp(line, "crash=abort")) {
        printf("@crash abort\\n");
        fflush(stdout);
        vTaskDelay(pdMS_TO_TICKS(100));
        abort();
    }
#endif
    if (!strcmp(line, "glog=off") || !strcmp(line, "glog=on")) {   /* T-5856 hang bisect */
        extern void muse_185b_glog_set(bool off);
        muse_185b_glog_set(!strcmp(line, "glog=off"));
        return true;
    }
    if (!strcmp(line, "gauge.rtc")) {
        extern void muse_185b_gauge_rtc_dump(void);
        muse_185b_gauge_rtc_dump();
        return true;
    }
    if (!strcmp(line, "rtc")) {
        extern void muse_185b_rtc_dump(void);
        muse_185b_rtc_dump();
        return true;
    }
    if (!strncmp(line, "rtc.set=", 8)) {
        extern void muse_185b_rtc_set(const char *iso);
        muse_185b_rtc_set(line + 8);
        return true;
    }
    if (!strncmp(line, "sdclk=", 6)) {   /* T-5856 hang bisect: SD clock, reboots */
        extern void muse_185b_sdclk_set(const char *arg);
        muse_185b_sdclk_set(line + 6);
        return true;
    }
    extern volatile int g_muse_sd_maint;   /* T-6187: pause the recorder watchdog */
    if (!strcmp(line, "sd.format=wipe")) {   /* destroys the card's contents */
        extern void muse_185b_sd_format_wipe(void);
        g_muse_sd_maint++;
        muse_185b_sd_format_wipe();
        g_muse_sd_maint--;
        return true;
    }
    if (!strcmp(line, "rm.raw")) {
        extern void muse_185b_sd_rm_raw(void);
        g_muse_sd_maint++;
        muse_185b_sd_rm_raw();
        g_muse_sd_maint--;
        return true;
    }
    if (!strcmp(line, "ls")) {
        extern void muse_185b_sd_ls(void);
        g_muse_sd_maint++;
        muse_185b_sd_ls();
        g_muse_sd_maint--;
        return true;
    }
    if (!strcmp(line, "records")) {
        extern void muse_185b_records_dump(void);
        muse_185b_records_dump();
        return true;
    }
    if (!strcmp(line, "sd")) {
        extern void muse_185b_sd_bench(void);
        g_muse_sd_maint++;
        muse_185b_sd_bench();
        g_muse_sd_maint--;
        return true;
    }
#endif
#if CONFIG_MUSE_SSEED_VOICE
    if (!strcmp(line, "stack")) {   /* T-5856 recorder stack high-water mark */
        muse_sseed_voice_stack_report();
        return true;
    }
    if (!strcmp(line, "recstat")) {
        muse_sseed_voice_record_status();
        return true;
    }
    if (!strcmp(line, "voice") || !strcmp(line, "voice.log") ||
        !strncmp(line, "voice.trace=", 12)) {
        muse_sseed_voice_diag_console(line);
        return true;
    }
    if (!strcmp(line, "mqtt") || !strncmp(line, "mqtt.", 5) ||
        !strncmp(line, "uplink.force=", 13)) {   /* ADR-251 B4; mqtt=on|off stays T-5782 */
        muse_sseed_voice_mqtt_console(line);
        return true;
    }
    if (!strncmp(line, "recstall.test=", 14)) {   /* T-6187 bench fault injection */
        unsigned s = (unsigned)strtoul(line + 14, NULL, 10);
        if (s == 0 || s > 600) {
            printf("@recstall.test refused: 1-600 s\\n");
        } else {
            muse_sseed_voice_rec_test_stall(s);
        }
        return true;
    }
    if (!strcmp(line, "rec=off") || !strcmp(line, "rec=on")) {   /* T-5856 hang bisect */
        muse_sseed_voice_rec_pause(!strcmp(line, "rec=off"));
        printf("@rec %s\\n", muse_sseed_voice_rec_paused() ? "off" : "on");
        return true;
    }
    if (!strcmp(line, "peak")) {   /* T-5856: recorded-stream max |sample| since last read */
        muse_sseed_voice_peak_report();
        return true;
    }
    if (!strcmp(line, "aecidle=block") || !strcmp(line, "aecidle=poll")) {   /* T-5782 bench */
        extern void muse_aec_idle_block(bool block);
        muse_aec_idle_block(!strcmp(line, "aecidle=block"));
        printf("@aecidle %s\\n", line + 8);
        return true;
    }
    if (!strcmp(line, "mqtt=on") || !strcmp(line, "mqtt=off")) {   /* T-5782 bench */
        muse_sseed_voice_mqtt_enable(!strcmp(line, "mqtt=on"));
        return true;
    }
    if (!strcmp(line, "slim=on") || !strcmp(line, "slim=off")) {   /* T-5856 slim capture A/B */
        muse_sseed_voice_slim_enable(!strcmp(line, "slim=on"));
        return true;
    }
    if (!strncmp(line, "wake.ms=", 8)) {   /* T-5856 bench: slim wake settle time */
        extern void muse_185b_codec_wake_settle(uint32_t ms);
        muse_185b_codec_wake_settle((uint32_t)atoi(line + 8));
        return true;
    }
    if (!strcmp(line, "cpucap=on") || !strcmp(line, "cpucap=off")) {   /* T-5856 CPU cap A/B */
        muse_sseed_voice_cpu_cap_enable(!strcmp(line, "cpucap=on"));
        return true;
    }
    if (!strncmp(line, "gpioscan=", 9)) {   /* T-6108 bench: is the PWR button visible? */
        extern void muse_185b_gpioscan(int secs);
        muse_185b_gpioscan(atoi(line + 9));
        return true;
    }
    if (!strcmp(line, "fps=on") || !strcmp(line, "fps=off")) {   /* display perf probe */
        extern void muse_185b_fps(bool on);
        muse_185b_fps(!strcmp(line, "fps=on"));
        return true;
    }
    if (!strncmp(line, "fps.stress=", 11)) {
        extern void muse_185b_fps_stress(int secs);
        muse_185b_fps_stress(atoi(line + 11));
        return true;
    }
    if (!strcmp(line, "te=on") || !strcmp(line, "te=off")) {   /* tearing-effect sync A/B */
        extern void muse_185b_te(bool on);
        muse_185b_te(!strcmp(line, "te=on"));
        return true;
    }
    if (!strcmp(line, "imu=off")) {   /* T-5782 bench: QMI8658 accel+gyro+osc off until reboot */
        extern void muse_185b_imu_power_down(void);
        muse_185b_imu_power_down();
        printf("@imu off\\n");
        return true;
    }
    if (!strcmp(line, "touch.rst=on") || !strcmp(line, "touch.rst=off")) {   /* T-5782 bench */
        extern void muse_185b_touch_reset_hold(bool hold);
        muse_185b_touch_reset_hold(!strcmp(line, "touch.rst=on"));
        return true;
    }
    if (!strcmp(line, "tasks")) {   /* T-5782: per-task runtime since boot */
        extern void muse_185b_tasks_dump(void);
        muse_185b_tasks_dump();
        return true;
    }
    if (!strcmp(line, "timers")) {   /* T-5782: esp_timer periods + fire counts */
        extern void muse_185b_timers_dump(void);
        muse_185b_timers_dump();
        return true;
    }
    if (!strncmp(line, "gauge.cap", 9)) {   /* settable cell capacity (NVS), re-applied after a gauge POR */
        extern void muse_185b_gauge_cap(int mah);
        muse_185b_gauge_cap(line[9] == '=' ? atoi(line + 10) : 0);
        return true;
    }
    if (!strncmp(line, "usbsense", 8)) {   /* T-6396 bench: >usbsense=gauge|auto */
        extern void muse_185b_usbsense(const char *mode);
        muse_185b_usbsense(line[8] == '=' ? line + 9 : NULL);
        return true;
    }
    if (!strncmp(line, "upload", 6)) {   /* T-6396 nightly capture upload */
        extern void muse_upload_console(const char *line);
        muse_upload_console(line);
        return true;
    }
    if (!strcmp(line, "gauge.por=yes")) {   /* T-6232 bench: gauge RESET 0x0041 (POR defaults) + re-arm restore */
        extern void muse_185b_gauge_por(void);
        muse_185b_gauge_por();
        return true;
    }
    if (!strncmp(line, "dssweep", 7)) {   /* T-5782: deep-sleep floor bisect */
        extern void muse_185b_dssweep(int secs);
        muse_185b_dssweep(line[7] == '=' ? atoi(line + 8) : 0);
        return true;
    }
    if (!strncmp(line, "dsfloor", 7)) {   /* T-5782: deep-sleep board floor test */
        extern void muse_185b_dsfloor(int secs);
        muse_185b_dsfloor(line[7] == '=' ? atoi(line + 8) : 0);
        return true;
    }
    if (!strcmp(line, "pm")) {   /* T-5782: PM locks + per-mode time since boot */
        extern void muse_185b_pm_dump(void);
        muse_185b_pm_dump();
        return true;
    }
    if (!strncmp(line, "simdtest=", 9)) {   /* T-6114: SIMD masked fill vs LVGL C, + timing */
        extern void muse_lv_simdtest(int cases);
        muse_lv_simdtest(atoi(line + 9));
        return true;
    }
    if (!strcmp(line, "simd=on") || !strcmp(line, "simd=off")) {   /* T-6114: SIMD blend A/B */
        extern void muse_lv_simd(int on);
        muse_lv_simd(!strcmp(line, "simd=on"));
        return true;
    }
    if (!strncmp(line, "blend.skip=", 11)) {   /* T-6114: skip a blend kind (upper bound) */
        extern void muse_lv_blend_skip(const char *arg);
        muse_lv_blend_skip(line + 11);
        return true;
    }
    if (!strncmp(line, "blend=", 6)) {   /* T-6114: LVGL blend work counters */
        extern void muse_lv_blend_cmd(const char *arg);
        muse_lv_blend_cmd(line + 6);
        return true;
    }
    if (!strcmp(line, "chirp")) {   /* T-5856 bench: speaker wake + acoustic check */
        extern void muse_audio_chirp(int rising);
        muse_audio_chirp(1);
        printf("@chirp done\\n");
        return true;
    }
    if (!strcmp(line, "test.voice")) {   /* T-6895 bench: speech AEC + doubletalk, logs AFE delay D */
        extern void muse_voice_request_mp3test(void);
        muse_voice_request_mp3test();
        printf("@test.voice queued (plays the voice clip once, audible)\\n");
        return true;
    }
    if (!strcmp(line, "test.afe_delay")) {   /* T-7373 bench: silent, AEC bypassed, logs AFE delay D */
        extern void muse_voice_request_afedelay(int mode);
        muse_voice_request_afedelay(0);
        printf("@test.afe_delay queued (silent: no playback, AEC held bypassed)\\n");
        return true;
    }
    if (!strcmp(line, "aec.cut") || !strcmp(line, "aec.cut=on") || !strcmp(line, "aec.cut=off")) {
        /* T-7375 bench: the AEC-on repeat cut (off by default, not saved) */
        extern void muse_aec_set_cut(bool on);
        extern void muse_aec_cut_state(bool *, bool *, int *, int *, unsigned *, unsigned *);
        if (line[7] == '=') muse_aec_set_cut(!strcmp(line, "aec.cut=on"));
        bool on, ok;
        int feed, fetch;
        unsigned marks, skipped;
        muse_aec_cut_state(&on, &ok, &feed, &fetch, &marks, &skipped);
        printf("@aec.cut %s config=%s feed=%d fetch=%d marks=%u skipped_no_bypass=%u\\n",
               on ? "on" : "off", ok ? "measured" : "UNMEASURED", feed, fetch, marks, skipped);
        return true;
    }
    if (!strcmp(line, "aec.probe") || !strcmp(line, "aec.probe=on") || !strcmp(line, "aec.probe=off")) {
        /* T-7375 bench: AEC turn-on repeat probe (off by default, not saved; logs numbers only) */
        extern bool muse_aec_set_probe(bool on);
        extern void muse_aec_probe_state(bool *, unsigned *, bool *, float *, float *);
        bool alloc_ok = true;
        if (line[9] == '=') alloc_ok = muse_aec_set_probe(!strcmp(line, "aec.probe=on"));
        bool on, est;
        unsigned count;
        float dup, ctl;
        muse_aec_probe_state(&on, &count, &est, &dup, &ctl);
        printf("@aec.probe %s%s probes=%u last dup=%s%.3f ctl=%.3f\\n", on ? "on" : "off",
               alloc_ok ? "" : " (alloc failed)", count, est ? "" : "no-estimate ", est ? dup : 0.0f,
               ctl);
        return true;
    }
    if (!strcmp(line, "test.afe_toggle=off2on") || !strcmp(line, "test.afe_toggle=on2off")) {
        /* T-7374 bench: silent, the AEC mode flips halfway with no reset */
        extern void muse_voice_request_afedelay(int mode);
        bool off2on = !strcmp(line, "test.afe_toggle=off2on");
        muse_voice_request_afedelay(off2on ? 1 : 2);
        printf("@test.afe_toggle queued (silent: AEC %s halfway, no reset)\\n",
               off2on ? "bypassed->on" : "on->bypassed");
        return true;
    }
    if (!strcmp(line, "codec.lp")) {   /* T-5856 bench: sweep 6 steps 1+2 on USB */
        extern esp_err_t muse_185b_es7210_mic1_only(void);
        extern esp_err_t muse_185b_es8311_suspend(void);
        esp_err_t a = muse_185b_es7210_mic1_only();
        esp_err_t b = muse_185b_es8311_suspend();
        printf("@codec.lp es7210 %s es8311 %s (reboot restores)\\n", esp_err_to_name(a), esp_err_to_name(b));
        return true;
    }
    if (!strcmp(line, "sweep")) {   /* T-5856 battery power sweep */
        muse_sseed_voice_sweep_arm();
        return true;
    }
    if (!strcmp(line, "ptt=down")) {   /* bench: the BOOT hold path (T-5855) */
        muse_state_poke();
        muse_sseed_voice_ptt_down();
        return true;
    }
    if (!strcmp(line, "ptt=up")) {
        if (muse_sseed_voice_ptt_up()) set_asleep(true, "serial tap");
        return true;
    }
    if (!strncmp(line, "mode=", 5)) {   /* bench: the Mode override (T-5855/T-5856) */
        const char *m = line + 5;
        muse_sseed_voice_set_mode(!strcmp(m, "live") ? MUSE_SSEED_MODE_LIVE
                                  : !strcmp(m, "capture") ? MUSE_SSEED_MODE_CAPTURE
                                  : MUSE_SSEED_MODE_AUTO);
        printf("@mode %s\\n", muse_sseed_voice_mode_label());
        return true;
    }
    if (!strcmp(line, "speaker") || !strncmp(line, "speaker=", 8)) {   /* T-6908 */
        /* The same saved setting as the face menu and the speaker button. */
        const char *v = line[7] ? line + 8 : "";
        if (!strcmp(v, "on") || !strcmp(v, "off")) {
            muse_settings_set_speaker_on(!strcmp(v, "on"));
        } else if (*v) {
            printf("@speaker usage: >speaker | >speaker=on|off\\n");
            return true;
        }
        printf("@speaker %s\\n", muse_settings_speaker_on() ? "on" : "off");
        return true;
    }
    /* Saved Wi-Fi from the bench (the operator): >wifi lists them,
     * >wifi.ssid=<name> then >wifi.pass=<password> (empty: open) adds one.
     * Up to MUSE_WIFI_SAVED_MAX, newest first; one more pushes out the least
     * recently joined. It joins whichever saved network is in range. The
     * password is never echoed. */
    static char s_wifi_add[MUSE_SSID_MAX + 1];
    if (!strcmp(line, "wifi")) {
        muse_wifi_status_t w;
        muse_wifi_status(&w);
        muse_wifi_saved_t saved[MUSE_WIFI_SAVED_MAX];
        int n = muse_wifi_saved(saved, MUSE_WIFI_SAVED_MAX);
        printf("@wifi state=%d ssid=%s ip=%s rssi=%d saved=%d/%d:", (int)w.state, w.ssid,
               w.ip, w.rssi, n, MUSE_WIFI_SAVED_MAX);
        for (int i = 0; i < n; i++) printf(" [%s]%s", saved[i].ssid, saved[i].hidden ? "(hidden)" : "");
        printf("\\n");
        return true;
    }
    if (!strncmp(line, "wifi.ssid=", 10)) {
        if (!line[10] || strlen(line + 10) > MUSE_SSID_MAX) {
            printf("@wifi refused: name 1-%d bytes\\n", MUSE_SSID_MAX);
        } else {
            strlcpy(s_wifi_add, line + 10, sizeof(s_wifi_add));
            printf("@wifi ssid [%s] staged; now >wifi.pass=<password>\\n", s_wifi_add);
        }
        return true;
    }
    if (!strncmp(line, "wifi.pass=", 10)) {
        size_t len = strlen(line + 10);
        if (!s_wifi_add[0]) {
            printf("@wifi refused: >wifi.ssid=<name> first\\n");
        } else if (len > MUSE_PASS_MAX || (len && len < 8)) {
            printf("@wifi refused: password 8-%d bytes, or empty for an open network\\n", MUSE_PASS_MAX);
        } else {
            muse_settings_set_wifi(s_wifi_add, line + 10);
            printf("@wifi saved [%s] (%u-byte password)\\n", s_wifi_add, (unsigned)len);
            s_wifi_add[0] = 0;
        }
        return true;
    }
#endif
    if (!strncmp(line, "face=", 5)) {''')

# T-5856: ESP-IDF 6.0.1 lock-order deadlock. gpio_wakeup_disable() ->
# io_mux_enable_lp_io_clock() takes s_io_mux_spinlock then rtc_spinlock, while
# the SDMMC driver re-applies its bus width on every transaction ->
# gpio_reset_pin(12/13) -> rtc_gpio_deinit() takes rtc_spinlock then
# s_io_mux_spinlock. The 1 s button wait and an SD write on the other core spun
# forever (battery INT_WDT core dumps). A board hook serializes the two with a
# mutex; the default is a no-op.
muse_board = esp / 'components/muse/muse_board.c'
replace(muse_board,
        '''void muse_gpio_buttons_wait(muse_gpio_button_t *const *b, int n, int timeout_ms)
{''',
        '''__attribute__((weak)) void muse_board_iomux_guard(bool take)
{
    (void)take;
}

void muse_gpio_buttons_wait(muse_gpio_button_t *const *b, int n, int timeout_ms)
{''')
replace(muse_board,
        '''    s_waiter = xTaskGetCurrentTaskHandle();
    esp_sleep_enable_gpio_wakeup();
    for (int i = 0; i < n; i++) {''',
        '''    s_waiter = xTaskGetCurrentTaskHandle();
    muse_board_iomux_guard(true);
    esp_sleep_enable_gpio_wakeup();
    for (int i = 0; i < n; i++) {''')
replace(muse_board,
        '''        gpio_intr_enable(b[i]->gpio);
    }
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(timeout_ms));
    for (int i = 0; i < n; i++) {
        gpio_intr_disable(b[i]->gpio);
        gpio_wakeup_disable(b[i]->gpio);
    }''',
        '''        gpio_intr_enable(b[i]->gpio);
    }
    muse_board_iomux_guard(false);
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(timeout_ms));
    muse_board_iomux_guard(true);
    for (int i = 0; i < n; i++) {
        gpio_intr_disable(b[i]->gpio);
        gpio_wakeup_disable(b[i]->gpio);
    }
    muse_board_iomux_guard(false);''')

muse_ui = esp / 'components/muse/muse_ui.c'
replace(muse_ui,
        '#include "muse_pixel.h"\n',
        '''#include "muse_pixel.h"
#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
#include "mote_face_settings.h"
#include "mote_pixel.h"
#endif
''')
replace(muse_ui,
        'static lv_image_dsc_t s_muse_src;\n',
        '''static lv_image_dsc_t s_muse_src;
#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
static lv_obj_t *s_mote_shadow;
static lv_image_dsc_t s_mote_shadow_src;
static int32_t cell_px(int cell, int size);

static void mote_shadow_resize(int size)
{
    s_mote_shadow_src.header = s_muse_src.header;
    s_mote_shadow_src.header.h = cell_px(MOTE_SHADOW_END, size) - cell_px(MOTE_SHADOW_TOP, size);
    s_mote_shadow_src.data = (const uint8_t *)&s_mote_shadow_src;
}

static void mote_shadow_align(void)
{
    lv_obj_align_to(s_mote_shadow, s_canvas, LV_ALIGN_TOP_MID, 0,
                    cell_px(MOTE_SHADOW_TOP, s_muse_src.header.w));
}
#endif
''')
replace(muse_ui,
        '''    if (dsc->src != &s_muse_src) {
        return LV_RESULT_INVALID;
    }
    *header = s_muse_src.header;
''',
        '''#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
    if (dsc->src == &s_mote_shadow_src) {
        *header = s_mote_shadow_src.header;
        return LV_RESULT_OK;
    }
#endif
    if (dsc->src != &s_muse_src) {
        return LV_RESULT_INVALID;
    }
    *header = s_muse_src.header;
''')
replace(muse_ui,
        'lv_draw_buf_reshape(dsc->user_data, LV_COLOR_FORMAT_RGB565, w, y2 - y1 + 1, LV_STRIDE_AUTO)',
        'lv_draw_buf_reshape(dsc->user_data, s_muse_src.header.cf, w, y2 - y1 + 1, LV_STRIDE_AUTO)')
replace(muse_ui,
        '    muse_pixel_scale((uint16_t *)buf->data, buf->header.stride / sizeof(uint16_t), full->x1, full->x2, y1, y2);\n',
        '''#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
    bool shadow = dsc->src == &s_mote_shadow_src;
    int offset = shadow ? cell_px(MOTE_SHADOW_TOP, s_muse_src.header.w) : 0;
    int stride = buf->header.stride / sizeof(uint16_t);
    const int rows = y2 - y1 + 1;
    mote_pixel_scale_layer(shadow ? MOTE_PIXEL_SHADOW : MOTE_PIXEL_BODY,
                           (uint16_t *)buf->data, stride, full->x1, full->x2, y1 + offset, y2 + offset);
    /* RGB565A8 stores the alpha plane after all RGB rows in this strip. */
    uint8_t *alpha = buf->data + rows * buf->header.stride;
    for (int row = 0; row < rows; ++row) {
        const uint16_t *color = (const uint16_t *)buf->data + row * stride;
        for (int x = 0; x < w; ++x) {
            alpha[row * stride + x] = color[x] ? LV_OPA_COVER : LV_OPA_TRANSP;
        }
    }
#else
    muse_pixel_scale((uint16_t *)buf->data, buf->header.stride / sizeof(uint16_t), full->x1, full->x2, y1, y2);
#endif
''')
replace(muse_ui,
        '    s_muse_src.header.cf = LV_COLOR_FORMAT_RGB565;\n',
        '''#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
    s_muse_src.header.cf = LV_COLOR_FORMAT_RGB565A8;
#else
    s_muse_src.header.cf = LV_COLOR_FORMAT_RGB565;
#endif
''')
replace(muse_ui,
        '    muse_pixel_set_size(s_canvas_px);\n',
        '''    muse_pixel_set_size(s_canvas_px);
#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
    mote_shadow_resize(s_canvas_px);
#endif
''')
replace(muse_ui,
        'lv_draw_buf_create(s_canvas_px, STRIP_ROWS, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO)',
        'lv_draw_buf_create(s_canvas_px, STRIP_ROWS, s_muse_src.header.cf, LV_STRIDE_AUTO)')
replace(muse_ui,
        '    lv_image_set_src(s_canvas, &s_muse_src);   /* picks up the new size */\n',
        '''    lv_image_set_src(s_canvas, &s_muse_src);   /* picks up the new size */
#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
    mote_shadow_resize(px);
    lv_image_set_src(s_mote_shadow, &s_mote_shadow_src);
#endif
''')
replace(muse_ui,
        '    lv_obj_align(s_canvas, LV_ALIGN_CENTER, 0, s_muse_y);\n',
        '''    lv_obj_align(s_canvas, LV_ALIGN_CENTER, 0, s_muse_y);
#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
    mote_shadow_align();
#endif
''')
replace(muse_ui,
        '    muse_image_init();\n    s_canvas = lv_image_create(face);\n',
        '''    muse_image_init();
#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
    s_mote_shadow = lv_image_create(face);
    lv_obj_remove_flag(s_mote_shadow, LV_OBJ_FLAG_CLICKABLE);
    lv_image_set_src(s_mote_shadow, &s_mote_shadow_src);
#endif
    s_canvas = lv_image_create(face);
''')
replace(muse_ui,
        '    s_muse_y = s_big_y;\n',
        '''    s_muse_y = s_big_y;
#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
    mote_shadow_align();
#endif
''')
replace(muse_ui,
        '    s_big_y = s_small ? 0 : art_bottom - (s_canvas_px / 2 - ART_BLANK_ROWS * (s_canvas_px / MUSE_PX_W));\n',
        '''#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
    const int status_y_offset = 5;
    const int name_and_sprite_y_offset = 20;
#else
    const int status_y_offset = 0;
    const int name_and_sprite_y_offset = 0;
#endif
    s_big_y = (s_small ? 0 : art_bottom - (s_canvas_px / 2 - ART_BLANK_ROWS * (s_canvas_px / MUSE_PX_W)))
              + name_and_sprite_y_offset;
''')
for label, rim_y, small_y, full_y, offset in (
    ('status', 40, 1, 20, 'status_y_offset'),
    ('s_state_lbl', 64, 22, 40, 'status_y_offset'),
    ('s_name_lbl', 88, 32, 60, 'name_and_sprite_y_offset'),
):
    label_y = f'muse_board->rim_controls ? {rim_y} : s_small ? {small_y} : {full_y} + s_dy'
    align = f'    lv_obj_align({label}, LV_ALIGN_TOP_MID, 0, '
    replace(muse_ui, f'{align}{label_y});\n', f'{align}({label_y}) + {offset});\n')
replace(muse_ui,
        '''    if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
        /* Wake on touch;''',
        '''    if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
#if CONFIG_MUSE_SSEED_VOICE
        /* T-5855: touch never wakes (no lock screen); the cover swallows it. */
        if (muse_state_asleep()) return;
#endif
        /* Wake on touch;''')

replace(muse_ui,
        'static void update_status(muse_mode_t mode, float now)\n',
        '''#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
static void apply_face_visibility(uint8_t hidden)
{
    bool compact = s_small && !s_tall && s_h < 200;
    bool read_layout = s_answer == ANSWER_READ;
    lv_obj_set_flag(s_power_lbl, LV_OBJ_FLAG_HIDDEN, hidden & MOTE_FACE_POWER);
    lv_obj_set_flag(s_wifi_icon, LV_OBJ_FLAG_HIDDEN, hidden & MOTE_FACE_WIFI);
    lv_obj_set_flag(s_ble_icon, LV_OBJ_FLAG_HIDDEN, hidden & MOTE_FACE_BLE);
    lv_obj_set_flag(s_state_lbl, LV_OBJ_FLAG_HIDDEN, compact || read_layout || (hidden & MOTE_FACE_ACTIVITY));
    lv_obj_set_flag(s_name_lbl, LV_OBJ_FLAG_HIDDEN, compact || read_layout || (hidden & MOTE_FACE_ID));
    bool hide_captions = hidden & MOTE_FACE_CAPTIONS;
    lv_obj_set_flag(s_caption_lbl, LV_OBJ_FLAG_HIDDEN,
                    hide_captions || s_answer >= 0 || !lv_label_get_text(s_caption_lbl)[0]);
    if (s_reply_lbl) {
        lv_obj_set_flag(s_reply_lbl, LV_OBJ_FLAG_HIDDEN,
                        hide_captions || s_answer < 0 || !lv_label_get_text(s_reply_lbl)[0]);
    }
}
#endif

static void update_status(muse_mode_t mode, float now)
''')
replace(muse_ui,
        '''        if (mode == MUSE_MODE_THINKING || mode == MUSE_MODE_SPEAKING) {
            answer = layout;
''',
        '''        if (mode == MUSE_MODE_THINKING || mode == MUSE_MODE_SPEAKING) {
#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
            if (!(mote_face_hidden() & MOTE_FACE_CAPTIONS))
#endif
                answer = layout;
''')
replace(muse_ui,
        '''        lv_label_set_text(lbl, caption);
        lv_obj_set_flag(lbl, LV_OBJ_FLAG_HIDDEN, !caption[0]);
        if (s_reply_lbl) {
            lv_obj_add_flag(answer >= 0 ? s_caption_lbl : s_reply_lbl, LV_OBJ_FLAG_HIDDEN);
        }
''',
        '''        lv_label_set_text(lbl, caption);
#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
        apply_face_visibility(mote_face_hidden());
#else
        lv_obj_set_flag(lbl, LV_OBJ_FLAG_HIDDEN, !caption[0]);
        if (s_reply_lbl) {
            lv_obj_add_flag(answer >= 0 ? s_caption_lbl : s_reply_lbl, LV_OBJ_FLAG_HIDDEN);
        }
#endif
''')
replace(muse_ui,
        '    update_chrome(now);\n',
        '''#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
    /* Apply settings while the second page is still open, before sliding back. */
    static uint8_t shown_hidden = UINT8_MAX;
    uint8_t hidden = mote_face_hidden();
    if (hidden != shown_hidden) {
        apply_face_visibility(hidden);
        shown_hidden = hidden;
    }
#endif
    update_chrome(now);
''')

muse_settings = esp / 'components/muse/muse_settings.c'
replace(muse_settings,
        '#include "sdkconfig.h"\n',
        '''#include "sdkconfig.h"
#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
#include "mote_face_settings.h"
#endif
''')
replace(muse_settings,
        'esp_err_t muse_settings_init(void)\n',
        '''#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
static uint8_t s_face_hidden;

uint8_t mote_face_hidden(void)
{
    return s_face_hidden;
}

bool mote_face_set_visible(mote_face_field_t field, bool visible)
{
    uint8_t hidden = visible ? s_face_hidden & ~field : s_face_hidden | field;
    if (hidden == s_face_hidden) {
        return true;
    }
    esp_err_t err = nvs_set_u8(s_nvs, "face_hidden", hidden);
    if (err == ESP_OK) {
        err = nvs_commit(s_nvs);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Could not save front-page settings: %s", esp_err_to_name(err));
        return false;
    }
    s_face_hidden = hidden;
    return true;
}
#endif

esp_err_t muse_settings_init(void)
''')
replace(muse_settings,
        '    load_u8("volume", &s.volume);\n',
        '''    load_u8("volume", &s.volume);
#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
    load_u8("face_hidden", &s_face_hidden);
    s_face_hidden &= MOTE_FACE_ALL;
#endif
''')

muse_menu = esp / 'components/muse/muse_menu.c'
replace(muse_menu,
        '#include "muse_state.h"\n',
        '#include "muse_state.h"\n#if CONFIG_MUSE_SSEED_VOICE\n#include "muse_sseed_voice.h"\n#endif\n')
replace(muse_menu,
        '    ITEM_SPEAKER,\n    ITEM_BRIGHTNESS,\n',
        '    ITEM_SPEAKER,\n#if CONFIG_MUSE_SSEED_VOICE\n    ITEM_MODE,\n#endif\n    ITEM_BRIGHTNESS,\n')
replace(muse_menu,
        '    [ITEM_SPEAKER] = "Speaker",\n',
        '    [ITEM_SPEAKER] = "Speaker",\n#if CONFIG_MUSE_SSEED_VOICE\n    [ITEM_MODE] = "Mode",\n#endif\n')
replace(muse_menu,
        '    [ITEM_SPEAKER] = "Toggle",\n',
        '    [ITEM_SPEAKER] = "Toggle",\n#if CONFIG_MUSE_SSEED_VOICE\n    [ITEM_MODE] = "Change",\n#endif\n')
replace(muse_menu,
        '''        strlcpy(buf, muse_settings_speaker_on() ? "On" : "Off", n);
        break;
''',
        '''        strlcpy(buf, muse_settings_speaker_on() ? "On" : "Off", n);
        break;
#if CONFIG_MUSE_SSEED_VOICE
    case ITEM_MODE:
        strlcpy(buf, muse_sseed_voice_mode_label(), n);
        break;
#endif
''')
replace(muse_menu,
        '''        muse_settings_set_speaker_on(!muse_settings_speaker_on());
        break;
''',
        '''        muse_settings_set_speaker_on(!muse_settings_speaker_on());
        break;
#if CONFIG_MUSE_SSEED_VOICE
    case ITEM_MODE:   /* Auto -> Live -> Capture, RAM only */
        muse_sseed_voice_set_mode((muse_sseed_voice_mode() + (direction < 0 ? 2 : 1)) % 3);
        break;
#endif
''')
# T-5855: touch boards reach settings by swiping left (muse_settings_ui), not
# the button menu, so the Mode override also lives on the SOUND page there.
settings_ui = esp / 'components/muse/muse_settings_ui.c'
replace(settings_ui,
        '#include "muse_settings.h"\n',
        '''#include "muse_settings.h"
#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
#include "mote_face_settings.h"
#endif
''')
# The upload keeper can leave the station connected with the preference off.
# Refresh the switch from the preference and display the hold separately.
replace(settings_ui,
        '#include "muse_wifi.h"\n',
        '''#include "muse_wifi.h"
#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B && CONFIG_MUSE_SSEED_VOICE
#include "muse_upload_api.h"
#endif
''')
replace(settings_ui,
        'static lv_obj_t *s_wifi_sw, *s_wifi_status, *s_wifi_saved, *s_wifi_scan_btn, *s_wifi_scan_lbl, *s_wifi_list;\n',
        '''static lv_obj_t *s_wifi_sw, *s_wifi_status, *s_wifi_saved, *s_wifi_scan_btn, *s_wifi_scan_lbl, *s_wifi_list;
#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B && CONFIG_MUSE_SSEED_VOICE
static lv_obj_t *s_wifi_upload_hold;
#endif
''')
replace(settings_ui,
        '    s_wifi_status = note(list, "");\n',
        '''    s_wifi_status = note(list, "");
#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B && CONFIG_MUSE_SSEED_VOICE
    s_wifi_upload_hold = note(list, "Wi-Fi requested for upload");
    lv_obj_set_flag(s_wifi_upload_hold, LV_OBJ_FLAG_HIDDEN, !muse_upload_holds_wifi());
#endif
''')
replace(settings_ui,
        '''    char buf[128];
    switch (w.state) {
    case MUSE_WIFI_OFF:
        strlcpy(buf, "Wi-Fi is off", sizeof(buf));
''',
        '''    bool upload_hold = false;
#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B && CONFIG_MUSE_SSEED_VOICE
    upload_hold = muse_upload_holds_wifi();
    lv_obj_set_flag(s_wifi_upload_hold, LV_OBJ_FLAG_HIDDEN, !upload_hold);
#endif
    char buf[128];
    switch (w.state) {
    case MUSE_WIFI_OFF:
        strlcpy(buf, upload_hold ? "Not connected" : "Wi-Fi is off", sizeof(buf));
''')
replace(settings_ui,
        '''    bool on = w.state != MUSE_WIFI_OFF;
    if (on != lv_obj_has_state(s_wifi_sw, LV_STATE_CHECKED)) {
        lv_obj_set_state(s_wifi_sw, LV_STATE_CHECKED, on);
    }
''',
        '''    bool preference_on = muse_settings_wifi_on();
    if (preference_on != lv_obj_has_state(s_wifi_sw, LV_STATE_CHECKED)) {
        lv_obj_set_state(s_wifi_sw, LV_STATE_CHECKED, preference_on);
    }
    bool on = w.state != MUSE_WIFI_OFF;
''')
replace(settings_ui,
        'static lv_obj_t *s_home, *s_wifi, *s_hatch, *s_ble, *s_sound, *s_sleep, *s_battery, *s_power, *s_text;\n',
        '''static lv_obj_t *s_home, *s_wifi, *s_hatch, *s_ble, *s_sound, *s_sleep, *s_battery, *s_power, *s_text;
#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
static lv_obj_t *s_general;
#endif
''')
replace(settings_ui,
        '    lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, NULL);\n',
        '    if (cb) lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, NULL);\n')
replace(settings_ui,
        '    lv_obj_t **const pages[] = { &s_wifi, &s_hatch, &s_ble, &s_sound, &s_sleep, &s_battery, &s_power, &s_text };\n',
        '''    lv_obj_t **const pages[] = {
        &s_wifi, &s_hatch, &s_ble, &s_sound, &s_sleep, &s_battery, &s_power, &s_text,
#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
        &s_general,
#endif
    };
''')
replace(settings_ui,
        '/* ---------- Home ---------- */\n',
        '''#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
static void on_front_page_switch(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target_obj(e);
    const mote_face_field_t *field = lv_event_get_user_data(e);
    bool visible = lv_obj_has_state(sw, LV_STATE_CHECKED);
    if (!mote_face_set_visible(*field, visible)) {
        lv_obj_set_state(sw, LV_STATE_CHECKED, !visible);
    }
}

static void build_general_page(lv_obj_t *tile)
{
    static const struct {
        const char *label;
        mote_face_field_t field;
    } options[] = {
        {"Battery / charging", MOTE_FACE_POWER},
        {"Wi-Fi indicator", MOTE_FACE_WIFI},
        {"Bluetooth indicator", MOTE_FACE_BLE},
        {"Activity label", MOTE_FACE_ACTIVITY},
        {"Gadget ID", MOTE_FACE_ID},
        {"Captions", MOTE_FACE_CAPTIONS},
    };
    lv_obj_t *list;
    s_general = page(tile, "GENERAL", true, &list);
    note(list, "Show on the front page");
    uint8_t hidden = mote_face_hidden();
    for (size_t i = 0; i < sizeof(options) / sizeof(options[0]); ++i) {
        lv_obj_t *sw = switch_row(list, options[i].label, !(hidden & options[i].field), NULL);
        lv_obj_add_event_cb(sw, on_front_page_switch, LV_EVENT_VALUE_CHANGED, (void *)&options[i].field);
    }
}

static const page_t GENERAL = { &s_general, build_general_page };
#endif

/* ---------- Home ---------- */
''')
replace(settings_ui,
        '    s_home = page(tile, "SETTINGS", false, &list);\n',
        '''    s_home = page(tile, "SETTINGS", false, &list);
#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B
    row(list, LV_SYMBOL_SETTINGS, "General", NULL, on_nav, (void *)&GENERAL);
#endif
''')
replace(settings_ui,
        '    s_ble = page(tile, "BLUETOOTH", true, &list);\n',
        '''    s_ble = page(tile, "BLUETOOTH", true, &list);
#if CONFIG_MUSE_SSEED_VOICE
    s_ble_sw = NULL;
    note(list, "Phone setup is unavailable in SSEED voice mode.");
    note(list, "Front-page indicator visibility is in Settings > General.");
    return;
#endif
''')
replace(settings_ui,
        'static void tick_ble(void)\n{\n',
        'static void tick_ble(void)\n{\n    if (!s_ble_sw) return;\n')
replace(settings_ui,
        '    case MUSE_BLE_OFF:\n        strlcpy(buf, "Off", sizeof(buf));\n',
        '    case MUSE_BLE_OFF:\n        strlcpy(buf, muse_settings_ble_on() ? "Not running" : "Off", sizeof(buf));\n')
replace(settings_ui,
        '''    muse_ble_status_t b;
    muse_ble_status(&b);
    set_text(s_home_ble, b.state == MUSE_BLE_OFF ? "Off" : (b.state == MUSE_BLE_CONNECTED ? "Connected" : "On"));
''',
        '''#if CONFIG_MUSE_SSEED_VOICE
    set_text(s_home_ble, "Unavailable");
#else
    muse_ble_status_t b;
    muse_ble_status(&b);
    set_text(s_home_ble, b.state == MUSE_BLE_OFF ? "Off" : (b.state == MUSE_BLE_CONNECTED ? "Connected" : "On"));
#endif
''')
replace(settings_ui,
        '#include "muse_ui.h"\n',
        '#include "muse_ui.h"\n#if CONFIG_MUSE_SSEED_VOICE\n#include "muse_sseed_voice.h"\n#endif\n')
replace(settings_ui,
        'static lv_obj_t *s_spk_sw, *s_vol_val,',
        '#if CONFIG_MUSE_SSEED_VOICE\nstatic lv_obj_t *s_mode_sl, *s_mode_val;\n#endif\nstatic lv_obj_t *s_spk_sw, *s_vol_val,')
replace(settings_ui,
        '''static void on_volume(lv_event_t *e)
{''',
        '''#if CONFIG_MUSE_SSEED_VOICE
/* Auto (USB = Live, battery = Capture), Live, Capture; RAM only. */
static void on_mode(lv_event_t *e)
{
    (void)e;
    muse_sseed_voice_set_mode((muse_sseed_mode_t)lv_slider_get_value(s_mode_sl));
    set_text(s_mode_val, muse_sseed_voice_mode_label());
}
#endif

static void on_volume(lv_event_t *e)
{''')
replace(settings_ui,
        '''        s_spk_sw = switch_row(list, "Speaker", muse_settings_speaker_on(), on_speaker_sw);''',
        '''        s_spk_sw = switch_row(list, "Speaker", muse_settings_speaker_on(), on_speaker_sw);
#if CONFIG_MUSE_SSEED_VOICE
        s_mode_sl = slider(list, "Mode", 0, 2, (int)muse_sseed_voice_mode(), &s_mode_val, on_mode);
        set_text(s_mode_val, muse_sseed_voice_mode_label());
        note(list, "Auto: hands-free on USB, hold BOOT to talk on battery. "
                   "Talking over a reply never needs BOOT.");
#endif''')
replace(settings_ui,
        '''    bool on = muse_settings_speaker_on();   /* also toggled from the face */''',
        '''#if CONFIG_MUSE_SSEED_VOICE
    if (s_mode_val) set_text(s_mode_val, muse_sseed_voice_mode_label());   /* Auto follows USB */
#endif
    bool on = muse_settings_speaker_on();   /* also toggled from the face */''')
# T-5856 slim capture path (board_waveshare_s3_185b.c muse_185b_codec_slim):
# every speaker write wakes the full codec path first, under the audio lock
# that already serializes writers, setters and codec power; capture polls
# muse_audio_slim() to re-slim after a quiet spell. A codec reopen or close
# hands the registers back to the driver.
replace_audio('#include "muse_board.h"\n#include "muse_aec.h"\n',
              '#include "muse_board.h"\n#include "muse_aec.h"\n'
              '#if CONFIG_MUSE_BOARD_WAVESHARE_S3_185B\n'
              'extern esp_err_t muse_185b_codec_slim(void);\n'
              'extern esp_err_t muse_185b_codec_wake(void);\n'
              'extern void muse_185b_codec_slim_forget(void);\n'
              '#else\n'
              'static inline esp_err_t muse_185b_codec_slim(void) { return ESP_OK; }\n'
              'static inline esp_err_t muse_185b_codec_wake(void) { return ESP_OK; }\n'
              'static inline void muse_185b_codec_slim_forget(void) {}\n'
              '#endif\n'
              'static int64_t s_spk_last_us;   /* last speaker write (T-5856 slim) */\n')
replace_audio('''    lock();
    esp_err_t status = ESP_OK;
''', '''    lock();
    muse_185b_codec_wake();   /* no-op unless capture slimmed the codecs */
    s_spk_last_us = esp_timer_get_time();
    esp_err_t status = ESP_OK;
''')
replace_audio('''        if (open_codecs() == ESP_OK) {
''', '''        if (open_codecs() == ESP_OK) {
            muse_185b_codec_slim_forget();   /* the driver's open re-initialized them */
''')
replace_audio('''        esp_codec_dev_close(s_mic);
        s_open = false;
''', '''        esp_codec_dev_close(s_mic);
        s_open = false;
        muse_185b_codec_slim_forget();
''')
replace_audio('''float muse_audio_dbfs(const int16_t *mono, size_t frames)
{''', '''/* T-5856: enter (after 3 s without speaker writes, so a reply's gaps don't
 * flap it) or leave the slim capture codec state. */
#define SLIM_QUIET_US (3 * 1000 * 1000)
void muse_audio_slim(bool want)
{
    if (muse_board->mic_init) return;
    lock();
    if (!want) {
        muse_185b_codec_wake();
    } else if (s_open && esp_timer_get_time() - s_spk_last_us >= SLIM_QUIET_US) {
        muse_185b_codec_slim();
    }
    unlock();
}

float muse_audio_dbfs(const int16_t *mono, size_t frames)
{''')
# T-5856 low-battery warning (the operator): the face's battery label
# reads LOW BATTERY at 10% or below on battery (muse_sseed_voice.c chirps).
replace(muse_ui,
        '''    } else if (s_small) {
        snprintf(buf, sizeof(buf), "%s%d%%", p.charging ? "+" : "", p.battery_pct);''',
        '''    } else if (!p.usb && !p.charging && p.battery_pct <= 10) {
        snprintf(buf, sizeof(buf), s_small ? "LOW %d%%" : "LOW BATTERY %d%%", p.battery_pct);
    } else if (s_small) {
        snprintf(buf, sizeof(buf), "%s%d%%", p.charging ? "+" : "", p.battery_pct);''')
# T-5856 CPU cap: sweep 6 measured ~9 mA for 80 MHz in capture. Upstream's
# set_cpu_low() reconfigures PM on every sleep/wake, so the cap lives there:
# asleep on battery with Capture recording, max 80 MHz (I2S holds the APB
# lock, so the CPU otherwise sits at the full 240 MHz). update_power() polls,
# so a change of the cap condition re-applies it.
replace(muse_input,
        '''static void set_cpu_low(bool low)
{''',
        '''#if CONFIG_MUSE_SSEED_VOICE
static bool cpu_cap_wanted(void) { return muse_sseed_voice_cpu_cap_wanted(); }
#else
static bool cpu_cap_wanted(void) { return false; }
#endif
static bool s_cpu_capped;

static void set_cpu_low(bool low)
{''')
replace(muse_input,
        '''    esp_pm_config_t pm = {
        .max_freq_mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
        .min_freq_mhz = low ? CONFIG_XTAL_FREQ : CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,''',
        '''    bool cap = low && cpu_cap_wanted();
    s_cpu_capped = cap;
    esp_pm_config_t pm = {
        .max_freq_mhz = cap ? 80 : CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
        .min_freq_mhz = low ? CONFIG_XTAL_FREQ : CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,''')
replace(muse_input,
        '''    if (pause == paused && want_low == s_cpu_low) {''',
        '''    bool want_cap = want_low && cpu_cap_wanted();
    if (pause == paused && want_low == s_cpu_low && want_cap == s_cpu_capped) {''')
replace(muse_input,
        '''    if (want_low != s_cpu_low) {
        set_cpu_low(want_low);''',
        '''    if (want_low != s_cpu_low || want_cap != s_cpu_capped) {
        set_cpu_low(want_low);''')
replace(muse_input,
        '''                                  : "full power");
    return paused;''',
        '''                                  : "full power");
    if (s_cpu_capped) ESP_LOGI(TAG, "capture asleep: CPU capped at 80 MHz");
    return paused;''')
if (overlay / 'dependencies.lock').exists():
    write_if_changed(esp / 'dependencies.lock', (overlay / 'dependencies.lock').read_bytes())
# T-6396: the night upload may hold Wi-Fi up on the charger even with the
# user's switch off (the operator); the switch itself is never changed.
# Weak default so images without the SSEED overlay still link.
glue = esp / 'main/muse_glue.c'
replace(glue,
        'static void op_wifi_apply(void) {\n',
        '__attribute__((weak)) bool muse_upload_wants_wifi(void) { return false; }\n\n'
        'static void op_wifi_apply(void) {\n')
replace(glue,
        '        if (!muse_settings_wifi_on() || !have) {\n',
        '        if (!(muse_settings_wifi_on() || muse_upload_wants_wifi()) || !have) {\n')
for path, text in changes.items():
    write_if_changed(path, text.encode())
print('Staged Muse 1.85B: no service token configured')
