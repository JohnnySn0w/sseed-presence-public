# Voice track: H01 A2DP feasibility + synth-voice pipeline

Date: 2026-09-29. Author: Agent_b (acct_research). Arc: sseed-presence badge presence PoC, step 3 (voice for the bridge persona). The operator: "work on audio for right now".

## Feasibility: CONFIRMED, no CFW needed for basic voice

The H01 stock firmware has classic-BT audio in the box (see `notes/2026-09-29-h01-firmware-architecture.md`):
- `JL_A2DP` music sink (`a2dp_dec` / `a2dp_tx`) -- the profile we want for streaming synthesized voice.
- `audio_dac`, `pc_spk` / `Vol_Pcspk`, `Spk test` -- a real DAC + speaker.
- Also `JL_HFP` (call audio) and `JL_SPP`, but A2DP is the right profile for media/voice playback.

So voice does NOT need the CFW: pair the badge as a classic-BT A2DP sink and stream audio to it. (The display/emote track is BLE; audio is a separate classic-BT track, as the handoff framed it.)

## Output-only: speaker yes, mic NO (the operator asked)

The box spec (`inventory/ebadge-zrun-h01-30/box-back-specs-h01.jpg`) lists a **built-in speaker**
and "camera control" (a phone-shutter trigger, not an onboard camera/mic) but **no microphone**.
The firmware's `JL_HFP` / `JL_REC` / `msbc` / `recorder` strings are JieLi SDK defaults with no
mic-pin/bias hardware config behind them. Concordant conclusion: the H01 is **voice-OUT only**.
It can SPEAK the bridge persona (A2DP -> speaker) but cannot capture audio. Voice INPUT for the
bridge needs a different device (Carthing mic, ReSpeaker, or the laptop).

## Pipeline built (autonomous half done)

- `tools/voice/speak.ps1` -- SAPI text->WAV->play. Selectable voice, rate; `-NoPlay` for headless validation. Validated: "Agent_b here. Bridge online, watching the desk." (David) -> 202858-byte WAV, no errors.
- `tools/voice/audio_probe.ps1` -- enumerates SAPI voices, default-output switch tooling, and BT audio endpoints.
- Laptop SAPI voices: Microsoft David (en-US male), Zira (en-US female), Haruka (ja-JP female). David/Zira fit a bridge persona.

## Remaining gate: pairing (needs the operator, ~2 clicks)

- The badge is NOT paired to the laptop as a classic-BT audio device (probe: only "an earbuds device" among BT audio endpoints; no H01). A2DP needs a classic-BT pairing, separate from the BLE link the emote push uses.
- No output-routing tool is installed (AudioDeviceCmdlets / nircmd / SoundVolumeView all absent), so selecting the badge as the default output is a Windows sound-UI step for the PoC. A routing helper can automate it later if the PoC warrants.

## A2DP pairing is finicky on this SKU (updated after a live attempt)

Tried to pair with the operator driving. The badge did NOT appear as a Windows audio endpoint
across repeated full BT-stack probes. The operator's insight: the badge's classic-BT is discoverable
only during **a brief pairing-mode window** (short-press the Bluetooth button per the manual),
and the Windows "Add a device" list shows it only inside that window -- my PnP probes kept
sampling outside it. Even paired, A2DP-to-PC may be marginal: the box lists a speaker but NOT
"Bluetooth speaker," so the A2DP sink profile may not be a first-class exposed feature. Net:
A2DP-to-PC is fragile here and not a reliable voice path.

## BETTER PATH (works, no pairing): voice embedded in an AVI, pushed over BLE

The H01 firmware has `avi_play_task` + MP3 / PCM / ADPCM / AAC audio decoders (firmware strings),
so an AVI whose audio track is synthesized speech should play through the speaker when the badge
displays it -- over the SAME BLE channel the emotes use, no A2DP pairing at all.

- Built with ffmpeg on the laptop: `ffmpeg -loop 1 -i <frame>.png -i tts_out.wav -c:v mjpeg
  -q:v 18 -vf scale=368:368 -r 1 -c:a libmp3lame -b:a 32k -shortest -f avi voice_sm.avi`
  -> **59728 B** (26KB MJPG video @1fps + 18KB MP3 audio). The naive version (25fps) was ~290KB;
  the video frames dominate, so keep fps low (1) and the clip short.
