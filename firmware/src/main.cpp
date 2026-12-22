// ESP32 + 2x DS18B20 (kirish/chiqish) + I2C LCD 16x2 -> HTTPS POST (JSON) -> Andijon viloyati issiqlik monitoring tizimi
// Serial buyruqlar (115200): i - holat, m - hozir o'lchab yuborish, s - datchiklarni qayta qidirish,
//   w - telefondan sozlash rejimi, n - Wi-Fi tarmoqlari, o - barcha pinlarda DS18B20 qidirish,
//   u - yangilanishni hozir tekshirish, r - qayta ishga tushirish,
//   I<muassasa> - muassasa nomini yozish, W<ssid>\t<parol> - Wi-Fi'ni yozish, T<token> - shaxsiy token (bo'sh - umumiy)

#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <esp_mac.h>
#include <esp_random.h>
#include <time.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>

#include "app.h"
#include "config.h"
#include "secrets.h"

// Sozlash sahifasidagi ro'yxatlar. Kalit (key) serverga yuboriladi, nom - sahifada ko'rinadi.
struct Option { const char *key; const char *name; };
// Andijon viloyati tumanlari va shaharlari
static const Option DISTRICTS[] = {
    {"andijon-sh", "Andijon shahri"}, {"xonobod-sh", "Xonobod shahri"}, {"andijon", "Andijon tumani"},
    {"asaka", "Asaka"}, {"baliqchi", "Baliqchi"}, {"boz", "Bo'ston"}, {"buloqboshi", "Buloqboshi"},
    {"izboskan", "Izboskan"}, {"jalaquduq", "Jalaquduq"}, {"xojaobod", "Xo'jaobod"},
    {"qorgontepa", "Qo'rg'ontepa"}, {"marhamat", "Marhamat"}, {"oltinkol", "Oltinko'l"},
    {"paxtaobod", "Paxtaobod"}, {"shahrixon", "Shahrixon"}, {"ulugnor", "Ulug'nor"}};
// Obyekt turlari: panel "Kataloglar -> Obyekt turlari" kalitlari bilan bir xil
static const Option OBJECT_TYPES[] = {
    {"school", "Maktab"}, {"kindergarten", "Bog'cha"}, {"college", "Kollej"}, {"clinic", "Poliklinika"},
    {"hospital", "Shifoxona"}, {"admin", "Ma'muriy bino"}, {"residential", "Turar-joy"}, {"other", "Boshqa"}};
#define COUNT_OF(a) (sizeof(a) / sizeof((a)[0]))

// Ichki holat kodlari (HTTPClient xato kodlari -1..-11 bilan to'qnashmaydi)
enum : int {
  ST_NONE = 0,
  ST_NO_DATA = -101,  // ikkala datchik ham o'qilmadi
  ST_NO_WIFI = -102,
  ST_BAD_URL = -104,
};

// Har bir quvur uchun alohida 1-Wire shina.
// Kirish = obratka (qozonxonaga qaytayotgan suv), Chiqish = qozonxonadan chiqayotgan issiq suv.
struct Probe {
  const char *name;
  const char *key;  // JSON'dagi nomi: inlet / outlet
  uint8_t pin;
  OneWire bus;
  DallasTemperature ds;
  DeviceAddress addr;
  bool found;
  float temp;
  float lastGood;   // oxirgi to'g'ri o'lchov (85 °C tekshiruvi uchun)
  Probe(const char *n, const char *k, uint8_t p)
      : name(n), key(k), pin(p), bus(p), ds(&bus), found(false), temp(NAN), lastGood(NAN) {}
};
static Probe inlet("Kirish", "inlet", INLET_PIN);
static Probe outlet("Chiqish", "outlet", OUTLET_PIN);
static Probe *const probes[] = {&inlet, &outlet};

static LiquidCrystal_I2C lcd(LCD_ADDR, 16, 2);
static WebServer web(80);
static DNSServer dns;

Preferences prefs;
String deviceId;
String deviceToken;
String institutionId;           // muassasa nomi (qo'lda yoziladi), bo'sh bo'lishi mumkin
static String districtKey;      // DISTRICTS kaliti yoki bo'sh
static String objectType;       // OBJECT_TYPES kaliti yoki bo'sh

static bool lcdOk = false;
static String apPass;
static unsigned long lastSend = 0;
static unsigned long lastWifiTry = 0;
static unsigned long lastConnectedAt = 0;
static int lastHttpCode = ST_NONE;
static bool wasConnected = false;
static bool ntpStarted = false;

static bool setupMode = false;
static unsigned long setupStarted = 0;
static unsigned long restartAt = 0;
static unsigned long btnDownAt = 0;

// ---------------------------------------------------------------- yordamchi

static String addrToStr(const DeviceAddress a) {
  char buf[17];
  for (int i = 0; i < 8; i++) snprintf(buf + i * 2, 3, "%02X", a[i]);
  return String(buf);
}

static String htmlEscape(const String &s) {
  String o;
  o.reserve(s.length() + 8);
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    switch (c) {
      case '&': o += "&amp;"; break;
      case '<': o += "&lt;"; break;
      case '>': o += "&gt;"; break;
      case '"': o += "&quot;"; break;
      case '\'': o += "&#39;"; break;
      default: o += c;
    }
  }
  return o;
}

// Muassasa nomi: 1-48 bayt, boshqaruv belgilarisiz (masalan "12-maktab", "3-son bog'cha")
static bool validInstitution(const String &id) {
  if (!id.length() || id.length() > 48) return false;
  for (size_t i = 0; i < id.length(); i++)
    if ((uint8_t)id[i] < 0x20) return false;
  return true;
}

