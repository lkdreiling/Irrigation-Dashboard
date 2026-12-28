// CYD_Weather.ino -- on-device local weather dashboard for the ESP32-3248S035C
// "Cheap Yellow Display". Pulls Open-Meteo over WiFi and shows Now / Rain /
// Soil / Water tabs, plus a Set(tings) tab to pick location by ZIP on the
// touchscreen -- the ZIP is geocoded and saved to flash, so it survives reboots.
//
// Board: ESP32 Dev Module.
// Libraries: TFT_eSPI, TAMC_GT911, ArduinoJson, Preferences (built in), WiFi.
// Put your WiFi (and a default/fallback location) in arduino_secrets.h.

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <Wire.h>
#include <TFT_eSPI.h>
#include <TAMC_GT911.h>
#include "arduino_secrets.h"

// ---------- hardware pins ----------
#define BL_PIN 27
#define TOUCH_SDA 33
#define TOUCH_SCL 32
#define TOUCH_INT 21
#define TOUCH_RST 25
#define TOUCH_W 320
#define TOUCH_H 480

TFT_eSPI tft = TFT_eSPI();
TAMC_GT911 ts = TAMC_GT911(TOUCH_SDA, TOUCH_SCL, TOUCH_INT, TOUCH_RST, TOUCH_W, TOUCH_H);
Preferences prefs;

// ---------- layout ----------
#define SCR_W 320
#define SCR_H 480
#define TABBAR_H 48
#define CONTENT_Y 52

#define BG      TFT_BLACK
#define FG      TFT_WHITE
#define ACCENT  TFT_CYAN
#define DIM     0x8410     // grey
#define TABBG   0x18E3     // dark grey
#define TABSEL  0x02B5     // teal

const char* TAB_NAMES[5] = {"Now", "Rain", "Soil", "Water", "Set"};
int curTab = 0;

// ---------- location ----------
float  gLat = WX_LATITUDE;
float  gLon = WX_LONGITUDE;
String gZip = "";
String gPlace = "";

// ---------- weather data ----------
struct Wx {
  bool  valid = false;
  float temp = NAN, feels = NAN, rh = NAN, wind = NAN, gust = NAN, precipNow = NAN;
  int   code = -1;
  int   days = 0;
  String dDate[7];
  int   dCode[7];
  float dMax[7], dMin[7], dRain[7], dProb[7], dEt0[7];
  float sm[4] = {NAN, NAN, NAN, NAN};   // soil moisture 0-1, 1-3, 3-9, 9-27 cm (m3/m3)
  float st[3] = {NAN, NAN, NAN};        // soil temp 0, 6, 18 cm (F)
} wx;

// ---------- input state ----------
bool wasTouched = false;
String zipEntry = "";
unsigned long lastFetch = 0;

// =====================================================================
const char* wmo(int c) {
  switch (c) {
    case 0:  return "Clear";
    case 1:  return "Mainly clear";
    case 2:  return "Partly cloudy";
    case 3:  return "Overcast";
    case 45: case 48: return "Fog";
    case 51: case 53: case 55: return "Drizzle";
    case 56: case 57: return "Frz drizzle";
    case 61: case 63: case 65: return "Rain";
    case 66: case 67: return "Frz rain";
    case 71: case 73: case 75: return "Snow";
    case 77: return "Snow grains";
    case 80: case 81: case 82: return "Showers";
    case 85: case 86: return "Snow showers";
    case 95: return "Thunderstorm";
    case 96: case 99: return "Thunder + hail";
    default: return "--";
  }
}

String mmdd(const String& iso) {        // "2026-12-28" -> "12/28"
  if (iso.length() >= 10) return iso.substring(5, 7) + "/" + iso.substring(8, 10);
  return iso;
}
String f0(float v, const char* u = "") { if (isnan(v)) return "--"; char b[24]; sprintf(b, "%.0f%s", v, u); return String(b); }
String f1(float v, const char* u = "") { if (isnan(v)) return "--"; char b[24]; sprintf(b, "%.1f%s", v, u); return String(b); }
String f2(float v, const char* u = "") { if (isnan(v)) return "--"; char b[24]; sprintf(b, "%.2f%s", v, u); return String(b); }

