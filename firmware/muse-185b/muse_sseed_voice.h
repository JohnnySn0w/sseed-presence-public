/* SSEED/Echo full-duplex voice transport for the Mote overlay. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

/* Starts the MQTT transport. Failure is non-fatal to the rest of Muse. */
esp_err_t muse_sseed_voice_start(void);

/* Called by Muse's single audio consumer for every 20 ms AFE output chunk. */
void muse_sseed_voice_capture(const int16_t *pcm, size_t frames, bool vad_speech);


/* BOOT button (T-5855). Press starts a possible push-to-talk; audio is held
 * back until the press outlasts a tap. Release returns true when the press
 * was a tap (the caller toggles sleep); a tap never reaches Echo. */
void muse_sseed_voice_ptt_down(void);
bool muse_sseed_voice_ptt_up(void);

/* Uplink mode. LIVE streams VAD-gated speech hands-free; CAPTURE sends
 * nothing except push-to-talk. AUTO picks LIVE on USB, CAPTURE on battery.
 * The override is RAM-only and resets to AUTO at boot. */
typedef enum {
    MUSE_SSEED_MODE_AUTO = 0,
    MUSE_SSEED_MODE_LIVE,
    MUSE_SSEED_MODE_CAPTURE,
} muse_sseed_mode_t;

static inline bool muse_sseed_voice_resolve_live(muse_sseed_mode_t mode, bool on_battery)
{
    if (mode == MUSE_SSEED_MODE_LIVE) return true;
    if (mode == MUSE_SSEED_MODE_CAPTURE) return false;
    return !on_battery;
}

muse_sseed_mode_t muse_sseed_voice_mode(void);
void muse_sseed_voice_set_mode(muse_sseed_mode_t mode);
/* The configured mode resolved against the current power source. Read-only. */
bool muse_sseed_voice_effective_live(void);
/* Menu label, e.g. "Auto: Live". */
const char *muse_sseed_voice_mode_label(void);

/* Capture mode wants the mic running even while asleep on battery (it records
 * to microSD, T-5856), so the voice task must not rest. */
bool muse_sseed_voice_capture_wanted(void);

/* T-5856 experiment: arm the battery power sweep ('>sweep'). */
void muse_sseed_voice_sweep_arm(void);
/* Bench (T-5856 hang bisect): stop or resume capture SD writes, mic left running. */
void muse_sseed_voice_rec_pause(bool paused);
/* T-6187 bench fault injection: rec_task stops draining for <seconds>. */
void muse_sseed_voice_rec_test_stall(unsigned seconds);
/* ADR-251 B4 (T-6391): per-device MQTT login console, >mqtt* and >uplink.force=. */
void muse_sseed_voice_mqtt_console(const char *line);
/* T-7019: read-only >voice snapshot and bounded >voice.trace=<seconds>. */
void muse_sseed_voice_diag_console(const char *line);
void muse_sseed_voice_stack_report(void);
void muse_sseed_voice_record_status(void);
void muse_sseed_voice_peak_report(void);   /* T-5856 >peak */
void muse_sseed_voice_slim_enable(bool on);   /* T-5856 >slim=on|off */
bool muse_sseed_voice_cpu_cap_wanted(void);   /* T-5856: capture asleep may run at 80 MHz */
void muse_sseed_voice_cpu_cap_enable(bool on);   /* >cpucap=on|off */
bool muse_sseed_voice_rec_paused(void);
void muse_sseed_voice_mqtt_enable(bool on);   /* T-5782 bench: >mqtt=off|on */
