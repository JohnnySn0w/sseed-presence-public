#!/usr/bin/env python3
"""Small MQTT 3.1.1 bench for the Mote/Echo full-duplex hardware test.

This is deliberately not a production broker.  It accepts one Mote, records
its QoS-1 16 kHz PCM frames, sends a supplied synthesized-voice WAV through
Echo's tts_raw envelope, and emits tts.killed when near-end speech arrives.
"""

from __future__ import annotations

import argparse
import base64
import json
import signal
import socket
import struct
import time
import wave
from pathlib import Path


UPLINK = "echo/input/raw_pcm"
TTS_RAW = "echo/home/tap/tts_raw"
TTS_EVENT = "echo/home/tap/tts"
TAP = "echo/debug/mote/afe"  # CONFIG_MUSE_SSEED_DEBUG_TAP bench images only
TAP_FLAGS = (("vad", 0x01), ("playing", 0x02), ("hold", 0x04), ("would_send", 0x08))
PLAY_NOW = False
STOP_NOW = False


def request_playback(_signum: int, _frame: object) -> None:
    global PLAY_NOW
    PLAY_NOW = True


def request_stop(_signum: int, _frame: object) -> None:
    global STOP_NOW
    STOP_NOW = True


def encode_remaining_length(length: int) -> bytes:
    out = bytearray()
    while True:
        digit = length % 128
        length //= 128
        if length:
            digit |= 0x80
        out.append(digit)
        if not length:
            return bytes(out)


def mqtt_packet(kind_flags: int, body: bytes) -> bytes:
    return bytes([kind_flags]) + encode_remaining_length(len(body)) + body


def mqtt_publish(topic: str, payload: bytes) -> bytes:
    topic_bytes = topic.encode()
    body = struct.pack("!H", len(topic_bytes)) + topic_bytes + payload
    return mqtt_packet(0x30, body)


def read_packet(conn: socket.socket) -> tuple[int, bytes]:
    first = conn.recv(1)
    if not first:
        raise EOFError
    multiplier = 1
    remaining = 0
    for _ in range(4):
        while True:
            try:
                raw = conn.recv(1)
                break
            except socket.timeout:
                continue
        if not raw:
            raise EOFError
        digit = raw[0]
        remaining += (digit & 0x7F) * multiplier
        if not digit & 0x80:
            break
        multiplier *= 128
    else:
        raise ValueError("invalid MQTT remaining length")
    body = bytearray()
    while len(body) < remaining:
        try:
            chunk = conn.recv(remaining - len(body))
        except socket.timeout:
            continue
        if not chunk:
            raise EOFError
        body.extend(chunk)
    return first[0], bytes(body)


def parse_utf8(body: bytes, offset: int) -> tuple[str, int]:
    if offset + 2 > len(body):
        raise ValueError("truncated MQTT string")
    length = struct.unpack_from("!H", body, offset)[0]
    offset += 2
    end = offset + length
    if end > len(body):
        raise ValueError("truncated MQTT string")
    return body[offset:end].decode(), end


def read_wav(path: Path) -> bytes:
    with wave.open(str(path), "rb") as wav:
        if (wav.getnchannels(), wav.getsampwidth(), wav.getframerate()) != (1, 2, 16000):
            raise ValueError("WAV must be 16 kHz, mono, signed 16-bit PCM")
        return wav.readframes(wav.getnframes())


def tts_messages(pcm: bytes) -> list[bytes]:
    correlation = "mote-bench-voice"
    messages = []
    chunk_bytes = 6400  # 200 ms, matching Echo's current renderer contract.
    for index, start in enumerate(range(0, len(pcm), chunk_bytes)):
        chunk = pcm[start : start + chunk_bytes]
        frames = len(chunk) // 2
        envelope = {
            "correlation_id": correlation,
            "capture_context_id": "home",
            "data": {
                "voice": "bench",
                "sample_rate": 16000,
                "sample_count": frames,
                "chunk_index": index,
                "start_sample": start // 2,
                "is_final": start + len(chunk) >= len(pcm),
                "pcm": base64.b64encode(chunk).decode(),
            },
        }
        messages.append(json.dumps(envelope, separators=(",", ":")).encode())
    return messages


def save_capture(path: Path, pcm: bytearray) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(path), "wb") as wav:
        wav.setnchannels(1)
        wav.setsampwidth(2)
        wav.setframerate(16000)
        wav.writeframes(pcm)


