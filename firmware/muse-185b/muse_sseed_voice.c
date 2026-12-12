/*
 * Mote <-> Echo voice loop.
 *
 * Uplink follows Echo's current satellite contract: 16 kHz mono signed
 * little-endian PCM in 20 ms MQTT messages. A small pre-roll plus a 500 ms
 * tail turns the board AFE's VAD into a transport gate without clipping word
 * starts or ends. Downlink consumes Echo's tts_raw JSON and queues its base64
 * PCM for the existing full-duplex codec path. No credentials are compiled
 * into this module. The default stays on the reversible LAN bridge; an
 * explicitly provisioned mobile-route tuple can select the public listener.
 *
 * T-5855: a BOOT hold is push-to-talk. Audio is held in a small ring from
 * the press and released only once the hold outlasts a tap, so a tap (sleep
 * toggle) never reaches Echo. LIVE mode (USB by default) keeps the hands-free
 * VAD gate; CAPTURE mode (battery by default) sends nothing but PTT.
 */

#include "muse_sseed_voice.h"
#include "muse_epc1.h"
#include "muse_tts_progress.h"

#include <math.h>
#include <ctype.h>
#include <stdatomic.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/temperature_sensor.h"
#include "esp_crt_bundle.h"
#include "esp_pm.h"
#include "esp_wifi.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "mqtt_client.h"
#include "sdkconfig.h"

#include "muse_aec.h"
#include "muse_audio.h"
#include "muse_caption.h"
#include "muse_mqtt_route.h"
#include "muse_mem.h"
#include "muse_settings.h"
#include "muse_state.h"
#include "muse_wifi.h"
#include "mote_face_settings.h"
#include "muse_voice_diag.h"
#include "muse_voice_log.h"
#include "muse_voice_log_file.h"
#include "muse_voice_gate.h"
#include "muse_voice_ptt.h"
#include "muse_offline_cue.h"
#include "muse_reply_duck.h"
#include "muse_upload_api.h"
#include "muse_mq_user.h"

#define RATE 16000
#define CHUNK_FRAMES 320
#define CHUNK_BYTES (CHUNK_FRAMES * sizeof(int16_t))
#define PREROLL_CHUNKS MUSE_VOICE_PREROLL_CHUNKS
/* Holds the undecided part of a press: 640 ms > MUSE_PTT_TAP_MS. */
#define PTT_RING_CHUNKS 32
_Static_assert(PTT_RING_CHUNKS * CHUNK_FRAMES * 1000u / RATE > MUSE_PTT_TAP_MS,
               "PTT ring must cover the tap window");
#if CONFIG_MUSE_SSEED_DEBUG_TAP
/* Bench tap record: 0xA5, flags, little-endian sequence, then one chunk. */
#define UPLINK_RECORD_BYTES (4 + CHUNK_BYTES)
#define UPLINK_TOPIC CONFIG_MUSE_SSEED_DEBUG_TAP_TOPIC
#define TAP_VAD 0x01
#define TAP_PLAYING 0x02
#define TAP_HOLD 0x04
#define TAP_WOULD_SEND 0x08
#define TAP_PTT 0x10
#define UPLINK_MAX_RECORD_BYTES UPLINK_RECORD_BYTES
#else
#define UPLINK_RECORD_BYTES CHUNK_BYTES
#define UPLINK_TOPIC CONFIG_MUSE_SSEED_UPLINK_TOPIC
/* Provisioned (per-device) uplink: EPC1 header + chunk on pcm_stamped. */
#define UPLINK_STAMPED_BYTES (MUSE_EPC1_HEADER_LEN + CHUNK_BYTES)
#define UPLINK_MAX_RECORD_BYTES UPLINK_STAMPED_BYTES
#endif
#define UPLINK_RECORDS 64
/* EPC1 frame length; the capture stamps themselves come from muse_aec. */
#define EPC1_CHUNK_NS (1000000000ull * CHUNK_FRAMES / RATE)
#define EPC1_WALL_MIN_S 1767225600LL   /* 2026-01-01: an earlier clock is unset */
#define PLAYBACK_BYTES (RATE * sizeof(int16_t) * 6)
/* T-6905: Echo sends a reply faster than real time, so a long one overflowed
 * the 6 s ring and was dropped. Chunks that do not fit wait in a PSRAM spill
 * queue (in order) until the playback task has room; bounded by count and by
 * a PSRAM reserve, so a runaway reply drops instead of starving the heap. */
#define SPILL_MAX_CHUNKS 900                  /* 200 ms chunks: up to 180 s */
#define SPILL_PSRAM_RESERVE (768 * 1024)
#define MAX_TTS_JSON (256 * 1024)

static const char *TAG = "mote_voice";

static esp_mqtt_client_handle_t s_client;
static StreamBufferHandle_t s_uplink;
static StreamBufferHandle_t s_playback;
typedef struct {
    uint8_t *buf;
    size_t len;
} tts_spill_t;
static QueueHandle_t s_spill;             /* tts_spill_t, oldest first */
static QueueHandle_t s_progress_queue;    /* completed physical-render receipts */
static SemaphoreHandle_t s_play_mux;      /* serializes ring writers and the spill order */
static unsigned s_spill_peak, s_spill_drops;   /* per reply; playback task logs + resets */
static int16_t *s_preroll;
static uint64_t s_preroll_ns[PREROLL_CHUNKS];   /* EPC1 capture stamp per pre-roll slot */
static size_t s_uplink_rec = UPLINK_RECORD_BYTES; /* record size; set once stamped */
static bool s_mq_provisioned;               /* user AND pass: login and per-device topics agree */
/* EPC1 uplink: always when provisioned; unprovisioned only by >mqtt.stamped=on
 * (T-5852 interim route: the shared bridge carries echo/input/pcm_stamped). */
static bool s_mq_stamped;
#define LEGACY_STAMPED_TOPIC "echo/input/pcm_stamped"   /* echo_audio_frame::TOPIC_STAMPED */
/* EPC1 session: one epoch per boot; the capture (audio) task owns the clock and seq. */
static uint64_t s_epc_epoch;
static int64_t s_epc_base_us;
static muse_epc1_clock_t s_epc_clock;
static uint64_t s_epc_seq;
static atomic_uint s_epc_seq_lo;   /* console copy: a 64-bit read could tear */
static uint8_t *s_epc_record;   /* PSRAM scratch: header + chunk, sent as one record */
static muse_voice_gate_t s_gate;
/* Playback side, read by the capture side for the AEC warm-up hold. */
static atomic_bool s_playing;
static atomic_uint s_ref_frames;   /* reference played since boot, saturating */
static atomic_uint s_reply_frames; /* reference played in this reply, saturating */
static bool s_warm_logged;
static atomic_bool s_connected;
static atomic_uint s_flush_req;
static unsigned s_flush_seen;
static TaskHandle_t s_uplink_task;
static TaskHandle_t s_playback_task;
static TaskHandle_t s_progress_task;
static temperature_sensor_handle_t s_temperature;
static muse_tts_progress_t s_tts_progress; /* under s_play_mux */
static muse_tts_progress_closed_t s_tts_closed; /* under s_play_mux: T-7579 late-kill ack */

/* Push-to-talk: the button task writes s_ptt, the audio task steps it. */
static portMUX_TYPE s_ptt_mux = portMUX_INITIALIZER_UNLOCKED;
static muse_ptt_t s_ptt;
static bool s_ptt_was_active;     /* audio task only */
static unsigned s_ptt_tail_chunks; /* audio task only: chunks sent in the current release tail */
static int16_t *s_ptt_ring;
static uint64_t s_ptt_ns[PTT_RING_CHUNKS];      /* EPC1 capture stamp per held chunk */
static size_t s_ptt_head, s_ptt_count;
static atomic_int s_mode = MUSE_SSEED_MODE_AUTO;
static int s_live_logged = -1;    /* audio task only: last effective mode logged */
/* The audio task is the sole writer of the packed snapshot. Console readers
 * never inspect s_gate directly while it is changing. Action counters retain
 * one-chunk transitions between trace samples. */
static atomic_uint s_voice_diag;
static atomic_uint s_voice_diag_seq;
static atomic_uint s_voice_diag_actions[MUSE_VOICE_DIAG_FORCED + 1];
static atomic_bool s_voice_diag_trace_active;
/* Wi-Fi status calls into the station manager, so the low-priority trace task
 * samples and atomically publishes the Wi-Fi fields at 5 Hz. The 50 Hz audio
 * task keeps only its existing upload-hold read. */
static atomic_uint s_voice_diag_wifi;
/* T-7020: distinguish a gate decision from the transport outcome without
 * retaining any payload. These monotonically increasing counters are copied
 * into the bounded SD state journal. */
static atomic_uint s_uplink_queued;
static atomic_uint s_uplink_queue_dropped;
static atomic_uint s_uplink_published;
static atomic_uint s_uplink_publish_failed;
static atomic_uint s_uplink_disconnected;
static atomic_bool s_voice_log_exporting;
static atomic_uint s_voice_log_records;
static atomic_uint s_voice_log_writes;
static atomic_uint s_voice_log_errors;
static atomic_uint s_voice_log_rotations;
static atomic_uint s_voice_log_missed_total;
/* Non-zero only while the journal owns the shared SD guard. rec_watch treats
 * that interval as intentional maintenance, so journal I/O cannot reboot the
 * device without masking a recorder stall that won the guard first. */
static atomic_uint s_voice_log_sd_owners;
/* A PTT that stops a reply also drops the rest of that reply's stream: Echo
 * keeps sending it. The mute lifts after a gap with no TTS (a new reply). */
#define REPLY_GAP_MS 1500
static atomic_bool s_reply_muted;
static bool s_barge;              /* audio task: a talk-over is still being sent */
/*
 * T-7581 fail-safe ducking (muse_reply_duck.h; design in
 * docs/T-7581-fail-safe-ducking.md). Main's stop, flush, credit and receipt
 * code is unchanged; this adds attribution beside it. Writers (every other
 * task only reads):
 *   s_tags, s_attr, s_recent, s_gen_last, s_admit_seq  MQTT task admits and
 *       tags reply audio, the chime and cue tag generation 0, the playback
 *       task takes, discards and resets; all under s_play_mux.
 *   s_view_*        playback task (seqlock); the capture task reads it.
 *   s_duck_req      capture task (atomic store, never the lock).
 *   s_mq_epoch      MQTT event handler (atomic), bumped on disconnect.
 *   s_attr_inval    bumped (under s_play_mux) by any change off the playback
 *       task that can turn A(G) false: a new open, an overlap, a kill or
 *       completion, an abandon, a reconnect drop, a tags desync, a natural
 *       close. A published verdict is trusted only while it is unchanged.
 */
#define CHUNK_MS (CHUNK_FRAMES * 1000u / RATE)
static muse_reply_tags_t s_tags;          /* under s_play_mux */
static muse_reply_attr_t s_attr;          /* under s_play_mux: the open reply */
static muse_recent_cids_t s_recent;       /* under s_play_mux */
static uint32_t s_gen_last, s_admit_seq;  /* under s_play_mux */
static atomic_uint s_mq_epoch;
static atomic_uint s_attr_inval;
static atomic_uint s_view_seq, s_view_gen, s_view_attr, s_view_resumes;
static atomic_uint s_view_epoch, s_view_inval, s_view_flush;
static atomic_uint s_duck_req;
static atomic_uint s_resume_events;       /* MQTT: accepted resumes (deadline veto) */
#if !CONFIG_MUSE_SSEED_DEBUG_TAP
static muse_duck_t s_duck;                /* capture task only */
#endif
static uint32_t s_last_tts_ms;    /* MQTT task only */

/* T-7581. Caller holds s_play_mux: anything that can turn A(G) false. */
static void reply_attr_invalidate(void)
{
    atomic_fetch_add(&s_attr_inval, 1);
}

/* T-7581. Playback task, caller holds s_play_mux: the stamp FIRST, then A(gen)
 * computed from it (agent_a REBOUND 1, MUST 3: the published epoch is the one
 * the verdict used, never a later one). */
static bool reply_attributable_locked(uint32_t gen, muse_view_stamp_t *st)
{
    st->inval = atomic_load(&s_attr_inval);
    st->flush = atomic_load(&s_flush_req);
    st->epoch = atomic_load(&s_mq_epoch);
    muse_attr_in_t in = {
        .chunk_gen = gen,
        .tags_desync = s_tags.desync,
        .reset_admit_seq = s_tags.reset_admit_seq,
        .session_active = s_tts_progress.active,
        .kill_pending = s_tts_progress.kill_pending,
        .muted = atomic_load(&s_reply_muted),
        .ptt_pending = st->flush != s_flush_seen,
        .epoch = st->epoch,
        .attr = &s_attr,
    };
    return muse_reply_attributable(&in);
}

/* T-7581. Playback task only (the seqlock's sole writer). */
static void reply_view_publish(uint32_t gen, bool attributable, uint32_t resumes,
                               const muse_view_stamp_t *st)
{
    unsigned seq = atomic_load(&s_view_seq);
    atomic_store(&s_view_seq, seq + 1);   /* odd: writing */
    atomic_store(&s_view_gen, gen);
    atomic_store(&s_view_attr, attributable ? 1u : 0u);
    atomic_store(&s_view_resumes, resumes);
    atomic_store(&s_view_epoch, st->epoch);
    atomic_store(&s_view_inval, st->inval);
    atomic_store(&s_view_flush, st->flush);
    atomic_store(&s_view_seq, seq + 2);   /* even: published */
}

static void reply_view_invalidate(void)
{
    static const muse_view_stamp_t none = { 0 };
    reply_view_publish(MUSE_REPLY_GEN_NONE, false, 0, &none);
}

/*
 * Reply captions (T-6908, muse_caption.h). Both sides count the playback
 * stream in frames: s_enq_frames when a chunk is queued (ring or spill, under
 * s_play_mux), s_play_frames as the playback task takes frames out. The
 * scheduler lives under s_play_mux; only the playback task shows captions,
 * through muse_state (the LVGL task draws them), never from the MQTT task.
 * All of it is in PSRAM: internal heap is what the Mote is short of.
 */
#define CAPTION_HOLD_MS 2500   /* the last caption stays this long after the reply */
extern bool muse_hatch_caption_at(const char *text, size_t at, char *out, size_t cap);
static EXT_RAM_BSS_ATTR muse_cap_t s_cap;
static uint64_t s_enq_frames;     /* under s_play_mux */
static uint64_t s_play_frames;    /* playback task only */
/* MQTT-task scratch, off its tight internal stack. */
static EXT_RAM_BSS_ATTR char s_mq_cid[MUSE_CAP_CID_MAX];
static EXT_RAM_BSS_ATTR char s_mq_type[32];

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

/* T-7416: a push-to-talk press confirmed while the voice link is down gets a
 * short falling cue instead of silence (muse_offline_cue.h). The press only
 * requests it; the playback task, the ring's single consumer, queues it after
 * any flush that same press caused (else drain_playback would erase it). */
static int16_t *s_offline_cue_pcm;          /* built once at start */
static atomic_bool s_offline_cue_req;
static atomic_uint s_offline_cue_flush;     /* flush generation the cue must follow */

static void offline_cue_request(void)
{
    if (!s_offline_cue_pcm) return;
    atomic_store(&s_offline_cue_flush, atomic_load(&s_flush_req));   /* before the flag */
    atomic_store(&s_offline_cue_req, true);
}

/*
 * Capture to microSD (T-5856; the operator approved the prototype). In
 * Capture mode (battery, or the override) the raw tap writes 16 kHz stereo
 * s16le files /sdcard/S#####.RAW (left MIC1, right MIC2, interleaved),
 * rotated every 30 min. Always raw, never the AEC output. Older
 * C#####.RAW files on a card are the earlier mono MIC1 format. Files stay on
 * the card; retention and upload are open.
 */
#define REC_RING_BYTES (512 * 1024)          /* 8 s of stereo slack for slow SD writes */
#define REC_BLOCK 4096                       /* the >sd-proven DMA write size */
#define REC_BYTES_PER_S (RATE * 2 * 2)       /* stereo s16le */
#define REC_FILE_BYTES (REC_BYTES_PER_S * 60 * 30)  /* 30 min per file */
#define REC_SYNC_US (10 * 1000 * 1000)
extern bool muse_185b_sd_mounted(void);
static StreamBufferHandle_t s_rec_ring;
static TaskHandle_t s_rec_task;   /* for the >stack bench report (T-5856) */
static bool s_rec_full_logged;
static atomic_bool s_recording;
static atomic_bool s_uplink_force;   /* ADR-251 B4 bench: send every 20 ms chunk, ungated */
static atomic_uint s_rec_dropped;
static atomic_bool s_slim_enabled = true;   /* T-5856 slim capture codecs */
static atomic_bool s_cpu_cap_enabled = true;   /* T-5856 80 MHz in capture asleep */
static atomic_bool s_rec_paused;          /* power sweep step 4: mic on, no SD */
/* ">rec=off" survives watchdog resets (RTC memory is kept across them, not
 * across power-on), so a T-5856 hang-bisect run stays mic-only after a reboot. */
#define REC_OFF_MAGIC 0x5EC0FF0Fu
static RTC_NOINIT_ATTR uint32_t s_rec_off_magic;

/*
 * T-6187 recorder health. A long-uptime run once showed Capture mode taking
 * live stereo while mote_rec opened no file. rec_task now stamps every return
 * from the ring (1 s receive timeout, so a healthy idle loop stamps at least
 * once a second) and the step it is in. The feed-task tap (rec_sink) watches
 * that stamp: a ring at least half full that has not drained for
 * REC_STALL_MS is a stall, logged once as @recstall; one that lasts
 * REC_STALL_REBOOT_MS reboots the Mote (a clean reboot recorded at once in
 * the original sighting), with the reason kept across the reset and written
 * to the SD notes on the next boot. A card that is genuinely full is not a
 * stall. ">recstat" reports all of it.
 */
enum {
    REC_ST_RECEIVE = 0,   /* waiting on the ring */
    REC_ST_GUARD = 1,     /* waiting for the io-mux guard */
    REC_ST_FREE = 2,      /* free-space query */
    REC_ST_OPEN = 3,      /* fopen / index scan / RECORDS.CSV */
    REC_ST_WRITE = 4,     /* fwrite / fsync / rotate */
    REC_ST_CARD_FULL = 5, /* card under the floor: sleeping a minute */
    REC_ST_BACKOFF = 6,   /* open or write failed: 5 s back-off */
};
#define REC_STALL_MS 20000u
#define REC_STALL_REBOOT_MS 90000u
#define REC_STALL_MAGIC 0x5EC57A11u
static atomic_uint s_rec_drain_ms;     /* esp_timer ms of rec_task's last ring return */
static atomic_int s_rec_state;
static atomic_uint s_rec_files;        /* files opened this boot */
static atomic_uint s_rec_free_err;     /* free-space queries that failed */
static atomic_uint s_rec_stalls;       /* stalls detected this boot */
static atomic_uint s_rec_nocard;       /* capture-on-with-no-card episodes this boot */
/* T-6890: warnings the feed task raises are written to the SD notes (GAUGE.CSV,
 * which rides the nightly upload) by rec_task, never from the feed task. */
static atomic_uint s_rec_note_nowrite_ms;   /* pending: write age when @recnowrite fired */
static atomic_uint s_rec_note_nocard_s;     /* pending: length of a finished no-card episode */
static atomic_uint s_rec_write_ms;     /* esp_timer ms of the last successful fwrite */
static atomic_bool s_rec_nowrite_logged;
static atomic_bool s_rec_card_full;    /* sticky: set at the floor check, cleared on the next open */
static atomic_uint s_rec_test_stall_s; /* bench fault injection: >recstall.test=<s> */
static atomic_bool s_rec_stall_logged;
/* Survive the reset: the reason (written to the SD notes once a card is up)
 * and the count of back-to-back stall reboots (capped, so a deterministic
 * stall cannot reboot-loop the Mote). */