static const Option *findOption(const Option *opts, size_t n, const String &key) {
  for (size_t i = 0; i < n; i++)
    if (key == opts[i].key) return &opts[i];
  return nullptr;
}

static String selectHtml(const char *name, const char *label, const Option *opts, size_t n, const String &cur) {
  String h = String("<label class=f for=") + name + ">" + label + "</label><select id=" + name + " name=" + name + ">";
  h += String("<option value=\"\"") + (cur.length() ? "" : " selected") + ">- tanlanmagan -</option>";
  for (size_t i = 0; i < n; i++)
    h += String("<option value=\"") + opts[i].key + "\"" + (cur == opts[i].key ? " selected" : "") + ">" +
         htmlEscape(opts[i].name) + "</option>";
  return h + "</select>";
}

static bool validToken(const String &t) {
  if (t.length() < 16 || t.length() > 128) return false;
  for (size_t i = 0; i < t.length(); i++) {
    char c = t[i];
    if (!isalnum((unsigned char)c) && c != '-' && c != '_') return false;
  }
  return true;
}

void lcdShow(const String &l1, const String &l2) {
  if (!lcdOk) return;
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(l1.substring(0, 16));
  lcd.setCursor(0, 1);
  lcd.print(l2.substring(0, 16));
}

// ---------------------------------------------------------------- datchiklar

static void scanSensors() {
  for (Probe *p : probes) {
    p->ds.begin();
    p->found = p->ds.getDeviceCount() > 0 && p->ds.getAddress(p->addr, 0);
    if (p->found) {
      p->ds.setResolution(p->addr, 12);
      Serial.printf("[SENSOR] %s: GPIO%u %s\n", p->name, p->pin, addrToStr(p->addr).c_str());
    } else {
      Serial.printf("[SENSOR] %s: GPIO%u da datchik topilmadi\n", p->name, p->pin);
    }
  }
}

static float readOnce(Probe *p) {
  p->ds.requestTemperaturesByAddress(p->addr);
  return p->ds.getTempC(p->addr);
}

static void readSensors(bool verbose = true) {
  for (Probe *p : probes) {
    p->temp = NAN;
    if (!p->found) continue;
    float t = readOnce(p);
    // 85.0 - DS18B20 yoqilgandagi (o'lchanmagan) qiymat. Lekin qozondan chiqqan suv haqiqatan 85 °C bo'lishi mumkin:
    // oldingi o'lchov 80..90 oralig'ida bo'lsa qabul qilamiz, aks holda bir marta qayta o'lchaymiz.
    if (t == 85.0f && !(p->lastGood > 80.0f && p->lastGood < 90.0f)) {
      t = readOnce(p);
      if (t == 85.0f) t = DEVICE_DISCONNECTED_C;
    }
    if (t != DEVICE_DISCONNECTED_C && t >= -55 && t <= 125) {
      p->temp = t;
      p->lastGood = t;
    }
    if (!verbose) continue;
    if (isnan(p->temp)) Serial.printf("[SENSOR] %s o'qilmadi\n", p->name);
    else Serial.printf("[SENSOR] %s: %.2f C\n", p->name, p->temp);
  }
}

// ---------------------------------------------------------------- Wi-Fi

// Oxirgi uzilish sababi (wifi_err_reason_t), 0 - ulangan yoki noma'lum. Wi-Fi hodisalari vazifasida yoziladi.
static volatile uint8_t wifiReason = 0;
static uint8_t wifiReasonLogged = 0;

static void onWifiEvent(WiFiEvent_t event, WiFiEventInfo_t info) {
  if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
    wifiReason = 0;
  } else if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    uint8_t r = info.wifi_sta_disconnected.reason;
    if (r != WIFI_REASON_ASSOC_LEAVE) wifiReason = r;  // o'zimiz uzganimiz (qayta ulanish) sabab emas
  }
}

// Uzilish sababi odam tushunadigan qilib; bo'sh qator - aniq sabab yo'q
static const char *wifiReasonText(uint8_t r) {
  switch (r) {
    case WIFI_REASON_NO_AP_FOUND: return "tarmoq yo'q";
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT: return "parol xato";
    case WIFI_REASON_BEACON_TIMEOUT: return "signal yo'q";
    default: return "";
  }
}

// LCD uchun (16 belgigacha): "WiFi parol xato", "WiFi tarmoq yo'q", "WiFi yo'q"
static String wifiLcdText() {
  const char *t = wifiReasonText(wifiReason);
  return *t ? String("WiFi ") + t : String("WiFi yo'q");
}

// secrets.h to'ldirilmagan bo'lsa, plata xotirasida (NVS) saqlangan Wi-Fi ishlatiladi
static bool useSavedWifi() {
  return strlen(WIFI_SSID) == 0 || strcmp(WIFI_SSID, "WiFi_nomi") == 0;
}

static bool savedWifi(String *ssidOut, String *passOut = nullptr) {
  wifi_config_t conf = {};
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK || conf.sta.ssid[0] == 0) return false;
  char s[33] = {0};
  memcpy(s, conf.sta.ssid, 32);  // 32 belgili SSID nol bilan tugamasligi mumkin
  if (ssidOut) *ssidOut = String(s);
  if (passOut) {
    char p[65] = {0};
    memcpy(p, conf.sta.password, 64);
    *passOut = String(p);
  }
  return true;
}

static void enterSetupMode(const char *why);

