"""B5 listener: reads 4-channel S32_LE 48kHz PCM from the device streamer,
downmixes to mono, decimates 48kHz -> 16kHz, converts S32 -> S16, publishes
20 ms chunks (640 bytes) to MQTT for Echo's mqtt_audio_source adapter.

Runs on the operator's laptop, upstream stdin comes over TCP from the device's
dev_stream_b5.sh (arecord -D hw:0,0 -c 4 -f S32_LE -r 48000).

Frame math:
  wire in : 48000 samples/s * 4 ch * 4 bytes = 768000 bytes/sec
  60ms wire block = 46080 bytes = 2880 4-channel samples
  after downmix + decimate 48k->16k = 960 mono S32 samples
  after S32 -> S16 = 1920 bytes -> 3 publish chunks of 640 bytes each

Uses numpy for the resample math (arrays are small so this is well under
1% CPU on any modern laptop). Falls back to a pure-python decimation if
numpy isn't installed (~3x slower but still real-time).
"""
import os
import socket
import struct
import sys
import time

import paho.mqtt.client as mqtt

try:
    import numpy as np
    HAVE_NUMPY = True
except ImportError:
    HAVE_NUMPY = False

BROKER_HOST = os.environ.get("MIC_BROKER_HOST", "198.51.100.49")
BROKER_PORT = int(os.environ.get("MIC_BROKER_PORT", "1883"))
TOPIC = os.environ.get("MIC_TOPIC", "echo/input/raw_pcm/carthing")
LISTEN_HOST = os.environ.get("MIC_LISTEN_HOST", "0.0.0.0")
LISTEN_PORT = int(os.environ.get("MIC_LISTEN_PORT", "9999"))
CHANNELS_IN = int(os.environ.get("MIC_CHANNELS", "4"))
RATE_IN = int(os.environ.get("MIC_RATE_IN", "48000"))
RATE_OUT = int(os.environ.get("MIC_RATE_OUT", "16000"))
DECIMATE = RATE_IN // RATE_OUT  # must be exact (3 for 48k->16k)
assert RATE_IN % RATE_OUT == 0, "sample rate ratio must be an integer"
BYTES_PER_SAMPLE_IN = 4  # S32_LE
BYTES_PER_SAMPLE_OUT = 2  # S16_LE
CHUNK_OUT_SAMPLES = 320  # 20ms at 16kHz
CHUNK_OUT_BYTES = CHUNK_OUT_SAMPLES * BYTES_PER_SAMPLE_OUT  # 640
# read 60ms of 4-channel S32 at a time (matches CHUNK_OUT_SAMPLES * 3 mono
# samples = 960 mono samples -> 3 publish chunks per read)
READ_MULTIPLIER = 3
READ_MONO_SAMPLES = CHUNK_OUT_SAMPLES * DECIMATE * READ_MULTIPLIER
READ_WIRE_BYTES = READ_MONO_SAMPLES * CHANNELS_IN * BYTES_PER_SAMPLE_IN

LOG_EVERY = 250  # ~5s at 50 fps

print(
    f"listen_and_publish(b5): listen=tcp://{LISTEN_HOST}:{LISTEN_PORT}  "
    f"broker={BROKER_HOST}:{BROKER_PORT}  topic={TOPIC}  "
    f"in={CHANNELS_IN}ch S32_LE {RATE_IN}Hz  out=1ch S16_LE {RATE_OUT}Hz  numpy={HAVE_NUMPY}",
    file=sys.stderr,
    flush=True,
)


def resample_np(wire: bytes) -> bytes:
    """Downmix (mean across CHANNELS_IN) + decimate DECIMATE:1 + S32->S16.
    Returns raw i16-LE bytes. Uses numpy for the math."""
    a = np.frombuffer(wire, dtype=np.int32).reshape(-1, CHANNELS_IN)
    mono32 = a.mean(axis=1, dtype=np.int64)  # avoid overflow during mean
    # decimate (no low-pass -- adequate for a demo, could add a scipy filter)
    decimated = mono32[::DECIMATE]
    # S32 -> S16: right-shift by 16 (top 16 bits carry the significant range)
    s16 = np.clip(decimated >> 16, -32768, 32767).astype(np.int16)
    return s16.tobytes()