// =====================================================================
bool httpGetJson(const String& url, JsonDocument& doc) {
  WiFiClientSecure client; client.setInsecure();
  HTTPClient https; https.setConnectTimeout(8000); https.setTimeout(8000);
  if (!https.begin(client, url)) { Serial.println("begin() failed"); return false; }
  int code = https.GET();
  if (code != 200) { Serial.printf("HTTP %d\n", code); https.end(); return false; }
  String payload = https.getString();
  https.end();
  DeserializationError e = deserializeJson(doc, payload);
  if (e) { Serial.print("JSON: "); Serial.println(e.c_str()); return false; }
  return true;
}

bool geocodeZip(const String& zip) {
  String url = "https://api.zippopotam.us/us/" + zip;
  Serial.println("Geocode " + url);
  JsonDocument doc;
  if (!httpGetJson(url, doc)) return false;
  JsonVariant place = doc["places"][0];
  if (place.isNull()) return false;
  float la = String((const char*)(place["latitude"]  | "")).toFloat();
  float lo = String((const char*)(place["longitude"] | "")).toFloat();
  if (la == 0 && lo == 0) return false;
  gLat = la; gLon = lo; gZip = zip;
  gPlace = String((const char*)(place["place name"] | ""));
  prefs.putFloat("lat", gLat);
  prefs.putFloat("lon", gLon);
  prefs.putString("zip", gZip);
  prefs.putString("place", gPlace);
  Serial.printf("-> %.4f, %.4f  %s\n", gLat, gLon, gPlace.c_str());
  return true;
}

int hourIndexForNow(JsonDocument& doc) {
  String cur = String((const char*)(doc["current"]["time"] | "")).substring(0, 13);  // YYYY-MM-DDTHH
  JsonArray times = doc["hourly"]["time"].as<JsonArray>();
  int i = 0;
  for (JsonVariant t : times) {
    if (String((const char*)t).substring(0, 13) == cur) return i;
    i++;
  }
  return 0;
}

bool fetchWeather() {
  String url = "https://api.open-meteo.com/v1/forecast";
  url += "?latitude="  + String(gLat, 4);
  url += "&longitude=" + String(gLon, 4);
  url += "&current=temperature_2m,relative_humidity_2m,apparent_temperature,wind_speed_10m,wind_gusts_10m,precipitation,weather_code";
  url += "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_sum,precipitation_probability_max,et0_fao_evapotranspiration";
  url += "&hourly=soil_moisture_0_to_1cm,soil_moisture_1_to_3cm,soil_moisture_3_to_9cm,soil_moisture_9_to_27cm,soil_temperature_0cm,soil_temperature_6cm,soil_temperature_18cm";
  url += "&temperature_unit=fahrenheit&wind_speed_unit=mph&precipitation_unit=inch";
  url += "&timezone=auto&forecast_days=7&forecast_hours=24";

  Serial.println("Fetch " + url);
  JsonDocument doc;
  if (!httpGetJson(url, doc)) { wx.valid = false; return false; }

  wx.temp      = doc["current"]["temperature_2m"]       | NAN;
  wx.feels     = doc["current"]["apparent_temperature"] | NAN;
  wx.rh        = doc["current"]["relative_humidity_2m"] | NAN;
  wx.wind      = doc["current"]["wind_speed_10m"]       | NAN;
  wx.gust      = doc["current"]["wind_gusts_10m"]       | NAN;
  wx.precipNow = doc["current"]["precipitation"]        | NAN;
  wx.code      = doc["current"]["weather_code"]         | -1;

  int n = doc["daily"]["time"].size();
  if (n > 7) n = 7;
  wx.days = n;
  for (int i = 0; i < n; i++) {
    wx.dDate[i] = String((const char*)(doc["daily"]["time"][i] | ""));
    wx.dCode[i] = doc["daily"]["weather_code"][i]                  | -1;
    wx.dMax[i]  = doc["daily"]["temperature_2m_max"][i]            | NAN;
    wx.dMin[i]  = doc["daily"]["temperature_2m_min"][i]            | NAN;
    wx.dRain[i] = doc["daily"]["precipitation_sum"][i]             | NAN;
    wx.dProb[i] = doc["daily"]["precipitation_probability_max"][i] | NAN;
    wx.dEt0[i]  = doc["daily"]["et0_fao_evapotranspiration"][i]    | NAN;
  }

  int h = hourIndexForNow(doc);
  wx.sm[0] = doc["hourly"]["soil_moisture_0_to_1cm"][h]  | NAN;
  wx.sm[1] = doc["hourly"]["soil_moisture_1_to_3cm"][h]  | NAN;
  wx.sm[2] = doc["hourly"]["soil_moisture_3_to_9cm"][h]  | NAN;
  wx.sm[3] = doc["hourly"]["soil_moisture_9_to_27cm"][h] | NAN;
  wx.st[0] = doc["hourly"]["soil_temperature_0cm"][h]    | NAN;
  wx.st[1] = doc["hourly"]["soil_temperature_6cm"][h]    | NAN;
  wx.st[2] = doc["hourly"]["soil_temperature_18cm"][h]   | NAN;

  wx.valid = true;
  lastFetch = millis();
  Serial.printf("Now %.1fF feels %.1f RH %.0f wind %.1f\n", wx.temp, wx.feels, wx.rh, wx.wind);
  return true;
}

