#!/bin/sh
# Yangi qurilmani tayyorlash (macOS/Linux). Misol:  ./proshivka-qil.sh "12-maktab"
# Wi-Fi bilan:  ./proshivka-qil.sh "12-maktab" --wifi "WiFi_nomi"   (parol so'raladi)
cd "$(dirname "$0")" || exit 1
if [ -x .venv/bin/python ]; then PY=.venv/bin/python; else PY=python3; fi
exec "$PY" tools/proshivka.py "$@"