- Pushed via `tools/badge/push_avi.py` (raw AVI over `_send_blob(..., extension=EXTENSION_ANIMATED)`,
  bounded + os._exit watchdog). **Uploaded clean: 59728 B, 122 chunks, SESSION_CLOSE status 0x00.**
  KEY: the badge accepts ANIMATED files far above the 14KB still-image cap (58KB went through),
  so audio-length clips fit.
- FIRST ATTEMPT CRASHED THE BADGE. The 58KB AVI (MP3 audio + `yuv444p` MJPG) uploaded clean but
  REBOOTED the badge when loaded -- the firmware's `avi_play_task` choked on the format. Lesson
  (again): RE the accepted format from source BEFORE pushing to hardware. Do NOT re-load that AVI.

### The EXACT accepted AVI format (from ZRun's own converter -- authoritative)

Decompiled ZRun (`com/zijun/zrun/.../video`, on the GPU box) builds the badge push-AVI with this ffmpeg:
```
-vf scale=W:H:force_original_aspect_ratio=disable,setsar=1,fps=24
-c:v mjpeg -q:v 5 -pix_fmt yuvj420p
-c:a pcm_s16le -ar 16000 -ac 1
-f avi
```
So the badge's AVI player wants **video = MJPG, `yuvj420p`** and **audio = PCM s16le, 16 kHz, mono**.
My crash was **MP3 audio + `yuv444p`** -- both wrong. Pushed AVIs DO carry audio; it must be PCM.
PCM is uncompressed (~32 KB/s at 16k mono), so keep clips SHORT; low fps is fine (the badge plays
the e87 lib's low-fps silent slideshows, so fps is not the crash factor -- the audio codec + pixfmt
were). Rebuilt `voice3.avi` = "Agent_b online." at the correct spec (~81 KB); PENDING the operator's go to
push (must confirm the badge recovered from the reboot first).

## RESULT: VOICE-OUT WORKS (2026-09-29, confirmed by the operator)

`voice4.avi` (correct PCM/yuvj420p, "Agent_b.", **57 KB**) uploaded clean (status 0x00) and **the
badge SPOKE it through the speaker** -- voice-out over BLE works with NO pairing. Confirmed facts:
- The PCM/yuvj420p format does NOT crash (the earlier reboots were purely MP3 + yuv444p).
- **Animated size cap ~58-83 KB**: 57 KB OK, 83 KB (`voice3.avi`) got no initial-window-ack
  (refused). PCM is ~32 KB/s so a clip must stay SHORT (~1.5 s of speech max at 16k mono).
- **The badge LOOPS AVIs indefinitely** and there is NO protocol flag to stop it (the e87 lib's
  `send_slideshow(loop=...)` is "Ignored -- the badge loops AVI files natively"). So AVI voice is
  a LOOPING phrase, not one-shot.
- One reboot on FIRST load of voice4 (then stable, audio looping). Hypothesis: the near-empty
  video track (1 fps -> ~1-2 frames) vs ZRun's 24 fps makes the decoder choke on init. Untested
  fix: more frames (match ZRun's fps) traded against the size cap (higher fps balloons the MJPG).

### Control + design model
- To STOP the loop: push a static emote right after -- it replaces the AVI on the display.
- Truly clean single-play needs the CFW to gate playback -> fold into T-4312 (CFW arc).
- Persona voice: `speak.ps1` picks the SAPI voice; pipeline is `text -> speak.ps1 WAV ->
  ffmpeg (PCM/yuvj420p, short) -> push_avi.py`.

## Next
1. Reboot polish: rebuild at higher fps (more frames) within the ~57 KB cap (trim SAPI silence to
   afford it) and re-test whether the load-reboot goes away.
2. Productionize: one-command `say_on_badge` (text -> WAV -> AVI -> push), + an optional
   "push emote to stop" chaser for single-utterance behavior.
3. Integrate with presence: a persona state carries a frame AND an optional spoken line.
