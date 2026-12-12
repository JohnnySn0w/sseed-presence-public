# Mote continuous capture build: power budget and plan (T-5856)

**Status, 2026-11-02:** draft with measured battery draw (a 14-minute unplugged run, raw samples in `2026-11-02-mote-gauge-battery-run.csv`). Figures marked as estimates are still unmeasured. No capture behavior ships without the operator's OK, because privacy and retention are his calls.

## What the operator decided

Unless push-to-talk is active, the continuous capture build records raw audio to microSD. Echo receives audio only during PTT (T-5855). A separate receiver, outside Echo and outside ADR-251, takes one upload per day at night. Capture mode therefore needs no AFE, AEC or VAD. The power question becomes mic, codec, SD writes and an idle CPU, plus the Wi-Fi policy that PTT requires.

## The budget

The cell is 500 mAh. On 2026-11-02 the BQ27220's Design Capacity and Full Charge Capacity both read 500 mAh (registers 0x3C and 0x12). A later gauge reset restored its 3000 mAh ROM defaults and made SoC wrong. Build 4815cdd0 (2026-11-04) adds a persisted, settable nominal and restores Full Charge Capacity after a gauge reset; physical verification read 494/500 mAh and 99% SoC. This gauge sample ignores the attempted Design Capacity data-memory update and still reports that metadata as 3000 mAh, which affects SOH metadata but not the FCC-based SoC and remaining-capacity metrics. The firmware reports that mismatch explicitly rather than claiming both fields changed.

Sixteen hours from 500 mAh allows an average of about **31 mA** at the cell. Usable capacity is lower: a margin for cutoff and ageing of roughly 10 to 15 percent leaves about 27 mA. That figure is the target every design option has to meet.

## Where the current goes today (measured)

The BQ27220 logger sampled every 10 s while the operator ran the Mote unplugged on 2026-11-02 (firmware 1ed4d130, SSEED voice mode, AFE and AEC running). Asleep with Wi-Fi napped, it drew **52.7 mA**, flat across 47 samples (52 to 54 mA). Asleep with Wi-Fi still associated, it drew about **55 mA**. Awake with the screen on, it drew **250 to 370 mA** instantaneous. The run used 13 of 500 mAh in about 14 minutes.

"Asleep" today means only that the screen is dark: the CPU, the AFE (AEC, BSS and VADNet), I2S and the codecs keep running, which is the T-5782 finding. Turning Wi-Fi off saves only about 2 mA, because the radio already sits in modem sleep. At 53 mA the cell lasts about 9.4 h, against the 16 h target (31 mA, about 27 mA after margin), so the floor has to come down by roughly half. The radio is not the lever; the always-on audio compute and the never-sleeping CPU are.

The ESP32-S3 datasheet figures this section used to cite (modem sleep at 80 MHz around 20 to 30 mA, light sleep in the hundreds of microamps) are consistent with that read: the chip is running flat out on audio when "asleep".

The microSD card (SL16G, 16 GB SDHC) mounts at 20 MHz and wrote a 1 MiB test file at 453 KB/s and read it at 1290 KB/s with zero errors, 14 times the 32 KB/s raw capture needs. Its FAT volume reports about 504 MB total, so the card may carry a small first partition; check before relying on its full size. Burst current during writes is still unmeasured.

## Capture prototype, first battery run (measured)

The first capture build (sseed-presence b98620c: raw MIC1 to microSD, AFE idle, and the voice task kept from resting so the mic runs while asleep) drew **188 mA asleep** over an 18-minute unplugged run (`2026-11-02-mote-gauge-capture-run.csv`), against 52.7 mA for the plain rest state. The comparison is not like for like. Upstream's rest state (`set_resting` in muse_voice.c) turns the codecs off, lets Wi-Fi nap and lets the CPU sleep, so the 53 mA floor had no audio at all. Keeping the voice task awake keeps the whole full-power path: Wi-Fi stayed associated for the entire run (it never napped), the codecs and probably the speaker amplifier stayed powered, and the capture, feed, recorder and voice loops keep the CPU at its maximum frequency. Recording itself worked: 0 chunks dropped on the bench.