def resample_py(wire: bytes) -> bytes:
    """Same math without numpy. About 3x slower but portable."""
    n_frames = len(wire) // (CHANNELS_IN * BYTES_PER_SAMPLE_IN)
    samples = struct.unpack(f"<{n_frames * CHANNELS_IN}i", wire)
    mono = []
    for i in range(n_frames):
        s = 0
        base = i * CHANNELS_IN
        for c in range(CHANNELS_IN):
            s += samples[base + c]
        mono.append(s // CHANNELS_IN)
    # decimate
    decimated = mono[::DECIMATE]
    # S32 -> S16
    out = []
    for v in decimated:
        w = v >> 16
        if w > 32767:
            w = 32767
        elif w < -32768:
            w = -32768
        out.append(w)
    return struct.pack(f"<{len(out)}h", *out)


resample = resample_np if HAVE_NUMPY else resample_py

try:
    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id="carthing-mic-relay")
except AttributeError:
    client = mqtt.Client(client_id="carthing-mic-relay")
client.connect(BROKER_HOST, BROKER_PORT, keepalive=60)
client.loop_start()

srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind((LISTEN_HOST, LISTEN_PORT))
srv.listen(1)
print(f"listen_and_publish(b5): awaiting device connect...", file=sys.stderr, flush=True)

try:
    while True:
        conn, addr = srv.accept()
        print(f"listen_and_publish(b5): device connected {addr}", file=sys.stderr, flush=True)
        published_chunks = 0
        started = time.monotonic()
        residue = b""
        try:
            while True:
                buf = residue
                while len(buf) < READ_WIRE_BYTES:
                    data = conn.recv(READ_WIRE_BYTES - len(buf))
                    if not data:
                        break
                    buf += data
                if len(buf) < READ_WIRE_BYTES:
                    print(
                        f"listen_and_publish(b5): peer closed after {published_chunks} chunks",
                        file=sys.stderr,
                        flush=True,
                    )
                    break
                # process an exact-aligned block; extra bytes stay for next round
                aligned = (len(buf) // (CHANNELS_IN * BYTES_PER_SAMPLE_IN)) * (
                    CHANNELS_IN * BYTES_PER_SAMPLE_IN
                )
                block = buf[:aligned]
                residue = buf[aligned:]
                mono16 = resample(block)
                # publish 640-byte chunks
                for offset in range(0, len(mono16), CHUNK_OUT_BYTES):
                    chunk = mono16[offset : offset + CHUNK_OUT_BYTES]
                    if len(chunk) == CHUNK_OUT_BYTES:
                        client.publish(TOPIC, payload=chunk, qos=0)
                        published_chunks += 1
                if published_chunks % LOG_EVERY == 0 and published_chunks:
                    elapsed = time.monotonic() - started
                    # sample the input peak from the last block for the log
                    if HAVE_NUMPY:
                        a = np.frombuffer(block, dtype=np.int32).reshape(-1, CHANNELS_IN)
                        peak_in = int(np.abs(a).max())
                    else:
                        peak_in = max(abs(v) for v in struct.unpack(f"<{len(block)//4}i", block[:min(len(block), 4096)]))
                    print(
                        f"listen_and_publish(b5): {published_chunks} chunks in {elapsed:.1f}s, "
                        f"avg_fps={published_chunks/elapsed:.1f}, raw_peak_S32={peak_in}",
                        file=sys.stderr,
                        flush=True,
                    )
        finally:
            conn.close()
        print(
            f"listen_and_publish(b5): session ended ({published_chunks} chunks); awaiting next connect...",
            file=sys.stderr,
            flush=True,
        )
except KeyboardInterrupt:
    print("listen_and_publish(b5): interrupted", file=sys.stderr, flush=True)
finally:
    client.loop_stop()
    client.disconnect()
    srv.close()
