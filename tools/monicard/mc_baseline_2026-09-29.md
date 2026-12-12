# MoniCard pre-write state baseline — 2026-09-29 (agent_b)

Device MoniCard-XXXX `00:00:5E:00:53:6E`, captured over stock BLE CONTROL (cat 31).
**Correction to BLE_PROTOCOL.md / mc.py:** the READ sub-opcode arg is a **single byte `0x01`**,
NOT `bytes([1,0])`. A 2-byte read arg makes handlers return a 2-byte status (e.g. `02 00`)
instead of the real payload — this caused an earlier mis-read where CONTROL_INFO looked 2-byte.

| Opcode | Name | resp data | decoded |
|---|---|---|---|
| 16 | READ_CARD_INFO | `02` | own-card status = 0x02 (UNSET) |
| 14 | SET_CARD_INFO (read) | `0000` | current card-link value = 0 (unset) |
| 18 | SERIAL | ascii | `<serial>` |
| 20 | VERSION | ascii | `v2.0.0` |
| 22 | BATTERY | `6400` | 100% |
| 24 | CONTROL_INFO | `0101010101010001` | adv,buzzer,vibration,light,peer_sense,ambience=1; beiyong3=0; save_power=1 |
| 30 | undoc30 | `0100` | 1 |
| 32 | FS_INFO | `00100000 720a0000 4d050000` | block 4096, total 2674, free 1357 |
| 34 | SET_TAGS (read) | `0100` | 1 |
| 36 | CARDS_COUNT | `0100` | 1 received card |
| 38 | CARD_BY_ID(0) | `0000 <device-mac-hex> 02` | id=0, mac ascii "<device-mac>" (own MAC), trail 02 |
| 40 | DELETE_CARD (read) | `0100` | 1 |
| 42 | SET_CAROUSEL (read) | `0000` | 0 |
| 44 | CAROUSEL | `0200` | 2 |

Revert reference: to restore "unset" after a card-link write, target opcode-16 status back to 0x02
/ opcode-14 value back to 0 (mechanism TBD from the SET_CARD_INFO write RE).
Undoc getters 10/12/26/28 = 0. All reads use `enc(31, cmd, b'\x01')`, write-with-response.