static RTC_NOINIT_ATTR uint32_t s_rec_stall_magic, s_rec_stall_state, s_rec_stall_age_ms;
static RTC_NOINIT_ATTR uint32_t s_rec_reboot_magic, s_rec_reboots;
#define REC_STALL_REBOOT_CAP 3u
#define REC_NOWRITE_MS 60000u
extern volatile int g_muse_sd_maint;   /* board: >ls/>rm.raw/>sd/>sd.format hold the SD */

static inline uint32_t rec_now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

/* MQTT DATA events may split a large TTS JSON document across callbacks. */
static char *s_rx;
static size_t s_rx_len, s_rx_total;
static char s_rx_topic[96];

static void queue_record(const void *record)
{
    if (xStreamBufferSpacesAvailable(s_uplink) < UPLINK_RECORD_BYTES) {
        atomic_fetch_add(&s_uplink_queue_dropped, 1);
        ESP_LOGW(TAG, "uplink overrun; dropping 20 ms");
        return;
    }
    if (xStreamBufferSend(s_uplink, record, UPLINK_RECORD_BYTES, 0) == UPLINK_RECORD_BYTES) {
        atomic_fetch_add(&s_uplink_queued, 1);
    } else {
        atomic_fetch_add(&s_uplink_queue_dropped, 1);
    }
}

#if CONFIG_MUSE_SSEED_DEBUG_TAP
static uint16_t s_tap_seq;

static void queue_tap(const int16_t *pcm, uint8_t flags)
{
    uint8_t record[UPLINK_RECORD_BYTES];
    record[0] = 0xA5;
    record[1] = flags;
    record[2] = (uint8_t)s_tap_seq;
    record[3] = (uint8_t)(s_tap_seq >> 8);
    s_tap_seq++;
    memcpy(record + 4, pcm, CHUNK_BYTES);
    queue_record(record);
}
#else
static uint64_t epc1_now_ns(void)
{
    return (uint64_t)(esp_timer_get_time() - s_epc_base_us) * 1000ull;
}

/* Legacy (unprovisioned) bridge: raw PCM, unchanged. Per-device: one EPC1
 * frame stamped with the chunk's capture time. seq advances for every chunk
 * that reaches the queue, so an overrun drop shows up as a seq gap. */
static void queue_uplink(const int16_t *pcm, uint64_t cap_ns)
{
    if (!s_mq_stamped) {
        queue_record(pcm);
        return;
    }
    uint64_t seq = s_epc_seq++;
    atomic_store(&s_epc_seq_lo, (unsigned)s_epc_seq);
    if (xStreamBufferSpacesAvailable(s_uplink) < UPLINK_STAMPED_BYTES) {
        atomic_fetch_add(&s_uplink_queue_dropped, 1);
        ESP_LOGW(TAG, "uplink overrun; dropping 20 ms (seq %llu)", (unsigned long long)seq);
        return;
    }
    int64_t wall = 0;
    struct timeval tv;
    if (gettimeofday(&tv, NULL) == 0 && tv.tv_sec >= EPC1_WALL_MIN_S) {
        int64_t wall_now = (int64_t)tv.tv_sec * 1000000000LL + (int64_t)tv.tv_usec * 1000LL;
        wall = wall_now - (int64_t)(epc1_now_ns() - cap_ns);
    }
    /* One send per record: a receive returns whatever is buffered, so a
     * header sent on its own could be read alone and misalign the stream. */
    muse_epc1_header(s_epc_record, 0, s_epc_epoch, seq, cap_ns, wall);
    memcpy(s_epc_record + MUSE_EPC1_HEADER_LEN, pcm, CHUNK_BYTES);
    if (xStreamBufferSend(s_uplink, s_epc_record, UPLINK_STAMPED_BYTES, 0) ==
        UPLINK_STAMPED_BYTES) {
        atomic_fetch_add(&s_uplink_queued, 1);
    } else {
        atomic_fetch_add(&s_uplink_queue_dropped, 1);
    }
}
#endif

bool muse_sseed_voice_effective_live(void)
{
    muse_sseed_mode_t m = (muse_sseed_mode_t)atomic_load(&s_mode);
    return muse_sseed_voice_resolve_live(m, muse_state_on_battery());
}

static void voice_diag_publish(muse_sseed_mode_t mode, bool resolved_live,
                               bool connected, bool upload_hold, bool replying,
                               bool raw, bool vad, bool warming,
                               muse_voice_diag_action_t action)
{
    muse_voice_diag_t d = {
        .mode = (unsigned)mode,
        .resolved_live = resolved_live,
        .mqtt_connected = connected,
        .upload_hold = upload_hold,
        .replying = replying,
        .raw = raw,
        .vad = vad,
        .warming = warming,
        .tainted = s_gate.tainted,
        .speech = s_gate.speech,
        .settle = s_gate.settle > 0 ? (unsigned)s_gate.settle : 0,
        .action = action,
        .valid = true,
    };
    atomic_store(&s_voice_diag, muse_voice_diag_pack(&d));
    atomic_fetch_add(&s_voice_diag_seq, 1);
    if ((unsigned)action <= MUSE_VOICE_DIAG_FORCED) {
        atomic_fetch_add(&s_voice_diag_actions[action], 1);
    }
}

static void ptt_ring_reset(void)
{
    s_ptt_head = s_ptt_count = 0;
}

__attribute__((unused)) static void ptt_ring_push(const int16_t *pcm, uint64_t cap_ns)
{
    size_t slot = (s_ptt_head + s_ptt_count) % PTT_RING_CHUNKS;
    memcpy(s_ptt_ring + slot * CHUNK_FRAMES, pcm, CHUNK_BYTES);
    s_ptt_ns[slot] = cap_ns;
    if (s_ptt_count < PTT_RING_CHUNKS) {
        s_ptt_count++;
    } else {
        s_ptt_head = (s_ptt_head + 1) % PTT_RING_CHUNKS;   /* keep the newest */
    }
}

/* Returns true when push-to-talk owns this chunk (sent or held back). */
static bool ptt_capture(const int16_t *pcm, uint64_t cap_ns, bool connected)
{
    /* Read the clock under the lock: a release that lands between an earlier
     * read and the lock would make now - tail_from wrap and drop the tail. */
    portENTER_CRITICAL(&s_ptt_mux);
    muse_ptt_action_t action = muse_ptt_step(&s_ptt, now_ms());
    portEXIT_CRITICAL(&s_ptt_mux);

    if (action == MUSE_PTT_IDLE) {
        if (s_ptt_was_active) {
            /* A press ended (tap or hold): drop any held-back audio and let
             * the hands-free gate start clean. */
            s_ptt_was_active = false;
            ptt_ring_reset();
            muse_voice_gate_reset(&s_gate);
            if (s_ptt_tail_chunks) {
                ESP_LOGI(TAG, "push-to-talk tail sent: %u chunks (%u ms)", s_ptt_tail_chunks,
                         s_ptt_tail_chunks * (unsigned)(CHUNK_FRAMES * 1000 / RATE));
                s_ptt_tail_chunks = 0;
            }
        }
        return false;
    }
    if (action != MUSE_PTT_TAIL) s_ptt_tail_chunks = 0;   /* a new press cancels the tail */
    if (!s_ptt_was_active) {
        s_ptt_was_active = true;
        ptt_ring_reset();
    }
#if CONFIG_MUSE_SSEED_DEBUG_TAP
    if (action == MUSE_PTT_FLUSH) {
        ESP_LOGI(TAG, "push-to-talk confirmed (tap build: flagged, ungated)");
        if (atomic_load(&s_playing)) {
            atomic_store(&s_reply_muted, true);
            atomic_fetch_add(&s_flush_req, 1);
        }
    }
    (void)connected;
    (void)cap_ns;
    return false;   /* the tap build streams everything; caller flags TAP_PTT */
#else
    switch (action) {
    case MUSE_PTT_BUFFER:
        ptt_ring_push(pcm, cap_ns);
        break;
    case MUSE_PTT_FLUSH:
        ESP_LOGI(TAG, "push-to-talk confirmed; sending %u held chunks",
                 (unsigned)s_ptt_count);
        /* Talking over a reply stops it here, before Echo hears a word. */
        if (atomic_load(&s_playing)) {
            atomic_store(&s_reply_muted, true);
            atomic_fetch_add(&s_flush_req, 1);
        }
        if (!connected) offline_cue_request();   /* after any flush bump above */
        if (connected) {
            for (size_t i = 0; i < s_ptt_count; i++) {
                size_t slot = (s_ptt_head + i) % PTT_RING_CHUNKS;
                queue_uplink(s_ptt_ring + slot * CHUNK_FRAMES, s_ptt_ns[slot]);
            }
            queue_uplink(pcm, cap_ns);
        }
        ptt_ring_reset();
        break;
    case MUSE_PTT_SEND:
    case MUSE_PTT_TAIL:   /* T-6918: end-of-turn tail after release, real room audio */
        if (connected) queue_uplink(pcm, cap_ns);
        if (action == MUSE_PTT_TAIL && connected) s_ptt_tail_chunks++;
        break;
    case MUSE_PTT_IDLE:
        break;
    }
    return true;
#endif
}

/* T-6396: the nightly upload waits until no capture file can be open. */
bool muse_sseed_voice_recording(void)
{
    return atomic_load(&s_recording);
}

bool muse_sseed_voice_capture_wanted(void)
{
    return !muse_sseed_voice_effective_live() && muse_185b_sd_mounted();
}

/* T-5856 bench: max |sample| per channel of the recorded stream since the
 * last >peak, so a codec power change can be checked for live audio without
 * pulling the card. */
static atomic_int s_cap_peak[2];
static atomic_uint s_cap_blocks;

void muse_sseed_voice_peak_report(void)
{
    int p1 = atomic_exchange(&s_cap_peak[0], 0);
    int p2 = atomic_exchange(&s_cap_peak[1], 0);
    unsigned blocks = atomic_exchange(&s_cap_blocks, 0);
    printf("@peak mic1 %d mic2 %d blocks %u%s\n", p1, p2, blocks,
           atomic_load(&s_recording) ? "" : " (not recording)");
}

void muse_sseed_voice_record_status(void)
{
    size_t bytes = s_rec_ring ? xStreamBufferBytesAvailable(s_rec_ring) : 0;
    int state = s_rec_task ? (int)eTaskGetState(s_rec_task) : -1;
    printf("@recstat recording=%u paused=%u ring=%u dropped=%u task_state=%d"
           " step=%d drain_age_ms=%u files=%u free_err=%u stalls=%u nocard=%u sd=%u reboots=%u\n",
           atomic_load(&s_recording), atomic_load(&s_rec_paused), (unsigned)bytes,
           atomic_load(&s_rec_dropped), state, atomic_load(&s_rec_state),
           (unsigned)(rec_now_ms() - atomic_load(&s_rec_drain_ms)), atomic_load(&s_rec_files),
           atomic_load(&s_rec_free_err), atomic_load(&s_rec_stalls), atomic_load(&s_rec_nocard),
           (unsigned)muse_185b_sd_mounted(),
           s_rec_reboot_magic == REC_STALL_MAGIC ? (unsigned)s_rec_reboots : 0u);
    fflush(stdout);
}

/*
 * Raw recording tap (T-5856, the operator): stereo MIC1+MIC2 at
 * 16 kHz straight from the AEC feed task, before the AFE, the raw-MIC1 path
 * or push-to-talk see it. The recording stays the raw baseline whatever else
 * runs, including a reply playing (no echo cancel in the file). Runs in the
 * feed task: never blocks.
 */
/* T-6187 stall watch, run from the feed task on every tap call. Never blocks. */
static void rec_watch(void)
{
    if (muse_voice_log_watchdog_paused(g_muse_sd_maint,
                                       atomic_load(&s_voice_log_sd_owners))) {
        /* A bench SD command holds the card on purpose; don't count it. */
        atomic_store(&s_rec_drain_ms, rec_now_ms());
        atomic_store(&s_rec_write_ms, rec_now_ms());
        return;
    }
    /* Load the stamps BEFORE reading the clock: rec_task on the other core can
     * stamp between the two reads, and a stamp newer than "now" would wrap the
     * age to ~4.29e9 ms. A negative age is treated as 0 for the same reason. */
    uint32_t drained = atomic_load(&s_rec_drain_ms);
    uint32_t wrote = atomic_load(&s_rec_write_ms);
    uint32_t now = rec_now_ms();
    int32_t sage = (int32_t)(now - drained);
    uint32_t age = sage > 0 ? (uint32_t)sage : 0;
    int32_t swage = (int32_t)(now - wrote);
    uint32_t wage = swage > 0 ? (uint32_t)swage : 0;
    size_t used = xStreamBufferBytesAvailable(s_rec_ring);
    int step = atomic_load(&s_rec_state);
    /* The ring keeps draining but nothing reaches the card (every open fails,
     * card-full that isn't): fail loudly, once per episode. No reboot. */
    if (wage >= REC_NOWRITE_MS && !atomic_load(&s_rec_card_full)) {
        if (!atomic_exchange(&s_rec_nowrite_logged, true)) {
            printf("@recnowrite no successful write for %u ms; step=%d files=%u\n", (unsigned)wage, step,
                   atomic_load(&s_rec_files));
            ESP_LOGE(TAG, "capture: nothing written for %u ms (step %d)", (unsigned)wage, step);
            atomic_store(&s_rec_note_nowrite_ms, wage ? wage : 1);
        }
    } else if (wage < REC_NOWRITE_MS) {
        atomic_store(&s_rec_nowrite_logged, false);
    }
    if (age < REC_STALL_MS || used < REC_RING_BYTES / 2 || atomic_load(&s_rec_card_full)) {
        atomic_store(&s_rec_stall_logged, false);
        return;
    }
    if (!atomic_exchange(&s_rec_stall_logged, true)) {
        atomic_fetch_add(&s_rec_stalls, 1);
        printf("@recstall drain_age_ms=%u ring=%u step=%d dropped=%u files=%u\n", (unsigned)age,
               (unsigned)used, step, atomic_load(&s_rec_dropped), atomic_load(&s_rec_files));
        ESP_LOGE(TAG, "capture: recorder stalled at step %d for %u ms; rebooting at %u ms", step,
                 (unsigned)age, (unsigned)REC_STALL_REBOOT_MS);
    }
    if (age >= REC_STALL_REBOOT_MS) {
        if (s_rec_reboot_magic != REC_STALL_MAGIC) {
            s_rec_reboot_magic = REC_STALL_MAGIC;
            s_rec_reboots = 0;
        }
        if (s_rec_reboots >= REC_STALL_REBOOT_CAP) {
            return;   /* capped: stay up, keep @recstall in >recstat, don't loop */
        }
        s_rec_reboots++;
        s_rec_stall_magic = REC_STALL_MAGIC;
        s_rec_stall_state = (uint32_t)step;
        s_rec_stall_age_ms = age;
        esp_restart();
    }
}

#define REC_SINK_FRAMES 256
static void rec_sink(const int16_t *tdm, size_t frames)
{
    bool capture = !muse_sseed_voice_effective_live() && s_rec_ring && !muse_sseed_voice_rec_paused();
    bool want = capture && muse_185b_sd_mounted();
    atomic_store(&s_recording, want);
    /* T-6187: capture wanted but no card mounted records nothing. Say so once
     * per episode instead of staying silent (the mount task keeps retrying). */
    static bool no_card_logged;
    static uint32_t no_card_since_ms;
    if (capture && !want) {
        if (!no_card_logged) {
            no_card_logged = true;
            no_card_since_ms = rec_now_ms();
            atomic_fetch_add(&s_rec_nocard, 1);
            printf("@recnocard capture is on but no SD card is mounted; not recording\n");
            ESP_LOGE(TAG, "capture: no SD card mounted; not recording");
        }
    } else {
        if (no_card_logged && want) {
            /* The card came up mid-capture: leave a note for the SD record. */
            uint32_t secs = (rec_now_ms() - no_card_since_ms) / 1000;
            atomic_store(&s_rec_note_nocard_s, secs ? secs : 1);
        }
        no_card_logged = false;   /* episode over: card up, or capture off */
    }
    /* A capture session starts now (boot, Live -> Capture, card mounted late):
     * nothing was owed before it, so restart both ages from here. */
    static bool was_want;
    if (want && !was_want) {
        atomic_store(&s_rec_write_ms, rec_now_ms());
        atomic_store(&s_rec_drain_ms, rec_now_ms());
        atomic_store(&s_rec_nowrite_logged, false);
    }
    was_want = want;
    if (!want) return;
    rec_watch();
    static int16_t lr[2 * REC_SINK_FRAMES];
    int p1 = 0, p2 = 0;
    while (frames) {
        size_t n = frames > REC_SINK_FRAMES ? REC_SINK_FRAMES : frames;
        for (size_t i = 0; i < n; i++) {
            int16_t a = tdm[i * MUSE_AEC_TDM_CHANNELS + MUSE_AEC_SLOT_MIC1];
            int16_t b = tdm[i * MUSE_AEC_TDM_CHANNELS + MUSE_AEC_SLOT_MIC2];
            lr[2 * i] = a;
            lr[2 * i + 1] = b;
            int va = a < 0 ? -(int)a : a, vb = b < 0 ? -(int)b : b;
            if (va > p1) p1 = va;
            if (vb > p2) p2 = vb;
        }
        size_t bytes = n * 2 * sizeof(int16_t);
        if (xStreamBufferSpacesAvailable(s_rec_ring) >= bytes) {
            xStreamBufferSend(s_rec_ring, lr, bytes, 0);
        } else {
            atomic_fetch_add(&s_rec_dropped, 1);
        }
        tdm += n * MUSE_AEC_TDM_CHANNELS;
        frames -= n;
    }
    if (p1 > atomic_load(&s_cap_peak[0])) atomic_store(&s_cap_peak[0], p1);
    if (p2 > atomic_load(&s_cap_peak[1])) atomic_store(&s_cap_peak[1], p2);
    atomic_fetch_add(&s_cap_blocks, 1);
}

#if !CONFIG_MUSE_SSEED_DEBUG_TAP
/* T-7581. Capture task: the latest playback view, without the lock. A torn
 * read is not valid; a verdict whose stamp is no longer current (an
 * invalidation, a flush or ptt, a disconnect, main's mute since it was
 * taken) is valid but not attributable, so the onset takes main's stop. */
static muse_play_view_t reply_view_read(void)
{
    muse_play_view_t v = { 0 };
    unsigned before = atomic_load(&s_view_seq);
    v.gen = atomic_load(&s_view_gen);
    v.attributable = atomic_load(&s_view_attr) != 0;
    v.resumes = atomic_load(&s_view_resumes);
    v.stamp.epoch = atomic_load(&s_view_epoch);
    v.stamp.inval = atomic_load(&s_view_inval);
    v.stamp.flush = atomic_load(&s_view_flush);
    v.valid = muse_seq_stable(before, atomic_load(&s_view_seq));
    v.resume_events = atomic_load(&s_resume_events);   /* direct, not published */
    muse_view_stamp_t now = {
        .epoch = atomic_load(&s_mq_epoch),
        .inval = atomic_load(&s_attr_inval),
        .flush = atomic_load(&s_flush_req),
    };
    v.attributable = v.attributable &&
        muse_view_current(&v.stamp, &now, atomic_load(&s_reply_muted));
    return v;
}

/* T-7581. Capture task, once per chunk on the hands-free path. onset is
 * main's trigger. Returns true when this onset is ducked (so main's stop
 * must not run); false means main's stop runs, exactly as on main.
 * *deadline: speech held past the confirm window during the duck; the duck
 * has ended and the caller runs main's stop block if still replying. */
