"""Serial bench for the Mote push-to-talk path (T-5855). Runs inside the build host.

Drives the SSEED PTT path with the console commands >ptt=down / >ptt=up
(SSEED images accept only '>'-prefixed commands; bare keys are ignored), then dumps the T-5856 gauge ring with ">gauge".
Pair it with tools/esp32/mote_mqtt_bench.py on the hypervisor host, started with
--play-after 9999, and send that python process SIGUSR1 about 24 s in so the
reply is playing at the "HOLD during reply" step. Signal the bench process
itself, not a timeout wrapper, and never pkill -f from an ssh command line
(it matches the ssh shell). Expect: hold 2.5 s -> about 125 frames
(about 25 held + live); tap -> 0 frames and "sleeping (serial tap)";
hold during reply -> "Echo stopped reply playback" and no restart.
"""
import serial,time,sys
P="/dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_00:00:5E:00:53:F4-if00"
s=serial.Serial(P,115200,timeout=0.2); out=[]
def pump(sec):
    t=time.time()
    while time.time()-t<sec:
        b=s.read(4096)
        if b: out.append(b)
def mark(m): out.append(("\n### %s @%.1f\n"%(m,time.time())).encode())
pump(14)                      # wait for MQTT connect
mark("HOLD 2.5s"); s.write(b">ptt=down\r\n"); pump(2.5); s.write(b">ptt=up\r\n"); pump(2)
mark("TAP 0.2s"); s.write(b">ptt=down\r\n"); pump(0.2); s.write(b">ptt=up\r\n"); pump(2)
mark("WAKE (BOOT only now; just wait)"); pump(2)
mark("PLAY"); open("/tmp/ptt_play","w").write("1"); pump(3.0)
mark("HOLD during reply"); s.write(b">ptt=down\r\n"); pump(1.5); s.write(b">ptt=up\r\n"); pump(3)
mark("GAUGE"); s.write(b">gauge\r\n"); pump(3)
print(b"".join(out).decode("utf-8","replace"))
