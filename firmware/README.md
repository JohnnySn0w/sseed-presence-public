# JieLi badge/device firmware catalog (ZGN Tec OTA cloud)

Pulled 2026-09-24 (T-3962). The ZRun companion-app OTA endpoint
`POST https://www.zgntec.com/hy-cloud/app/prod/upgrade` is a serial oracle: for a provisioned
`model`=serial, a `version` below current returns an unauthenticated Tencent-COS URL
(`.../OTA/prod/<serial>/<file>`). Sweep of serials 1-5000 found 19 provisioned devices.
All are the JieLi OTA container (magic `BC AF 01` + version + a trailer naming
`lcflash_ota.bin`/`cfg_tool.bin`); bodies are encrypted/packed (flat ~8.0 entropy).
Mechanism + RE gating: `../notes/2026-09-23-zrun-ota-endpoint-re.md`. Append new devices as found.

| Serial(s) | Chip | Class | Version | Date | Size (B) | MD5 | File |
|---|---|---|---|---|---|---|---|
| 1552 | QX7413 | E87 | 11.1.0.2 | 20251229 | 1,080,387 | `1f7eccfbf8e9...` | `QX7413_E87_EN_OTA_APP_20251229_V11.1.0.2.bin` |
| 1558 | QX7613 | E87 | 1.0.3 | 20260104 | 1,079,363 | `b92d7703b55f...` | `QX7613_E87_C32_OTA_APP_V1.0.3_20260104.bin` |
| 1616 | QX7416 | Y-series | 12.5.1.8 | 20260815 | 2,157,595 | `179fff519a72...` | `update_QX7416_Y22_128_LONG2_D_TP_NO_UPDATE_V12.5.1.8_20260815.bin` |
| 1618 | QX7416 | Y-series | 12.6.0.4 | 20260612 | 2,150,907 | `aaf4fdc71a1d...` | `update_QX7416_Y22_128_LONG2_NEW_V12.6.0.4_20260612.bin` |
| 1589 | QX7416 | Y-series | 10.3.0.8 | 20260610 | 2,171,387 | `4cb55ed72c2c...` | `update_QX7416_Y22_128_LONG2_V10.3.0.8_20260610.bin` |
| 1594 | QX7416 | Y-series | 12.4.2.4 | 20260610 | 2,171,387 | `603fa3638316...` | `update_QX7416_Y22_128_LONG2_V12.4.2.4_20260610.bin` |
| 1580 | QX7416 | Y-series | 10.2.3.9 | 20260610 | 2,179,579 | `06f503bf53b3...` | `update_QX7416_Y22_128_LONG_V10.2.3.9_20260610.bin` |
| 1574 | QX7416 | Y-series | 10.1.4.3 | 20260316 | 2,167,291 | `91b1df2ea111...` | `update_QX7416_Y22_128_MA_V10.1.4.3_20260316.bin` |
| 1578 | QX7416 | Y-series | 10.1.5.0 | 20260610 | 2,183,675 | `6f431608fa66...` | `update_QX7416_Y22_128_MA_V10.1.5.0_20260610.bin` |
| 1570 | QX7416 | Y-series | 10.1.1.1 | 20260316 | 2,163,195 | `4fc0bdb660e9...` | `update_QX7416_Y22_128_V10.1.1.1_20260316.bin` |
| 1581 | QX7416 | Y-series | 10.1.1.8 | 20260610 | 2,179,579 | `ea0ec4d4e81c...` | `update_QX7416_Y22_128_V10.1.1.8_20260610.bin` |
| 1617 | QX7416 | Y-series | 12.2.1.3 | 20260717 | 2,290,171 | `6496972d419f...` | `update_QX7416_Y24_128_D_V12.2.1.3_20260717.bin` |
| 1637 | QX7416 | Y-series | 12.3.0.1 | 20260717 | 2,290,171 | `eecfb67609ce...` | `update_QX7416_Y24_128_D_V12.3.0.1_20260717.bin` |
| 1642 | QX7416 | Y-series | 12.1.1.3 | 20260912 | 2,370,683 | `946051179738...` | `update_QX7416_Y28_128_D_V12.1.1.3_20260912.bin` |
| 1592 | QX7409 | badge | 11.1.0.7 | 20260514 | 1,131,067 | `cc1c3f9eef75...` | `update_QX7409_BADGE01_H01_V11.1.0.7_20260514.bin` |
| 1555 | QX7413 | badge | 11.1.2.3 | 20251215 | 1,159,739 | `f04147154d81...` | `QX7413_BADGE01_M3_128_OTA_APP_20251215_V11.1.2.3.bin` |
| 1606 | QX7413 | badge/E87 | 11.1.0.1 | 20260611 | 1,057,339 | `3f8869ec84c3...` | `QX7413_BADGE01_E87_RUSSIAN_20260611_V11.1.0.1.bin` |
| 1607 | QX7613 | badge/E87 | 11.1.0.1 | 20260610 | 1,057,339 | `b19f931989bc...` | `QX7613_BADGE01_E87_RUSSIAN_C32_20260610_V11.1.0.1.bin` |
| 1678 | ? | bracelet | 11.1.0.3 | ? | 1,117,275 | `1d927dccdb88...` | `E05_KAIDENG_260920_V11.1.0.3_bracelet_ota.bin` |
