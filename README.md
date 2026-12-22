# Andijon viloyati issiqlik monitoring tizimi: kotyol moduli (ESP32, v2.1.0)

ESP32 (DS18B20 x2 + I2C LCD) kotyol suvining kirish/chiqish haroratini o'lchab, har 60 soniyada HTTPS orqali
panelga yuboradi: `https://issiqlik-api.yaxshihayot.uz/index.php/api/integrations/telemetry`.
Paneldan masofadan yangilanadi (OTA): `https://issiqlik-api.yaxshihayot.uz/ota/index.php`.
Panel: https://issiqlik.yaxshihayot.uz (qurilma **ESP32 modullari -> Yangi modul** orqali qo'shilmaguncha 403).

## Ulanish

| Qism | Pin |
|---|---|
| Kirish datchigi (obratka, qozonxonaga qaytayotgan suv) | GPIO4 |
| Chiqish datchigi (qozonxonadan chiqayotgan issiq suv) | GPIO5 |
| LCD 16x2 I2C (0x27) | SDA 21, SCL 22 |
| Wi-Fi tugmasi (bosilganda 3.3V) | GPIO2 |

Har bir DS18B20 DATA simi 4.7 kOm orqali 3.3V ga tortiladi.

## Yig'ish

1. `firmware/include/secrets.example.h` ni `secrets.h` nomi bilan nusxalang va `API_TOKEN` ni yozing
   (panelda modul qo'shishda "Mavjud API kalit" ga aynan shu qiymat kiritiladi). `secrets.h` git'ga qo'shilmaydi.
2. Python muhit (bir marta, shu kompyuterda; Python 3.12):
   Windows: `py -3.12 -m venv .venv` va `.venv\Scripts\pip install pyserial esptool platformio`,
   macOS/Linux: `python3 -m venv .venv && .venv/bin/pip install pyserial esptool platformio`. Git ham kerak.
3. Yig'ish: `cd firmware && pio run`. Platforma versiyasi qotirilgan (pioarduino 55.03.312-1, Arduino-ESP32 3.3.12).
   Windows'da uzun fayl yo'llari o'chiq bo'lsa, ESP32 kutubxonalari `~/.platformio` ga ochilmaydi, shuning uchun
   PlatformIO `C:\pio` da turadi: qo'lda yig'ishdan oldin `set PLATFORMIO_CORE_DIR=C:\pio` (proshivka skripti buni o'zi qiladi).
   Birinchi yig'ish 10-25 daqiqa (platforma yuklanadi), keyingilari bir necha soniya.

Yangi qurilma uchun bitta buyruq (zaxira + proshivka + muassasa + tekshiruv):

```
proshivka-qil.cmd "12-maktab"                         # Windows
./proshivka-qil.sh "12-maktab"                        # macOS / Linux
./proshivka-qil.sh "12-maktab" --wifi "WiFi_nomi"     # parol so'raladi (ekranda ko'rinmaydi)
./proshivka-qil.sh                                    # muassasasiz: joyida telefondan sozlanadi
./proshivka-qil.sh "12-maktab" --token                # shaxsiy token
```

`tools/qurilmalar.csv` - qaysi plata (MAC) qaysi muassasaga yozilgani, versiyasi va AP paroli.
`tools/tokenlar.csv` va `backup/` - MAXFIY, tarqatmang.

## Masofadan yangilash (OTA)

1. `firmware/include/config.h` da `FW_VERSION` ni oshiring (masalan `2.1.1`), `pio run`.
2. `firmware/.pio/build/esp32dev/firmware.bin` ni panelga yuklang va tarqatishni boshlang.
3. Qurilmalar 30 daqiqa ichida tekshiradi, yuklab oladi (HTTPS + SHA-256), qayta ishga tushadi.
   Yangi proshivka serverga yubora olmasa (10 daqiqa onlayn / 1 soat) yoki qulasa - **avtomatik eskisiga qaytadi**.
   Holat panelga hisobot qilinadi: `installed`, `ok`, `failed`, `rolled_back`.

## Ishlatish

- Wi-Fi'ni sozlash: Wi-Fi tugmasini **5 soniya** (yoki BOOT'ni 3 soniya) bosib turing -> telefonda
  `Harorat-Sozlash` tarmog'i -> `http://192.168.4.1`. **Parol har bir platada boshqa** (8 raqam):
  LCD'da chiqadi, `tools/qurilmalar.csv` da va serial `i` buyrug'ida bor.
  Sahifada Wi-Fi bilan birga tuman, muassasa nomi va obyekt turini ham tanlash mumkin (ixtiyoriy).
- Wi-Fi ulanmasa LCD'da sababi chiqadi: `WiFi parol xato`, `WiFi tarmoq yo'q`, `WiFi signal yo'q`
  (serial'da `[WIFI] Ulanmadi: ...`). Qurilma har 30 soniyada qayta urinadi, 1 soat ulanmasa qayta ishga tushadi.
  Wi-Fi uzilganda sozlash rejimi o'zi yoqilmaydi (faqat Wi-Fi umuman sozlanmagan bo'lsa).
- Bir xil nomli bir nechta Wi-Fi nuqtasi bo'lsa, eng kuchlisiga ulanadi. Routerda qurilma `esp32-<mac>` nomi bilan ko'rinadi.
- Server manzili faqat proshivkada - telefondan o'zgartirib bo'lmaydi.
- Bitta datchik ishlasa `temperature_c` + `"probe":"inlet|outlet"` yuboriladi.
- Serial (115200) buyruqlari: `i` holat, `s` datchiklarni qidirish, `m` o'lchab yuborish, `w` sozlash rejimi,
  `u` yangilanishni hozir tekshirish, `o` barcha pinlarda datchik qidirish, `n` Wi-Fi tarmoqlari, `r` qayta yuklash,
  `I<muassasa>` muassasa nomi, `W<ssid>\t<parol>` Wi-Fi, `T<token>` shaxsiy token (`T` bo'sh - umumiy tokenga qaytish).