static bool reply_duck_capture(bool onset, bool speech, bool *deadline)
{
    *deadline = false;
    muse_play_view_t v = reply_view_read();
    muse_duck_action_t act = muse_duck_step(&s_duck, &v, onset, speech, CHUNK_MS);
    switch (act) {
    case MUSE_DUCK_DOWN:
        ESP_LOGI(TAG, "speech over reply: ducking playback (attributable reply)");
        break;
    case MUSE_DUCK_MAIN_STOP:
        ESP_LOGI(TAG, "speech over reply: not attributable (%s); main stop",
                 !v.valid ? "unstable view" : v.gen == MUSE_REPLY_GEN_NONE ? "no reply at speaker"
                 : "attribution lost");
        break;
    case MUSE_DUCK_RESTORE:
        ESP_LOGI(TAG, "talk-over ended or Echo resumed: playback restored (duck only)");
        break;
    case MUSE_DUCK_RELEASE:
        ESP_LOGI(TAG, "duck released: attribution lost or not current, or Echo resumed (no stop)");
        break;
    case MUSE_DUCK_DEADLINE:
        ESP_LOGI(TAG, "speech over reply held %u ms: duck ends; main's stop if still replying",
                 (unsigned)MUSE_DUCK_CONFIRM_MS);
        *deadline = true;
        break;
    case MUSE_DUCK_NONE:
        break;
    }
    atomic_store(&s_duck_req, s_duck.ducked ? muse_duck_request_make(s_duck.gen) : 0);
    return onset && s_duck.ducked;
}

/* T-7581. Capture task: the hands-free gate was bypassed or reset (PTT,
 * forced uplink, link down). Any duck ends here, gain only; the next onset
 * decides from its own view (agent_a REBOUND 1, MUST 5). */
static void reply_duck_idle(void)
{
    if (s_duck.ducked) ESP_LOGI(TAG, "duck released: hands-free gate reset (no stop)");
    muse_duck_reset(&s_duck);
    atomic_store(&s_duck_req, 0);
}
#else
static void reply_duck_idle(void) {}
#endif

void muse_sseed_voice_capture(const int16_t *pcm, size_t frames, bool vad_speech)
{
    muse_sseed_mode_t mode = (muse_sseed_mode_t)atomic_load(&s_mode);
    bool resolved_live = muse_sseed_voice_effective_live();
    bool replying = atomic_load(&s_playing);
    bool connected = atomic_load(&s_connected);
    bool raw = !resolved_live && !replying;
    if (!s_uplink || !s_preroll || !s_ptt_ring || frames != CHUNK_FRAMES) {
        muse_voice_gate_reset(&s_gate);
        voice_diag_publish(mode, resolved_live, connected, false, replying,
                           raw, vad_speech, false,
                           MUSE_VOICE_DIAG_BLOCKED);
        return;
    }
    /* EPC1: stamp every delivered chunk, sent or not, so the sample clock
     * advances with the audio (muse_epc1.h). */
    int64_t now_us = esp_timer_get_time();
    int64_t src_us = muse_aec_stamp_us();
    int64_t src_ns = src_us == MUSE_EPC1_UNKNOWN ? -1
                     : src_us <= s_epc_base_us ? 0 : (src_us - s_epc_base_us) * 1000;
    uint64_t cap_ns = muse_epc1_clock_step(&s_epc_clock, src_ns, EPC1_CHUNK_NS,
                                           (uint64_t)(now_us - s_epc_base_us) * 1000ull);
    /* Capture mode skips the AFE except while a reply plays (talk-over). */
    muse_aec_set_raw(raw);
    /* Recording runs from the raw tap (rec_sink), not from this stream. */
    bool upload_hold = muse_upload_holds_wifi();
    /* Before the link check, so a press is classified on time even offline. */
    bool ptt = ptt_capture(pcm, cap_ns, connected);
#if CONFIG_MUSE_SSEED_DEBUG_TAP
    bool ptt_flag = s_ptt_was_active;
#endif
    if (ptt) {
        reply_duck_idle();                /* T-7581 */
        muse_voice_gate_reset(&s_gate);   /* PTT bypasses the VAD gate */
        voice_diag_publish(mode, resolved_live, connected, upload_hold, replying,
                           raw, vad_speech, false,
                           MUSE_VOICE_DIAG_PTT);
        return;
    }
#if !CONFIG_MUSE_SSEED_DEBUG_TAP
    if (atomic_load(&s_uplink_force)) {   /* B4 bench: every chunk, ungated */
        reply_duck_idle();                /* T-7581 */
        if (connected) queue_uplink(pcm, cap_ns);
        voice_diag_publish(mode, resolved_live, connected, upload_hold, replying,
                           raw, vad_speech, false,
                           MUSE_VOICE_DIAG_FORCED);
        return;
    }
#endif
    /* Upload may keep Wi-Fi joined while the user switch is off. External
     * power still means Live: upload and hands-free voice share the link. */
    bool live = muse_sseed_voice_effective_live();
    if ((int)live != s_live_logged) {
        ESP_LOGI(TAG, "uplink mode %s", muse_sseed_voice_mode_label());
        s_live_logged = live;
    }
    /* Talking over a reply never needs BOOT (the operator): while a
     * reply plays, the hands-free gate runs in every mode. Outside a reply,
     * CAPTURE sends nothing unless BOOT is held. */
    uint32_t ref = atomic_load(&s_ref_frames);
    bool warming = muse_voice_warming(replying, ref, atomic_load(&s_reply_frames));
    if (!connected || !(live || replying || s_barge)) {
        s_barge = false;
        reply_duck_idle();                /* T-7581 */
        muse_voice_gate_reset(&s_gate);
        voice_diag_publish(mode, resolved_live, connected, upload_hold, replying,
                           raw, vad_speech, warming,
                           MUSE_VOICE_DIAG_BLOCKED);
        return;
    }

    if (!s_warm_logged && ref >= MUSE_VOICE_WARMUP_FRAMES) {
        s_warm_logged = true;
        ESP_LOGI(TAG, "AEC warm-up complete; barge-in armed");
    }

    if (!s_gate.speech) {
        size_t slot = muse_voice_gate_slot(&s_gate);
        memcpy(s_preroll + slot * CHUNK_FRAMES, pcm, CHUNK_BYTES);
        s_preroll_ns[slot] = cap_ns;
    }
    size_t first = 0, count = 0;
    muse_gate_action_t action = muse_voice_gate_step(&s_gate, vad_speech, warming,
                                                     &first, &count);
    muse_voice_diag_action_t diag_action = action == MUSE_GATE_OPEN ? MUSE_VOICE_DIAG_OPEN
                                           : action == MUSE_GATE_SEND ? MUSE_VOICE_DIAG_SEND
                                           : MUSE_VOICE_DIAG_HOLD;
    voice_diag_publish(mode, resolved_live, connected, upload_hold, replying,
                       raw, vad_speech, warming, diag_action);
    if (s_barge && action == MUSE_GATE_HOLD && !s_gate.speech) {
        s_barge = false;   /* the talk-over utterance (and its tail) ended */
    }
#if CONFIG_MUSE_SSEED_DEBUG_TAP
    (void)first;
    (void)count;
    queue_tap(pcm, (vad_speech ? TAP_VAD : 0) |
                   (ptt_flag ? TAP_PTT : 0) |
                   (atomic_load(&s_playing) ? TAP_PLAYING : 0) |
                   (warming ? TAP_HOLD : 0) |
                   (action != MUSE_GATE_HOLD ? TAP_WOULD_SEND : 0));
#else
    /* T-7581: at main's trigger, duck instead of stopping only for an
     * attributable reply; otherwise main's stop below runs unchanged. */
    bool deadline = false;
    bool ducked_onset = reply_duck_capture(action == MUSE_GATE_OPEN && replying,
                                           vad_speech && !warming, &deadline);
    if (deadline && replying) {
        /* T-7581 confirm deadline (agent_a smaller cut): main's stop block,
         * verbatim, under main's own condition, only later. */
        s_barge = true;   /* keep sending until this utterance ends */
        /* Barge-in: stop the reply here, without waiting for Echo's
         * tts.killed, and drop the rest of its stream. */
        ESP_LOGI(TAG, "speech over reply: stopping playback");
        atomic_store(&s_reply_muted, true);
        atomic_fetch_add(&s_flush_req, 1);
    }
    switch (action) {
    case MUSE_GATE_OPEN:
        if (replying && ducked_onset) {
            s_barge = true;   /* keep sending until this utterance ends */
        } else if (replying) {
            s_barge = true;   /* keep sending until this utterance ends */
            /* Barge-in: stop the reply here, without waiting for Echo's
             * tts.killed, and drop the rest of its stream. */
            ESP_LOGI(TAG, "speech over reply: stopping playback");
            atomic_store(&s_reply_muted, true);
            atomic_fetch_add(&s_flush_req, 1);
        }
        for (size_t i = 0; i < count; i++) {
            size_t slot = (first + i) % PREROLL_CHUNKS;
            queue_uplink(s_preroll + slot * CHUNK_FRAMES, s_preroll_ns[slot]);
        }
        break;
    case MUSE_GATE_SEND:
        queue_uplink(pcm, cap_ns);
        break;
    case MUSE_GATE_HOLD:
        break;
    }
#endif
}

static void drain_playback(int16_t *scratch)
{
    xSemaphoreTake(s_play_mux, portMAX_DELAY);
    tts_spill_t item;
    while (xQueueReceive(s_spill, &item, 0) == pdTRUE) free(item.buf);
    while (xStreamBufferReceive(s_playback, scratch, CHUNK_BYTES, 0)) {
        /* Drain in the single consumer instead of racing a writer with reset. */
    }
    s_enq_frames = s_play_frames;   /* nothing queued is left to reach */
    muse_cap_flush(&s_cap);
    muse_reply_tags_reset(&s_tags, s_admit_seq);   /* T-7581: queue empty */
    xSemaphoreGive(s_play_mux);
}

/* Playback task: move spilled chunks into the ring as it frees, in order. */
static void refill_playback(void)
{
    if (!uxQueueMessagesWaiting(s_spill)) return;
    xSemaphoreTake(s_play_mux, portMAX_DELAY);
    tts_spill_t item;
    while (xQueuePeek(s_spill, &item, 0) == pdTRUE &&
           xStreamBufferSpacesAvailable(s_playback) >= item.len) {
        xQueueReceive(s_spill, &item, 0);
        xStreamBufferSend(s_playback, item.buf, item.len, 0);
        free(item.buf);
    }
    xSemaphoreGive(s_play_mux);
}

/*
 * Boot chime (the operator): the AEC only cancels well after it has heard
 * its own speaker, so the first reply after a reboot used to need a 3 s
 * barge-in hold. A soft chord over low-level noise (broadband, so the filter
 * converges across the band, not just at a few tones) plays through the normal
 * reply path at startup and completes MUSE_VOICE_WARMUP_FRAMES before any real
 * reply arrives.
 */
#define CHIME_FRAMES (MUSE_VOICE_WARMUP_FRAMES + RATE / 5)   /* warm-up + 200 ms */

/* Synthesized 20 ms at a time in a low-priority task as the reply ring drains,
 * so building it never stalls the UI or audio (the operator). */
