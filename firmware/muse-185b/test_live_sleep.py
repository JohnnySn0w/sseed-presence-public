#!/usr/bin/env python3
"""Host regression for Mote Live sleep policy against staged production TUs."""

import argparse
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile
import unittest


FAKE_HEADERS = (
    "esp_attr.h", "esp_err.h", "esp_heap_caps.h", "esp_log.h", "esp_timer.h",
    "esp_codec_dev.h", "lvgl.h", "driver/gpio.h", "nvs.h", "nvs_flash.h",
    "freertos/FreeRTOS.h", "freertos/task.h", "freertos/queue.h",
    "freertos/idf_additions.h", "freertos/semphr.h",
)

SDK = None
VERIFY_MUTATIONS = False


def replace_once(text, before, after):
    if text.count(before) != 1:
        raise AssertionError(f"harness integration point count {text.count(before)}: {before[:80]!r}")
    return text.replace(before, after)


def build_harness(root, mutation=None):
    temp = tempfile.TemporaryDirectory()
    stage = Path(temp.name)
    muse = root / "components/muse"
    tests = root / "tests"
    for source in muse.glob("*.h"):
        shutil.copyfile(source, stage / source.name)
    for name in ("muse_voice.c", "muse_input.c"):
        shutil.copyfile(muse / name, stage / name)
    shutil.copyfile(tests / "muse_ptt_ui_fakes.h", stage / "muse_ptt_ui_fakes.h")
    for name in FAKE_HEADERS:
        path = stage / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text('#include "muse_ptt_ui_fakes.h"\n')
    (stage / "sdkconfig.h").write_text(
        "#pragma once\n"
        "#define CONFIG_MUSE_BOARD_M5STACK_STOPWATCH 0\n"
        "#define CONFIG_MUSE_BOARD_WAVESHARE_S3_185B 1\n"
        "#define CONFIG_MUSE_REALTIME_VOICE 0\n"
        "#define CONFIG_MUSE_SSEED_VOICE 1\n"
        "#define CONFIG_MUSE_HATCH 1\n"
        "#define CONFIG_MUSE_VIDEO 0\n"
        "#define CONFIG_MUSE_WATCHER_CAMERA 0\n"
        "#define CONFIG_PM_ENABLE 0\n"
        "#define CONFIG_SPIRAM 1\n"
        "#define CONFIG_MUSE_DEFAULT_VOLUME 20\n"
    )

    if mutation == "resolver":
        header = (stage / "muse_sseed_voice.h").read_text()
        header = replace_once(header,
                              "if (mode == MUSE_SSEED_MODE_LIVE) return true;",
                              "if (mode == MUSE_SSEED_MODE_LIVE) return false;")
        (stage / "muse_sseed_voice.h").write_text(header)
    elif mutation == "voice-rest":
        voice = (stage / "muse_voice.c").read_text()
        voice = replace_once(
            voice,
            "rest = rest && ((!muse_sseed_voice_effective_live()\n"
            "                            && !muse_sseed_voice_capture_wanted())\n"
            "                           || muse_input_forced_nap());",
            "rest = rest && !muse_sseed_voice_capture_wanted();")
        (stage / "muse_voice.c").write_text(voice)
    elif mutation == "input-nap":
        input_c = (stage / "muse_input.c").read_text()
        input_c = replace_once(
            input_c,
            "                 && (muse_input_forced_nap()\n"
            "                     || (!muse_sseed_voice_effective_live()\n"
            "                         && (muse_voice_resting() || muse_sseed_voice_capture_wanted())))\n",
            "                 && (muse_voice_resting() || muse_sseed_voice_capture_wanted())\n")
        (stage / "muse_input.c").write_text(input_c)

    harness = (tests / "muse_ptt_voice_harness.c").read_text()
    harness = replace_once(
        harness,
        "static bool held, ready, ended_event, ready_event, hold_event, resume_event, notes_mode;",
        "static bool held, ready, ended_event, ready_event, hold_event, resume_event, notes_mode;\n"
        "static bool battery, sd_present, ui_dark = true, console_host;\n"
        "static muse_sseed_mode_t configured_mode = MUSE_SSEED_MODE_AUTO;\n"
        "static bool break_on_wait;\n"
        "static int audio_power_offs, audio_power_ons, capture_calls, waits, wifi_nap_calls, wifi_apply_calls;\n"
        "static bool wifi_napping;\n"
        "static int display_pause_calls;\n")
    harness = replace_once(harness,
                           "bool muse_state_on_battery(void) { return false; }",
                           "bool muse_state_on_battery(void) { return battery; }")
    harness = replace_once(harness,
                           "bool muse_state_asleep(void) { return sleep_state; }",
                           "bool muse_state_asleep(void) { return sleep_state; }\n"
                           "void muse_state_set_asleep(bool v) { sleep_state = v; }")
    harness = replace_once(harness,
                           "void muse_state_wait_awake(uint32_t ms) { vTaskDelay(ms); }",
                           "void muse_state_wait_awake(uint32_t ms) { ++waits; vTaskDelay(ms); if (break_on_wait) longjmp(finish, 3); }")
    harness = replace_once(harness,
                           "void muse_wifi_apply(void) {}",
                           "void muse_wifi_apply(void) { ++wifi_apply_calls; }")
    harness = replace_once(harness,
                           "void muse_audio_power(bool v) { (void)v; }",
                           "void muse_audio_power(bool v) { if (v) ++audio_power_ons; else ++audio_power_offs; }")
    harness = replace_once(
        harness,
        "    if (terminate_task && frame>20) longjmp(finish,1);",
        "    if (scenario==53 && frame==18) sleep_state=false;\n"
        "    if (terminate_task && frame>20) longjmp(finish,1);")
    harness = replace_once(
        harness,
        "void muse_audio_loopback_test(int v) { (void)v; }",
        "void muse_audio_loopback_test(int v) { (void)v; }\n"
        "void muse_audio_doubletalk_test(int v) { (void)v; }\n"
        "void muse_audio_speech_aec_test(const int16_t *p, size_t n, int v) { (void)p; (void)n; (void)v; }\n"
        "void muse_audio_afe_delay_test(const int16_t *p, size_t n, int m) { (void)p; (void)n; (void)m; }\n"
        "bool muse_audio_aec_ready(void) { return true; }\n"
        "bool muse_audio_vad_speech(void) { return false; }\n"
        "void muse_sseed_voice_capture(const int16_t *p, size_t n, bool vad) { (void)p; (void)n; (void)vad; ++capture_calls; }\n"
        "bool muse_sseed_voice_capture_wanted(void) { return !muse_sseed_voice_effective_live() && sd_present; }\n"
        "bool muse_sseed_voice_effective_live(void) { return muse_sseed_voice_resolve_live(configured_mode, battery); }\n"
        "esp_err_t muse_sseed_voice_start(void) { return ESP_OK; }\n"
        "void muse_sseed_voice_ptt_down(void) {}\n"
        "bool muse_sseed_voice_ptt_up(void) { return false; }\n"
        "bool muse_sseed_voice_cpu_cap_wanted(void) { return false; }\n"
        "void muse_sseed_voice_sweep_arm(void) {}\n"
        "void muse_sseed_voice_rec_pause(bool v) { (void)v; }\n"
        "void muse_sseed_voice_rec_test_stall(unsigned v) { (void)v; }\n"
        "void muse_sseed_voice_mqtt_console(const char *v) { (void)v; }\n"
        "void muse_sseed_voice_diag_console(const char *v) { (void)v; }\n"
        "void muse_sseed_voice_stack_report(void) {}\n"
        "void muse_sseed_voice_record_status(void) {}\n"
        "void muse_sseed_voice_peak_report(void) {}\n"
        "void muse_sseed_voice_slim_enable(bool v) { (void)v; }\n"
        "void muse_sseed_voice_cpu_cap_enable(bool v) { (void)v; }\n"
        "bool muse_sseed_voice_rec_paused(void) { return false; }\n"
        "void muse_sseed_voice_mqtt_enable(bool v) { (void)v; }\n")
    harness = replace_once(
        harness,
        "float muse_audio_level(const int16_t *p,size_t n) { assert(n); return (float)p[0]/1000; }",
        "float muse_audio_level(const int16_t *p,size_t n) { assert(n); return (float)p[0]/1000; }\n"
        "static void display_pause(bool v) { (void)v; ++display_pause_calls; }\n"
        "static const muse_board_t live_board = {.display_pause = display_pause};\n"
        "const muse_board_t *muse_board = &live_board;\n"
        "bool muse_ui_dark(void) { return ui_dark; }\n"
        "bool muse_console_host(void) { return console_host; }\n"
        "void muse_wifi_nap(bool v) { wifi_napping = v; ++wifi_nap_calls; }\n"
        "void muse_state_set_as_if_battery(bool v) { (void)v; }\n")
    harness = replace_once(
        harness,
        "void vTaskDelay(int ms) { clock_us += (int64_t)ms*1000; }",
        "void vTaskDelay(int ms) { clock_us += (int64_t)ms*1000; }\n"
        "void xTaskNotifyGive(TaskHandle_t task) { (void)task; }\n")

    scenarios = r'''
    if (scenario==42 || scenario==43 || scenario==44 || scenario==45 || scenario==52) {
        sleep_state=true; battery=scenario!=52; terminate_task=true;
        configured_mode=scenario==42 || scenario==45 ? MUSE_SSEED_MODE_LIVE : MUSE_SSEED_MODE_CAPTURE;
        if (scenario==52) configured_mode=MUSE_SSEED_MODE_AUTO;
        sd_present=scenario==43;
        s_nap_now=scenario==45;
        break_on_wait=true;
        int outcome=setjmp(finish);
        if (!outcome) voice_task(NULL);
        if (scenario==42 || scenario==43 || scenario==52) {
            assert(outcome==1 && audio_power_offs==0 && capture_calls>0 && !waits);
        } else {
            assert(outcome==3 && audio_power_offs==1 && capture_calls==0 && waits==1);
        }
        return 0;
    }
    if (scenario==46) {
        assert(!muse_sseed_voice_resolve_live(MUSE_SSEED_MODE_AUTO, true));
        assert(muse_sseed_voice_resolve_live(MUSE_SSEED_MODE_AUTO, false));
        assert(muse_sseed_voice_resolve_live(MUSE_SSEED_MODE_LIVE, true));
        assert(muse_sseed_voice_resolve_live(MUSE_SSEED_MODE_LIVE, false));
        assert(!muse_sseed_voice_resolve_live(MUSE_SSEED_MODE_CAPTURE, true));
        assert(!muse_sseed_voice_resolve_live(MUSE_SSEED_MODE_CAPTURE, false));
        return 0;
    }
    if (scenario==47) {
        sleep_state=true; battery=true; configured_mode=MUSE_SSEED_MODE_LIVE; s_resting=true;
        bool paused=update_power();
        assert(!paused && !display_pause_calls);
        assert(!update_wifi_nap(0, paused));
        assert(!update_wifi_nap(pdMS_TO_TICKS(WIFI_NAP_MS+1), paused));
        assert(!wifi_nap_calls && !wifi_napping);

        configured_mode=MUSE_SSEED_MODE_AUTO; sd_present=true;
        paused=update_power();
        assert(paused && display_pause_calls==1);
        assert(!update_wifi_nap(pdMS_TO_TICKS(WIFI_NAP_MS+1), paused));
        assert(update_wifi_nap(pdMS_TO_TICKS(2*WIFI_NAP_MS+2), paused));
        assert(wifi_nap_calls==1 && wifi_napping);
        return 0;
    }
    if (scenario==48) {
        sleep_state=true; battery=true; configured_mode=MUSE_SSEED_MODE_LIVE; s_resting=true; s_settle=7;
        bool paused=update_power();
        assert(!paused && !update_wifi_nap(pdMS_TO_TICKS(WIFI_NAP_MS+1), paused));
        set_asleep(false, "test wake");
        paused=update_power();
        assert(!paused && !update_wifi_nap(pdMS_TO_TICKS(WIFI_NAP_MS+2), paused));
        assert(!wifi_nap_calls && !wifi_apply_calls && s_settle==7 && s_resting);
        return 0;
    }
    if (scenario==49) {
        sleep_state=true; battery=true; configured_mode=MUSE_SSEED_MODE_LIVE; s_nap_now=true;
        bool paused=update_power();
        assert(paused);
        assert(update_wifi_nap(0, paused));
        assert(wifi_nap_calls==1 && wifi_napping);
        set_asleep(false, "forced wake");
        paused=update_power();
        assert(!paused && !update_wifi_nap(1, paused));
        assert(!s_nap_now && wifi_nap_calls==2 && !wifi_napping);
        return 0;
    }
    if (scenario==50) {
        sleep_state=true; battery=false; configured_mode=MUSE_SSEED_MODE_AUTO; s_resting=true;
        bool paused=update_power();
        assert(!paused && !update_wifi_nap(0, paused));
        assert(!update_wifi_nap(pdMS_TO_TICKS(WIFI_NAP_MS+1), paused));
        set_asleep(false, "auto external wake");
        assert(!wifi_nap_calls && !wifi_apply_calls && !display_pause_calls);
        return 0;
    }
    if (scenario==51) {
        sleep_state=true; battery=true; configured_mode=MUSE_SSEED_MODE_CAPTURE; sd_present=true;
        bool paused=update_power();
        assert(paused && !update_wifi_nap(0, paused));
        assert(update_wifi_nap(pdMS_TO_TICKS(WIFI_NAP_MS+1), paused));
        assert(wifi_nap_calls==1 && wifi_napping);
        return 0;
    }
    if (scenario==53) {
        sleep_state=true; battery=true; configured_mode=MUSE_SSEED_MODE_LIVE; terminate_task=true;
        int outcome=setjmp(finish);
        if (!outcome) voice_task(NULL);
        assert(outcome==1 && !sleep_state && capture_calls==20 && s_pre_fill==PRE_CHUNKS);
        assert(!audio_power_offs && !audio_power_ons && !waits);
        return 0;
    }
'''
    harness = replace_once(
        harness,
        "    if (scenario>=20 && scenario<=21) {",
        scenarios + "\n    if (scenario>=20 && scenario<=21) {")
    source = stage / "live_sleep_harness.c"
    source.write_text(harness)
    out = stage / "live_sleep_harness"
    command = [
        *shlex.split(os.environ.get("CC", "cc")), "-std=gnu11", "-Wall", "-Wextra", "-Werror",
        "-Wno-unused-parameter", "-Wno-unused-variable", "-Wno-unused-function",
        "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections", "-g", "-O1",
        "-include", str(tests / "host_compat.h"), "-I", str(stage), str(source), "-lm", "-o", str(out),
    ]
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode:
        temp.cleanup()
        raise AssertionError(result.stdout + result.stderr)
    return temp, out


class LiveSleepPolicyTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp, cls.binary = build_harness(SDK)
        cls.addClassCleanup(cls.temp.cleanup)

    def run_case(self, scenario, binary=None, expect_ok=True):
        result = subprocess.run([str(binary or self.binary), str(scenario)], capture_output=True,
                                text=True, timeout=10)
        if expect_ok:
            self.assertEqual(result.returncode, 0, f"scenario {scenario}: " + result.stdout + result.stderr)
        else:
            self.assertNotEqual(result.returncode, 0,
                                f"scenario {scenario} unexpectedly survived mutation: " +
                                result.stdout + result.stderr)

    def test_effective_live_mode_power_truth_table(self):
        self.run_case(46)

    def test_steady_state_sleep_naps_only_capture_modes(self):
        self.run_case(47)
        self.run_case(48)
        self.run_case(49)
        self.run_case(50)
        self.run_case(51)

    def test_effective_live_never_enters_voice_rest(self):
        for scenario in (42, 43, 44, 45, 52):
            self.run_case(scenario)

    def test_effective_live_wake_preserves_transport_and_gate(self):
        self.run_case(48)
        self.run_case(53)

    def test_old_predicates_are_falsified(self):
        if not VERIFY_MUTATIONS:
            self.skipTest("mutation verification not requested")
        cases = (("resolver", 46), ("voice-rest", 42), ("input-nap", 47), ("input-nap", 48))
        binaries = {}
        temps = []
        self.addCleanup(lambda: [t.cleanup() for t in temps])
        for mutation, scenario in cases:
            if mutation not in binaries:
                temp, binary = build_harness(SDK, mutation)
                temps.append(temp)
                binaries[mutation] = binary
            self.run_case(scenario, binaries[mutation], expect_ok=False)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument("--verify-mutations", action="store_true")
    parser.add_argument("sdk", type=Path)
    known, remaining = parser.parse_known_args()
    SDK = known.sdk.resolve()
    VERIFY_MUTATIONS = known.verify_mutations
    if not (SDK / "components/muse/muse_input.c").is_file():
        raise SystemExit(f"not a staged Muse ESP32 tree: {SDK}")
    unittest.main(argv=[__file__, *remaining])