// =====================================================================
void clearContent() { tft.fillRect(0, CONTENT_Y, SCR_W, SCR_H - CONTENT_Y, BG); }

void drawTabs() {
  int w = SCR_W / 5;
  for (int i = 0; i < 5; i++) {
    int x = i * w;
    uint16_t bg = (i == curTab) ? TABSEL : TABBG;
    tft.fillRect(x, 0, w - 1, TABBAR_H, bg);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor((i == curTab) ? FG : DIM, bg);
    tft.drawString(TAB_NAMES[i], x + w / 2, TABBAR_H / 2, 2);
  }
}

void rowLV(int y, const char* label, const String& val, uint16_t vc = FG) {
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(DIM, BG);
  tft.drawString(label, 18, y + 6, 2);
  tft.setTextDatum(TR_DATUM);
  tft.setTextColor(vc, BG);
  tft.drawString(val, SCR_W - 18, y, 4);
}

void drawNoData() {
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(DIM, BG);
  tft.drawString("No data yet", SCR_W / 2, 240, 4);
}

void drawNow() {
  clearContent();
  if (!wx.valid) { drawNoData(); return; }
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(FG, BG);
  tft.drawString(f0(wx.temp), SCR_W / 2 - 24, 120, 7);
  tft.setTextDatum(ML_DATUM);
  tft.drawString("F", SCR_W / 2 + 66, 104, 4);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(ACCENT, BG);
  tft.drawString(wmo(wx.code), SCR_W / 2, 176, 4);
  int y = 212;
  rowLV(y, "Feels like", f0(wx.feels, " F"));                y += 40;
  rowLV(y, "Humidity",   f0(wx.rh, " %"));                   y += 40;
  rowLV(y, "Wind",       f1(wx.wind, " mph"));               y += 40;
  rowLV(y, "Gusts",      f1(wx.gust, " mph"));               y += 40;
  if (wx.days > 0) {
    rowLV(y, "High / Low", f0(wx.dMax[0]) + " / " + f0(wx.dMin[0]) + " F"); y += 40;
    rowLV(y, "Rain today", f2(wx.dRain[0], " in"));          y += 40;
  }
  tft.setTextDatum(BC_DATUM);
  tft.setTextColor(DIM, BG);
  String loc = gPlace.length() ? gPlace : (gZip.length() ? ("ZIP " + gZip) : (String(gLat, 2) + ", " + String(gLon, 2)));
  tft.drawString(loc, SCR_W / 2, SCR_H - 6, 2);
}