static void boot_chime_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(1500));   /* let the AFE start so it sees the reference */
    static const float freqs[] = { 523.25f, 659.25f, 783.99f, 1046.5f };
    static const float amps[] = { 1100.0f, 1100.0f, 1100.0f, 500.0f };
    float phase[4] = { 0 };
    uint32_t seed = 0x5eed;
    const float attack = 0.4f * RATE, release = 0.8f * RATE;
    int16_t pcm[CHUNK_FRAMES];
    for (size_t i = 0; i < CHIME_FRAMES; i += CHUNK_FRAMES) {
        for (size_t n = 0; n < CHUNK_FRAMES; n++) {
            size_t k = i + n;
            float env = 0.0f;
            if (k < CHIME_FRAMES) {
                env = 1.0f;
                if (k < attack) env = 0.5f - 0.5f * cosf((float)M_PI * k / attack);
                if (k > CHIME_FRAMES - release) env = 0.5f - 0.5f * cosf((float)M_PI * (CHIME_FRAMES - k) / release);
            }
            float v = 0.0f;
            for (size_t f = 0; f < 4; f++) {
                v += sinf(phase[f]) * amps[f];
                phase[f] += 2.0f * (float)M_PI * freqs[f] / RATE;
                if (phase[f] > 2.0f * (float)M_PI) phase[f] -= 2.0f * (float)M_PI;
            }
            seed = seed * 1664525u + 1013904223u;
            v += (float)((int32_t)(seed >> 16) - 32768) / 32768.0f * 700.0f;   /* soft noise bed */
            v *= env * (0.85f + 0.15f * sinf(2.0f * (float)M_PI * 3.0f * k / RATE));
            pcm[n] = (int16_t)v;
        }
        for (int tries = 0; tries < 100; tries++) {   /* up to ~1 s, as before */
            xSemaphoreTake(s_play_mux, portMAX_DELAY);
            bool sent = xStreamBufferSpacesAvailable(s_playback) >= CHUNK_BYTES &&
                        xStreamBufferSend(s_playback, pcm, CHUNK_BYTES, 0) == CHUNK_BYTES;
            if (sent) s_enq_frames += CHUNK_FRAMES;
            if (sent) {   /* T-7581: generation 0; out of order behind spill = desync */
                if (uxQueueMessagesWaiting(s_spill)) muse_reply_tags_desync(&s_tags);
                else muse_reply_tags_push(&s_tags, MUSE_REPLY_GEN_NONE, CHUNK_FRAMES);
                if (s_tags.desync) reply_attr_invalidate();
            }
            xSemaphoreGive(s_play_mux);
            if (sent) break;
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    ESP_LOGI(TAG, "boot chime sent (%.1f s) to warm up the AEC", (float)CHIME_FRAMES / RATE);
    for (;;) vTaskDelay(portMAX_DELAY);   /* caps-allocated stack: park, don't self-delete */
}

extern void muse_board_iomux_guard(bool take);   /* board hook (T-5856) */
extern esp_err_t muse_185b_sd_free_bytes_ex(uint64_t *out);
extern void muse_185b_sd_note(const char *note);
#define REC_MIN_FREE_BYTES (8ull * 1024 * 1024)   /* stop opening new files below this */

static unsigned next_rec_index(void)
{
    char path[32];
    struct stat st;
    for (unsigned i = 0; i < 100000; i++) {
        snprintf(path, sizeof(path), "/sdcard/S%05u.RAW", i);
        if (stat(path, &st) != 0) return i;
    }
    return 0;
}

static void record_start_stamp(const char *raw_path)
{
    time_t now = time(NULL);
    if (now < 1704067200) return;   /* 2024-01-01: RTC absent or never set */
    struct tm utc;
    if (!gmtime_r(&now, &utc)) return;
    struct stat st;
    bool header = stat("/sdcard/RECORDS.CSV", &st) != 0 || st.st_size == 0;
    FILE *meta = fopen("/sdcard/RECORDS.CSV", "a");
    if (!meta) {
        ESP_LOGW(TAG, "capture: could not append RTC metadata");
        return;
    }
    if (header) fputs("file,start_utc\n", meta);
    const char *name = strrchr(raw_path, '/');
    fprintf(meta, "%s,%04d-%02d-%02dT%02d:%02d:%02dZ\n", name ? name + 1 : raw_path,
            utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday,
            utc.tm_hour, utc.tm_min, utc.tm_sec);
    fclose(meta);
}

static void rec_task(void *arg)
{
    (void)arg;
    uint8_t *buf = heap_caps_malloc(REC_BLOCK, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!buf) {
        ESP_LOGW(TAG, "capture: no DMA buffer; recording disabled");
        for (;;) vTaskDelay(portMAX_DELAY);
    }
    FILE *f = NULL;
    char path[32] = "";
    size_t file_bytes = 0;
    unsigned index = 0;
    bool indexed = false;
    int64_t last_sync = 0;
    atomic_store(&s_rec_drain_ms, rec_now_ms());
    atomic_store(&s_rec_write_ms, rec_now_ms());
    for (;;) {
        unsigned test_s = atomic_exchange(&s_rec_test_stall_s, 0);
        if (test_s) {   /* bench fault injection: stop draining for test_s seconds */
            atomic_store(&s_rec_state, REC_ST_GUARD);
            ESP_LOGW(TAG, "capture: test stall %u s", test_s);
            vTaskDelay(pdMS_TO_TICKS(test_s * 1000));
        }
        atomic_store(&s_rec_state, REC_ST_RECEIVE);
        size_t got = xStreamBufferReceive(s_rec_ring, buf, REC_BLOCK, pdMS_TO_TICKS(1000));
        atomic_store(&s_rec_drain_ms, rec_now_ms());
        /* All SD access runs under the board's io-mux guard (T-5856: an
         * ESP-IDF lock-order deadlock between the SDMMC driver's pin setup
         * and the button wait's GPIO wakeup toggling). Never block inside it. */
        bool open_failed = false, card_full = false;
        atomic_store(&s_rec_state, REC_ST_GUARD);
        muse_board_iomux_guard(true);
        {
            char note[96];
            unsigned nw = atomic_exchange(&s_rec_note_nowrite_ms, 0);
            if (nw) {
                snprintf(note, sizeof(note), "recorder wrote nothing for %u ms (files %u)", nw,
                         atomic_load(&s_rec_files));
                muse_185b_sd_note(note);
            }
            unsigned nc = atomic_exchange(&s_rec_note_nocard_s, 0);
            if (nc) {
                snprintf(note, sizeof(note), "capture ran %u s with no SD card mounted", nc);
                muse_185b_sd_note(note);
            }
        }
        if (!got) {
            if (f && !atomic_load(&s_recording)) {
                fclose(f);
                f = NULL;
                ESP_LOGI(TAG, "capture: closed %s (%.0f s, %u chunks dropped)", path,
                         file_bytes / (double)REC_BYTES_PER_S, atomic_load(&s_rec_dropped));
            }
        } else {
            uint64_t free_bytes = UINT64_MAX;
            if (!f) {
                atomic_store(&s_rec_state, REC_ST_FREE);
                esp_err_t ferr = muse_185b_sd_free_bytes_ex(&free_bytes);
                if (ferr != ESP_OK) {
                    /* T-6187: unknown is not full. Open anyway; a write
                     * failure still backs off below. */
                    free_bytes = UINT64_MAX;
                    if (atomic_fetch_add(&s_rec_free_err, 1) == 0) {
                        ESP_LOGW(TAG, "capture: free-space query failed (%s); recording anyway",
                                 esp_err_to_name(ferr));
                    }
                }
            }
            if (!f && free_bytes < REC_MIN_FREE_BYTES) {
                card_full = true;   /* nothing opened; the chunk is dropped */
                atomic_store(&s_rec_card_full, true);
            } else if (!f) {
                atomic_store(&s_rec_card_full, false);
                atomic_store(&s_rec_state, REC_ST_OPEN);
                if (!indexed) {
                    index = next_rec_index();
                    indexed = true;
                }
                snprintf(path, sizeof(path), "/sdcard/S%05u.RAW", index++);
                f = fopen(path, "wb");
                if (f) {
                    atomic_fetch_add(&s_rec_files, 1);
                    record_start_stamp(path);
                    if (s_rec_stall_magic == REC_STALL_MAGIC) {
                        /* The card is up now: record why the last boot ended. */
                        char note[96];
                        snprintf(note, sizeof(note), "recstall reboot %u/%u: step %u, no drain for %u ms",
                                 (unsigned)s_rec_reboots, REC_STALL_REBOOT_CAP,
                                 (unsigned)s_rec_stall_state, (unsigned)s_rec_stall_age_ms);
                        muse_185b_sd_note(note);
                        s_rec_stall_magic = 0;
                    }
                    file_bytes = 0;
                    last_sync = esp_timer_get_time();
                    ESP_LOGI(TAG, "capture: recording to %s (raw s16le 16 kHz stereo MIC1/MIC2)", path);
                } else {
                    open_failed = true;
                }
            }
            if (f) atomic_store(&s_rec_state, REC_ST_WRITE);
            if (f && fwrite(buf, 1, got, f) != got) {
                ESP_LOGW(TAG, "capture: write failed on %s; closing", path);
                fclose(f);
                f = NULL;
                open_failed = true;   /* back off 5 s before the next file */
            } else if (f) {
                file_bytes += got;
                atomic_store(&s_rec_write_ms, rec_now_ms());
                /* Five minutes of good writing ends a stall-reboot streak. */
                if (s_rec_reboot_magic == REC_STALL_MAGIC && s_rec_reboots &&
                    file_bytes >= (size_t)REC_BYTES_PER_S * 300) {
                    s_rec_reboots = 0;
                }
                int64_t now = esp_timer_get_time();
                if (now - last_sync >= REC_SYNC_US) {
                    fflush(f);
                    fsync(fileno(f));
                    last_sync = now;
                }
                if (file_bytes >= REC_FILE_BYTES) {
                    fclose(f);
                    f = NULL;
                    ESP_LOGI(TAG, "capture: rotated %s (30 min)", path);
                }
            }
        }
        muse_board_iomux_guard(false);
        if (card_full) {
            atomic_store(&s_rec_state, REC_ST_CARD_FULL);
            if (!s_rec_full_logged) {
                ESP_LOGW(TAG, "capture: card has under %llu MB free; not recording",
                         REC_MIN_FREE_BYTES / (1024 * 1024));
                s_rec_full_logged = true;
            }
            vTaskDelay(pdMS_TO_TICKS(60000));   /* check again in a minute */
            continue;
        }
        s_rec_full_logged = false;
        if (open_failed) {
            atomic_store(&s_rec_state, REC_ST_BACKOFF);
            ESP_LOGW(TAG, "capture: cannot open %s", path);
            vTaskDelay(pdMS_TO_TICKS(5000));
            atomic_store(&s_rec_drain_ms, rec_now_ms());   /* a timed back-off is progress */
        }
    }
}

/*
 * Power sweep (T-5856 experiment). Armed with '>sweep' over USB; once the Mote
 * is on battery it steps through cumulative power cuts, three minutes each,
 * tagging every gauge sample with the step (the cfg column of >gauge).
 * Sweep 1 (bcb0ad0) measured amp, Wi-Fi, 80 MHz and SD cuts; sweep 2 (this)
 * measures the panel-sleep fix: see sweep_apply.
 * It never restores anything: reboot after the run. Replugging USB ends it.
 */
#define SWEEP_STEP_US (180LL * 1000 * 1000)
#define SWEEP_STEPS 4
#define SWEEP_DONE 254
#define SWEEP_ABORTED 253   /* cfg column: a sweep cut short by USB */
#define SWEEP_SETTLE_S 20
extern volatile uint8_t g_mote_power_cfg;
static atomic_bool s_sweep_armed;

void muse_sseed_voice_stack_report(void)
{
    /* Minimum free stack ever seen, in bytes (T-5856 recorder-stack check). */
    printf("@stack mote_rec %u free of 4096 (min ever)\n",
           s_rec_task ? (unsigned)uxTaskGetStackHighWaterMark2(s_rec_task) : 0u);
    TaskHandle_t t = xTaskGetHandle("muse_input");
    if (t) printf("@stack muse_input %u free (min ever)\n", (unsigned)uxTaskGetStackHighWaterMark2(t));
    /* T-6391: the tasks the MQTT route handler can run on. mqtt_task runs
     * every route change (6144); a DISCONNECTED from a failed publish lands
     * on mote_uplink (6144) or mote_progress (4096), where the guard skips
     * the change but the rest of the handler still runs. */
    static const char *const mq_tasks[] = {"mqtt_task", "mote_uplink", "mote_progress"};
    for (size_t i = 0; i < sizeof(mq_tasks) / sizeof(*mq_tasks); i++) {
        t = xTaskGetHandle(mq_tasks[i]);
        if (t) printf("@stack %s %u free (min ever)\n", mq_tasks[i], (unsigned)uxTaskGetStackHighWaterMark2(t));
    }
}

void muse_sseed_voice_rec_test_stall(unsigned seconds)
{
    atomic_store(&s_rec_test_stall_s, seconds);
    printf("@recstall.test %u s armed (rec_task stops draining)\n", seconds);
}

void muse_sseed_voice_rec_pause(bool paused)
{
    s_rec_off_magic = paused ? REC_OFF_MAGIC : 0;
    atomic_store(&s_rec_paused, paused);
}

bool muse_sseed_voice_rec_paused(void)
{
    bool paused = atomic_load(&s_rec_paused) || s_rec_off_magic == REC_OFF_MAGIC;
    /* Mark mic-only runs in GAUGE.CSV's cfg column (100) unless a sweep owns it. */
    if (paused && g_mote_power_cfg == 255) g_mote_power_cfg = 100;
    else if (!paused && g_mote_power_cfg == 100) g_mote_power_cfg = 255;
    return paused;
}

void muse_sseed_voice_sweep_arm(void)
{
    atomic_store(&s_sweep_armed, true);
    ESP_LOGI(TAG, "power sweep armed: unplug USB to start (%d x %lld s)", SWEEP_STEPS,
             SWEEP_STEP_US / 1000000);
}

extern void muse_185b_touch_deep_sleep(void);
extern void muse_185b_imu_power_down(void);
extern esp_err_t muse_185b_es7210_mic1_only(void);
extern esp_err_t muse_185b_es8311_suspend(void);
extern esp_err_t muse_185b_es7210_off(void);

extern void muse_185b_sd_note(const char *note);

static void sweep_note_sleep(const char *tag, int step)
{
    extern void muse_185b_sleep_stats_str(char *buf, size_t n);
    char ls[96], note[128];
    muse_185b_sleep_stats_str(ls, sizeof(ls));
    snprintf(note, sizeof(note), "sweep %s %d %s", tag, step, ls);
    muse_185b_sd_note(note);
}

static void sweep_apply(int step)
{
    /* Sweep 9 (T-5782, Live rest wake-storm A/B, 3 min each, one ~12.5 min
     * unplug), cumulative: 0 Live rest as shipped, 1 AEC idle tasks block
     * instead of polling (muse_aec_idle_block), 2 + MQTT client stopped,
     * 3 + IMU powered down and touch held in reset. Each step boundary
     * notes the light-sleep census in GAUGE.CSV. Sweep 8 (CPU cap A/B) and
     * earlier sweeps are in git history and the T-5856 plan note. CST816
     * deep sleep is never used: it wedges the shared I2C bus. */
    sweep_note_sleep("pre", step);
    switch (step) {
    case 0:
        muse_sseed_voice_set_mode(MUSE_SSEED_MODE_LIVE);
        muse_aec_idle_block(false);
        break;
    case 1:
        muse_aec_idle_block(true);
        break;
    case 2:
        muse_sseed_voice_mqtt_enable(false);
        break;
    case 3: {
        extern void muse_185b_touch_reset_hold(bool hold);
        muse_185b_imu_power_down();
        muse_185b_touch_reset_hold(true);
        break;
    }
    default:
        break;
    }
    g_mote_power_cfg = (uint8_t)step;
    char note[32];
    snprintf(note, sizeof(note), "sweep step %d applied", step);
    muse_185b_sd_note(note);
    ESP_LOGI(TAG, "power sweep step %d", step);
}

/*
 * Low-battery warning (the operator): a falling three-chirp alert at 10%
 * and again at 5% on battery; USB or a recovery to 15% re-arms both. The
 * face's battery label turns to "LOW BATTERY n%" (muse_ui.c, prepare.py).
 */
#define LOWBATT_WARN_PCT 10
#define LOWBATT_CRIT_PCT 5
#define LOWBATT_REARM_PCT 15
static int s_lowbatt_level;   /* 0 none sent, 1 the 10% alert, 2 the 5% alert */

static void lowbatt_alert(int pct)
{
    extern void muse_audio_chirp(int rising);
    ESP_LOGW(TAG, "low battery: %d%%", pct);
    muse_185b_sd_note(pct <= LOWBATT_CRIT_PCT ? "low battery 5%" : "low battery 10%");
    for (int i = 0; i < 3; i++) {
        muse_audio_chirp(0);
        vTaskDelay(pdMS_TO_TICKS(120));
    }
}

static void lowbatt_check(void)
{
    muse_power_t p = muse_state_power();
    if (p.battery_pct < 0) return;
    if (p.usb || p.charging || p.battery_pct >= LOWBATT_REARM_PCT) {
        s_lowbatt_level = 0;
        return;
    }
    int want = p.battery_pct <= LOWBATT_CRIT_PCT ? 2 : p.battery_pct <= LOWBATT_WARN_PCT ? 1 : 0;
    if (want > s_lowbatt_level) {
        s_lowbatt_level = want;
        lowbatt_alert(p.battery_pct);
    }
}

static void sweep_task(void *arg)
{
    (void)arg;
    int64_t battery_since = 0;
    for (;;) {
        lowbatt_check();
        /* Start only after SWEEP_SETTLE_S of continuous battery: a USB
         * start-of-frame gap (host autosuspend, hub hiccup) reads as on-battery
         * for a moment, and on 2026-11-03 such a blip started and aborted an
         * armed sweep before the operator's real unplug. */
        bool battery = muse_state_on_battery();
        if (!atomic_load(&s_sweep_armed) || !battery) {
            battery_since = 0;
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        if (!battery_since) battery_since = esp_timer_get_time();
        if (esp_timer_get_time() - battery_since < SWEEP_SETTLE_S * 1000000LL) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        bool completed = true;
        for (int step = 0; step < SWEEP_STEPS; step++) {
            sweep_apply(step);
            int64_t until = esp_timer_get_time() + SWEEP_STEP_US;
            while (esp_timer_get_time() < until && muse_state_on_battery()) {
                vTaskDelay(pdMS_TO_TICKS(1000));
            }
            if (!muse_state_on_battery()) {
                completed = false;
                break;
            }
        }
        battery_since = 0;
        sweep_note_sleep("end", SWEEP_STEPS);
        if (completed) {
            atomic_store(&s_sweep_armed, false);
            g_mote_power_cfg = SWEEP_DONE;
            ESP_LOGI(TAG, "power sweep ended; reboot to restore amp, Wi-Fi, CPU and recording");
        } else {
            /* USB came back mid-sweep: stay armed so the next unplug reruns it.
             * Earlier steps' cuts stay applied until a reboot. */
            g_mote_power_cfg = SWEEP_ABORTED;
            ESP_LOGW(TAG, "power sweep aborted (USB back); still armed for the next unplug");
        }
    }
}

extern bool muse_185b_codec_is_slim(void);
extern void muse_audio_slim(bool want);

bool muse_sseed_voice_cpu_cap_wanted(void)
{
    return atomic_load(&s_cpu_cap_enabled) && muse_sseed_voice_capture_wanted();
}

void muse_sseed_voice_cpu_cap_enable(bool on)
{
    atomic_store(&s_cpu_cap_enabled, on);
    printf("@cpucap %s\n", on ? "on" : "off");
}

void muse_sseed_voice_slim_enable(bool on)
{
    atomic_store(&s_slim_enabled, on);
    printf("@slim %s\n", on ? "on" : "off");
}

/* ---- Caption display (playback task only) ---- */

static EXT_RAM_BSS_ATTR char s_cap_page[MUSE_CAPTION_MAX];
static EXT_RAM_BSS_ATTR char s_cap_shown[MUSE_CAPTION_MAX];
static bool s_cap_showing;
static uint32_t s_cap_quiet_since;   /* when playback last stopped */
static const char *s_cap_text;       /* caption being paged... */
static uint64_t s_cap_start;         /* ...its stream start (a freed text's address recurs)... */
static size_t s_cap_byte;            /* ...and the furthest byte shown of it */

/* Captions own the text only in IDLE and SPEAKING: other modes' text
 * (powering off, an error) stays. The mode check and set are not one atomic
 * step; a power-off landing between them is redone by its own next update. */
static bool caption_mode_ok(void)
{
    muse_mode_t m = muse_state_mode(NULL);
    return m == MUSE_MODE_IDLE || m == MUSE_MODE_SPEAKING;
}

static void caption_show(const char *page)
{
    if (!strcmp(page, s_cap_shown) || !caption_mode_ok()) return;
    strlcpy(s_cap_shown, page, sizeof(s_cap_shown));
    /* SPEAKING moves the text to the reply page, as Muse's own replies do. */
    if (muse_state_mode(NULL) == MUSE_MODE_IDLE) muse_state_set_mode(MUSE_MODE_SPEAKING);
    muse_state_set_caption("%s", page);
    s_cap_showing = true;
}

static void caption_clear(void)
{
    s_cap_text = NULL;
    if (!s_cap_showing) return;
    s_cap_showing = false;
    s_cap_shown[0] = 0;
    if (!caption_mode_ok()) return;
    muse_state_set_caption("%s", "");
    if (muse_state_mode(NULL) == MUSE_MODE_SPEAKING) muse_state_set_mode(MUSE_MODE_IDLE);
}

/* Shows the page being heard; after the reply, holds it, then clears it. */
static void caption_tick(bool active)
{
    uint32_t now = now_ms();
    uint64_t start = 0, end = 0;
    bool open_end = false;
    xSemaphoreTake(s_play_mux, portMAX_DELAY);
    const char *text = muse_cap_at(&s_cap, s_play_frames, &start, &end, &open_end);
    xSemaphoreGive(s_play_mux);
    /* Only this task releases pinned captions, so `text` stays valid here.
     * With the face Captions switch off the scheduler keeps moving
     * (muse_cap_at) but nothing shows; switching back on resumes mid-sentence. */
    bool hidden = mote_face_hidden() & MOTE_FACE_CAPTIONS;
    if (hidden) {
        caption_clear();
    } else if (text) {
        if (text != s_cap_text || start != s_cap_start) {
            s_cap_text = text;
            s_cap_start = start;
            s_cap_byte = 0;
        }
        size_t at = muse_cap_byte_at(strlen(text), s_play_frames, start, end, open_end);
        if (at < s_cap_byte) at = s_cap_byte;   /* never page backwards */
        s_cap_byte = at;
        if (muse_hatch_caption_at(text, at, s_cap_page, sizeof(s_cap_page))) {
            caption_show(s_cap_page);
        }
    }
    if (active) {
        s_cap_quiet_since = now;
        return;
    }
    /* tts.completed and an emptied queue mean the same here; the hold lets
     * the last line be read when the audio ends. The heard caption is dropped
     * then even while hidden, so switching back on never shows stale text. */
    if (text && (uint32_t)(now - s_cap_quiet_since) >= CAPTION_HOLD_MS) {
        xSemaphoreTake(s_play_mux, portMAX_DELAY);
        muse_cap_drop_heard(&s_cap, s_play_frames);
        xSemaphoreGive(s_play_mux);
        caption_clear();
    }
}

/* Playback task only. Runs once the press's flush (if any) has been drained;
 * the rate limit is spent only when the cue is really queued. */
static void offline_cue_service(void)
{
    static muse_offline_cue_t cue;
    if (!atomic_load(&s_offline_cue_req)) return;
    if (!muse_offline_cue_after_flush(s_flush_seen, atomic_load(&s_offline_cue_flush))) return;
    atomic_store(&s_offline_cue_req, false);
    uint32_t now = now_ms();
    if (!muse_offline_cue_due(&cue, false, now)) return;   /* rate-limited: stay quiet */
    const size_t frames = muse_offline_cue_frames(RATE);
    const size_t bytes = frames * sizeof(int16_t);
    xSemaphoreTake(s_play_mux, portMAX_DELAY);
    bool sent = xStreamBufferSpacesAvailable(s_playback) >= bytes &&
                xStreamBufferSend(s_playback, s_offline_cue_pcm, bytes, 0) == bytes;
    if (sent) s_enq_frames += frames;
    if (sent) {   /* T-7581: generation 0; out of order behind spill = desync */
        if (uxQueueMessagesWaiting(s_spill)) muse_reply_tags_desync(&s_tags);
        else muse_reply_tags_push(&s_tags, MUSE_REPLY_GEN_NONE, frames);
        if (s_tags.desync) reply_attr_invalidate();
    }
    xSemaphoreGive(s_play_mux);
    if (sent) muse_offline_cue_mark(&cue, now);
    ESP_LOGW(TAG, "push-to-talk while the voice link is down: %s",
             sent ? "offline cue queued" : "offline cue skipped (playback ring full)");
}

static void playback_task(void *arg)
{
    (void)arg;

    int16_t pcm[CHUNK_FRAMES];
    const int16_t silence[CHUNK_FRAMES] = { 0 };
    bool active = false;
    size_t played_frames = 0;
    unsigned reonsets = 0;
    /* T-7581: reply gain and the reply of the last chunk written. */
    float duck_gain = 1.0f;
    const float duck_down = muse_duck_ramp_step(MUSE_DUCK_RAMP_MS, RATE);
    const float duck_up = muse_duck_ramp_step(MUSE_RESUME_RAMP_MS, RATE);
    uint32_t last_gen = MUSE_REPLY_GEN_NONE;
    for (;;) {
        unsigned req = atomic_load(&s_flush_req);
        if (req != s_flush_seen) {
            drain_playback(pcm);
            caption_clear();   /* killed or talked over: its captions go with it */
            s_flush_seen = req;
            bool silent = !active || muse_audio_write(silence, CHUNK_FRAMES) == ESP_OK;
            active = false;
            atomic_store(&s_playing, false);
            muse_aec_far_active(false);
            played_frames = 0;
            reonsets = 0;
            muse_tts_progress_receipt_t receipt;
            xSemaphoreTake(s_play_mux, portMAX_DELAY);
            bool receipt_ready = silent &&
                muse_tts_progress_take_after_silence(&s_tts_progress, &receipt);
            if (!silent && s_tts_progress.kill_pending) {
                ESP_LOGW(TAG, "reply silence write failed; progress ack withheld");
                muse_tts_progress_init(&s_tts_progress);
            }
            xSemaphoreGive(s_play_mux);
            if (receipt_ready && xQueueSend(s_progress_queue, &receipt, 0) != pdTRUE) {
                ESP_LOGW(TAG, "progress receipt queue full; Echo timeout remains recovery");
            }
            ESP_LOGI(TAG, "Echo stopped reply playback");
            reply_view_invalidate();   /* T-7581: a flush ends attribution */
            continue;
        }
        offline_cue_service();
        /* T-5856 slim capture: MIC1+MIC2 only and the speaker codec down
         * while nothing plays in Capture; any speaker write wakes it. */
        bool want_slim = atomic_load(&s_slim_enabled) && !active && !muse_sseed_voice_effective_live();
        if (want_slim != muse_185b_codec_is_slim()) muse_audio_slim(want_slim);
        refill_playback();
        TickType_t wait_from = xTaskGetTickCount();
        size_t got = xStreamBufferReceive(s_playback, pcm, CHUNK_BYTES,
                                           pdMS_TO_TICKS(20));
        uint32_t waited_ms = (uint32_t)((xTaskGetTickCount() - wait_from) * portTICK_PERIOD_MS);
        if (!got) {
            bool was_active = active;   /* T-7581 */
            if (active) {
                ESP_LOGI(TAG, "reply playback drained after %.0f ms (%u underrun re-onsets, "
                         "spill peak %u chunks, %u dropped, %u captions dropped)",
                         1000.0 * played_frames / RATE, reonsets, s_spill_peak, s_spill_drops,
                         s_cap.dropped);
                s_spill_peak = s_spill_drops = 0;
                reonsets = 0;
                active = false;
                played_frames = 0;
                atomic_store(&s_playing, false);
                muse_aec_far_active(false);
            }
            xSemaphoreTake(s_play_mux, portMAX_DELAY);
            bool closed = muse_tts_progress_close_natural_remember(&s_tts_progress, &s_tts_closed);
            /* T-7581. A natural close ends attribution; an ordinary underrun
             * of the same reply does not (agent_a REBOUND 1, MUST 6: the duck,
             * its hold and the confirm window carry across it). The queue is
             * rechecked under the lock before the record resets: the MQTT
             * task may have queued since the receive came back empty
             * (MUST 1). */
            if (closed) reply_attr_invalidate();
            if (!uxQueueMessagesWaiting(s_spill) && xStreamBufferIsEmpty(s_playback) == pdTRUE) {
                muse_reply_tags_reset(&s_tags, s_admit_seq);
            }
            muse_view_stamp_t idle_st;
            bool idle_attr = (was_active || closed) &&
                             reply_attributable_locked(last_gen, &idle_st);
            uint32_t idle_resumes = s_attr.gen == last_gen ? s_attr.resumes : 0;
            xSemaphoreGive(s_play_mux);
            if (idle_attr) reply_view_publish(last_gen, true, idle_resumes, &idle_st);
            else if (was_active || closed) reply_view_invalidate();
            caption_tick(false);
            continue;
        }
        s_play_frames += got / sizeof(int16_t);   /* the stream position just taken */
        if (got != CHUNK_BYTES) {
            ESP_LOGW(TAG, "short reply frame: %u bytes", (unsigned)got);
            memset((uint8_t *)pcm + got, 0, CHUNK_BYTES - got);
        }
        /* T-7581: the chunk's reply from the queue record, and whether it may
         * be ducked (decided before the write). */
        xSemaphoreTake(s_play_mux, portMAX_DELAY);
        if (got != CHUNK_BYTES) muse_reply_tags_desync(&s_tags);
        uint32_t chunk_gen = muse_reply_tags_take(&s_tags, got / sizeof(int16_t));
        muse_view_stamp_t duck_st;
        bool duck_ok = reply_attributable_locked(chunk_gen, &duck_st);
        xSemaphoreGive(s_play_mux);
        if (!active) {
            float celsius = NAN;
            if (s_temperature) temperature_sensor_get_celsius(s_temperature, &celsius);
            ESP_LOGI(TAG, "reply playback start: queued %u, internal %u, psram %u, chip %.1f C",
                     (unsigned)xStreamBufferBytesAvailable(s_playback),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT),
                     celsius);
            active = true;
            atomic_store(&s_reply_frames, 0);
            atomic_store(&s_playing, true);
            muse_aec_far_active(true);
        } else if (muse_voice_gap_is_onset(waited_ms)) {
            /* The speaker starved; its restart is a new onset for the AEC. */
            atomic_store(&s_reply_frames, 0);
            reonsets++;
        }
        caption_tick(true);   /* before the 20 ms write: the line appears as it is said */
        /* T-7581: the duck gain, only on a chunk of the ducked reply that is
         * attributable now, and in the samples, so the MIC3 reference the
         * AEC cancels against carries the same level as the speaker. */
        if (chunk_gen != last_gen) duck_gain = 1.0f;   /* never start at another's gain */
        last_gen = chunk_gen;
        muse_duck_gain_apply(&duck_gain,
                             duck_ok && muse_duck_request_for(atomic_load(&s_duck_req), chunk_gen),
                             duck_down, duck_up, pcm, CHUNK_FRAMES);
        if (muse_audio_write(pcm, CHUNK_FRAMES) != ESP_OK) {
            ESP_LOGW(TAG, "reply playback write failed");
            active = false;
            atomic_store(&s_playing, false);
            muse_aec_far_active(false);
            played_frames = 0;
            drain_playback(pcm);
            caption_clear();
            xSemaphoreTake(s_play_mux, portMAX_DELAY);
            muse_tts_progress_abandon(&s_tts_progress);
            xSemaphoreGive(s_play_mux);
            reply_view_invalidate();   /* T-7581: a failed write ends attribution */
            continue;
        }
        xSemaphoreTake(s_play_mux, portMAX_DELAY);
        muse_tts_progress_note_rendered(&s_tts_progress, CHUNK_FRAMES);
        /* T-7581: published only after a successful write. */
        muse_view_stamp_t view_st;
        bool view_attr = reply_attributable_locked(chunk_gen, &view_st);
        uint32_t view_resumes = s_attr.gen == chunk_gen ? s_attr.resumes : 0;
        xSemaphoreGive(s_play_mux);
        reply_view_publish(chunk_gen, view_attr, view_resumes, &view_st);
        played_frames += CHUNK_FRAMES;
        if (atomic_load(&s_ref_frames) < MUSE_VOICE_WARMUP_FRAMES) {
            atomic_fetch_add(&s_ref_frames, CHUNK_FRAMES);
        }
        if (atomic_load(&s_reply_frames) < MUSE_VOICE_ONSET_FRAMES) {
            atomic_fetch_add(&s_reply_frames, CHUNK_FRAMES);
        }
    }
}

static const char *json_string_value(char *json, const char *key, size_t *len)
{
    char *p = strstr(json, key);
    if (!p) return NULL;
    p += strlen(key);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p++ != ':') return NULL;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p++ != '"') return NULL;
    char *end = strchr(p, '"');
    if (!end) return NULL;
    *len = (size_t)(end - p);
    return p;
}