static void startWifi() {
  lastWifiTry = millis();
  String ssid, pass;
  if (!useSavedWifi()) {
    ssid = WIFI_SSID;
    pass = WIFI_PASSWORD;
  } else if (!savedWifi(&ssid, &pass)) {
    // Faqat shu holatda sozlash rejimi o'zi yoqiladi: Wi-Fi umuman sozlanmagan
    enterSetupMode("Wi-Fi sozlanmagan");
    return;
  }
  Serial.printf("[WIFI] '%s' ga ulanish...\n", ssid.c_str());
  WiFi.disconnect(false, false);  // saqlangan sozlamani o'chirmaydi
  // SSID/parol har safar aniq beriladi: shunda barcha kanallar qidiriladi va eng kuchli nuqta tanlanadi
  WiFi.begin(ssid.c_str(), pass.length() ? pass.c_str() : nullptr);
}

static void handleWifi() {
  bool connected = WiFi.status() == WL_CONNECTED;
  if (connected && !wasConnected) {
    Serial.printf("[WIFI] Ulandi: '%s', IP %s, RSSI %d dBm, kanal %d\n", WiFi.SSID().c_str(),
                  WiFi.localIP().toString().c_str(), WiFi.RSSI(), (int)WiFi.channel());
    if (!ntpStarted) {
      configTime(0, 0, NTP_SERVER1, NTP_SERVER2);  // UTC; SNTP keyin o'zi yangilab turadi
      ntpStarted = true;
    }
  } else if (!connected && wasConnected) {
    Serial.println("[WIFI] Aloqa uzildi");
  }
  wasConnected = connected;

  uint8_t r = wifiReason;
  if (!connected && r && r != wifiReasonLogged) {
    const char *t = wifiReasonText(r);
    Serial.printf("[WIFI] Ulanmadi: %s (sabab %u)\n", *t ? t : "boshqa", r);
  }
  wifiReasonLogged = r;

  if (connected) {
    lastConnectedAt = millis();
    return;
  }
  // Wi-Fi uzoq vaqt yo'q: sozlash rejimiga O'TMAYMIZ (begona odam AP'ga ulanib olmasin), faqat qayta urinamiz
  if (millis() - lastConnectedAt >= WIFI_REBOOT_AFTER_MS) {
    Serial.println("[WIFI] 1 soatdan beri ulanmadi, qayta ishga tushirilmoqda");
    delay(200);
    ESP.restart();
  }
  // Ulanish jarayonini bo'lmaslik uchun oraliq 30 s; orada autoReconnect ham ishlaydi
  if (millis() - lastWifiTry >= WIFI_RETRY_MS) startWifi();
}

// ---------------------------------------------------------------- yuborish

static String buildJson(float in, float out) {
  String body = "{\"device_id\":\"" + deviceId + "\"";
  // Joylashuv (sozlash sahifasida tanlangan bo'lsa): tuman, obyekt turi, muassasa nomi
  if (districtKey.length()) body += ",\"district\":\"" + districtKey + "\"";
  if (objectType.length()) body += ",\"object_type\":\"" + objectType + "\"";
  if (institutionId.length()) body += ",\"institution_name\":\"" + jsonEscape(institutionId) + "\"";
  bool hasIn = !isnan(in), hasOut = !isnan(out);
  if (hasIn && hasOut) {
    body += ",\"inlet_temperature_c\":" + String(in, 2);
    body += ",\"outlet_temperature_c\":" + String(out, 2);
  } else {
    // panel juftlikni faqat ikkalasi bo'lsa qabul qiladi; bittasi bo'lsa umumiy harorat sifatida yuboramiz,
    // "probe" esa qaysi datchik ekanini bildiradi (obratka va podacha aralashib ketmasligi uchun)
    body += ",\"temperature_c\":" + String(hasIn ? in : out, 2);
    body += String(",\"probe\":\"") + (hasIn ? inlet.key : outlet.key) + "\"";
  }
  return body + "}";
}

static int postReading(float in, float out) {
  NetworkClientSecure tls;
  HTTPClient http;
  if (!httpsBegin(http, tls, SERVER_URL, HTTP_TIMEOUT_MS)) {
    Serial.printf("[HTTP] URL noto'g'ri: %s\n", SERVER_URL);
    return ST_BAD_URL;
  }
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(buildJson(in, out));
  String resp = code > 0 ? http.getString() : String();
  http.end();

  if (code >= 200 && code < 300) {
    Serial.printf("[HTTP] Yuborildi (%d)\n", code);
  } else if (code > 0) {
    Serial.printf("[HTTP] Server javobi %d: %s\n", code, resp.substring(0, 160).c_str());
  } else {
    Serial.printf("[HTTP] Xato %d: %s\n", code, HTTPClient::errorToString(code).c_str());
  }
  otaTelemetryResult(code);
  return code;
}

static void sendReadings() {
  if (isnan(inlet.temp) && isnan(outlet.temp)) {
    Serial.println("[HTTP] O'lchov yo'q, yuborilmadi");
    lastHttpCode = ST_NO_DATA;
    return;
  }
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[HTTP] Wi-Fi yo'q, yuborilmadi");
    lastHttpCode = ST_NO_WIFI;
    return;
  }
  lastHttpCode = postReading(inlet.temp, outlet.temp);
}

static String tempStr(float t) {
  return isnan(t) ? String("--") : String(t, 1) + (char)223;  // "45.3°" - 16 belgiga sig'adi
}

static void updateLcd() {
  String l1 = "K:" + tempStr(inlet.temp) + " C:" + tempStr(outlet.temp);
  String l2;
  if (WiFi.status() != WL_CONNECTED) l2 = wifiLcdText();
  else if (lastHttpCode >= 200 && lastHttpCode < 300) l2 = "Server OK";
  else if (lastHttpCode == ST_NONE) l2 = "Server ...";
  else if (lastHttpCode == 403) l2 = "Panelda yo'q 403";
  else if (lastHttpCode == ST_NO_DATA) l2 = "Datchik yo'q";
  else if (lastHttpCode > 0) l2 = "Server: " + String(lastHttpCode);
  else l2 = "Tarmoq xato " + String(lastHttpCode);
  lcdShow(l1, l2);
}

