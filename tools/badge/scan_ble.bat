@echo off
REM Trigger this right when you start BLE on the badge. Optional arg = seconds (default 30).
"C:\Users\<user>\AppData\Local\Programs\Python\Python310\python.exe" -u "C:\Users\<user>\ble_adscan.py" %*
pause