static bool json_integer_is(const char *json, const char *key, long want)
{
    const char *p = strstr(json, key);
    if (!p) return false;
    p += strlen(key);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p++ != ':') return false;
    return strtol(p, NULL, 10) == want;
}

static bool json_bool_is(const char *json, const char *key, bool want)
{
    const char *p = strstr(json, key);
    if (!p) return false;
    p += strlen(key);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p++ != ':') return false;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    const char *literal = want ? "true" : "false";
    size_t n = strlen(literal);
    if (strncmp(p, literal, n)) return false;
    p += n;
    return !*p || *p == ',' || *p == '}' || *p == ' ' || *p == '\t' ||
           *p == '\r' || *p == '\n';
}

static void receive_tts(char *json, size_t len)
{
    (void)len;
    uint32_t now = now_ms();
    bool gap = (uint32_t)(now - s_last_tts_ms) >= REPLY_GAP_MS;
    s_last_tts_ms = now;
    bool replace_after_gap = atomic_load(&s_reply_muted) && gap;
    if (atomic_load(&s_reply_muted)) {
        if (!gap) return;   /* rest of the reply the user talked over */
    }
    if (!json_integer_is(json, "\"sample_rate\"", RATE)) {
        ESP_LOGW(TAG, "ignoring TTS at a non-16 kHz rate");
        return;
    }
    char cid[MUSE_TTS_PROGRESS_CID_CAP];
    char ctx[MUSE_TTS_PROGRESS_CONTEXT_CAP];
    if (!muse_json_string(json, "correlation_id", cid, sizeof(cid)) ||
        !muse_json_string(json, "capture_context_id", ctx, sizeof(ctx))) {
        ESP_LOGW(TAG, "ignoring TTS without renderer correlation");
        return;
    }
    size_t b64_len = 0;
    const char *b64 = json_string_value(json, "\"pcm\"", &b64_len);
    if (!b64 || !b64_len) return;

    size_t decoded_len = 0;
    int rc = mbedtls_base64_decode(NULL, 0, &decoded_len,
                                   (const unsigned char *)b64, b64_len);
    if (rc != MBEDTLS_ERR_BASE64_BUFFER_TOO_SMALL || !decoded_len ||
        decoded_len > PLAYBACK_BYTES || (decoded_len & 1)) {
        ESP_LOGW(TAG, "invalid TTS PCM (%u base64 bytes)", (unsigned)b64_len);
        return;
    }
    size_t queued_len = (decoded_len + CHUNK_BYTES - 1) / CHUNK_BYTES * CHUNK_BYTES;
    uint8_t *decoded = heap_caps_calloc(1, queued_len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!decoded) {
        ESP_LOGW(TAG, "no PSRAM for %u-byte TTS chunk", (unsigned)decoded_len);
        return;
    }
    size_t actual_len = 0;
    rc = mbedtls_base64_decode(decoded, decoded_len, &actual_len,
                               (const unsigned char *)b64, b64_len);
    if (rc != 0) {
        ESP_LOGW(TAG, "base64 decode failed: -0x%x", -rc);
        free(decoded);
        return;
    }
    bool raw_final = json_bool_is(json, "\"is_final\"", true);
    uint64_t raw_start = 0, raw_count = 0, raw_total = 0;
    if (raw_final &&
        (!muse_json_u64(json, "start_sample", &raw_start) ||
         !muse_json_u64(json, "sample_count", &raw_count) ||
         !muse_tts_progress_final_total(raw_start, raw_count,
             actual_len / sizeof(int16_t), &raw_total))) {
        ESP_LOGW(TAG, "ignoring malformed final TTS chunk");
        free(decoded);
        return;
    }
    /* Caption anchor: which reply, and where in it this chunk starts. */
    char *cap_cid = s_mq_cid;
    if (!muse_json_string(json, "correlation_id", cap_cid, MUSE_CAP_CID_MAX) || !cap_cid[0]) {
        strcpy(cap_cid, "-");
    }
    uint64_t start_sample = 0;
    (void)muse_json_u64(json, "start_sample", &start_sample);
    uint64_t chunk_index = 0;   /* T-7581: Echo's per-reply chunk counter */
    bool has_chunk_index = muse_json_u64(json, "chunk_index", &chunk_index);
    xSemaphoreTake(s_play_mux, portMAX_DELAY);
    bool had_active = s_tts_progress.active;
    bool continuing = had_active && !replace_after_gap &&
        muse_tts_progress_matches(&s_tts_progress, cid, ctx);
    bool matching = muse_tts_progress_accept_chunk_at(&s_tts_progress, cid, ctx,
                                                      start_sample, replace_after_gap);
    if (matching && !continuing) {
        /* T-7581: a new reply opens; record what attribution needs. */
        s_admit_seq++;
        s_gen_last = muse_reply_gen_next(s_gen_last);
        s_attr = (muse_reply_attr_t){
            .gen = s_gen_last,
            .admit_seq = s_admit_seq,
            .epoch = atomic_load(&s_mq_epoch),
            .fresh = has_chunk_index && chunk_index == 0 && start_sample == 0,
            .seen_before = muse_recent_cids_seen_then_add(&s_recent, cid),
        };
        reply_attr_invalidate();
    }
    if (!matching && had_active) {   /* T-7581: identity ambiguity */
        s_attr.overlap = true;
        reply_attr_invalidate();
    }
    if (!matching) {
        xSemaphoreGive(s_play_mux);
        ESP_LOGW(TAG, "ignoring stale or overlapping TTS chunk");
        free(decoded);
        return;
    }
    UBaseType_t spilled = uxQueueMessagesWaiting(s_spill);
    bool queued = false;
    if (!spilled && xStreamBufferSpacesAvailable(s_playback) >= queued_len) {
        xStreamBufferSend(s_playback, decoded, queued_len, 0);
        queued = true;
        ESP_LOGI(TAG, "queued %.0f ms of Echo TTS",
                 1000.0 * actual_len / (RATE * sizeof(int16_t)));
    } else if (spilled < SPILL_MAX_CHUNKS &&
               heap_caps_get_free_size(MALLOC_CAP_SPIRAM) > SPILL_PSRAM_RESERVE) {
        /* Ring full, or earlier chunks already waiting: keep the order. */
        tts_spill_t item = { decoded, queued_len };
        xQueueSend(s_spill, &item, 0);
        decoded = NULL;
        queued = true;
        if (spilled + 1 > s_spill_peak) s_spill_peak = spilled + 1;
    } else {
        s_spill_drops++;
        ESP_LOGW(TAG, "reply spill full (%u chunks); dropping %u TTS bytes",
                 (unsigned)spilled, (unsigned)actual_len);
    }
    if (queued) {
        muse_reply_tags_push(&s_tags, s_attr.gen, queued_len / sizeof(int16_t));   /* T-7581 */
        if (s_tags.desync) reply_attr_invalidate();
        muse_cap_chunk(&s_cap, cap_cid, start_sample, actual_len / sizeof(int16_t), s_enq_frames);
        s_enq_frames += queued_len / sizeof(int16_t);
        if (raw_final) {
            (void)muse_tts_progress_note_eos(&s_tts_progress, cid, ctx, true,
                                             raw_total);
        }
        if (replace_after_gap) {
            atomic_store(&s_reply_muted, false);
            ESP_LOGI(TAG, "new reply after a talk-over stop; playback unmuted");
        }
    } else if (!had_active || replace_after_gap) {
        muse_tts_progress_abandon(&s_tts_progress);
        reply_attr_invalidate();   /* T-7581 */
    }
    xSemaphoreGive(s_play_mux);
    free(decoded);
}

static void receive_tts_eos(const char *json)
{
    char cid[MUSE_TTS_PROGRESS_CID_CAP];
    char ctx[MUSE_TTS_PROGRESS_CONTEXT_CAP];
    uint64_t total_frames = 0;
    if (!muse_json_string(json, "correlation_id", cid, sizeof(cid)) ||
        !muse_json_string(json, "capture_context_id", ctx, sizeof(ctx)) ||
        !json_integer_is(json, "\"sample_rate\"", RATE) ||
        !json_bool_is(json, "\"is_final\"", true) ||
        !muse_json_u64(json, "start_sample", &total_frames)) {
        ESP_LOGW(TAG, "ignoring malformed TTS EOS");
        return;
    }
    xSemaphoreTake(s_play_mux, portMAX_DELAY);
    bool accepted = muse_tts_progress_note_eos(&s_tts_progress, cid, ctx, true,
                                                total_frames);
    xSemaphoreGive(s_play_mux);
    if (!accepted) ESP_LOGW(TAG, "ignoring stale or mismatched TTS EOS");
}

/* tts.segment / tts.started: copy the caption text out of the event. */
static void receive_caption(const char *json, bool whole)
{
    char *cid = s_mq_cid;
    if (!muse_json_string(json, "correlation_id", cid, MUSE_CAP_CID_MAX) || !cid[0]) strcpy(cid, "-");
    uint64_t start_sample = 0;
    if (!whole && !muse_json_u64(json, "start_sample", &start_sample)) return;
    long span = muse_json_string_span(json, "text");
    if (span <= 0) return;   /* a tts.started without text (older Echo) */
    char *text = heap_caps_malloc((size_t)span + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!text) return;
    if (!muse_json_string(json, "text", text, (size_t)span + 1)) {
        free(text);
        return;
    }
    xSemaphoreTake(s_play_mux, portMAX_DELAY);
    if (whole) {
        muse_cap_started(&s_cap, cid, text);
    } else {
        muse_cap_segment(&s_cap, cid, start_sample, text);
    }
    xSemaphoreGive(s_play_mux);
}

static bool topic_is(const char *topic, const char *suffix)
{
    size_t a = strlen(topic), b = strlen(suffix);
    return a >= b && strcmp(topic + a - b, suffix) == 0;
}

static void complete_message(void)
{
    if (!s_rx || s_rx_len != s_rx_total) return;
    s_rx[s_rx_len] = 0;
    if (topic_is(s_rx_topic, "/tts_raw")) {
        receive_tts(s_rx, s_rx_len);
    } else if (topic_is(s_rx_topic, "/tts_raw_eos")) {
        receive_tts_eos(s_rx);
    } else if (topic_is(s_rx_topic, "/tts")) {
        char *type = s_mq_type;
        type[0] = 0;
        (void)muse_json_string(s_rx, "event_type", type, sizeof(s_mq_type));
        if (!strcmp(type, "tts.segment")) {
            receive_caption(s_rx, false);
        } else if (!strcmp(type, "tts.started")) {
            receive_caption(s_rx, true);
        } else if (!strcmp(type, "tts.resumed")) {
            /* T-7581 (ADR-239): Echo ruled a talk-over brief. Counted for the
             * open reply only; anything else is ignored, as main ignores it. */
            char cid[MUSE_TTS_PROGRESS_CID_CAP];
            char ctx[MUSE_TTS_PROGRESS_CONTEXT_CAP];
            bool counted = false;
            if (muse_json_string(s_rx, "correlation_id", cid, sizeof(cid)) &&
                muse_json_string(s_rx, "capture_context_id", ctx, sizeof(ctx))) {
                xSemaphoreTake(s_play_mux, portMAX_DELAY);
                if (muse_tts_progress_matches(&s_tts_progress, cid, ctx) &&
                    !s_tts_progress.kill_pending &&
                    !atomic_load(&s_reply_muted)) {
                    s_attr.resumes++;
                    atomic_fetch_add(&s_resume_events, 1);   /* T-7581 deadline veto */
                    counted = true;
                }
                xSemaphoreGive(s_play_mux);
            }
            ESP_LOGI(TAG, "tts.resumed %s", counted ? "counted for the open reply" : "ignored");
        } else if (!strcmp(type, "tts.killed") || !strcmp(type, "tts.completed")) {
            char cid[MUSE_TTS_PROGRESS_CID_CAP];
            char ctx[MUSE_TTS_PROGRESS_CONTEXT_CAP];
            bool identified = muse_json_string(s_rx, "correlation_id", cid, sizeof(cid)) &&
                              muse_json_string(s_rx, "capture_context_id", ctx, sizeof(ctx));
            bool accepted = false;
            bool late_acked = false;
            muse_tts_progress_receipt_t late;
            if (identified) {
                xSemaphoreTake(s_play_mux, portMAX_DELAY);
                accepted = !strcmp(type, "tts.killed")
                    ? muse_tts_progress_mark_killed(&s_tts_progress, cid, ctx)
                    : muse_tts_progress_mark_completed(&s_tts_progress, cid, ctx);
                if (accepted) reply_attr_invalidate();   /* T-7581 */
                /* T-7579: a kill for a reply that already played out and closed
                 * locally is acked as fully played (rendered = total). */
                if (!accepted && !strcmp(type, "tts.killed")) {
                    late_acked = muse_tts_progress_late_kill_receipt(&s_tts_closed, cid, ctx, &late);
                }
                xSemaphoreGive(s_play_mux);
            }
            if (late_acked) {
                if (xQueueSend(s_progress_queue, &late, 0) != pdTRUE) {
                    ESP_LOGW(TAG, "progress receipt queue full; Echo timeout remains recovery");
                } else {
                    ESP_LOGI(TAG, "tts.killed after a natural close: acked as fully played");
                }
            } else if (accepted && !strcmp(type, "tts.killed")) {
                atomic_fetch_add(&s_flush_req, 1); /* captions leave with matching audio */
            } else if (!accepted) {
                ESP_LOGW(TAG, "ignoring stale or malformed %s lifecycle", type);
            }
        }
        /* tts.completed: the captions clear once the queued audio has played
         * out, after CAPTION_HOLD_MS (caption_tick). */
    }
    free(s_rx);
    s_rx = NULL;
    s_rx_len = s_rx_total = 0;
    s_rx_topic[0] = 0;
}

/*
 * ADR-251 B4 (T-6391): per-device broker login. An admin provisions the
 * device's LAN URI, username (dev-<device>), secret and broker CA into NVS
 * over the bench console (never over the air). With a username set, the
 * client logs in, pins the CA for mqtts://, and uses the device's own topics
 * echo/<user>/input/raw_pcm, echo/<user>/tap/tts_raw and echo/<user>/tap/tts.
 * Unprovisioned, the Kconfig LAN bridge and shared topics apply unchanged.
 * An optional LAN SSID + public mqtts URI tuple selects the pinned internal
 * CA at home and ESP-IDF's public certificate bundle everywhere else.
 * Changes apply on the next boot. The secret is never printed.
 */