A self-cycling sweep on battery (bcb0ad0, `2026-11-02-mote-gauge-power-sweep.csv`, 18 samples per step, all asleep) then took cumulative cuts from the 192 mA capture baseline: speaker amp off 187 mA (5 mA saved), Wi-Fi stopped 178 mA (8 mA), CPU pinned at 80 MHz 158 mA (20 mA), and SD writes paused 149 mA (9 mA). Those four levers are worth only about 42 mA together, and about 148 mA remains with just the mic path running. Even upstream's full rest state draws 53 mA, far above what a sleeping ESP32-S3 should need, so a large always-on load sits outside these levers. The leading suspect is the ST77916 panel: `esp_lcd_panel_disp_sleep` reports "not supported by this panel", so the panel probably stays powered with only its backlight off. Two fixes followed, each measured with a self-cycling sweep (csv files `...-power-sweep2.csv` and `...-power-sweep3.csv`). Sending the panel its own sleep-in command (raw SLPIN, a1d9823) cut the rest state from 53-55 mA to **41-46 mA**. Pausing LVGL and lowering the CPU while capturing asleep (upstream only did that when the voice task rested; 2f8ed4e) cut capture from 192 to **157 mA**, and pinning the CPU at 80 MHz on top gave 141 mA. Capture therefore still costs about 115 mA above rest: the two codecs, the mic pipeline, and a CPU that can't light-sleep while the I2S clock lock is held. Next comes a per-chip sweep: CST816 touch deep sleep, QMI8658 power-down, the ES8311 DAC closed while only recording, and a lighter ES7210 setup. A switch into capture also waited up to 60 s for the voice task's rest backstop before starting; a mode change should nudge it.

So the real question is the cost of the minimum capture path (ADC and I2S on, DAC and amplifier off, Wi-Fi napped, CPU allowed down to 80 MHz or into light sleep between DMA bursts), measured piece by piece.

## Battery-capture hang (root cause found)

While capturing on battery the Mote froze at random, from about 10 s to nearly 10 minutes in: screen dark, no serial, BOOT dead, recoverable only by an esptool reset. It never happened on USB.

The cause is a lock-order deadlock in ESP-IDF 6.0.1, found in two battery core dumps. `rtc_gpio_deinit()` takes `rtc_spinlock` and then `s_io_mux_spinlock`. The SDMMC driver reaches it on every transaction, because `sd_host_slot_sdmmc_do_transaction` re-applies the bus width and `configure_pin` calls `gpio_reset_pin` on the RTC-capable data pins (GPIO 12 and 13 on this board). `io_mux_enable_lp_io_clock()` takes the same two locks in the opposite order, and `gpio_wakeup_disable()` reaches it. Upstream's `muse_gpio_buttons_wait` calls that for the BOOT button once a second while the display is paused on battery. With the recorder writing on CPU0 and the input task on CPU1, each held one spinlock and spun forever on the other. This explains why only SD writes trigger it, why only battery (that is the only state that runs the button wait), and why the timing is random.

The fix (735f3b2) serializes the two paths with a recursive FreeRTOS mutex: a board hook, `muse_board_iomux_guard`, that is a weak no-op in `muse_board.c` and a real mutex in the 1.85B board file. It wraps the button wait's wakeup enable and disable, all of the recorder's SD work, the SD mount, and the gauge and bench SD helpers. A mutex blocks instead of spinning, so the two can no longer interleave. Confirmation on battery is in progress.