void drawDailyList(const char* title, bool water) {
  clearContent();
  tft.setTextDatum(TC_DATUM);
  tft.setTextColor(ACCENT, BG);
  tft.drawString(title, SCR_W / 2, 60, 4);
  if (!wx.valid) { drawNoData(); return; }
  int y = 100;
  tft.setTextColor(DIM, BG);
  tft.setTextDatum(TL_DATUM); tft.drawString("Day", 18, y, 2);
  if (water) {
    tft.setTextDatum(TC_DATUM); tft.drawString("ET0", 150, y, 2);
    tft.setTextDatum(TC_DATUM); tft.drawString("Rain", 220, y, 2);
    tft.setTextDatum(TR_DATUM); tft.drawString("Net", SCR_W - 18, y, 2);
  } else {
    tft.setTextDatum(TC_DATUM); tft.drawString("Chance", 185, y, 2);
    tft.setTextDatum(TR_DATUM); tft.drawString("Amount", SCR_W - 18, y, 2);
  }
  y += 30;
  for (int i = 0; i < wx.days; i++) {
    tft.setTextDatum(TL_DATUM); tft.setTextColor(FG, BG);
    tft.drawString(i == 0 ? "Today" : mmdd(wx.dDate[i]), 18, y, 2);
    if (water) {
      tft.setTextDatum(TC_DATUM); tft.setTextColor(FG, BG);
      tft.drawString(f2(wx.dEt0[i]), 150, y, 2);
      tft.setTextDatum(TC_DATUM);
      tft.drawString(f2(wx.dRain[i]), 220, y, 2);
      float bal = (isnan(wx.dRain[i]) || isnan(wx.dEt0[i])) ? NAN : (wx.dRain[i] - wx.dEt0[i]);
      tft.setTextDatum(TR_DATUM);
      tft.setTextColor(bal < 0 ? TFT_ORANGE : TFT_GREEN, BG);
      tft.drawString(f2(bal), SCR_W - 18, y, 2);
    } else {
      tft.setTextDatum(TC_DATUM); tft.setTextColor(FG, BG);
      tft.drawString(f0(wx.dProb[i], "%"), 185, y, 2);
      tft.setTextDatum(TR_DATUM); tft.setTextColor(ACCENT, BG);
      tft.drawString(f2(wx.dRain[i], " in"), SCR_W - 18, y, 2);
    }
    y += 42;
  }
}

void drawSoil() {
  clearContent();
  tft.setTextDatum(TC_DATUM);
  tft.setTextColor(ACCENT, BG);
  tft.drawString("Soil (current)", SCR_W / 2, 60, 4);
  if (!wx.valid) { drawNoData(); return; }
  int y = 110;
  tft.setTextDatum(TL_DATUM); tft.setTextColor(DIM, BG);
  tft.drawString("Moisture (vol %)", 18, y, 2); y += 30;
  rowLV(y, "0-1 cm",  f0(wx.sm[0] * 100.0, " %")); y += 36;
  rowLV(y, "1-3 cm",  f0(wx.sm[1] * 100.0, " %")); y += 36;
  rowLV(y, "3-9 cm",  f0(wx.sm[2] * 100.0, " %")); y += 36;
  rowLV(y, "9-27 cm", f0(wx.sm[3] * 100.0, " %")); y += 44;
  tft.setTextDatum(TL_DATUM); tft.setTextColor(DIM, BG);
  tft.drawString("Temperature", 18, y, 2); y += 30;
  rowLV(y, "Surface", f1(wx.st[0], " F")); y += 36;
  rowLV(y, "6 cm",    f1(wx.st[1], " F")); y += 36;
  rowLV(y, "18 cm",   f1(wx.st[2], " F")); y += 36;
}

// ---------- settings / ZIP keypad ----------
#define KP_X 16
#define KP_Y 215
#define KP_W 92
#define KP_H 58
#define KP_GX 6
#define KP_GY 8
const char* KP[4][3] = {{"1","2","3"},{"4","5","6"},{"7","8","9"},{"Clr","0","OK"}};

void kpRect(int i, int j, int& x, int& y) { x = KP_X + j * (KP_W + KP_GX); y = KP_Y + i * (KP_H + KP_GY); }

void drawEntry() {
  tft.fillRect(18, 150, SCR_W - 36, 46, TABBG);
  tft.drawRect(18, 150, SCR_W - 36, 46, DIM);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(FG, TABBG);
  tft.drawString(zipEntry.length() ? zipEntry : "_ _ _ _ _", SCR_W / 2, 172, 4);
}

void statusMsg(const String& m, uint16_t c) {
  tft.fillRect(18, 150, SCR_W - 36, 46, BG);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(c, BG);
  tft.drawString(m, SCR_W / 2, 172, 2);
}

void drawSettings() {
  clearContent();
  tft.setTextDatum(TC_DATUM);
  tft.setTextColor(ACCENT, BG);
  tft.drawString("Set location", SCR_W / 2, 58, 4);
  tft.setTextDatum(TC_DATUM); tft.setTextColor(DIM, BG);
  String cur = (gZip.length() ? ("ZIP " + gZip + "  ") : "") + String(gLat, 2) + ", " + String(gLon, 2);
  if (gPlace.length()) cur = gPlace + "  (" + cur + ")";
  tft.drawString(cur, SCR_W / 2, 92, 2);
  tft.setTextDatum(TL_DATUM); tft.setTextColor(DIM, BG);
  tft.drawString("Enter 5-digit ZIP:", 18, 128, 2);
  drawEntry();
  for (int i = 0; i < 4; i++) for (int j = 0; j < 3; j++) {
    int x, y; kpRect(i, j, x, y);
    bool special = (i == 3 && (j == 0 || j == 2));
    uint16_t bg = special ? TABSEL : TABBG;
    tft.fillRoundRect(x, y, KP_W, KP_H, 6, bg);
    tft.drawRoundRect(x, y, KP_W, KP_H, 6, DIM);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(FG, bg);
    tft.drawString(KP[i][j], x + KP_W / 2, y + KP_H / 2, 4);
  }
}

