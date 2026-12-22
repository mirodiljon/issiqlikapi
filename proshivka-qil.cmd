@echo off
rem Yangi qurilmani tayyorlash. Misol:  proshivka-qil.cmd "12-maktab"
rem Wi-Fi bilan:  proshivka-qil.cmd "12-maktab" --wifi "WiFi_nomi"   (parol so'raladi)
cd /d "%~dp0"
if exist ".venv\Scripts\python.exe" (".venv\Scripts\python.exe" tools\proshivka.py %*) else (py -3 tools\proshivka.py %*)