def run(args: argparse.Namespace) -> int:
    global PLAY_NOW, STOP_NOW
    PLAY_NOW = False
    STOP_NOW = False
    signal.signal(signal.SIGUSR1, request_playback)
    signal.signal(signal.SIGTERM, request_stop)
    signal.signal(signal.SIGINT, request_stop)
    speech = read_wav(args.wav)
    outgoing = tts_messages(speech)
    captured = bytearray()
    frames = 0
    peak = 0
    preplay_peak = 0
    playback_echo_peak = 0
    threshold_announced = False
    subscribed: set[str] = set()
    played_at: float | None = None
    killed_at: float | None = None
    next_tts_chunk = 0
    tap_rows: list[str] = []
    tap_lost = 0
    tap_last_seq: int | None = None
    next_tts_at: float | None = None

    with socket.socket() as listener:
        listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        listener.bind((args.listen, args.port))
        listener.listen(1)
        print(f"listening on {args.listen}:{args.port}; WAV={len(speech) / 32000:.2f}s", flush=True)
        conn, address = listener.accept()
        print(f"Mote connected from {address[0]}:{address[1]}", flush=True)
        with conn:
            conn.settimeout(0.1)
            connected_at = time.monotonic()
            deadline = connected_at + args.duration
            while time.monotonic() < deadline and not STOP_NOW:
                now = time.monotonic()
                if played_at is None and TTS_RAW in subscribed and TTS_EVENT in subscribed:
                    if PLAY_NOW or now - connected_at >= args.play_after:
                        started = json.dumps({
                            "type": "tts.started",
                            "correlation_id": "mote-bench-voice",
                        }, separators=(",", ":")).encode()
                        conn.sendall(mqtt_publish(TTS_EVENT, started))
                        played_at = time.monotonic()
                        for message in outgoing[:args.lead_chunks]:
                            conn.sendall(mqtt_publish(TTS_RAW, message))
                            next_tts_chunk += 1
                        next_tts_at = played_at + args.chunk_interval
                        PLAY_NOW = False
                        print(
                            "sent synthesized speech; wait for the calibration window, then talk "
                            f"(lead={next_tts_chunk * 200}ms, "
                            f"guard={args.kill_guard:.2f}s)",
                            flush=True,
                        )
                if (played_at is not None and killed_at is None and
                        next_tts_at is not None and next_tts_chunk < len(outgoing) and
                        now >= next_tts_at):
                    conn.sendall(mqtt_publish(TTS_RAW, outgoing[next_tts_chunk]))
                    next_tts_chunk += 1
                    next_tts_at += args.chunk_interval
                try:
                    header, body = read_packet(conn)
                except socket.timeout:
                    continue
                except EOFError:
                    print("Mote disconnected", flush=True)
                    break

                packet_type = header >> 4
                if packet_type == 1:  # CONNECT
                    conn.sendall(b"\x20\x02\x00\x00")
                elif packet_type == 8:  # SUBSCRIBE
                    if len(body) < 2:
                        raise ValueError("truncated SUBSCRIBE")
                    packet_id = body[:2]
                    offset = 2
                    grants = bytearray()
                    while offset < len(body):
                        topic, offset = parse_utf8(body, offset)
                        if offset >= len(body):
                            raise ValueError("truncated subscription QoS")
                        requested_qos = body[offset]
                        offset += 1
                        subscribed.add(topic)
                        grants.append(min(requested_qos, 1))
                    conn.sendall(mqtt_packet(0x90, packet_id + bytes(grants)))
                    print(f"subscriptions: {', '.join(sorted(subscribed))}", flush=True)
                elif packet_type == 3:  # PUBLISH
                    topic, offset = parse_utf8(body, 0)
                    qos = (header >> 1) & 0x03
                    packet_id = b""
                    if qos:
                        if offset + 2 > len(body):
                            raise ValueError("truncated PUBLISH packet id")
                        packet_id = body[offset : offset + 2]
                        offset += 2
                    payload = body[offset:]
                    if qos == 1:
                        conn.sendall(mqtt_packet(0x40, packet_id))
                    if topic == TAP and len(payload) == 644 and payload[0] == 0xA5:
                        seq = payload[2] | payload[3] << 8
                        if tap_last_seq is not None:
                            delta = (seq - tap_last_seq) & 0xFFFF
                            if delta == 0 or delta > 0x8000:
                                continue  # QoS1 redelivery from the previous session
                            tap_lost += delta - 1
                        tap_last_seq = seq
                        since = "" if played_at is None else f"{now - played_at:.3f}"
                        bits = ",".join(str(int(bool(payload[1] & m))) for _, m in TAP_FLAGS)
                        tap_rows.append(f"{seq},{len(captured) // 640},{since},{bits}")
                        captured.extend(payload[4:])
                    elif topic == UPLINK:
                        frames += 1
                        captured.extend(payload)
                        frame_peak = 0
                        if len(payload) >= 2:
                            even_payload = payload[: len(payload) & ~1]
                            samples = struct.unpack(f"<{len(even_payload) // 2}h", even_payload)
                            frame_peak = max(abs(sample) for sample in samples)
                            peak = max(peak, frame_peak)
                            if played_at is None:
                                preplay_peak = max(preplay_peak, frame_peak)
                            elif killed_at is None and now - played_at < args.kill_guard:
                                playback_echo_peak = max(playback_echo_peak, frame_peak)
                        if frames == 1 or frames % 25 == 0:
                            since = ("" if played_at is None
                                     else f" t_since_started={now - played_at:.2f}s")
                            print(f"uplink frames={frames} bytes={len(captured)} peak={peak}{since}",
                                  flush=True)
                        barge_threshold = max(
                            args.kill_peak,
                            int(preplay_peak * 1.5),
                            int(playback_echo_peak * 1.35),
                        )
                        if (played_at is not None and not threshold_announced and
                                now - played_at >= args.kill_guard):
                            print(
                                f"barge detector armed: echo_peak={playback_echo_peak} "
                                f"threshold={barge_threshold}",
                                flush=True,
                            )
                            threshold_announced = True
                        if (played_at is not None and killed_at is None and
                                now - played_at >= args.kill_guard and
                                (args.kill_on_uplink or frame_peak >= barge_threshold)):
                            killed = json.dumps({
                                "type": "tts.killed",
                                "correlation_id": "mote-bench-voice",
                                "reason": "barge_in",
                            }, separators=(",", ":")).encode()
                            conn.sendall(mqtt_publish(TTS_EVENT, killed))
                            killed_at = time.monotonic()
                            print(f"sent tts.killed after uplink frame {frames}", flush=True)
                elif packet_type == 12:  # PINGREQ
                    conn.sendall(b"\xd0\x00")
                elif packet_type == 14:  # DISCONNECT
                    break

    save_capture(args.capture, captured)
    if tap_rows:
        header = "seq,chunk,t_since_started," + ",".join(name for name, _ in TAP_FLAGS)
        args.capture.with_suffix(".csv").write_text(header + "\n" + "\n".join(tap_rows) + "\n")
        print(f"tap chunks={len(tap_rows)} lost={tap_lost} "
              f"vad={sum(r.split(',')[3] == '1' for r in tap_rows)} "
              f"would_send={sum(r.split(',')[6] == '1' for r in tap_rows)}", flush=True)
    print(
        f"capture={args.capture} frames={frames} duration={len(captured) / 32000:.2f}s "
        f"peak={peak} killed={'yes' if killed_at is not None else 'no'}",
        flush=True,
    )
    return 0 if played_at is not None and (frames > 0 or tap_rows) else 2


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--wav", type=Path, required=True, help="16 kHz mono s16 WAV to play")
    parser.add_argument("--capture", type=Path, default=Path("mote-uplink.wav"))
    parser.add_argument("--listen", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=1883)
    parser.add_argument("--duration", type=float, default=90.0)
    parser.add_argument("--play-after", type=float, default=2.0,
                        help="automatic playback delay; SIGUSR1 plays immediately")
    parser.add_argument("--chunk-interval", type=float, default=0.2,
                        help="seconds between 200 ms TTS chunks after the lead buffer")
    parser.add_argument("--lead-chunks", type=int, default=3,
                        help="TTS chunks sent immediately to seed the playback buffer")
    parser.add_argument("--kill-guard", type=float, default=0.6,
                        help="minimum playback seconds before uplink may trigger tts.killed")
    parser.add_argument("--kill-peak", type=int, default=600,
                        help="minimum uplink absolute sample peak for barge-in")
    parser.add_argument("--kill-on-uplink", action="store_true",
                        help="treat any VAD-gated uplink during playback as barge-in")
    return run(parser.parse_args())


if __name__ == "__main__":
    raise SystemExit(main())
