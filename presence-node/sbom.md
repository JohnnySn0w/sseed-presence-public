# presence-node SBOM (draft, 2026-10-05)

This is the software bill of materials for the presence node's three layers: device firmware, the phone bridge, and the host side. Versions are pinned at bring-up (for firmware, the nRF Connect SDK release in use); until then the version column records the intended line. Licenses are those of the upstream projects as generally published. Re-verify each one against the exact pinned release before any distribution. A CycloneDX JSON export can be generated once versions are pinned.

## Device firmware (nRF54L15)

| Component | Version | Supplier | License | Role | Form |
| --- | --- | --- | --- | --- | --- |
| nRF Connect SDK | v3.x (pin at bring-up) | Nordic | LicenseRef-Nordic-5-Clause + Apache-2.0 | Base SDK, board support, nPM1300 and sensor glue | source |
| Zephyr RTOS | as bundled with NCS | Zephyr Project | Apache-2.0 | RTOS, drivers (in-tree vcnl4040, lis2dw12), PDM/I2S, BLE host | source |
| SoftDevice Controller | as bundled with NCS | Nordic | LicenseRef-Nordic-5-Clause | BLE link layer, BLE 6.0 and Channel Sounding | binary |
| nRF Connect SDK Channel Sounding / ranging library | as bundled with NCS | Nordic | LicenseRef-Nordic-5-Clause | Distance estimation from CS procedures | source/binary per NCS release |
| nrfx | as bundled with NCS | Nordic | BSD-3-Clause | Peripheral HAL (PDM, I2S) | source |
| MCUboot | as bundled with NCS | MCUboot project | Apache-2.0 | Bootloader, signed images, OTA swap | source |
| liblc3 | latest release | Google | Apache-2.0 | LC3 speech codec (uplink and downlink); Opus is the alternative | source |
| Opus (alternative codec) | 1.5.x | Xiph.Org | BSD-3-Clause | Speech codec if LC3 is not used | source |
| WebRTC VAD (extracted) | pin at bring-up | WebRTC project | BSD-3-Clause | Voice activity detection after the mic's hardware AAD | source |
| SpeexDSP | 1.2.x | Xiph.Org | BSD-3-Clause | Echo cancellation and preprocessing, if full-duplex is needed | source |
| TensorFlow Lite Micro + CMSIS-NN | pin at bring-up | Google / Arm | Apache-2.0 | Wake-word or addressed-speech model (stretch) | source |
| Wake-word model | TBD | ours or Edge Impulse | TBD | Keyword spotting; licensing depends on how it is trained | model blob |
| presence-node app | ours | SSEED | TBD (repo license) | Audio pipeline, GATT voice service, sensors, power policy | source |

## Phone bridge (preferred backhaul)

| Component | Version | Supplier | License | Role |
| --- | --- | --- | --- | --- |
| Nordic Android BLE Library | 2.x | Nordic | BSD-3-Clause | GATT client, connection management |
| liblc3 or Opus decoder/encoder | as above | Google / Xiph.Org | Apache-2.0 / BSD-3-Clause | Transcode between the BLE link and the network |
| Bridge service app | ours | SSEED | TBD | Relays node audio and events to SSEED; background service |

## Host side (SSEED)

| Component | Version | Supplier | License | Role |
| --- | --- | --- | --- | --- |
| STT: faster-whisper or whisper.cpp | pin at bring-up | SYSTRAN / ggml | MIT | Speech to text on 16 kHz mono |
| TTS: Piper (local option) | pin at bring-up | Piper project | MIT; voice models carry their own licenses | Local speech synthesis to cut cloud-TTS cost |
| Cloud TTS (alternative) | n/a | TBD | commercial terms | Higher-quality voice when cost allows |
| Bridge persona service | ours | SSEED | TBD | Turns transcripts into persona responses and earcons |

## Notes

Nordic's 5-Clause license allows use only with Nordic hardware. That fits this design, but it makes the firmware non-portable to other silicon. The binary components (the SoftDevice Controller, and parts of the Channel Sounding stack depending on the NCS release) cannot be audited at source level and should be pinned by hash. Model weights (the wake word, STT and TTS voices) are SBOM entries too; their licenses vary and must be checked per model before redistribution.