static void measureAndSend() {
  if (!inlet.found || !outlet.found) scanSensors();
  readSensors();
  if (!isnan(inlet.temp) || !isnan(outlet.temp)) Serial.printf("[DATA] %s\n", buildJson(inlet.temp, outlet.temp).c_str());
  sendReadings();
  updateLcd();
}

// Tez o'lchov: LCD va serial'ga JSON qatori (USB orqali kuzatish uchun)
static unsigned long lastMeasure = 0;
static unsigned long lastRescan = 0;
static void measureLocal() {
  if ((!inlet.found || !outlet.found) && millis() - lastRescan > 30000) {
    lastRescan = millis();
    scanSensors();
  }
  readSensors(false);
  if (!isnan(inlet.temp) || !isnan(outlet.temp)) Serial.printf("[DATA] %s\n", buildJson(inlet.temp, outlet.temp).c_str());
  updateLcd();
}

// ---------------------------------------------------------------- sozlash sahifasi

static const char PAGE_HEAD[] PROGMEM = R"HTML(<!doctype html><html lang="uz"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Harorat sozlash</title>
<style>body{font-family:system-ui,sans-serif;max-width:440px;margin:0 auto;padding:16px;background:#f6f7f9;color:#16191d}
h1{font-size:20px;margin:8px 0}.muted{color:#6b7280;font-size:13px}
.net{display:flex;justify-content:space-between;align-items:center;gap:8px;background:#fff;border:1px solid #e5e7eb;border-radius:10px;padding:10px 12px;margin:6px 0;font-weight:400}
.f{display:block;margin:14px 0 4px;font-weight:600}
input[type=text],input[type=password],select{width:100%;box-sizing:border-box;padding:10px;border:1px solid #d1d5db;border-radius:8px;font-size:16px;background:#fff}
button{width:100%;margin-top:18px;padding:12px;border:0;border-radius:8px;background:#2563eb;color:#fff;font-size:16px}
a{color:#2563eb}</style></head><body>)HTML";

static void sendPage(int code, const String &body) {
  String h = FPSTR(PAGE_HEAD);
  h += body;
  h += "</body></html>";
  web.send(code, "text/html; charset=utf-8", h);
}

// Wi-Fi tarmoqlari ro'yxati: sozlash rejimiga kirganda BIR MARTA qidiriladi va xotirada turadi.
// Sahifa har ochilganda qidirish mumkin emas: qidiruv 2-4 s davom etadi, shu paytda AP kanalidan chiqiladi,
// telefonning captive-portal so'rovlari (har biri / ga yo'naltiriladi) esa qidiruvni qayta-qayta boshlab,
// 192.168.4.1 ni javob bermaydigan qilib qo'yadi. Yangilash ("/scan") orqa fonda (async) bajariladi.
struct Net { String ssid; int rssi; bool open; };
static Net nets[32];
static int netCount = 0;
static bool scanRunning = false;

static void collectScan(int n) {
  netCount = 0;
  for (int i = 0; i < n; i++) {
    String s = WiFi.SSID(i);
    if (s.isEmpty()) continue;
    int j = 0;
    while (j < netCount && nets[j].ssid != s) j++;
    if (j < netCount) {  // takror: kuchlirog'ini qoldiramiz
      if (WiFi.RSSI(i) > nets[j].rssi) nets[j].rssi = WiFi.RSSI(i);
      continue;
    }
    if (netCount >= (int)COUNT_OF(nets)) continue;
    nets[netCount++] = {s, (int)WiFi.RSSI(i), WiFi.encryptionType(i) == WIFI_AUTH_OPEN};
  }
  WiFi.scanDelete();
  for (int x = 0; x < netCount; x++)
    for (int y = x + 1; y < netCount; y++)
      if (nets[y].rssi > nets[x].rssi) { Net t = nets[x]; nets[x] = nets[y]; nets[y] = t; }
  Serial.printf("[SETUP] %d ta Wi-Fi tarmog'i topildi\n", netCount);
}

static void pollScan() {
  if (!scanRunning) return;
  int n = WiFi.scanComplete();
  if (n >= 0) { collectScan(n); scanRunning = false; }
  else if (n == WIFI_SCAN_FAILED) scanRunning = false;
}

static void handleScan() {
  if (!scanRunning) scanRunning = WiFi.scanNetworks(true) == WIFI_SCAN_RUNNING;
  web.sendHeader("Refresh", "6; url=/");
  sendPage(200, "<h1>Qidirilmoqda...</h1><p>Wi-Fi tarmoqlari qidirilmoqda. Sahifa 6 soniyadan keyin o'zi yangilanadi.</p>"
                "<p class=muted><a href=/>Orqaga</a></p>");
}

static void handleRoot() {
  String current;
  savedWifi(&current);
  String h = "<h1>Kotyol harorati qurilmasi</h1><p class=muted>Andijon viloyati issiqlik monitoring tizimi<br>Qurilma: " +
             deviceId + " &middot; v" FW_VERSION +
             (current.length() ? "<br>Hozirgi Wi-Fi: " + htmlEscape(current) : String()) + "</p><form method=post action=/save>";
  h += "<span class=f>Wi-Fi tarmog'ini tanlang</span>";
  if (netCount == 0) h += "<p class=muted>Tarmoq topilmadi. <a href=/scan>Qayta qidirish</a></p>";
  for (int k = 0; k < netCount; k++) {
    String e = htmlEscape(nets[k].ssid);
    h += "<label class=net><span><input type=radio name=ssid value=\"" + e + "\"> " + e + "</span><span class=muted>" +
         String(nets[k].rssi) + " dBm" + (nets[k].open ? " &middot; ochiq" : "") + "</span></label>";
  }
  h += "<label class=f for=m>Yoki tarmoq nomini yozing</label><input id=m type=text name=ssid_manual maxlength=32 autocapitalize=none>";
  h += "<label class=f for=p>Wi-Fi paroli</label><input id=p type=password name=pass maxlength=63>";
  h += "<p class=muted>Wi-Fi'ni o'zgartirmoqchi bo'lmasangiz, tarmoq va parolni bo'sh qoldiring.</p>";
  h += "<h1 style=\"margin-top:22px\">Joylashuv</h1><p class=muted>Ixtiyoriy: tanlanmasa yoki bo'sh qoldirilsa yuborilmaydi.</p>";
  h += selectHtml("dist", "Tuman", DISTRICTS, COUNT_OF(DISTRICTS), districtKey);
  h += "<label class=f for=i>Muassasa nomi</label><input id=i type=text name=inst maxlength=48 "
       "placeholder=\"masalan: 12-maktab\" value=\"" + htmlEscape(institutionId) + "\">";
  h += selectHtml("otype", "Obyekt turi", OBJECT_TYPES, COUNT_OF(OBJECT_TYPES), objectType);
  h += "<button type=submit>Saqlash</button></form><p class=muted><a href=/scan>Ro'yxatni yangilash</a></p>";
  sendPage(200, h);
}

static void handleSave() {
  String ssid = web.arg("ssid_manual");
  ssid.trim();
  if (ssid.isEmpty()) ssid = web.arg("ssid");
  String pass = web.arg("pass");
  String inst = web.arg("inst");
  inst.trim();
  String dist = web.arg("dist");
  String otype = web.arg("otype");

  String err;
  if (ssid.length() > 32) err = "Tarmoq nomi 32 belgidan oshmasin.";
  else if (ssid.isEmpty() && pass.length()) err = "Parol kiritildi, lekin Wi-Fi tarmog'i tanlanmadi.";
  else if (pass.length() > 0 && (pass.length() < 8 || pass.length() > 63)) err = "Parol 8-63 belgidan iborat bo'lishi kerak.";
  else if (inst.length() && !validInstitution(inst)) err = "Muassasa nomi 48 belgidan oshmasin.";
  else if (dist.length() && !findOption(DISTRICTS, COUNT_OF(DISTRICTS), dist)) err = "Noto'g'ri tuman.";
  else if (otype.length() && !findOption(OBJECT_TYPES, COUNT_OF(OBJECT_TYPES), otype)) err = "Noto'g'ri obyekt turi.";
  if (err.length()) {
    sendPage(400, "<h1>Xato</h1><p>" + htmlEscape(err) + "</p><p><a href=/>Orqaga</a></p>");
    return;
  }

  if (ssid.length()) {
    wifi_config_t conf = {};
    memcpy(conf.sta.ssid, ssid.c_str(), ssid.length());
    memcpy(conf.sta.password, pass.c_str(), pass.length());
    esp_wifi_set_storage(WIFI_STORAGE_FLASH);
    esp_err_t rc = esp_wifi_set_config(WIFI_IF_STA, &conf);
    if (rc != ESP_OK) {
      sendPage(500, "<h1>Xato</h1><p>Wi-Fi sozlamasi saqlanmadi (" + String(rc) + ").</p><p><a href=/>Orqaga</a></p>");
      return;
    }
  }
  // Bo'sh qoldirilgan maydon - tozalanadi (forma joriy qiymatlar bilan to'ldirilgan holda ochiladi)
  prefs.putString("inst", inst);
  prefs.putString("dist", dist);
  prefs.putString("otype", otype);
  institutionId = inst;
  districtKey = dist;
  objectType = otype;

  Serial.printf("[SETUP] Saqlandi: Wi-Fi '%s', tuman: %s, muassasa: %s, obyekt turi: %s. Qayta ishga tushirilmoqda...\n",
                ssid.length() ? ssid.c_str() : "(o'zgarmadi)", dist.length() ? dist.c_str() : "-",
                inst.length() ? inst.c_str() : "-", otype.length() ? otype.c_str() : "-");
  sendPage(200, "<h1>Saqlandi</h1><p>Qurilma 3 soniyadan keyin qayta ishga tushadi" +
                    (ssid.length() ? " va <b>" + htmlEscape(ssid) + "</b> tarmog'iga ulanadi" : String()) +
                    ".</p><p class=muted>Telefoningizni odatdagi Wi-Fi'ga qaytaring. Parol noto'g'ri bo'lsa, "
                    "LCD'da \"WiFi parol xato\" chiqadi: Wi-Fi tugmasini 5 soniya bosib, qaytadan sozlang.</p>");
  lcdShow("Saqlandi", "qayta yuklanmoqda");
  restartAt = millis() + 3000;
}

static void handleNotFound() {
  web.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/", true);
  web.send(302, "text/plain", "");
}

static void enterSetupMode(const char *why) {
  if (setupMode) return;
  setupMode = true;
  setupStarted = millis();
  Serial.printf("[SETUP] Sozlash rejimi: %s\n", why);
  lcdShow("Sozlash rejimi", "WiFi qidirilmoqda");
  WiFi.setAutoReconnect(false);  // STA saqlangan tarmoqni qidirib kanal almashtirmasin (AP uziladi)
  WiFi.disconnect(false, false);
  WiFi.mode(WIFI_AP_STA);
  collectScan(WiFi.scanNetworks());  // AP yoqilishidan oldin, telefon hali ulanmagan paytda
  WiFi.softAP(SETUP_AP_SSID, apPass.c_str());
  delay(200);
  IPAddress ip = WiFi.softAPIP();
  dns.start(53, "*", ip);
  web.begin();
  Serial.printf("[SETUP] Telefonda '%s' Wi-Fi'ga ulaning (parol: %s), so'ng http://%s ni oching\n",
                SETUP_AP_SSID, apPass.c_str(), ip.toString().c_str());
  lcdShow(SETUP_AP_SSID, "Parol: " + apPass);
}

// ---------------------------------------------------------------- boshqaruv

static void printInfo() {
  Serial.printf("[INFO] Qurilma: %s, versiya: %s, muassasa: %s, rejim: %s\n", deviceId.c_str(), FW_VERSION,
                institutionId.length() ? institutionId.c_str() : "(tanlanmagan)", setupMode ? "sozlash" : "ish");
  Serial.printf("[INFO] Tuman: %s, obyekt turi: %s\n", districtKey.length() ? districtKey.c_str() : "-",
                objectType.length() ? objectType.c_str() : "-");
  Serial.printf("[INFO] AP paroli: %s\n", apPass.c_str());
  Serial.printf("[INFO] Token: %s\n", prefs.isKey("tok") ? "shaxsiy" : (strlen(API_TOKEN) ? "umumiy (secrets.h)" : "YO'Q"));
  Serial.printf("[INFO] Wi-Fi: %s, IP: %s, RSSI: %d\n",
                WiFi.status() == WL_CONNECTED ? "ulangan" : "yo'q",
                WiFi.localIP().toString().c_str(), WiFi.RSSI());
  uint8_t r = wifiReason;
  Serial.printf("[INFO] SSID: %s, BSSID: %s, kanal: %d, oxirgi uzilish sababi: %u %s\n", WiFi.SSID().c_str(),
                WiFi.BSSIDstr().c_str(), (int)WiFi.channel(), r, wifiReasonText(r));
  Serial.printf("[INFO] Server: %s, oxirgi javob: %d, vaqt: %s\n", SERVER_URL, lastHttpCode,
                time(nullptr) > 1700000000 ? "sinxron" : "yo'q");
  Serial.printf("[INFO] Kirish: %s, chiqish: %s, LCD: %s\n", inlet.found ? "bor" : "yo'q", outlet.found ? "bor" : "yo'q",
                lcdOk ? "bor" : "yo'q");
  otaPrintInfo();
}

// ---- Wi-Fi tugmasi (GPIO2). Platada bo'sh holatda LOW, bosilganda 3.3V (HIGH).
// WIFI_BUTTON_HOLD_MS (5 s) bosib turilsa Wi-Fi sozlash rejimi. Bosish payti uzilish (interrupt) bilan qayd etiladi,
// shuning uchun o'lchash/HTTPS paytida ham vaqt to'g'ri hisoblanadi; kontakt sakrashi (50 ms gacha) e'tiborsiz.
static volatile uint32_t wifiBtnRiseAt = 0;   // bosilgan payt (0 - bosilmagan)
static volatile uint32_t wifiBtnFallAt = 0;   // oxirgi qo'yib yuborilgan payt
static volatile uint32_t wifiBtnRiseKeep = 0; // sakrash bo'lsa asl bosilgan payt
static volatile bool wifiBtnEvent = false;    // kamida HOLD_MS bosilib qo'yib yuborildi
static bool wifiBtnWaitRelease = false;
static uint32_t wifiBtnIgnoreUntil = 0;
static int wifiBtnShown = -1;                 // LCD'da ko'rsatilgan qolgan soniya

static void IRAM_ATTR wifiBtnIsr() {
  uint32_t now = millis();
  if (digitalRead(WIFI_BUTTON_PIN) == WIFI_BUTTON_ACTIVE) {
    if (!wifiBtnRiseAt) {
      bool bounce = wifiBtnRiseKeep && now - wifiBtnFallAt < 50;
      wifiBtnRiseAt = bounce ? wifiBtnRiseKeep : (now ? now : 1);
    }
  } else if (wifiBtnRiseAt) {
    if (now - wifiBtnRiseAt >= WIFI_BUTTON_HOLD_MS) wifiBtnEvent = true;
    wifiBtnRiseKeep = wifiBtnRiseAt;
    wifiBtnFallAt = now;
    wifiBtnRiseAt = 0;
  }
}

static void attachWifiButton() {
  pinMode(WIFI_BUTTON_PIN, WIFI_BUTTON_ACTIVE == HIGH ? INPUT_PULLDOWN : INPUT_PULLUP);
  wifiBtnRiseAt = 0;
  wifiBtnEvent = false;
  attachInterrupt(digitalPinToInterrupt(WIFI_BUTTON_PIN), wifiBtnIsr, CHANGE);
}

static void calibrateWifiButton() {
  attachWifiButton();
  wifiBtnIgnoreUntil = millis() + 1000;
  Serial.printf("[BTN] Wi-Fi tugmasi GPIO%d (bosilganda %s), hozir: %s\n", WIFI_BUTTON_PIN,
                WIFI_BUTTON_ACTIVE == HIGH ? "HIGH" : "LOW",
                digitalRead(WIFI_BUTTON_PIN) == WIFI_BUTTON_ACTIVE ? "bosilgan" : "bo'sh");
}

static void onWifiButton() {
  if (setupMode) {
    Serial.println("[BTN] Wi-Fi tugmasi: sozlash bekor qilindi, qayta ishga tushirilmoqda");
    lcdShow("Bekor qilindi", "qayta yuklanmoqda");
    delay(500);
    ESP.restart();
  }
  Serial.println("[BTN] Wi-Fi tugmasi bosildi");
  enterSetupMode("Wi-Fi tugmasi");
}

static void checkButton() {
  // BOOT (GPIO0): 3 soniya bosib turish
  if (digitalRead(SETUP_BUTTON_PIN) == LOW) {
    if (!btnDownAt) btnDownAt = millis();
    else if (!setupMode && millis() - btnDownAt >= 3000) enterSetupMode("BOOT tugmasi");
  } else {
    btnDownAt = 0;
  }

  // Wi-Fi tugmasi: 5 soniya bosib turish
  bool down = digitalRead(WIFI_BUTTON_PIN) == WIFI_BUTTON_ACTIVE;
  if (wifiBtnWaitRelease) {
    // bitta bosib turishdan ikki marta ishlamasligi uchun qo'yib yuborilishini kutamiz
    if (!down) {
      wifiBtnWaitRelease = false;
      wifiBtnIgnoreUntil = millis() + 400;
    }
    wifiBtnEvent = false;
    return;
  }
  uint32_t rise = wifiBtnRiseAt;
  uint32_t heldMs = (down && rise) ? millis() - rise : 0;
  bool ev = wifiBtnEvent || heldMs >= WIFI_BUTTON_HOLD_MS;
  wifiBtnEvent = false;
  if ((long)(millis() - wifiBtnIgnoreUntil) < 0) return;

  if (ev) {
    wifiBtnShown = -1;
    wifiBtnWaitRelease = down;
    wifiBtnIgnoreUntil = millis() + 1000;
    onWifiButton();
    return;
  }
  // Ushlab turilganda LCD'da qolgan soniyani ko'rsatamiz; erta qo'yib yuborilsa - bekor
  if (heldMs >= 700) {
    int left = (int)((WIFI_BUTTON_HOLD_MS - heldMs + 999) / 1000);
    if (left != wifiBtnShown) {
      wifiBtnShown = left;
      char l2[17];
      snprintf(l2, sizeof(l2), "ushlang: %d s", left);
      lcdShow(setupMode ? "Sozlash bekor" : "WiFi qayta sozl.", l2);
      Serial.printf("[BTN] Wi-Fi tugmasi bosib turilibdi, %d s qoldi\n", left);
    }
  } else if (!down && wifiBtnShown >= 0) {
    wifiBtnShown = -1;
    Serial.println("[BTN] Erta qo'yib yuborildi (5 s kerak) - hech narsa qilinmadi");
    lcdShow(setupMode ? "Sozlash rejimi" : "Bekor qilindi", setupMode ? "Parol: " + apPass : String());
    lastMeasure = 0;  // LCD tez orada haroratga qaytadi
  }
}

// 'o': DS18B20 qaysi pinlarga ulanganini topish (simlar noto'g'ri ulangan bo'lsa)
static void pinScan() {
  const uint8_t pins[] = {4, 5, 13, 14, 15, 16, 17, 18, 19, 23, 25, 26, 27, 32, 33};
  for (uint8_t p : pins) {
    OneWire ow(p);
    DallasTemperature ds(&ow);
    ds.begin();
    int cnt = ds.getDeviceCount();
    ds.requestTemperatures();
    for (int i = 0; i < cnt; i++) {
      DeviceAddress a;
      if (ds.getAddress(a, i)) Serial.printf("[PINSCAN] GPIO%-2u #%d %s %.2f C\n", p, i, addrToStr(a).c_str(), ds.getTempC(a));
    }
  }
  Serial.println("[PINSCAN] tugadi");
}

static void wifiScan() {
  int n = WiFi.scanNetworks();
  Serial.printf("[SCAN] %d ta tarmoq\n", n);
  for (int i = 0; i < n; i++)
    Serial.printf("[SCAN] %-32s %s ch%-2d %4d dBm %s\n", WiFi.SSID(i).c_str(), WiFi.BSSIDstr(i).c_str(), (int)WiFi.channel(i),
                  (int)WiFi.RSSI(i), WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "ochiq" : "");
  WiFi.scanDelete();
}

static void handleSerial() {
  if (!Serial.available()) return;
  char c = Serial.read();
  if (c == 's') scanSensors();
  else if (c == 'm' && !setupMode) measureAndSend();
  else if (c == 'i') printInfo();
  else if (c == 'w') enterSetupMode("serial buyruq");
  else if (c == 'o') pinScan();
  else if (c == 'n') wifiScan();
  else if (c == 'u') otaCheckNow();
  else if (c == 'r') ESP.restart();
  else if (c == 'I') {
    // "I<muassasa>\n": muassasa nomini xotiraga yozish (proshivka skripti uchun), masalan "I12-maktab"
    String v = Serial.readStringUntil('\n');
    v.trim();
    if (validInstitution(v)) {
      prefs.putString("inst", v);
      institutionId = v;
      Serial.printf("[SET] Muassasa: %s\n", v.c_str());
    } else {
      Serial.printf("[SET] Noto'g'ri muassasa: '%s'\n", v.c_str());
    }
  } else if (c == 'W') {
    // "W<ssid>\t<parol>\n": Wi-Fi'ni xotiraga yozish (joyiga borguncha oldindan sozlash uchun)
    String line = Serial.readStringUntil('\n');
    line.trim();
    int tab = line.indexOf('\t');
    String ssid = tab < 0 ? line : line.substring(0, tab);
    String pass = tab < 0 ? "" : line.substring(tab + 1);
    if (!ssid.length() || ssid.length() > 32 || pass.length() > 63 || (pass.length() && pass.length() < 8)) {
      Serial.println("[SET] Wi-Fi nomi yoki paroli noto'g'ri");
    } else {
      WiFi.disconnect(false, false);
      WiFi.begin(ssid.c_str(), pass.length() ? pass.c_str() : nullptr);  // NVS ga saqlanadi
      wifiReason = 0;
      lastWifiTry = millis();
      Serial.printf("[SET] Wi-Fi saqlandi: '%s'\n", ssid.c_str());
    }
  } else if (c == 'T') {
    // "T<token>\n": shaxsiy qurilma tokeni (server shu qurilma uchun kutgan token); "T\n" - umumiy tokenga qaytish
    String v = Serial.readStringUntil('\n');
    v.trim();
    if (!v.length()) {
      prefs.remove("tok");
      deviceToken = API_TOKEN;
      Serial.println("[SET] Token: umumiy");
    } else if (validToken(v)) {
      prefs.putString("tok", v);
      deviceToken = v;
      Serial.printf("[SET] Token: shaxsiy (%s...)\n", v.substring(0, 4).c_str());
    } else {
      Serial.println("[SET] Token noto'g'ri (16-128 belgi: harf, raqam, - _)");
    }
  }
}

void setup() {
  Serial.begin(115200);
  Serial.setTimeout(1000);
  delay(300);
  Serial.printf("\n=== Andijon viloyati issiqlik monitoring tizimi: kotyol moduli (DS18B20 x2) v%s ===\n", FW_VERSION);
  pinMode(SETUP_BUTTON_PIN, INPUT_PULLUP);
  calibrateWifiButton();

  Wire.begin(I2C_SDA, I2C_SCL);
  Wire.beginTransmission(LCD_ADDR);
  lcdOk = Wire.endTransmission() == 0;
  if (lcdOk) {
    lcd.init();
    lcd.backlight();
  }
  Serial.printf("[LCD] %s\n", lcdOk ? "topildi" : "topilmadi (ixtiyoriy)");
  lcdShow("Andijon issiqlik", "v" FW_VERSION);

  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_WIFI_STA);  // eFuse'dan; Wi-Fi ishga tushmasdan oldin ham to'g'ri
  char idBuf[20];
  snprintf(idBuf, sizeof(idBuf), "esp32-%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  deviceId = idBuf;

  prefs.begin("harorat", false);
  institutionId = prefs.getString("inst", "");
  if (!validInstitution(institutionId)) institutionId = "";
  districtKey = prefs.getString("dist", "");
  if (!findOption(DISTRICTS, COUNT_OF(DISTRICTS), districtKey)) districtKey = "";
  objectType = prefs.getString("otype", "");
  if (!findOption(OBJECT_TYPES, COUNT_OF(OBJECT_TYPES), objectType)) objectType = "";
  deviceToken = prefs.getString("tok", "");
  if (!validToken(deviceToken)) deviceToken = API_TOKEN;
  Serial.printf("[INFO] Qurilma ID: %s, muassasa: %s\n", deviceId.c_str(),
                institutionId.length() ? institutionId.c_str() : "(tanlanmagan)");
  Serial.printf("[INFO] Server: %s\n", SERVER_URL);
  otaSetup();

  web.on("/", HTTP_GET, handleRoot);
  web.on("/save", HTTP_POST, handleSave);
  web.on("/scan", HTTP_GET, handleScan);
  web.onNotFound(handleNotFound);

  scanSensors();

  // Wi-Fi: routerda qurilma nomi bilan ko'rinadi; uyqu rejimi o'chiq (ulanish barqaror, HTTPS tezroq);
  // bir xil nomli bir nechta nuqta bo'lsa barcha kanallar qidirilib, eng kuchlisiga ulanadi.
  WiFi.persistent(true);
  WiFi.setHostname(deviceId.c_str());
  WiFi.onEvent(onWifiEvent);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);

  // Sozlash AP paroli: har bir platada alohida, bir marta yaratiladi (Wi-Fi yoqilgandan keyin - haqiqiy tasodifiy son)
  apPass = prefs.getString("appass", "");
  if (apPass.length() != 8) {
    char b[9];
    snprintf(b, sizeof(b), "%08lu", (unsigned long)(esp_random() % 100000000UL));
    apPass = b;
    prefs.putString("appass", apPass);
  }

  lastConnectedAt = millis();
  startWifi();
  lastSend = millis() - SEND_INTERVAL_MS + FIRST_SEND_DELAY_MS;
}

void loop() {
  checkButton();
  handleSerial();

  if (setupMode) {
    dns.processNextRequest();
    web.handleClient();
    pollScan();
    if (restartAt && (long)(millis() - restartAt) >= 0) ESP.restart();
    if (millis() - setupStarted >= SETUP_TIMEOUT_MS) {
      Serial.println("[SETUP] Vaqt tugadi, qayta ishga tushirilmoqda");
      ESP.restart();
    }
  } else {
    handleWifi();
    if (!setupMode && millis() - lastSend >= SEND_INTERVAL_MS) {
      lastSend = millis();
      lastMeasure = millis();
      measureAndSend();
    } else if (!setupMode && millis() - lastMeasure >= MEASURE_INTERVAL_MS) {
      lastMeasure = millis();
      measureLocal();
    }
    if (!setupMode) otaLoop(WiFi.status() == WL_CONNECTED);
  }
  delay(5);
}
