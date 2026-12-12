# Mote avatar, front-page settings and recovery (2026-11-12)

**Status: built, flashed and verified on 2026-11-12.** Firmware commit `6fcd71f` is installed on Mote MAC `00:00:5E:00:53:f4`. Its runtime name is `Mote-XXXXXX`. This record supersedes the earlier CC0 sprite investigation; the filename is retained for existing links.

## Current implementation

The [original procedural avatar](../firmware/muse-185b/mote_pixel.c) has an off-white body, mint crosshair eyes, a one-pixel outline, three-pixel cheeks, a tapered forehead shine and a flat resting base. It covers boot, idle, listening, thinking, speaking, error, off and tap reactions. Four silhouettes provide compression, takeoff and landing for boot and idle hops, with secondary tuft motion. The underside uses two shading bands.

The 1.85B build selects `avatar/mote_pixel.c` through the overlay, preserving the SDK renderer interface and original Muse source. A transparent sprite and separate five-row violet dithered shadow compose over the background. The resting shadow half-width is 27 grid pixels and stays grounded during hops. Gadget ID, sprite and shadow are 20 display pixels below the original layout; status and activity are five pixels lower.

Swipe left to **Settings → General** for six saved visibility switches: battery/charging text, Wi-Fi indicator, Bluetooth indicator, activity label, gadget ID and captions. These control presentation. The separate Wi-Fi and Bluetooth pages control radio functionality. Visibility is stored in the NVS `face_hidden` mask.

The visible name is `Mote-XXXXXX`, using the last three Wi-Fi MAC bytes as uppercase hex. Backend identity remains unchanged. Captions can show transcript/reply text supplied by the original Muse integration. The current Echo/SSEED audio path does not supply reply text, so turning captions on does not generate subtitles.

## Bluetooth boot-loop diagnosis and final fix

After the settings changes, the device boot-looped with the separate phone-setup Bluetooth setting persisted as on. The Bluetooth controller failed its allocation with roughly 5 KB of internal RAM free. Startup ignored `nimble_port_init()` failure and proceeded into GATT initialization, dereferencing an uninitialized pointer. The decoded trace was `ble_gatts_count_cfg → ble_svc_gap_init → ble_server_start → start_ble_setup_server_if_needed → app_ble_companion_set → keeper_task`. The initial boot-path exclusion did not cover the keeper task replaying saved settings.

Rolling back to `9b44520`, before General settings, reproduced the crash with the same NVS. Commit `c97c58c` first gated the keeper path and hid the unavailable Bluetooth page. Commit `93ffc88` supersedes that interim approach:

- Central `ble_server_start` policy rejects phone setup in SSEED voice mode for every caller.
- Supported modes check mutex allocation, NimBLE initialization, GATT registration, GAP naming and host-task creation before declaring startup successful.
- Failed later stages deinitialize the stack; cleanup failure blocks retry. Concurrent starts are rejected, and retries reuse allocated mutexes.
- Callers use actual server state and only advance setup after successful startup. Advertising requires a device name.
- **Settings → Bluetooth** is restored and shows **Unavailable** in SSEED voice mode, with an explanation. General still controls indicator visibility separately.

All recovery flashes preserved NVS.

## Validation and installed image

Host checks covered all eight avatar modes, the seven-pixel hop, independent sprite/shadow compositing across all 18 hop steps, and all six visibility settings with simulated NVS. An extracted startup-function harness exercised both BLE policy variants, initialization, service-registration, task-allocation and cleanup failures, plus successful retry without reallocating mutexes.

the build host built the final gated image using the [canonical build flow](../docs/esp32-buildflow.md). App SHA-256 is `0f76eef6662bf9c7ce3560eed5fac9bdd81a8738ae056df982ce2a3da733aa36`. All seven transferred package files matched their source hashes, and esptool verified all five flash writes on COM3. Runtime status confirmed `Mote-XXXXXX`, with no crash or reset during a 17-second observation and a successful subsequent status response. The earlier failure cycled in roughly 3.3 seconds.

Local artifacts are under `scratch/esp-build/muse-185b/avatar-6fcd71f/`. Host previews and probes are under `scratch/mote-blob-preview/`. Keep firmware packages, factory backups and diagnostic logs available for recovery; raw logs may contain private network details.

## Remaining checks

- Review the final layout, tuft motion and shadow on the physical display. The operator confirmed the original avatar flash worked; later visual changes still need hands-on acceptance.
- Exercise all six General switches through the touchscreen and confirm persistence after reboot. Host behavior is checked, but physical tap-through is not recorded.
- Phone pairing on BLE-enabled firmware variants has not been hardware-tested.
- Echo reply captions would require a separate text integration and playback synchronization; that work is not implemented.

Use `>face=<mode>` for pose checks and `>fps=on` / `>fps=off` for redraw measurements. Preview GIFs include `mote-boot-shadow-layer.gif` and `mote-happy-shadow-layer.gif` under `scratch/mote-blob-preview/`.

## Archived sprite research

The original candidate was [Xylo by megupets](https://opengameart.org/content/xylo), offered under CC0. It was superseded by the original procedural Mote character. The download, conversion and face-mapping plan is retired; earlier versions of this note remain in Git history. No Xylo assets are used by the shipped avatar.
