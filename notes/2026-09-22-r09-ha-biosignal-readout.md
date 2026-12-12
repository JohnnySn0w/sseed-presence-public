# R09 biosignal readout via Home Assistant (dm94/colmi-ha) — 2026-09-22

**Purpose.** Read the Colmi R09's biosignals (skin temperature + HRV primary; plus
HR, SpO2, blood pressure, stress, battery) into Home Assistant as entities, for
SSEED to consume. No custom firmware, no phone, no new hardware — it reuses the
ESPHome BLE proxy already deployed under 5 ft from the ring on `boxon`.

Chosen after the 2026-09-22 planning with the operator: he mostly wants the biosignals,
and `boxon` (the hypervisor) already runs a HASS VM whose ESP32 is flashed as an ESPHome
Bluetooth proxy right by the ring. That is exactly the transport this integration
wants.

## The path
Ring (BLE) -> existing ESP32 ESPHome Bluetooth proxy -> HA `bluetooth` integration
(proxy-transparent) -> `dm94/colmi-ha` custom integration -> HA sensor entities ->
SSEED.

- `boxon` = the hypervisor host; HASS is a VM on it; the ESP32 (already an ESPHome BLE
  proxy for that HASS) sits < 5 ft from the ring.
- R09 identity: adv name `R09_XXXX`, MAC `00:00:5E:00:53:02`.

## Prereqs to confirm (in HA)
1. The `bluetooth` integration is enabled.
2. The ESP proxy is in **active** mode (`bluetooth_proxy:` with active connections;
   HA's ready-made proxy firmware is active by default). Active is required to
   connect and GATT-read the ring; passive only relays advertisements.
3. The ring shows up: Settings > Devices & Services > Bluetooth should list
   `R09_XXXX` when it is advertising (wake the ring if it is asleep).

## Install (dm94/colmi-ha)
- HACS (recommended): add `https://github.com/dm94/colmi-ha` as a custom
  repository (category: Integration), install, restart HA.
- Manual: copy `custom_components/colmi_r09` into HA `config/custom_components/`,
  restart.
- Add it: Settings > Devices & Services > Add Integration > Colmi. It auto-detects
  the ring when nearby, or enter the MAC `00:00:5E:00:53:02` if detection fails.

## Entities exposed
battery %, heart rate, SpO2, blood pressure (systolic/diastolic), body temperature,
HRV (ms), stress (0-100). **Temp + HRV are the SSEED ANS signals.**

## Expectations / caveats
- **Slow polling:** ~5-8 min per measurement cycle, default 10 min interval. Do NOT
  set below 5 min (drains the ring). Fine for an ANS trend, not for beat-to-beat.
- **Reported HR/HRV is the on-device number**, which tested poorly vs a Polar H10
  (see `2026-09-14-colmi-ppg-vs-reported-hrv-tip.md`). High-fidelity HRV needs raw
  PPG, which is rate-limited on stock and is a separate CFW/RE question. **Skin
  temperature is the reliable, load-bearing signal.**
- The R09 auto-disconnects when idle; the integration reconnects each poll. Keep the
  ring in the ESP proxy's range.

## Verify
After install, the Colmi device shows entities; first values arrive after a poll
cycle (up to ~10 min). Battery and body temperature are the quickest sanity checks.

## SSEED consumption (follow-on)
Once entities are live, SSEED reads them from HA (HA REST/websocket API, or MQTT via
the HA MQTT bridge), conditioning presence/emote logic on the ANS read (temp + HRV).
Wiring that is a follow-on once the entities exist.