void drawCurrentTab() {
  switch (curTab) {
    case 0: drawNow(); break;
    case 1: drawDailyList("Rain forecast", false); break;
    case 2: drawSoil(); break;
    case 3: drawDailyList("Water: ET0 vs rain", true); break;
    case 4: drawSettings(); break;
  }
}

// =====================================================================
void handleSettingsTap(int x, int y) {
  for (int i = 0; i < 4; i++) for (int j = 0; j < 3; j++) {
    int bx, by; kpRect(i, j, bx, by);
    if (x >= bx && x < bx + KP_W && y >= by && y < by + KP_H) {
      const char* k = KP[i][j];
      if (!strcmp(k, "Clr")) {
        if (zipEntry.length()) zipEntry.remove(zipEntry.length() - 1);
        drawEntry();
      } else if (!strcmp(k, "OK")) {
        if (zipEntry.length() == 5) {
          statusMsg("Looking up...", ACCENT);
          if (geocodeZip(zipEntry)) {
            statusMsg("Saved! Fetching...", TFT_GREEN);
            fetchWeather();
            zipEntry = "";
            curTab = 0; drawTabs(); drawCurrentTab();
          } else {
            statusMsg("ZIP not found", TFT_RED);
          }
        } else {
          statusMsg("Need 5 digits", TFT_ORANGE);
        }
      } else {
        if (zipEntry.length() < 5) { zipEntry += k; drawEntry(); }
      }
      return;
    }
  }
}

void handleTap(int x, int y) {
  if (y < TABBAR_H) {
    int w = SCR_W / 5; int t = x / w;
    if (t < 0) t = 0; if (t > 4) t = 4;
    if (t != curTab) { curTab = t; drawTabs(); drawCurrentTab(); }
    return;
  }
  if (curTab == 4) handleSettingsTap(x, y);
}

// =====================================================================
void bootScreen(const char* msg, uint16_t c) {
  tft.fillScreen(BG);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(c, BG);
  tft.drawString(msg, SCR_W / 2, SCR_H / 2, 4);
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n=== CYD weather dashboard ===");

  pinMode(BL_PIN, OUTPUT); digitalWrite(BL_PIN, HIGH);
  tft.init(); tft.setRotation(0); tft.fillScreen(BG);

  Wire.begin(TOUCH_SDA, TOUCH_SCL);
  ts.begin(); ts.setRotation(ROTATION_NORMAL);

  prefs.begin("cyd", false);
  gLat   = prefs.getFloat("lat", WX_LATITUDE);
  gLon   = prefs.getFloat("lon", WX_LONGITUDE);
  gZip   = prefs.getString("zip", "");
  gPlace = prefs.getString("place", "");

  bootScreen("Connecting WiFi...", TFT_YELLOW);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) { delay(300); Serial.print("."); }
  Serial.println();
  if (WiFi.status() != WL_CONNECTED) {
    bootScreen("WiFi FAILED", TFT_RED);
    Serial.println("Check SSID/password in arduino_secrets.h");
    delay(1500);
  } else {
    Serial.print("WiFi OK, IP "); Serial.println(WiFi.localIP());
    bootScreen("Fetching weather...", TFT_GREEN);
    fetchWeather();
  }

  drawTabs();
  drawCurrentTab();
}

void loop() {
  ts.read();
  bool now = ts.isTouched;
  if (now && !wasTouched) {
    int x = (SCR_W - 1) - ts.points[0].x;   // GT911 reads 180 rotated vs display
    int y = (SCR_H - 1) - ts.points[0].y;
    handleTap(x, y);
  }
  wasTouched = now;

  if (WiFi.status() == WL_CONNECTED && millis() - lastFetch > 15UL * 60UL * 1000UL) {
    if (fetchWeather() && curTab != 4) drawCurrentTab();
  }
  delay(20);
}
