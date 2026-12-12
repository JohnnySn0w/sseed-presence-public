#!/usr/bin/env python3
"""Colmi R09 temperature capture, take 2. Read-only.
cmd 115 (0x73) is "Device Notify"; Temperature is NotifyType 5. Send type-5
requests, then passively listen for the notification and log every packet so we
can anchor the decode on a known body temperature (ring is worn + warm)."""
import asyncio
from colmi_r02_client.client import (
    Client, UART_SERVICE_UUID, UART_RX_CHAR_UUID, UART_TX_CHAR_UUID,
)
from colmi_r02_client import packet as pkt

MAC = "00:00:5E:00:53:02"
NOTIFY_CMD = 115  # Device Notify
TEMP_TYPE = 5


class ProbeClient(Client):
    def __init__(self, *a, **k):
        super().__init__(*a, **k)
        self.rx = []

    async def connect(self):
        await self.bleak_client.connect()
        await asyncio.sleep(2)
        svc = self.bleak_client.services.get_service(UART_SERVICE_UUID)
        assert svc
        self.rx_char = svc.get_characteristic(UART_RX_CHAR_UUID)
        assert self.rx_char
        for i in range(4):
            try:
                await self.bleak_client.start_notify(UART_TX_CHAR_UUID, self._handle_tx)
                return
            except Exception as e:
                if i == 3:
                    raise
                await asyncio.sleep(1.5)

    def _handle_tx(self, _ch, p):
        b = bytes(p)
        self.rx.append(b)
        # decode candidates for a temperature field
        le12 = b[1] | (b[2] << 8)
        print(f"RX cmd={b[0]} hex={b.hex()} | b1={b[1]} b2={b[2]} b3={b[3]} "
              f"le(b1b2)={le12} ->/10={le12/10:.1f} b1/10={b[1]/10:.1f}")


async def main():
    for attempt in range(1, 7):
        try:
            c = ProbeClient(MAC)
            async with c:
                print("CONNECTED")
                # Candidate requests to select the Temperature notify type.
                for sub in ([TEMP_TYPE], [TEMP_TYPE, 1], [1, TEMP_TYPE], [2, TEMP_TYPE]):
                    before = len(c.rx)
                    await c.send_packet(pkt.make_packet(NOTIFY_CMD, bytearray(sub)))
                    await asyncio.sleep(3)
                    print(f"  sent 115 sub={sub} -> {len(c.rx) - before} new")
                # Passive listen for pushed temperature notifications.
                print("LISTENING 30s...")
                await asyncio.sleep(30)
                print(f"TOTAL_RX={len(c.rx)}")
                return
        except Exception as e:
            print(f"[attempt {attempt}] failed: {e!r}")
            await asyncio.sleep(2)
    print("PROBE_FAILED")


asyncio.run(main())
