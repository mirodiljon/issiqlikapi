#pragma once

// ---- Proshivka versiyasi ----
// Har bir yangi reliz (OTA) oldidan oshiring. Dashboardga yuklanganda versiya .bin ichidan o'qiladi.
#define FW_VERSION "2.1.0"   // kotyol moduli (xona moduli 1.x bilan aralashtirmang)
// Modul turi: panel OTA'da proshivkani faqat shu turdagi qurilmalarga beradi (kotyol | xona)
#define DEVICE_TYPE "kotyol"

// ---- Server (Andijon viloyati issiqlik monitoring tizimi) ----
// Manzil faqat proshivkada turadi: telefondagi sozlash sahifasidan o'zgartirib bo'lmaydi (token o'g'irlanmasligi uchun).
// Panel (issiqlik.yaxshihayot.uz) qurilmani device_id orqali kotyolga o'zi biriktiradi.
#define SERVER_HOST     "issiqlik-api.yaxshihayot.uz"
#define SERVER_URL      "https://" SERVER_HOST "/index.php/api/integrations/telemetry"
#define OTA_URL         "https://" SERVER_HOST "/ota/index.php"

// ---- Pinlar ----
// Kirish  = obratka: tizimdan qozonxonaga QAYTIB kelayotgan suv (sovuqroq)  -> inlet_temperature_c
// Chiqish = qozonxonadan CHIQAYOTGAN issiq suv (podacha, issiqroq)          -> outlet_temperature_c
// Har bir DS18B20 DATA simi 4.7 kOm pull-up orqali 3.3V ga ulanadi.
#define INLET_PIN   4     // kirish (obratka) datchigi
#define OUTLET_PIN  5     // chiqish (qozonxonadan chiqish) datchigi
#define I2C_SDA     21    // LCD (ixtiyoriy)
#define I2C_SCL     22
#define LCD_ADDR    0x27  // 16x2 I2C LCD; topilmasa e'tiborsiz qoldiriladi

// ---- Vaqtlar (ms) ----
#define MEASURE_INTERVAL_MS  5000UL     // har 5 soniyada o'lchash, LCD va serial'ga [DATA] JSON
#define SEND_INTERVAL_MS     60000UL    // har 60 soniyada internet orqali serverga yuborish
#define FIRST_SEND_DELAY_MS  20000UL    // ishga tushgandan keyin birinchi yuborish (proshivka skriptiga vaqt qoladi)
#define WIFI_RETRY_MS        30000UL    // Wi-Fi uzilsa qayta urinish oralig'i (ulanish jarayonini bo'lmaslik uchun)
#define WIFI_REBOOT_AFTER_MS 3600000UL  // 1 soat ulanmasa qayta ishga tushish (Wi-Fi stekini tiklash)
#define HTTP_TIMEOUT_MS      10000

// ---- Vaqt (NTP, UTC) ----
#define NTP_SERVER1 "pool.ntp.org"
#define NTP_SERVER2 "time.google.com"

// ---- Masofadan yangilash (OTA) ----
#define OTA_CHECK_FIRST_MS      60000UL    // Wi-Fi ulangandan 1 daqiqa keyin birinchi tekshiruv
#define OTA_CHECK_INTERVAL_MS   1800000UL  // keyin har 30 daqiqada (dashboardda tarqatish boshlansa shu vaqt ichida oladi)
#define OTA_RETRY_MS            600000UL   // tekshiruv xato bo'lsa 10 daqiqadan keyin
// Yangi proshivka serverga muvaffaqiyatli yubora olmasa, eskisiga avtomatik qaytadi:
#define OTA_CONFIRM_ONLINE_MS   600000UL   // Wi-Fi ulangan holda 10 daqiqa ichida, yoki
#define OTA_CONFIRM_TOTAL_MS    3600000UL  // umuman 1 soat ichida

// ---- Telefondan sozlash rejimi ----
// Kirish: Wi-Fi tugmasini (GPIO2) 5 soniya bosib turish, BOOT tugmasini 3 soniya bosib turish, serial'da 'w',
// yoki xotirada Wi-Fi umuman yo'q bo'lsa. Wi-Fi uzilganda o'zi YOQILMAYDI (begona odam ulanib olmasligi uchun).
// Sozlash rejimida Wi-Fi tugmasi yana 5 soniya bosib turilsa - bekor.
#define WIFI_BUTTON_PIN      2              // eski proshivkada "Button Check (Pin 2)"; platada tekshirildi
#define WIFI_BUTTON_ACTIVE   HIGH           // bo'sh holatda LOW, bosilganda 3.3V
#define WIFI_BUTTON_HOLD_MS  5000UL         // shuncha bosib turilsa Wi-Fi sozlash rejimi (sozlashda - bekor)
#define SETUP_AP_SSID        "Harorat-Sozlash"
// AP paroli har bir platada alohida (8 raqam), birinchi ishga tushganda yaratiladi va xotirada saqlanadi.
// LCD'da, serial 'i' buyrug'ida ko'rinadi va proshivka skripti tools/qurilmalar.csv ga yozib qo'yadi.
#define SETUP_BUTTON_PIN     0              // BOOT tugmasi
#define SETUP_TIMEOUT_MS     600000UL       // 10 daqiqada sozlanmasa qayta ishga tushadi