A second, separate bug showed up after the fix shipped: after about two hours of battery capture the screen stopped waking on a button press, while recording, logging and the console all kept working (the press logged `waking (BOOT)`). Espressif's `esp_lvgl_adapter` sets its `paused` flag before clearing its pause-ack semaphore, so if the LVGL worker on the other core acknowledges in that gap the ack is lost; with an infinite pause timeout the worker parks on `ulTaskNotifyTake` for good and `update_sleep()`, which turns the panel back on, never runs again. Our capture-time display pause (2f8ed4e) made that race far more frequent than upstream's rare use. The fix (44bccbd) pauses with a 500 ms timeout and kicks the `lvgl` task on a timeout and on every resume; a caught race logs `lvgl pause lost its ack`. The same build lets the CPU drop to low power during capture again (the 1f5256b workaround is reverted, 071d26f) and the card is now a single 15.5 GB FAT volume.

Getting there took several wrong turns, recorded briefly because the tools outlived them. Pinning the CPU out of light sleep (1f5256b), halving the PSRAM clock, a 5 MHz SD clock, removing the second SD writer, and moving the recorder stack to internal RAM all failed to stop it; only `>rec=off` (mic running, no SD writes) ran clean. Upstream ships the interrupt and task watchdogs off, so hangs never reset until `sdkconfig.hangdiag` turned them on. The core dump first read back empty because full DRAM capture overflowed the 1 MB partition ("Not enough space to save core dump!"), which briefly looked like a memory-bus stall; with task stacks only it saves and decodes cleanly. The bench commands that remain useful are `>rec=off|on`, `>glog=off|on`, `>sdclk=<kHz>|0`, `>gauge.rtc` (a per-boot record in RTC memory), `>stack`, and `>crash=intwdt|abort` for proving the dump path.

To read a crash back, send `>gauge.rtc` (or `>gauge.sd`) for reset reasons (5 interrupt watchdog, 6 task watchdog, 11 a USB reset), then run `esptool read-flash 0xE30000 0x10000` and `esp-coredump --chip esp32s3 info_corefile -t raw -c <dump> <elf>` against the matching build's ELF.

## Design options, roughly in order of payoff

Turning Wi-Fi off between PTT presses is the largest single saving. The cost is PTT latency: a cold association takes one to three seconds, and the 640 ms PTT ring can't cover that. Either the ring grows (PSRAM holds minutes) and PTT audio is sent after the link comes up, or the radio stays associated in modem sleep with a long DTIM listen interval. The second option is simpler and costs a few milliamps. The first is cheaper in power and fits the operator's "Echo only on PTT" rule.

Capture should not run the AFE at all. Dropping the CPU to 80 MHz in capture mode and allowing automatic light sleep between I2S DMA interrupts is the main saving, now that the measurement shows Wi-Fi is worth only 2 mA. That means auditing the APB_FREQ_MAX locks: the I2S driver can run from a clock source that survives a lower APB, but this needs testing on the ES7210 path.

Capture should use one mic, not both, and skip the AFE task entirely. The T-5800 AFE is the heaviest compute on the chip and is only needed for hands-free LIVE mode on USB.

Batching SD writes into large PSRAM-backed chunks keeps the card asleep between them. A cheap energy-based silence skip could cut storage and SD energy further, but the operator chose raw and unparsed, so it stays an option, not the default.

The display stays fully off with the panel asleep (`esp_lcd_panel_disp_sleep` reports unsupported on this panel, so blank and drop the backlight instead), and the amplifier stays disabled until a reply plays.

## Deep-sleep board-floor bisect (measured)

The 2026-11-04 bisect ran four 1502-second steps with RTC-preserved BQ27220
deltas. Baseline deep sleep, with the backlight and amplifier held off and the
panel in SLPIN, used 12 mAh (**28.8 mA**). Applying the complete ES8311 suspend
and ES7210 power-down sequences cut that to 2 mAh (**4.8 mA**). Adding touch
reset and IMU power-down stayed at 2 mAh (**4.8 mA**), below the gauge's 2.4 mA
resolution for this window. Holding LCD reset low was counterproductive:
13 mAh (**31.2 mA**). Firmware must not use LCD reset as a rest-power control.