#define MQ_NS "mote_mqtt"
#define MQ_CA_MAX 2048
static char s_mq_uri[96], s_mq_user[40], s_mq_pass[80], s_mq_cn[64];
static char s_mq_lan_ssid[MUSE_MQTT_LAN_SSID_MAX + 1];
static char s_mq_public_uri[MUSE_MQTT_URI_CAP];
static char *s_mq_ca;                       /* PEM, PSRAM, NULL if unset */
static atomic_int s_mq_route = MUSE_MQTT_ROUTE_LAN;
static atomic_uint s_mq_route_deferred;   /* DISCONNECTED seen off the client task */
/* Bench only (not saved): >mqtt.route_test=away|home|off overrides the SSID
 * classification so a home-to-away change can be driven through the real
 * client path with >mqtt.drop (T-6391 review: evidence that the first
 * connect after the change is TLS to the public host). */
static atomic_int s_mq_route_test;   /* 0 off, 1 away, 2 home */
static atomic_bool s_mq_ever_connected;     /* reconnect stats start after the first CONNACK */
static char s_topic_up[96], s_topic_tts_raw[96], s_topic_tts_eos[96], s_topic_tts[96];
static char s_topic_progress[96];
_Static_assert(sizeof(UPLINK_TOPIC) <= sizeof(s_topic_up), "uplink topic too long");
_Static_assert(sizeof(CONFIG_MUSE_SSEED_TTS_RAW_TOPIC) <= sizeof(s_topic_tts_raw), "tts_raw topic too long");
_Static_assert(sizeof(CONFIG_MUSE_SSEED_TTS_RAW_TOPIC "_eos") <= sizeof(s_topic_tts_eos),
               "tts_raw_eos topic too long");
_Static_assert(sizeof(CONFIG_MUSE_SSEED_TTS_EVENT_TOPIC) <= sizeof(s_topic_tts), "tts topic too long");
_Static_assert(sizeof(CONFIG_MUSE_SSEED_TTS_EVENT_TOPIC "_progress") <= sizeof(s_topic_progress),
               "tts_progress topic too long");
static char *s_mq_ca_b64;                   /* console accumulator for >mqtt.ca+= */
static size_t s_mq_ca_b64_len;
static atomic_uint s_mq_reconnects, s_mq_last_reconnect_ms, s_mq_max_reconnect_ms;
static atomic_uint s_mq_disc_ms;            /* esp_timer ms at the last disconnect, 0 if connected */
static atomic_uint s_mq_disconnects;

static uint32_t voice_diag_refresh_wifi(void)
{
    muse_wifi_status_t status;
    muse_wifi_status(&status);
    muse_voice_diag_wifi_t state;
    switch (status.state) {
    case MUSE_WIFI_OFF: state = MUSE_VOICE_DIAG_WIFI_OFF; break;
    case MUSE_WIFI_NO_NETWORK: state = MUSE_VOICE_DIAG_WIFI_NO_NETWORK; break;
    case MUSE_WIFI_CONNECTING: state = MUSE_VOICE_DIAG_WIFI_CONNECTING; break;
    case MUSE_WIFI_CONNECTED: state = MUSE_VOICE_DIAG_WIFI_CONNECTED; break;
    case MUSE_WIFI_FAILED: state = MUSE_VOICE_DIAG_WIFI_FAILED; break;
    case MUSE_WIFI_NOT_NEARBY: state = MUSE_VOICE_DIAG_WIFI_NOT_NEARBY; break;
    default: state = MUSE_VOICE_DIAG_WIFI_OFF; break;
    }
    muse_voice_diag_t d = {
        .wifi_on = muse_settings_wifi_on(),
        .wifi_state = state,
        .upload_want = muse_upload_wants_wifi(),
    };
    uint32_t snapshot = muse_voice_diag_pack(&d);
    atomic_store(&s_voice_diag_wifi, snapshot);
    return snapshot;
}

/* ---- Bounded SD voice-state journal (T-7020) ----
 *
 * The audio task only updates atomics. This low-priority task samples those
 * atomics, batches text records, and is the only new SD writer. Records carry
 * the same named fields as >voice plus transport outcome counters; they never
 * contain PCM, transcripts, broker credentials, or reply text. */
#define VOICE_LOG_ACTIVE "/sdcard/VOICE.CSV"
#define VOICE_LOG_PREVIOUS "/sdcard/VOICE.PREV"
#define VOICE_LOG_BATCH_BYTES 8192u
#define VOICE_LOG_LINE_BYTES 768u
#define VOICE_LOG_TAIL_BYTES 1024u

typedef enum {
    VOICE_LOG_STORAGE_OK = 0,
    VOICE_LOG_STORAGE_NO_SD,
    VOICE_LOG_STORAGE_NO_SPACE,
    VOICE_LOG_STORAGE_IO,
} voice_log_storage_t;

static const char *voice_log_storage_name(voice_log_storage_t state)
{
    static const char *const names[] = { "ok", "no_sd", "no_space", "io" };
    return (unsigned)state < sizeof(names) / sizeof(names[0]) ? names[state] : "invalid";
}

static void voice_log_topic(char out[96])
{
    const char *in = s_topic_up[0] ? s_topic_up : "-";
    size_t n = 0;
    while (*in && n + 1 < 96) {
        unsigned char c = (unsigned char)*in++;
        out[n++] = isalnum(c) || c == '_' || c == '-' || c == '.' || c == '/' ? (char)c : '?';
    }
    out[n] = 0;
}

static size_t voice_log_format(char *out, size_t cap, muse_voice_log_reason_t reason,
                               uint32_t voice, uint32_t wifi, unsigned suppressed,
                               unsigned storage_missed, voice_log_storage_t recovered_from)
{
    muse_voice_diag_t d = muse_voice_diag_unpack(voice);
    muse_voice_diag_t w = muse_voice_diag_unpack(wifi);
    d.wifi_on = w.wifi_on;
    d.wifi_state = w.wifi_state;
    d.upload_want = w.upload_want;
    char topic[96];
    voice_log_topic(topic);
    unsigned rec = atomic_fetch_add(&s_voice_log_records, 1) + 1;
    int n = snprintf(out, cap,
        "V%u rec=%u ms=%u reason=%s diag_seq=%u voice=%08lx wifi=%08lx"
        " mode=%s resolved=%s mqtt_connected=%u wifi_on=%u wifi_state=%s"
        " upload_want=%u upload_hold=%u replying=%u raw=%u vad=%u warming=%u"
        " settle=%u tainted=%u speech=%u action=%s"
        " actions=%u,%u,%u,%u,%u,%u"
        " uplink=%u,%u,%u,%u,%u suppressed=%u storage_missed=%u recovered_from=%s"
        " topic=%s",
        MUSE_VOICE_LOG_VERSION, rec, (unsigned)now_ms(), muse_voice_log_reason_name(reason),
        (unsigned)atomic_load(&s_voice_diag_seq), (unsigned long)voice, (unsigned long)wifi,
        muse_voice_diag_mode_name(d.mode), d.resolved_live ? "live" : "capture",
        (unsigned)d.mqtt_connected, (unsigned)d.wifi_on,
        muse_voice_diag_wifi_name(d.wifi_state), (unsigned)d.upload_want,
        (unsigned)d.upload_hold, (unsigned)d.replying, (unsigned)d.raw,
        (unsigned)d.vad, (unsigned)d.warming, d.settle, (unsigned)d.tainted,
        (unsigned)d.speech, muse_voice_diag_action_name(d.action),
        (unsigned)atomic_load(&s_voice_diag_actions[MUSE_VOICE_DIAG_BLOCKED]),
        (unsigned)atomic_load(&s_voice_diag_actions[MUSE_VOICE_DIAG_HOLD]),
        (unsigned)atomic_load(&s_voice_diag_actions[MUSE_VOICE_DIAG_OPEN]),
        (unsigned)atomic_load(&s_voice_diag_actions[MUSE_VOICE_DIAG_SEND]),
        (unsigned)atomic_load(&s_voice_diag_actions[MUSE_VOICE_DIAG_PTT]),
        (unsigned)atomic_load(&s_voice_diag_actions[MUSE_VOICE_DIAG_FORCED]),
        (unsigned)atomic_load(&s_uplink_queued),
        (unsigned)atomic_load(&s_uplink_queue_dropped),
        (unsigned)atomic_load(&s_uplink_published),
        (unsigned)atomic_load(&s_uplink_publish_failed),
        (unsigned)atomic_load(&s_uplink_disconnected), suppressed, storage_missed,
        voice_log_storage_name(recovered_from), topic);
    if (n < 0 || (size_t)n + 15 >= cap) return 0;
    uint32_t crc = muse_voice_log_crc32(out, (size_t)n);
    int suffix = snprintf(out + n, cap - (size_t)n, " crc=%08lx\n", (unsigned long)crc);
    return suffix > 0 && (size_t)suffix < cap - (size_t)n ? (size_t)n + (size_t)suffix : 0;
}

static voice_log_storage_t voice_log_write(const char *batch, size_t len)
{
    if (!muse_185b_sd_mounted()) return VOICE_LOG_STORAGE_NO_SD;
    voice_log_storage_t result = VOICE_LOG_STORAGE_IO;
    muse_board_iomux_guard(true);
    /* Ownership, not intent to write, pauses rec_watch: if rec_task won the
     * guard and stalls, this task waits with the watchdog still armed. */
    atomic_fetch_add(&s_voice_log_sd_owners, 1);
    uint64_t free_bytes = 0;
    if (muse_185b_sd_free_bytes_ex(&free_bytes) != ESP_OK) goto out;
    if (!muse_voice_log_has_space(free_bytes, len)) {
        result = VOICE_LOG_STORAGE_NO_SPACE;
        goto out;
    }

    char tail[VOICE_LOG_TAIL_BYTES];
    bool rotated = false;
    if (muse_voice_log_file_append(VOICE_LOG_ACTIVE, VOICE_LOG_PREVIOUS,
                                   batch, len, tail, sizeof(tail), &rotated)) {
        if (rotated) atomic_fetch_add(&s_voice_log_rotations, 1);
        atomic_fetch_add(&s_voice_log_writes, 1);
        result = VOICE_LOG_STORAGE_OK;
    }
out:
    muse_board_iomux_guard(false);
    atomic_fetch_sub(&s_voice_log_sd_owners, 1);
    if (result != VOICE_LOG_STORAGE_OK) atomic_fetch_add(&s_voice_log_errors, 1);
    return result;
}

static bool voice_log_add(char *batch, size_t *used, unsigned *records,
                          muse_voice_log_reason_t reason, uint32_t voice, uint32_t wifi,
                          unsigned suppressed, unsigned storage_missed,
                          voice_log_storage_t recovered_from)
{
    char line[VOICE_LOG_LINE_BYTES];
    size_t len = voice_log_format(line, sizeof(line), reason, voice, wifi, suppressed,
                                  storage_missed, recovered_from);
    if (!len || len > VOICE_LOG_BATCH_BYTES - *used) return false;
    memcpy(batch + *used, line, len);
    *used += len;
    (*records)++;
    return true;
}

static void voice_log_task(void *arg)
{
    (void)arg;
    char *batch = heap_caps_malloc(VOICE_LOG_BATCH_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!batch) {
        ESP_LOGW(TAG, "voice log: no batch buffer; disabled");
        for (;;) vTaskDelay(portMAX_DELAY);
    }
    size_t used = 0;
    unsigned records = 0, missed = 0;
    uint32_t now = now_ms();
    uint32_t last_wifi_poll = now - MUSE_VOICE_LOG_WIFI_POLL_MS;
    uint32_t last_flush = now;
    uint32_t last_heartbeat = now - MUSE_VOICE_LOG_HEARTBEAT_MS;
    uint32_t last_summary = now;
    muse_voice_log_rate_t rate = { .window_ms = now };
    muse_voice_log_key_t last = { UINT32_MAX, UINT32_MAX };
    bool have_last = false;
    voice_log_storage_t failure = VOICE_LOG_STORAGE_OK;
    bool recovery_queued = false;

    for (;;) {
        now = now_ms();
        if ((uint32_t)(now - last_wifi_poll) >= MUSE_VOICE_LOG_WIFI_POLL_MS) {
            voice_diag_refresh_wifi();
            last_wifi_poll = now;
        }
        uint32_t voice = atomic_load(&s_voice_diag);
        uint32_t wifi = atomic_load(&s_voice_diag_wifi);
        muse_voice_log_key_t key = muse_voice_log_key(voice, wifi);
        bool voice_changed = !have_last || key.voice != last.voice;
        bool wifi_changed = !have_last || key.wifi != last.wifi;
        if (voice_changed || wifi_changed) {
            muse_voice_log_reason_t reason = !have_last ? MUSE_VOICE_LOG_BOOT
                                                  : voice_changed ? MUSE_VOICE_LOG_VOICE
                                                                  : MUSE_VOICE_LOG_WIFI;
            bool admitted = !have_last || muse_voice_log_admit(&rate, now);
            if (admitted && !voice_log_add(batch, &used, &records, reason, voice, wifi,
                                            0, 0, VOICE_LOG_STORAGE_OK)) {
                missed++;
                atomic_fetch_add(&s_voice_log_missed_total, 1);
            }
            last = key;
            have_last = true;
        }
        if ((uint32_t)(now - last_summary) >= 1000u) {
            unsigned suppressed = muse_voice_log_take_suppressed(&rate);
            if (suppressed && !voice_log_add(batch, &used, &records, MUSE_VOICE_LOG_COALESCED,
                                             voice, wifi, suppressed, 0,
                                             VOICE_LOG_STORAGE_OK)) {
                missed += suppressed;
                atomic_fetch_add(&s_voice_log_missed_total, suppressed);
            }
            last_summary = now;
        }
        if ((uint32_t)(now - last_heartbeat) >= MUSE_VOICE_LOG_HEARTBEAT_MS) {
            if (!voice_log_add(batch, &used, &records, MUSE_VOICE_LOG_HEARTBEAT,
                               voice, wifi, 0, 0, VOICE_LOG_STORAGE_OK)) {
                missed++;
                atomic_fetch_add(&s_voice_log_missed_total, 1);
            }
            last_heartbeat = now;
        }
        if (missed && failure != VOICE_LOG_STORAGE_OK && muse_185b_sd_mounted() &&
            !recovery_queued) {
            recovery_queued = voice_log_add(batch, &used, &records,
                                             MUSE_VOICE_LOG_STORAGE_RECOVERED,
                                             voice, wifi, 0, missed, failure);
        }
        if (muse_voice_log_should_flush(used, atomic_load(&s_voice_log_exporting),
                                        atomic_load(&s_recording),
                                        (uint32_t)(now - last_flush))) {
            voice_log_storage_t result = voice_log_write(batch, used);
            if (result == VOICE_LOG_STORAGE_OK) {
                if (failure != VOICE_LOG_STORAGE_OK) {
                    ESP_LOGI(TAG, "voice log: storage recovered from %s (%u records missed)",
                             voice_log_storage_name(failure), missed);
                }
                failure = VOICE_LOG_STORAGE_OK;
                missed = 0;
                recovery_queued = false;
            } else {
                if (result != failure) {
                    ESP_LOGW(TAG, "voice log: %s; voice path continues without SD evidence",
                             voice_log_storage_name(result));
                }
                failure = result;
                missed += records;
                atomic_fetch_add(&s_voice_log_missed_total, records);
                recovery_queued = false;
            }
            used = 0;
            records = 0;
            last_flush = now;
        }
        vTaskDelay(pdMS_TO_TICKS(MUSE_VOICE_LOG_POLL_MS));
    }
}

