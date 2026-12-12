#!/usr/bin/env python3
"""Read-only GATT enumeration for the Colmi R09 (services/chars/descriptors, no
value reads, so it survives a marginal link). Maps the OTA/DFU surface for the
firmware-intercept path. NO writes to the ring."""
import asyncio
from colmi_r02_client.client import (
    Client, UART_SERVICE_UUID, UART_RX_CHAR_UUID, UART_TX_CHAR_UUID,
)

MAC = "00:00:5E:00:53:02"


class EnumClient(Client):
    async def connect(self):
        await self.bleak_client.connect()
        await asyncio.sleep(2)
        # do NOT start_notify or read chars; just enumerate the resolved profile
        return


async def main():
    for attempt in range(1, 9):
        try:
            c = EnumClient(MAC)
            await c.bleak_client.connect()
            await asyncio.sleep(2)
            print("CONNECTED")
            for s in c.bleak_client.services:
                print(f"[service] {s.uuid}  ({s.description})")
                for ch in s.characteristics:
                    print(f"   [char] {ch.uuid}  props=[{','.join(ch.properties)}]  ({ch.description})")
                    for d in ch.descriptors:
                        print(f"      [desc] {d.uuid} ({d.description})")
            print("ENUM_DONE")
            try:
                await c.bleak_client.disconnect()
            except Exception:
                pass
            return
        except Exception as e:
            print(f"[attempt {attempt}] failed: {e!r}")
            await asyncio.sleep(2)
    print("ENUM_FAILED")


asyncio.run(main())