The result isolates about 24 mA of the former deep-sleep floor to codec silicon
left above its complete shutdown state, but three normal-rest integrations all
failed the physical gate. Applying the complete sequences after the generic
driver close drew 56-60 mA because MCLK had already stopped. Applying them
immediately before close drew 40 mA, no better than the 38-42 mA baseline.
Keeping MCLK active for the same 200 ms settle interval used by the successful
deep-sleep experiment regressed normal rest to a steady 87-88 mA. Speaker and
both microphone paths recovered after wake, so recovery was not the failure.

The experimental normal-rest changes were reverted. Complete codec shutdown is
proven only when the ESP32 enters deep sleep; it does not survive the generic
I2S close path in a useful power state. Live rest therefore keeps the known-good
generic close at about 40 mA. The remaining improvement requires a separately
characterised clock/pin shutdown path or hardware rail gating, not more raw
register writes in the current close sequence.

## Power Off overnight failure and fail-visible hardening

The 2026-11-06 overnight failure did not enter ESP deep sleep. Preserved boot
`9487b4df` logged continuously for 58,690 seconds. USB remained present through
24,673 seconds; after unplug the unit stayed in the ordinary display-asleep
state and drew about 78-83 mA until the cell collapsed. Remaining capacity fell
from 498/500 mAh at 4.111 V to zero. A fresh live touchscreen Settings > Power
> Power off attempt on the same installed image logged `shutting down` and made
COM3 disappear 9.31 seconds later, proving that the path can still reach deep
sleep. The retained CSV cannot distinguish a missed UI transition from a
transient shutdown abort on the failed night.

The failure path had a separate user-visible defect: it blanked and slept the
panel before fallible codec shutdown and BOOT-wake setup. Any error therefore
left an awake, draining MCU behind a black screen that looked successfully off.
The hardened ordering keeps the display visible until codec shutdown, the
200 ms settle and BOOT-wake arming succeed, then applies the display/output
holds immediately before deep sleep. The host regression covers success, both
codec failures, wake failure and output/display failure. The pinned the build host
gated build produced app SHA-256
`8be5968b4cd3e27ceae3d5803eb16d47e3c9b72f0e2f671fb8889db01ecb7bb1` and
ELF SHA-256
`09076de3cac53bed62209b44b340e5cbc5b32296881d528aad32a90b62823d90`;
it has not been flashed while the unplugged acceptance interval is in progress.

## Per-chip power sweeps (measured)

The per-chip sweep finally ran on the fixed firmware (2026-11-03, `2026-11-03-mote-gauge-power-sweep5.csv`, 12 samples per step, all asleep on battery, cumulative): capture as built 162 mA (Wi-Fi associated most of the step), IMU off 154 mA (Wi-Fi also dropped, so the 8 mA is not all IMU), SD writes paused with the mic still running 142 mA, the upstream Live rest state 39 mA, and capture again with the CPU at 80 MHz and light sleep allowed 145 mA. Plain capture with the low-power CPU allowed measured a steady 155 mA on a separate run. So SD writes cost about 12 mA, the IMU and Wi-Fi a few each, and about 100 mA goes to keeping the audio path awake at all: both codecs powered, I2S running, the capture and AEC tasks scheduled, and the CPU held awake to move samples. Even the 39 mA rest state is above the 31 mA a 16 h day needs on the 500 mAh cell.