static void voice_log_dump_file(const char *path, const char *slot)
{
    char *buf = heap_caps_malloc(VOICE_LOG_BATCH_BYTES + VOICE_LOG_LINE_BYTES,
                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) {
        printf("@voice.log %s error=no_memory\n", slot);
        return;
    }
    size_t offset = 0, carry = 0;
    bool opened = false;
    for (;;) {
        muse_board_iomux_guard(true);
        FILE *f = muse_185b_sd_mounted() ? fopen(path, "rb") : NULL;
        size_t got = 0;
        if (f) {
            opened = true;
            if (fseek(f, (long)offset, SEEK_SET) == 0) {
                got = fread(buf + carry, 1, VOICE_LOG_BATCH_BYTES - carry, f);
            }
            fclose(f);
        }
        muse_board_iomux_guard(false);
        if (!f && !opened) {
            printf("@voice.log %s none\n", slot);
            break;
        }
        offset += got;
        size_t total = carry + got, start = 0;
        for (size_t i = 0; i < total; i++) {
            if (buf[i] != '\n') continue;
            buf[i] = 0;
            printf("@voice.log %s %s\n", slot, buf + start);
            start = i + 1;
        }
        carry = total - start;
        if (carry) memmove(buf, buf + start, carry);
        if (!got) {
            if (carry) printf("@voice.log %s partial=%u ignored\n", slot, (unsigned)carry);
            break;
        }
        if (carry >= VOICE_LOG_LINE_BYTES) {
            printf("@voice.log %s oversized_partial=%u ignored\n", slot, (unsigned)carry);
            carry = 0;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    free(buf);
}

static void voice_log_dump(void)
{
    bool expected = false;
    if (!atomic_compare_exchange_strong(&s_voice_log_exporting, &expected, true)) {
        printf("@voice.log refused: export already active\n");
        return;
    }
    printf("@voice.log start format=V%u crc=crc32(bytes-before-space-crc)"
           " files=%s,%s max_total=%u\n",
           MUSE_VOICE_LOG_VERSION, VOICE_LOG_PREVIOUS, VOICE_LOG_ACTIVE,
           MUSE_VOICE_LOG_TOTAL_MAX_BYTES);
    g_muse_sd_maint++;
    voice_log_dump_file(VOICE_LOG_PREVIOUS, "previous");
    voice_log_dump_file(VOICE_LOG_ACTIVE, "active");
    g_muse_sd_maint--;
    printf("@voice.log end records=%u writes=%u errors=%u rotations=%u missed=%u\n",
           (unsigned)atomic_load(&s_voice_log_records),
           (unsigned)atomic_load(&s_voice_log_writes),
           (unsigned)atomic_load(&s_voice_log_errors),
           (unsigned)atomic_load(&s_voice_log_rotations),
           (unsigned)atomic_load(&s_voice_log_missed_total));
    atomic_store(&s_voice_log_exporting, false);
}

static void voice_diag_report(void)
{
    muse_voice_diag_t d = muse_voice_diag_unpack(atomic_load(&s_voice_diag));
    /* These are sampled together by the console/trace task, not the audio
     * task. The upload_hold above remains the exact value used by the gate. */
    muse_voice_diag_t wifi = muse_voice_diag_unpack(atomic_load(&s_voice_diag_wifi));
    d.wifi_on = wifi.wifi_on;
    d.wifi_state = wifi.wifi_state;
    d.upload_want = wifi.upload_want;
    printf("@voice valid=%u seq=%u mode=%s resolved=%s mqtt_connected=%u wifi_on=%u wifi_state=%s"
           " upload_want=%u upload_hold=%u"
           " replying=%u raw=%u vad=%u warming=%u settle=%u tainted=%u speech=%u"
           " action=%s counts=blocked:%u,hold:%u,open:%u,send:%u,ptt:%u,forced:%u topic=%s\n",
           (unsigned)d.valid, atomic_load(&s_voice_diag_seq),
           muse_voice_diag_mode_name(d.mode), d.resolved_live ? "live" : "capture",
           (unsigned)d.mqtt_connected, (unsigned)d.wifi_on,
           muse_voice_diag_wifi_name(d.wifi_state), (unsigned)d.upload_want,
           (unsigned)d.upload_hold, (unsigned)d.replying,
           (unsigned)d.raw, (unsigned)d.vad, (unsigned)d.warming, d.settle,
           (unsigned)d.tainted, (unsigned)d.speech, muse_voice_diag_action_name(d.action),
           atomic_load(&s_voice_diag_actions[MUSE_VOICE_DIAG_BLOCKED]),
           atomic_load(&s_voice_diag_actions[MUSE_VOICE_DIAG_HOLD]),
           atomic_load(&s_voice_diag_actions[MUSE_VOICE_DIAG_OPEN]),
           atomic_load(&s_voice_diag_actions[MUSE_VOICE_DIAG_SEND]),
           atomic_load(&s_voice_diag_actions[MUSE_VOICE_DIAG_PTT]),
           atomic_load(&s_voice_diag_actions[MUSE_VOICE_DIAG_FORCED]),
           s_topic_up[0] ? s_topic_up : "-");
}

static void voice_diag_trace_task(void *arg)
{
    unsigned seconds = (unsigned)(uintptr_t)arg;
    uint32_t started = now_ms();
    uint32_t last_heartbeat = started - 1000u;
    uint32_t last_wifi_poll = started - 200u;
    uint32_t last_state = UINT32_MAX;
    uint32_t last_wifi = UINT32_MAX;
    printf("@voice.trace start seconds=%u\n", seconds);
    for (;;) {
        uint32_t now = now_ms();
        if (now - started >= seconds * 1000u) break;
        if (now - last_wifi_poll >= 200u) {
            voice_diag_refresh_wifi();
            last_wifi_poll = now;
        }
        uint32_t state = atomic_load(&s_voice_diag);
        uint32_t wifi = atomic_load(&s_voice_diag_wifi);
        if (state != last_state || wifi != last_wifi || now - last_heartbeat >= 1000u) {
            voice_diag_report();
            last_state = state;
            last_wifi = wifi;
            last_heartbeat = now;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    voice_diag_report();
    printf("@voice.trace end seconds=%u\n", seconds);
    atomic_store(&s_voice_diag_trace_active, false);
    vTaskDelete(NULL);
}

void muse_sseed_voice_diag_console(const char *line)
{
    if (!strcmp(line, "voice.log")) {
        voice_log_dump();
        return;
    }
    if (!strcmp(line, "voice")) {
        voice_diag_refresh_wifi();
        voice_diag_report();
        return;
    }
    char *end = NULL;
    unsigned long seconds = strtoul(line + 12, &end, 10);
    if (!end || *end || seconds > MUSE_VOICE_DIAG_TRACE_MAX_S ||
        !muse_voice_diag_trace_seconds_valid((unsigned)seconds)) {
        printf("@voice.trace refused: use 1-%u seconds\n", MUSE_VOICE_DIAG_TRACE_MAX_S);
        return;
    }
    bool expected = false;
    if (!atomic_compare_exchange_strong(&s_voice_diag_trace_active, &expected, true)) {
        printf("@voice.trace refused: already active\n");
        return;
    }
    if (xTaskCreatePinnedToCoreWithCaps(voice_diag_trace_task, "mote_voice_diag", 3072,
                                        (void *)(uintptr_t)seconds, 1, NULL, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        atomic_store(&s_voice_diag_trace_active, false);
        printf("@voice.trace refused: no memory\n");
    }
}

static void mq_nvs_str(nvs_handle_t h, const char *key, char *out, size_t cap)
{
    size_t len = cap;
    if (nvs_get_str(h, key, out, &len) != ESP_OK) out[0] = 0;
}

static bool mq_load_config(void)
{
    free(s_mq_ca);
    s_mq_ca = NULL;
    nvs_handle_t h;
    if (nvs_open(MQ_NS, NVS_READONLY, &h) == ESP_OK) {
        mq_nvs_str(h, "uri", s_mq_uri, sizeof(s_mq_uri));
        mq_nvs_str(h, "user", s_mq_user, sizeof(s_mq_user));
        mq_nvs_str(h, "pass", s_mq_pass, sizeof(s_mq_pass));
        mq_nvs_str(h, "cn", s_mq_cn, sizeof(s_mq_cn));
        mq_nvs_str(h, "lan_ssid", s_mq_lan_ssid, sizeof(s_mq_lan_ssid));
        mq_nvs_str(h, "pub_uri", s_mq_public_uri, sizeof(s_mq_public_uri));
        char stamped[4];
        mq_nvs_str(h, "stamped", stamped, sizeof(stamped));
        s_mq_stamped = !strcmp(stamped, "1");
        size_t len = 0;
        if (nvs_get_str(h, "ca", NULL, &len) == ESP_OK && len > 1 && len <= MQ_CA_MAX) {
            s_mq_ca = heap_caps_malloc(len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (s_mq_ca && nvs_get_str(h, "ca", s_mq_ca, &len) != ESP_OK) {
                free(s_mq_ca);
                s_mq_ca = NULL;
            }
        }
        nvs_close(h);
    }
    /* A malformed or half-written tuple cannot silently enable away routing. */
    if (!muse_mqtt_lan_ssid_valid(s_mq_lan_ssid)) s_mq_lan_ssid[0] = 0;
    if (!muse_mqtt_public_uri_valid(s_mq_public_uri)) s_mq_public_uri[0] = 0;
    /* One test for both the login and the topics: a user without a pass would
     * otherwise log in anonymously yet publish on the per-device topics. */
    s_mq_provisioned = s_mq_user[0] && s_mq_pass[0];
    s_mq_stamped = s_mq_stamped || s_mq_provisioned;
    if (s_mq_provisioned && !muse_mq_user_ok(s_mq_user, sizeof(s_mq_user) - 1)) {
        /* Stored before T-7362 tightened >mqtt.user=. Kept so a working
         * device is not silently de-provisioned, but Echo will refuse it. */
        ESP_LOGW(TAG, "mqtt user '%s' is not a name Echo accepts; re-provision with >mqtt.user=", s_mq_user);
    }
    if (s_mq_provisioned) {
        snprintf(s_topic_up, sizeof(s_topic_up), "echo/%s/input/pcm_stamped", s_mq_user);
        snprintf(s_topic_tts_raw, sizeof(s_topic_tts_raw), "echo/%s/tap/tts_raw", s_mq_user);
        snprintf(s_topic_tts_eos, sizeof(s_topic_tts_eos), "echo/%s/tap/tts_raw_eos", s_mq_user);
        snprintf(s_topic_tts, sizeof(s_topic_tts), "echo/%s/tap/tts", s_mq_user);
        snprintf(s_topic_progress, sizeof(s_topic_progress), "echo/%s/tap/tts_progress", s_mq_user);
    } else {
        snprintf(s_topic_up, sizeof(s_topic_up), "%s",
                 s_mq_stamped ? LEGACY_STAMPED_TOPIC : UPLINK_TOPIC);
        snprintf(s_topic_tts_raw, sizeof(s_topic_tts_raw), "%s", CONFIG_MUSE_SSEED_TTS_RAW_TOPIC);
        if (!muse_tts_progress_topic_suffix(s_topic_tts_eos, sizeof(s_topic_tts_eos),
                                            s_topic_tts_raw, sizeof(s_topic_tts_raw),
                                            "_eos", sizeof("_eos"))) {
            free(s_mq_ca);
            s_mq_ca = NULL;
            return false;
        }
        snprintf(s_topic_tts, sizeof(s_topic_tts), "%s", CONFIG_MUSE_SSEED_TTS_EVENT_TOPIC);
        if (!muse_tts_progress_topic_suffix(s_topic_progress, sizeof(s_topic_progress),
                                            s_topic_tts, sizeof(s_topic_tts),
                                            "_progress", sizeof("_progress"))) {
            free(s_mq_ca);
            s_mq_ca = NULL;
            return false;
        }
    }
#if CONFIG_MUSE_SSEED_DEBUG_TAP
    snprintf(s_topic_up, sizeof(s_topic_up), "%s", UPLINK_TOPIC);   /* bench tap keeps its own topic */
#endif
    return true;
}

/* Echo's device-name rule (muse_mq_user.h, T-7362), capped to s_mq_user.
 * It is also topic-safe: no '+', '#' or '/'. */
static bool mq_user_ok(const char *u)
{
    return muse_mq_user_ok(u, sizeof(s_mq_user) - 1);
}

static void mq_ca_b64_reset(void)
{
    free(s_mq_ca_b64);
    s_mq_ca_b64 = NULL;
    s_mq_ca_b64_len = 0;
}

static esp_err_t mq_nvs_set(const char *key, const char *val)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(MQ_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = val ? nvs_set_str(h, key, val) : nvs_erase_key(h, key);
    if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

static bool mq_mobile_route_enabled(void);

/* Console: >mqtt | >mqtt.uri= | >mqtt.user= | >mqtt.pass= | >mqtt.cn= |
 * >mqtt.lan_ssid= | >mqtt.public_uri= | >mqtt.route_test= | >mqtt.drop |
 * >mqtt.ca+=<base64 chunk> | >mqtt.ca=save | >mqtt.ca=clear | >mqtt.stamped=on|off | >mqtt.clear |
 * >uplink.force=on|off. Settings apply on reboot. */
void muse_sseed_voice_mqtt_console(const char *line)
{
    esp_err_t err = ESP_OK;
    const char *note = "";
    if (!strncmp(line, "mqtt.uri=", 9) && strlen(line + 9) < sizeof(s_mq_uri) &&
        (!strncmp(line + 9, "mqtt://", 7) || !strncmp(line + 9, "mqtts://", 8))) {
        err = mq_nvs_set("uri", line + 9);
        note = "uri set; reboot to apply";
    } else if (!strncmp(line, "mqtt.user=", 10) && mq_user_ok(line + 10)) {
        err = mq_nvs_set("user", line + 10);
        note = "user set; reboot to apply";
    } else if (!strncmp(line, "mqtt.pass=", 10) && strlen(line + 10) >= 16 &&
               strlen(line + 10) < sizeof(s_mq_pass)) {
        err = mq_nvs_set("pass", line + 10);
        note = "secret set; reboot to apply";
    } else if (!strncmp(line, "mqtt.cn=", 8) && strlen(line + 8) < sizeof(s_mq_cn)) {
        err = mq_nvs_set("cn", line[8] ? line + 8 : NULL);
        note = "cn set; reboot to apply";
    } else if (!strncmp(line, "mqtt.lan_ssid=", 14) &&
               (!line[14] || muse_mqtt_lan_ssid_valid(line + 14))) {
        err = mq_nvs_set("lan_ssid", line[14] ? line + 14 : NULL);
        note = line[14] ? "LAN SSID set; reboot to apply" : "LAN SSID cleared; reboot to apply";
    } else if (!strncmp(line, "mqtt.public_uri=", 16) &&
               (!line[16] || muse_mqtt_public_uri_valid(line + 16))) {
        err = mq_nvs_set("pub_uri", line[16] ? line + 16 : NULL);
        note = line[16] ? "public URI set; reboot to apply" : "public URI cleared; reboot to apply";
    } else if (!strcmp(line, "mqtt.route_test=away") || !strcmp(line, "mqtt.route_test=home") ||
               !strcmp(line, "mqtt.route_test=off")) {
        int v = line[16] == 'a' ? 1 : line[16] == 'h' ? 2 : 0;
        atomic_store(&s_mq_route_test, v);
        printf("@mqtt route_test=%s (bench, not saved; mobile route %s); >mqtt.drop to apply\n",
               v == 1 ? "away" : v == 2 ? "home" : "off",
               mq_mobile_route_enabled() ? "enabled" : "DISABLED: needs lan_ssid, public_uri, an mqtts:// LAN uri and a saved ca");
        return;
    } else if (!strcmp(line, "mqtt.drop")) {
        /* Bench: a clean disconnect through the client's own path
         * (esp_mqtt_abort_connection -> DISCONNECTED -> route check -> INIT). */
        esp_err_t e = s_client ? esp_mqtt_client_disconnect(s_client) : ESP_ERR_INVALID_STATE;
        printf("@mqtt drop %s\n", e == ESP_OK ? "requested" : esp_err_to_name(e));
        return;
    } else if (!strncmp(line, "mqtt.ca+=", 9)) {
        size_t n = strlen(line + 9);
        if (s_mq_ca_b64_len + n + 1 > 2 * MQ_CA_MAX) {
            printf("@mqtt ca too long\n");
            return;
        }
        char *grown = heap_caps_realloc(s_mq_ca_b64, s_mq_ca_b64_len + n + 1,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!grown) {
            printf("@mqtt ca no memory\n");
            return;
        }
        s_mq_ca_b64 = grown;
        memcpy(s_mq_ca_b64 + s_mq_ca_b64_len, line + 9, n + 1);
        s_mq_ca_b64_len += n;
        printf("@mqtt ca chunk %u base64 chars buffered\n", (unsigned)s_mq_ca_b64_len);
        return;
    } else if (!strcmp(line, "mqtt.ca=save")) {
        size_t pem_len = 0;
        unsigned char *pem = NULL;
        int rc = s_mq_ca_b64_len ? mbedtls_base64_decode(NULL, 0, &pem_len,
                     (const unsigned char *)s_mq_ca_b64, s_mq_ca_b64_len) : -1;
        if (rc == MBEDTLS_ERR_BASE64_BUFFER_TOO_SMALL && pem_len < MQ_CA_MAX) {
            pem = heap_caps_calloc(1, pem_len + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            size_t got = 0;
            if (pem && mbedtls_base64_decode(pem, pem_len, &got, (const unsigned char *)s_mq_ca_b64,
                                             s_mq_ca_b64_len) == 0 &&
                strstr((char *)pem, "-----BEGIN CERTIFICATE-----")) {
                pem[got] = 0;
                err = mq_nvs_set("ca", (char *)pem);
                note = "ca saved; reboot to apply";
            } else {
                err = ESP_ERR_INVALID_ARG;
            }
        } else {
            err = ESP_ERR_INVALID_ARG;
        }
        free(pem);
        mq_ca_b64_reset();
    } else if (!strcmp(line, "mqtt.stamped=on") || !strcmp(line, "mqtt.stamped=off")) {
        err = mq_nvs_set("stamped", !strcmp(line, "mqtt.stamped=on") ? "1" : NULL);
        note = "stamped set; reboot to apply";
    } else if (!strcmp(line, "mqtt.ca=clear")) {
        mq_ca_b64_reset();   /* also drops an aborted paste */
        err = mq_nvs_set("ca", NULL);
        note = "ca cleared; reboot to apply";
    } else if (!strcmp(line, "mqtt.clear")) {
        mq_ca_b64_reset();
        nvs_handle_t h;
        err = nvs_open(MQ_NS, NVS_READWRITE, &h);
        if (err == ESP_OK) {
            err = nvs_erase_all(h);
            if (err == ESP_OK) err = nvs_commit(h);
            nvs_close(h);
        }
        note = "cleared (Kconfig bridge on reboot)";
    } else if (!strcmp(line, "mqtt.reboot")) {
        printf("@mqtt rebooting to apply\n");
        fflush(stdout);
        vTaskDelay(pdMS_TO_TICKS(200));
        esp_restart();
    } else if (!strcmp(line, "uplink.force=on") || !strcmp(line, "uplink.force=off")) {
        atomic_store(&s_uplink_force, !strcmp(line, "uplink.force=on"));
        note = atomic_load(&s_uplink_force) ? "uplink forced (bench)" : "uplink gated";
    } else if (strcmp(line, "mqtt") != 0) {
        if (!strncmp(line, "mqtt.user=", 10)) {
            printf("@mqtt user refused: must be a name Echo accepts, dev-<slug> with a-z, 0-9 and "
                   "single inner '-', at most %u bytes\n", (unsigned)(sizeof(s_mq_user) - 1));
        }
        printf("@mqtt usage: >mqtt | >mqtt.uri=mqtts://h:p | >mqtt.user=dev-<a-z0-9, inner -> | >mqtt.pass=<16+> | "
               ">mqtt.cn=<name> | >mqtt.lan_ssid=<name> | >mqtt.public_uri=mqtts://host:port | "
               ">mqtt.route_test=away|home|off | >mqtt.drop | "
               "(mobile route needs lan_ssid + public_uri + an mqtts uri + a saved ca) | "
               ">mqtt.ca+=<b64> | >mqtt.ca=save|clear | >mqtt.stamped=on|off | >mqtt.clear | "
               ">uplink.force=on|off\n");
        return;
    }
    /* Values are the ones active since boot; stored changes show after reboot. */
    muse_mqtt_route_t route = (muse_mqtt_route_t)atomic_load(&s_mq_route);
    const char *route_name = route == MUSE_MQTT_ROUTE_PUBLIC ? "public" : "lan";
    const char *lan_uri = s_mq_uri[0] ? s_mq_uri : CONFIG_MUSE_SSEED_BROKER_URI;
    const char *active_uri = route == MUSE_MQTT_ROUTE_PUBLIC ? s_mq_public_uri : lan_uri;
    printf("@mqtt %s %s active: route=%s mobile=%s route_deferred=%u uri=%s lan_uri=%s public_uri=%s lan_ssid=%s user=%s user_ok=%c secret=%s cn=%s ca=%u connected=%u reconnects=%u disconnects=%u"
           " last_reconnect_ms=%u max_reconnect_ms=%u heap_int=%u heap_int_min=%u heap_int_big=%u"
           " uplink_force=%u epc1=%u epc1_seq=%u epc1_unknown=%u epc1_lifted=%u topic=%s\n",
           err == ESP_OK ? "ok" : esp_err_to_name(err), note, route_name,
           mq_mobile_route_enabled() ? "on" : "off", (unsigned)atomic_load(&s_mq_route_deferred),
           active_uri, lan_uri,
           s_mq_public_uri[0] ? s_mq_public_uri : "-", s_mq_lan_ssid[0] ? s_mq_lan_ssid : "-",
           s_mq_provisioned ? s_mq_user : "-",
           !s_mq_provisioned ? '-' : muse_mq_user_ok(s_mq_user, sizeof(s_mq_user) - 1) ? '1' : '0',
           s_mq_pass[0] ? "set" : "unset", s_mq_cn[0] ? s_mq_cn : "-",
           s_mq_ca ? (unsigned)strlen(s_mq_ca) : 0u, (unsigned)atomic_load(&s_connected),
           atomic_load(&s_mq_reconnects), atomic_load(&s_mq_disconnects),
           atomic_load(&s_mq_last_reconnect_ms), atomic_load(&s_mq_max_reconnect_ms),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
           (unsigned)atomic_load(&s_uplink_force), (unsigned)(s_uplink_rec != UPLINK_RECORD_BYTES),
           atomic_load(&s_epc_seq_lo), (unsigned)s_epc_clock.unknown,
           (unsigned)s_epc_clock.lifted, s_topic_up);
}

static const char *mq_lan_uri(void)
{
    return s_mq_uri[0] ? s_mq_uri : CONFIG_MUSE_SSEED_BROKER_URI;
}

/* The LAN route must also pin the internal CA: with mqtts but no CA, the
 * LAN config would fall back to whatever default verification the SDK
 * applies, and the "every wrong-route attempt fails closed" argument would
 * rest on SDK options instead of on this code (T-6391 round-2 follow-up;
 * the built sdkconfig has CONFIG_ESP_TLS_INSECURE unset). */
static bool mq_mobile_route_enabled(void)
{
    return s_mq_provisioned &&
           muse_mqtt_mobile_route_enabled(s_mq_lan_ssid, s_mq_public_uri, mq_lan_uri(),
                                          s_mq_ca && s_mq_ca[0]);
}

/* The esp-mqtt client task, captured at MQTT_EVENT_BEFORE_CONNECT (always
 * dispatched from it). esp_mqtt_dispatch_event runs handlers on the CALLING
 * task, and esp_mqtt_client_publish calls esp_mqtt_abort_connection when a
 * write fails (esp-mqtt 1.1.0 mqtt_client.c:2652-2653), so DISCONNECTED can
 * also arrive on a publisher's stack: mote_progress has 3072 bytes, too
 * little for esp_mqtt_set_config's reallocation, URI parse and logging. */
static TaskHandle_t s_mq_task;

/* esp_mqtt_set_config resets fields omitted by its caller, so both init and
 * every route change use this complete configuration. Public trust never
 * coexists with the internal CA/CN override in the same config. */
static esp_mqtt_client_config_t mq_client_config(muse_mqtt_route_t route)
{
    bool public_route = route == MUSE_MQTT_ROUTE_PUBLIC;
    bool provisioned = s_mq_provisioned;
    esp_mqtt_client_config_t cfg = {
        .broker.address.uri = public_route ? s_mq_public_uri : mq_lan_uri(),
        .broker.verification.crt_bundle_attach = public_route ? esp_crt_bundle_attach : NULL,
        .broker.verification.certificate = public_route ? NULL : s_mq_ca,
        .broker.verification.common_name = public_route ? NULL :
                                                   (s_mq_cn[0] ? s_mq_cn : NULL),
        .credentials.client_id = provisioned ? s_mq_user : "mote-default",
        .credentials.username = provisioned ? s_mq_user : NULL,
        .credentials.authentication.password = provisioned ? s_mq_pass : NULL,
        .session.keepalive = 20,
        .network.reconnect_timeout_ms = 3000,
        .buffer.size = 128 * 1024,
        .buffer.out_size = 4096,
        .task.stack_size = 6144,
    };
    return cfg;
}

/* The route the current Wi-Fi calls for (WAIT_AP if no AP identity yet). */
static muse_mqtt_route_t mq_select_route(void)
{
    if (!mq_mobile_route_enabled()) return MUSE_MQTT_ROUTE_LAN;
    int test = atomic_load(&s_mq_route_test);
    if (test == 1) return MUSE_MQTT_ROUTE_PUBLIC;
    if (test == 2) return MUSE_MQTT_ROUTE_LAN;
    wifi_ap_record_t ap = {0};
    esp_err_t wifi_err = esp_wifi_sta_get_ap_info(&ap);
    size_t ssid_len = wifi_err == ESP_OK ? strnlen((const char *)ap.ssid, sizeof(ap.ssid)) : 0;
    return muse_mqtt_route_select(s_mq_lan_ssid, s_mq_public_uri, mq_lan_uri(),
                                  s_mq_ca && s_mq_ca[0], wifi_err == ESP_OK, ap.ssid, ssid_len);
}

/* Called from MQTT_EVENT_DISCONNECTED only. esp-mqtt dispatches that from
 * esp_mqtt_abort_connection with the transport closed and the state at
 * WAIT_RECONNECT; the next MQTT_STATE_INIT recreates the transport from
 * config->scheme and re-applies the TLS properties (esp-mqtt 1.1.0
 * mqtt_client.c:1991-2019, network.transport is NULL here), so a config set
 * now governs the whole next connect. Applying it at BEFORE_CONNECT (the
 * reviewed version) came after the transport was built from the OLD config.
 * set_config is called only on an actual change; it reallocates the client
 * buffers, and if it fails it has already freed the client's config, so the
 * only safe answer is a reboot without touching the client again. */
static void mq_route_on_disconnect(esp_mqtt_client_handle_t client)
{
    if (!mq_mobile_route_enabled()) return;
    /* Only on the client's own task (see s_mq_task). Skipping here is safe:
     * the next attempt uses the route in force, which with the TLS-only gate
     * fails closed if it is the wrong one, and that failure is dispatched
     * from the client task, where the change is then made.
     * MQTT 3.1.1 only: under MQTT v5 a DISCONNECTED can be dispatched while
     * the session is still up (esp-mqtt 1.1.0 mqtt_client.c:1831, broker
     * DISCONNECT packet), and set_config there would change a live session.
     * CONFIG_MQTT_PROTOCOL_5 is off; revisit this before turning it on. */
    if (!s_mq_task || xTaskGetCurrentTaskHandle() != s_mq_task) {
        atomic_fetch_add(&s_mq_route_deferred, 1);
        return;
    }
    muse_mqtt_route_t current = (muse_mqtt_route_t)atomic_load(&s_mq_route);
    muse_mqtt_route_t next = muse_mqtt_route_next(current, mq_select_route());
    if (next == current) return;
    esp_mqtt_client_config_t cfg = mq_client_config(next);
    esp_err_t err = esp_mqtt_set_config(client, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "MQTT route change failed (%s); the client config is gone, rebooting",
                 esp_err_to_name(err));
        esp_restart();
    }
    atomic_store(&s_mq_route, next);
    ESP_LOGI(TAG, "MQTT route %s -> %s (applies to the next connect)",
             current == MUSE_MQTT_ROUTE_PUBLIC ? "public" : "LAN",
             next == MUSE_MQTT_ROUTE_PUBLIC ? "public" : "LAN");
}

static void mqtt_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    esp_mqtt_event_handle_t ev = data;
    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_BEFORE_CONNECT:
        s_mq_task = xTaskGetCurrentTaskHandle();
        break;
    case MQTT_EVENT_CONNECTED: {
        atomic_store(&s_connected, true);
        atomic_store(&s_mq_ever_connected, true);
        esp_mqtt_client_subscribe(s_client, s_topic_tts_raw, 0);
        esp_mqtt_client_subscribe(s_client, s_topic_tts_eos, 1);
        esp_mqtt_client_subscribe(s_client, s_topic_tts, 0);
        uint32_t since = atomic_exchange(&s_mq_disc_ms, 0);
        if (since) {   /* B4: reconnect latency, disconnect to CONNACK */
            uint32_t ms = now_ms() - since;
            atomic_fetch_add(&s_mq_reconnects, 1);
            atomic_store(&s_mq_last_reconnect_ms, ms);
            if (ms > atomic_load(&s_mq_max_reconnect_ms)) atomic_store(&s_mq_max_reconnect_ms, ms);
            ESP_LOGI(TAG, "Echo bridge reconnected in %u ms; uplink %s", (unsigned)ms, s_topic_up);
            /* T-7583: a reply cut by the drop never finishes; free its session. */
            xSemaphoreTake(s_play_mux, portMAX_DELAY);
            bool dropped = muse_tts_progress_end_on_reconnect(&s_tts_progress);
            if (dropped) reply_attr_invalidate();   /* T-7581 */
            xSemaphoreGive(s_play_mux);
            if (dropped) ESP_LOGW(TAG, "reconnect: dropped the open reply session");
        } else {
            ESP_LOGI(TAG, "Echo bridge connected; uplink %s", s_topic_up);
        }
        break;
    }
    case MQTT_EVENT_DISCONNECTED:
        atomic_store(&s_connected, false);
        atomic_fetch_add(&s_mq_epoch, 1);   /* T-7581: attribution ends with the link */
        atomic_fetch_add(&s_mq_disconnects, 1);
        /* Boot retries before the first CONNACK are not reconnects. */
        if (atomic_load(&s_mq_ever_connected) && !atomic_load(&s_mq_disc_ms)) {
            atomic_store(&s_mq_disc_ms, now_ms() | 1);
        }
        mq_route_on_disconnect(ev->client);
        break;
    case MQTT_EVENT_DATA:
        if (ev->current_data_offset == 0) {
            free(s_rx);
            s_rx = NULL;
            s_rx_len = 0;
            s_rx_total = ev->total_data_len;
            size_t topic_len = ev->topic_len < (int)sizeof(s_rx_topic) - 1
                                   ? (size_t)ev->topic_len : sizeof(s_rx_topic) - 1;
            memcpy(s_rx_topic, ev->topic, topic_len);
            s_rx_topic[topic_len] = 0;
            if (!s_rx_total || s_rx_total > MAX_TTS_JSON) {
                ESP_LOGW(TAG, "dropping %u-byte MQTT message", (unsigned)s_rx_total);
                s_rx_total = 0;
                break;
            }
            s_rx = heap_caps_malloc(s_rx_total + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        }
        if (s_rx && (size_t)ev->current_data_offset == s_rx_len &&
            s_rx_len + ev->data_len <= s_rx_total) {
            memcpy(s_rx + s_rx_len, ev->data, ev->data_len);
            s_rx_len += ev->data_len;
            complete_message();
        }
        break;
    default:
        break;
    }
}

static void uplink_task(void *arg)
{
    (void)arg;
    uint8_t frame[UPLINK_MAX_RECORD_BYTES];
    const size_t rec = s_uplink_rec;   /* fixed before this task starts */
    for (;;) {
        size_t got = xStreamBufferReceive(s_uplink, frame, rec, portMAX_DELAY);
        if (got != rec) continue;
        if (!atomic_load(&s_connected)) {
            atomic_fetch_add(&s_uplink_disconnected, 1);
            continue;
        }
        int msg = esp_mqtt_client_publish(s_client, s_topic_up,
                                          (const char *)frame, rec, 1, 0);
        if (msg < 0) {
            atomic_fetch_add(&s_uplink_publish_failed, 1);
            ESP_LOGW(TAG, "uplink publish failed");
        } else {
            atomic_fetch_add(&s_uplink_published, 1);
        }
    }
}

static void progress_task(void *arg)
{
    (void)arg;
    muse_tts_progress_receipt_t receipt;
    char json[256];
    for (;;) {
        if (xQueueReceive(s_progress_queue, &receipt, portMAX_DELAY) != pdTRUE) continue;
        if (!muse_tts_progress_format_json(&receipt, RATE, json, sizeof(json))) {
            ESP_LOGW(TAG, "progress receipt serialization failed");
            continue;
        }
        if (!atomic_load(&s_connected)) {
            ESP_LOGW(TAG, "progress receipt not published while disconnected");
            continue;
        }
        int msg = esp_mqtt_client_publish(s_client, s_topic_progress, json, 0, 1, 0);
        if (msg < 0) ESP_LOGW(TAG, "progress receipt publish failed");
    }
}

esp_err_t muse_sseed_voice_start(void)
{
    if (s_client) return ESP_OK;
    /* The login decides the uplink record and topics, so validate it before
     * allocating queues, creating tasks or constructing an MQTT client. */
    if (!mq_load_config()) return ESP_ERR_INVALID_SIZE;
    /* The user-facing raw-mic gain can be 30 dB; the AFE runs at its own
     * fixed gain (MUSE_AEC_MIC_GAIN_DB, enforced in muse_audio). */
    muse_audio_set_mic_gain(MUSE_AEC_MIC_GAIN_DB);
#if !CONFIG_MUSE_SSEED_DEBUG_TAP
    if (s_mq_stamped) {
        s_epc_record = heap_caps_malloc(UPLINK_STAMPED_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_epc_record) return ESP_ERR_NO_MEM;
        s_uplink_rec = UPLINK_STAMPED_BYTES;
    }
#endif
    s_epc_epoch = ((uint64_t)esp_random() << 32) | esp_random();
    s_epc_base_us = esp_timer_get_time();
    muse_epc1_clock_init(&s_epc_clock);
    /* Sized by the actual record, so an unprovisioned queue is as before. */
    s_uplink = xStreamBufferCreateWithCaps(s_uplink_rec * UPLINK_RECORDS, s_uplink_rec,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_spill = xQueueCreateWithCaps(SPILL_MAX_CHUNKS, sizeof(tts_spill_t),
                                   MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_progress_queue = xQueueCreateWithCaps(4, sizeof(muse_tts_progress_receipt_t),
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_play_mux = xSemaphoreCreateMutex();
    if (!s_spill || !s_progress_queue || !s_play_mux) return ESP_ERR_NO_MEM;
    muse_tts_progress_init(&s_tts_progress);
    s_playback = xStreamBufferCreateWithCaps(PLAYBACK_BYTES, CHUNK_BYTES,
                                              MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_preroll = heap_caps_calloc(PREROLL_CHUNKS * CHUNK_FRAMES, sizeof(int16_t),
                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_ptt_ring = heap_caps_calloc(PTT_RING_CHUNKS * CHUNK_FRAMES, sizeof(int16_t),
                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_uplink || !s_playback || !s_preroll || !s_ptt_ring) return ESP_ERR_NO_MEM;
    /* Optional: without it a disconnected press is silent, as before. */
    s_offline_cue_pcm = heap_caps_malloc(muse_offline_cue_frames(RATE) * sizeof(int16_t),
                                         MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_offline_cue_pcm) muse_offline_cue_synth(s_offline_cue_pcm, RATE);

    /* The first transport is built from this config, so pick the route now.
     * No AP identity yet means LAN, which with the mobile route enabled is
     * mqtts with the pinned internal CA: an away first attempt fails closed
     * and the DISCONNECTED that follows moves to public. */
    muse_mqtt_route_t first = muse_mqtt_route_next(MUSE_MQTT_ROUTE_LAN, mq_select_route());
    atomic_store(&s_mq_route, first);
    const esp_mqtt_client_config_t cfg = mq_client_config(first);
    s_client = esp_mqtt_client_init(&cfg);
    if (!s_client) return ESP_FAIL;
    esp_err_t err = esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID,
                                                    mqtt_event, NULL);
    if (err == ESP_OK) err = esp_mqtt_client_start(s_client);
    if (err != ESP_OK) {
        esp_mqtt_client_destroy(s_client);
        s_client = NULL;
        return err;
    }
    const temperature_sensor_config_t temperature_config =
        TEMPERATURE_SENSOR_CONFIG_DEFAULT(10, 80);
    if (temperature_sensor_install(&temperature_config, &s_temperature) == ESP_OK) {
        if (temperature_sensor_enable(s_temperature) != ESP_OK) {
            temperature_sensor_uninstall(s_temperature);
            s_temperature = NULL;
        }
    }
    if (xTaskCreatePinnedToCoreWithCaps(playback_task, "mote_playback", 4096, NULL, 6,
                                        &s_playback_task, MUSE_AUDIO_CORE,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        esp_mqtt_client_stop(s_client);
        esp_mqtt_client_destroy(s_client);
        s_client = NULL;
        return ESP_ERR_NO_MEM;
    }
    /* T-7444: 6144, not 4096. Publishing over the public TLS route left 988 B
     * free (min ever, 2026-12-01 hotspot bench) vs 2668 on LAN. The stack is
     * in PSRAM, so the extra 2 KB costs no internal RAM. */
    if (xTaskCreatePinnedToCoreWithCaps(uplink_task, "mote_uplink", 6144, NULL, 5,
                                        &s_uplink_task, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        vTaskDelete(s_playback_task);
        s_playback_task = NULL;
        esp_mqtt_client_stop(s_client);
        esp_mqtt_client_destroy(s_client);
        s_client = NULL;
        return ESP_ERR_NO_MEM;
    }
    /* T-7444: 4096, not 3072. It publishes over TLS like mote_uplink, which
     * used ~1.4 KB on LAN but ~3.1 KB on the public route; mote_progress used
     * ~1.1 KB on LAN, so a public-route kill ack could reach 3072. PSRAM. */
    if (xTaskCreatePinnedToCoreWithCaps(progress_task, "mote_progress", 4096, NULL, 4,
                                        &s_progress_task, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        vTaskDelete(s_uplink_task);
        s_uplink_task = NULL;
        vTaskDelete(s_playback_task);
        s_playback_task = NULL;
        esp_mqtt_client_stop(s_client);
        esp_mqtt_client_destroy(s_client);
        s_client = NULL;
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreatePinnedToCoreWithCaps(sweep_task, "mote_sweep", 3072, NULL, 1, NULL, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGW(TAG, "power sweep task not started");
    }
    s_rec_ring = xStreamBufferCreateWithCaps(REC_RING_BYTES, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    /* PSRAM stack: normal recording peaks at about 2.4 KB of the 4 KB (>stack).
     * Moving it to internal RAM did not stop the T-5856 hang (a lock-order
     * deadlock, fixed by the io-mux guard) and left internal RAM near 1 KB. */
    if (!s_rec_ring || xTaskCreatePinnedToCoreWithCaps(rec_task, "mote_rec", 4096, NULL, 2, &s_rec_task, 0,
                                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGW(TAG, "capture recorder not started");
    }
    if (s_rec_task) muse_aec_set_raw_sink(rec_sink);
    if (xTaskCreatePinnedToCoreWithCaps(voice_log_task, "mote_voice_log", 4096, NULL, 1, NULL, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGW(TAG, "voice log task not started");
    }
    if (s_rec_stall_magic == REC_STALL_MAGIC) {
        /* The SD note is written by rec_task on its first open, once a card is
         * mounted (the mount runs 3 s after this); the magic stays set till then. */
        printf("@recstall-reboot %u/%u step=%u drain_age_ms=%u\n", (unsigned)s_rec_reboots,
               REC_STALL_REBOOT_CAP, (unsigned)s_rec_stall_state, (unsigned)s_rec_stall_age_ms);
    }
    if (xTaskCreatePinnedToCoreWithCaps(boot_chime_task, "mote_chime", 3072, NULL, 1, NULL, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGW(TAG, "boot chime task not started; first reply keeps the warm-up hold");
    }
    muse_upload_start();   /* T-6396 nightly capture upload */
    ESP_LOGI(TAG, "Echo bridge target %s; AFE input gain fixed at 0 dB",
             CONFIG_MUSE_SSEED_BROKER_URI);
    return ESP_OK;
}

void muse_sseed_voice_ptt_down(void)
{
    uint32_t now = now_ms();
    portENTER_CRITICAL(&s_ptt_mux);
    muse_ptt_press(&s_ptt, now);
    portEXIT_CRITICAL(&s_ptt_mux);
}

bool muse_sseed_voice_ptt_up(void)
{
    uint32_t now = now_ms();
    portENTER_CRITICAL(&s_ptt_mux);
    bool was_hold = s_ptt.confirmed;
    bool tap = muse_ptt_release(&s_ptt, now);
    portEXIT_CRITICAL(&s_ptt_mux);
    if (was_hold) ESP_LOGI(TAG, "push-to-talk released");
    return tap;
}

muse_sseed_mode_t muse_sseed_voice_mode(void)
{
    return (muse_sseed_mode_t)atomic_load(&s_mode);
}

void muse_sseed_voice_set_mode(muse_sseed_mode_t mode)
{
    if (mode > MUSE_SSEED_MODE_CAPTURE) mode = MUSE_SSEED_MODE_AUTO;
    atomic_store(&s_mode, mode);
    muse_state_nudge();   /* a resting voice task re-checks now, not at its 60 s backstop */
}

const char *muse_sseed_voice_mode_label(void)
{
    muse_sseed_mode_t mode = muse_sseed_voice_mode();
    switch (mode) {
    case MUSE_SSEED_MODE_LIVE:
        return "Live";
    case MUSE_SSEED_MODE_CAPTURE:
        return "Capture";
    default:
        return muse_sseed_voice_effective_live() ? "Auto: Live" : "Auto: Capture";
    }
}

/* T-5782 bench: stop or restart the MQTT client, to measure what its
 * reconnect loop costs on battery. With the bench broker unreachable it
 * retries every ~4.5 s all day, waking the radio and CPU each time. */
void muse_sseed_voice_mqtt_enable(bool on)
{
    if (!s_client) {
        printf("@mqtt no client\n");
        return;
    }
    esp_err_t err = on ? esp_mqtt_client_start(s_client) : esp_mqtt_client_stop(s_client);
    if (!on && err == ESP_OK) {
        /* A deliberate stop is not an outage: keep it out of reconnect
         * latency, and treat the retries after the next start like boot's. */
        atomic_store(&s_mq_disc_ms, 0);
        atomic_store(&s_mq_ever_connected, false);
        /* esp_mqtt_client_stop emits no DISCONNECTED event, so >mqtt would
         * keep reporting connected=1 after a stop. */
        atomic_store(&s_connected, false);
    }
    printf("@mqtt %s (%s)\n", on ? "on" : "off", esp_err_to_name(err));
}