Sweep 6 split that 100 mA by chip (2026-11-03, `2026-11-03-mote-gauge-power-sweep6.csv`, boot 2c93b667, 12 samples per step, asleep on battery, cumulative). Capture as built drew 160 mA. Powering down ES7210 MIC2/3/4 took it to 133 mA, though Wi-Fi also dropped off in that step, so roughly 20-25 mA of the 27 is the three unused mic channels. Suspending the ES8311 and the speaker amp brought it to about 98 mA, so the playback side costs about 35 mA while doing nothing. Turning off the whole ES7210 (the operator's question) took it to about 79 mA, so MIC1 on its own costs about 19 mA. Adding the 80 MHz CPU with light sleep allowed saved another 9 mA (70 mA), and the Live rest state read 38 mA. On USB with `>codec.lp` (MIC1 only, ES8311 off) the recording keeps writing at the full 16 kHz rate and `>peak` shows the same live noise floor as before (about 34), not zero, so MIC1 survives the cut; a loud-sound check is still owed.

So the slim capture path is clear: MIC1 only, ES8311 and amp off while recording, low CPU clock. That should land near 88-90 mA. What remains is about 40 mA for I2S, sample moving and SD writes above the 38 mA rest, plus MIC1's 19 mA. Bigger I2S DMA buffers and fewer, larger SD writes were the candidates for that 40 mA; the next section explains why they were not built. The operator then chose stereo, so the shipped path keeps MIC2 powered too.

## Slim stereo capture (built and measured)

The operator set the quality floor on 2026-11-03: raw stereo MIC1+MIC2 at 16 kHz is the baseline that must never degrade, push-to-talk to Echo must keep working when Wi-Fi is up, a charger is usually on hand, and he wants a warning at 10% battery. Build sseed-presence 55dbb20 does that. The recorder taps raw TDM in the AEC feed task and writes `/sdcard/S#####.RAW` (interleaved s16le, left MIC1, right MIC2, 64000 B/s, 30 min files), so the file is never the echo-cancelled stream even while a reply plays; older `C#####.RAW` files are the earlier mono format. While nothing plays in Capture, the ES7210 MIC3/MIC4 channels and the ES8311 with its amp are powered down. Any speaker write wakes them first: the ES8311 registers come back from a snapshot in the driver's start order, the amp comes on, and the writer waits 150 ms, because the amp measured quiet 50 ms after its enable and full at 100 ms. It re-slims after 3 s without speaker output. The low-battery alert is three falling chirps at 10% and again at 5%, and the face label reads LOW BATTERY.

Sweep 7 (`2026-11-03-mote-gauge-power-sweep7.csv`, boot f1275027, asleep on battery) measured stereo capture at 155 mA with slim off and 95 mA with slim on, and the slim state then held 94 mA for another 17 minutes, with the 24-minute unplug recorded as one gap-free file and no reset. That is about 5 h on the 500 mAh cell and roughly 8.5-10.5 h on the 800-1000 mAh that fits. Build 2d730b2 then capped the CPU at 80 MHz while Capture records asleep, as a patch to the upstream PM policy in `muse_input.c` (set_cpu_low and update_power). Sweep 8 (`2026-11-03-mote-gauge-power-sweep8.csv`, boot d673c149) measured 100 mA uncapped (with Wi-Fi associated for most of that step, so a few mA of it is Wi-Fi) and 87 mA capped, holding 87 mA after the sweep; against sweep 7's 95 mA Wi-Fi-free figure the cap saves about 8 mA. Slim stereo capture is now 87 mA: about 5.7 h on the 500 mAh cell and roughly 9-11.5 h on the 800-1000 mAh that fits. Larger I2S and SD batches are not worth building: both buffers must come from DMA-capable internal RAM, which already bottoms out near 11 KB free, light sleep stays blocked while I2S runs whatever the batch size, and SD power is mostly the card's active time rather than its transaction count, so the gain would be a few mA at real crash risk. Still open: and the low-battery chirp cannot sound in the Live rest state because the codecs are closed there.

## Receiving side

Echo needs nothing for batched capture; only PTT reaches it. The nightly receiver is a plain resumable file drop on the LAN (for example, chunked HTTP PUT with offsets, or rsync over a dedicated account) that runs when the Mote is on USB power at night. Retention and access for that store are the operator's decisions.

## Lean

With a charger on hand, the slim stereo path at 87 mA is usable now: about 5.7 h per charge on the current cell, roughly 9-11.5 h on the largest cell the case fits, and the 10% warning covers the handoff to the charger. The firmware side is done short of a lower-power mic front end; the remaining lever is the battery. Getting a full 16 h day without charging would still need about 1500 mAh or a lower-power mic front end.
