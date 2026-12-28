// CYD_Weather.ino -- on-device local weather dashboard for the ESP32-3248S035C
// "Cheap Yellow Display". Pulls Open-Meteo over WiFi.
//
// Tabs: Now (current) | Fcst (7-day: hi/lo, wind, humidity, dewpoint)
//       | Rain (past week + forecast, scrollable) | Soil (current, inches)
//       | Water (running balance, scrollable) | Set (ZIP location, saved to flash).
//
// Backlight dims at night (local time from the weather feed). Optional PIR
// motion-wake: wire a 3.3V PIR to PIR_PIN and set USE_PIR 1.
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
#define BL_CH  0          // LEDC channel for backlight PWM
#define TOUCH_SDA 33
#define TOUCH_SCL 32
#define TOUCH_INT 21
#define TOUCH_RST 25
#define TOUCH_W 320
#define TOUCH_H 480

// ---------- dimming / motion ----------
#define DAY_BRI    255    // daytime backlight (0-255)
#define NIGHT_BRI  20     // nighttime backlight
#define NIGHT_START 21    // dim from 9 pm
#define NIGHT_END   6     // back to bright at 6 am
#define USE_PIR    0      // set to 1 after wiring a PIR motion sensor to PIR_PIN
#define PIR_PIN    22
#define WAKE_MS    20000  // motion keeps the screen bright this long (ms)

TFT_eSPI tft = TFT_eSPI();
TAMC_GT911 ts = TAMC_GT911(TOUCH_SDA, TOUCH_SCL, TOUCH_INT, TOUCH_RST, TOUCH_W, TOUCH_H);
Preferences prefs;

// ---------- layout ----------
#define SCR_W 320
#define SCR_H 480
#define TABBAR_H 48
#define CONTENT_Y 52
#define NTABS 6

#define BG      TFT_BLACK
#define FG      TFT_WHITE
#define ACCENT  TFT_CYAN
#define DIM     0x8410
#define TABBG   0x18E3
#define TABSEL  0x02B5
#define CLOUDC  0xC618    // light grey

const char* TAB_NAMES[NTABS] = {"Now", "Fcst", "Rain", "Soil", "Water", "Set"};
int curTab = 0;

// scrollable-list viewport (Rain + Water); leaves room for the location footer
#define LIST_TOP 118
#define LIST_BOT 456
#define LIST_ROWH 34

// how often to re-fetch data, in minutes (Open-Meteo updates upstream ~every 15 min)
#define REFRESH_MIN 5

// ---------- location ----------
float  gLat = WX_LATITUDE;
float  gLon = WX_LONGITUDE;
String gZip = "";
String gPlace = "";
String gState = "";

// ---------- weather data ----------
// Daily window holds ~7 past days + today + ~6 forecast days; todayIdx marks today.
struct Wx {
  bool  valid = false;
  float temp = NAN, feels = NAN, dew = NAN, rh = NAN, wind = NAN, gust = NAN, precipNow = NAN;
  int   code = -1;
  int   n = 0;           // number of days in the window
  int   todayIdx = 0;    // index of today within the window
  String date[24];
  int   dcode[24];
  float dmax[24], dmin[24], drain[24], dprob[24], det0[24], ddef[24];
  float dwind[24], dhum[24], ddwp[24];  // daily wind max, humidity mean, dewpoint mean
  float sm[4] = {NAN, NAN, NAN, NAN};   // soil moisture 0-1,1-3,3-9,9-27 cm (m3/m3)
  float st[3] = {NAN, NAN, NAN};        // soil temp 0,6,18 cm (F)
} wx;

// ---------- input / state ----------
bool wasTouched = false;
int  pressX = 0, pressY = 0, lastDragY = 0, dragAccum = 0;
bool dragging = false;
int  scrollRow = 0;
String zipEntry = "";
unsigned long lastFetch = 0;
int  gHour = 12;                 // local hour from the weather feed
int  curBri = -1;
unsigned long lastMotion = 0;
unsigned long lastClockDraw = 0;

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

String mmdd(const String& iso) {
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
  gState = String((const char*)(place["state abbreviation"] | ""));
  prefs.putFloat("lat", gLat);
  prefs.putFloat("lon", gLon);
  prefs.putString("zip", gZip);
  prefs.putString("place", gPlace);
  prefs.putString("st", gState);
  Serial.printf("-> %.4f, %.4f  %s, %s\n", gLat, gLon, gPlace.c_str(), gState.c_str());
  return true;
}

int hourIndex(JsonDocument& doc, const String& h13) {
  JsonArray times = doc["hourly"]["time"].as<JsonArray>();
  int i = 0;
  for (JsonVariant t : times) {
    if (String((const char*)t).substring(0, 13) == h13) return i;
    i++;
  }
  return 0;
}

bool fetchWeather() {
  String base = "https://api.open-meteo.com/v1/forecast";
  base += "?latitude="  + String(gLat, 4);
  base += "&longitude=" + String(gLon, 4);

  // ---------- call 1: current + daily core (15 days history + 7 forecast) ----------
  String u1 = base;
  u1 += "&current=temperature_2m,relative_humidity_2m,apparent_temperature,dew_point_2m,wind_speed_10m,wind_gusts_10m,precipitation,weather_code";
  u1 += "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_sum,precipitation_probability_max,et0_fao_evapotranspiration";
  u1 += "&temperature_unit=fahrenheit&wind_speed_unit=mph&precipitation_unit=inch";
  u1 += "&timezone=auto&past_days=15&forecast_days=7";

  Serial.println("Fetch(1) " + u1);
  JsonDocument d1;
  if (!httpGetJson(u1, d1)) { wx.valid = false; return false; }

  wx.temp      = d1["current"]["temperature_2m"]       | NAN;
  wx.feels     = d1["current"]["apparent_temperature"] | NAN;
  wx.dew       = d1["current"]["dew_point_2m"]         | NAN;
  wx.rh        = d1["current"]["relative_humidity_2m"] | NAN;
  wx.wind      = d1["current"]["wind_speed_10m"]       | NAN;
  wx.gust      = d1["current"]["wind_gusts_10m"]       | NAN;
  wx.precipNow = d1["current"]["precipitation"]        | NAN;
  wx.code      = d1["current"]["weather_code"]         | -1;

  String nowTime = String((const char*)(d1["current"]["time"] | ""));
  String today   = nowTime.substring(0, 10);
  String nowH13  = nowTime.substring(0, 13);
  if (nowTime.length() >= 13) gHour = nowTime.substring(11, 13).toInt();

  const int MAXD = 40;
  int total = d1["daily"]["time"].size();
  if (total > MAXD) total = MAXD;
  String aDate[MAXD]; int aCode[MAXD];
  float aMax[MAXD], aMin[MAXD], aRain[MAXD], aProb[MAXD], aEt0[MAXD], aDef[MAXD];
  for (int i = 0; i < total; i++) {
    aDate[i] = String((const char*)(d1["daily"]["time"][i] | ""));
    aCode[i] = d1["daily"]["weather_code"][i]                  | -1;
    aMax[i]  = d1["daily"]["temperature_2m_max"][i]            | NAN;
    aMin[i]  = d1["daily"]["temperature_2m_min"][i]            | NAN;
    aRain[i] = d1["daily"]["precipitation_sum"][i]             | NAN;
    aProb[i] = d1["daily"]["precipitation_probability_max"][i] | NAN;
    aEt0[i]  = d1["daily"]["et0_fao_evapotranspiration"][i]    | NAN;
  }

  // running soil-water balance across the full series (cap at 0)
  float bal = 0;
  for (int i = 0; i < total; i++) {
    float r = isnan(aRain[i]) ? 0 : aRain[i];
    float e = isnan(aEt0[i])  ? 0 : aEt0[i];
    bal += r - e;
    if (bal > 0) bal = 0;
    aDef[i] = bal;
  }

  // locate today, build a window: 7 past days .. 6 forecast days
  int ti = -1;
  for (int i = 0; i < total; i++) if (aDate[i] == today) { ti = i; break; }
  if (ti < 0) ti = (total > 7) ? total - 7 : 0;
  int start = ti - 7; if (start < 0) start = 0;
  int end   = ti + 6; if (end > total - 1) end = total - 1;
  wx.n = end - start + 1;
  wx.todayIdx = ti - start;
  for (int i = 0; i < wx.n; i++) {
    int k = start + i;
    wx.date[i] = aDate[k]; wx.dcode[i] = aCode[k];
    wx.dmax[i] = aMax[k]; wx.dmin[i] = aMin[k];
    wx.drain[i] = aRain[k]; wx.dprob[i] = aProb[k];
    wx.det0[i] = aEt0[k]; wx.ddef[i] = aDef[k];
    wx.dwind[i] = NAN; wx.dhum[i] = NAN; wx.ddwp[i] = NAN;
  }

  // ---------- call 3: daily wind / humidity / dewpoint (isolated; optional) ----------
  String u3 = base;
  u3 += "&daily=wind_speed_10m_max,relative_humidity_2m_mean,dew_point_2m_mean";
  u3 += "&temperature_unit=fahrenheit&wind_speed_unit=mph&timezone=auto&past_days=15&forecast_days=7";
  Serial.println("Fetch(3) " + u3);
  JsonDocument d3;
  if (httpGetJson(u3, d3)) {
    int t3 = d3["daily"]["time"].size();
    for (int i = 0; i < wx.n; i++) {
      int k = start + i;
      if (k >= 0 && k < t3) {
        wx.dwind[i] = d3["daily"]["wind_speed_10m_max"][k]       | NAN;
        wx.dhum[i]  = d3["daily"]["relative_humidity_2m_mean"][k] | NAN;
        wx.ddwp[i]  = d3["daily"]["dew_point_2m_mean"][k]         | NAN;
      }
    }
  }

  // ---------- call 2: current-hour soil ----------
  String u2 = base;
  u2 += "&hourly=soil_moisture_0_to_1cm,soil_moisture_1_to_3cm,soil_moisture_3_to_9cm,soil_moisture_9_to_27cm,soil_temperature_0cm,soil_temperature_6cm,soil_temperature_18cm";
  u2 += "&temperature_unit=fahrenheit&timezone=auto&forecast_hours=24";
  Serial.println("Fetch(2) " + u2);
  JsonDocument d2;
  if (httpGetJson(u2, d2)) {
    int h = hourIndex(d2, nowH13);
    wx.sm[0] = d2["hourly"]["soil_moisture_0_to_1cm"][h]  | NAN;
    wx.sm[1] = d2["hourly"]["soil_moisture_1_to_3cm"][h]  | NAN;
    wx.sm[2] = d2["hourly"]["soil_moisture_3_to_9cm"][h]  | NAN;
    wx.sm[3] = d2["hourly"]["soil_moisture_9_to_27cm"][h] | NAN;
    wx.st[0] = d2["hourly"]["soil_temperature_0cm"][h]    | NAN;
    wx.st[1] = d2["hourly"]["soil_temperature_6cm"][h]    | NAN;
    wx.st[2] = d2["hourly"]["soil_temperature_18cm"][h]   | NAN;
  }

  wx.valid = true;
  lastFetch = millis();
  Serial.printf("Now %.1fF feels %.1f dew %.1f RH %.0f wind %.1f balToday %.2f hr=%d n=%d\n",
                wx.temp, wx.feels, wx.dew, wx.rh, wx.wind,
                wx.n ? wx.ddef[wx.todayIdx] : 0.0, gHour, wx.n);
  return true;
}

// =====================================================================
// backlight / brightness (LEDC API differs between ESP32 core 2.x and 3.x)
void blWrite(int duty) {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWrite(BL_PIN, duty);
#else
  ledcWrite(BL_CH, duty);
#endif
}

void applyBrightness() {
  bool night = (gHour >= NIGHT_START || gHour < NIGHT_END);
  int b = night ? NIGHT_BRI : DAY_BRI;
#if USE_PIR
  if (millis() - lastMotion < WAKE_MS) b = DAY_BRI;
#endif
  if (b != curBri) { blWrite(b); curBri = b; }
}

// ---------- weather icons ----------
void drawSun(int cx, int cy, int r, uint16_t col) {
  tft.fillCircle(cx, cy, r, col);
  for (int a = 0; a < 360; a += 45) {
    float rad = a * 0.01745329;
    tft.drawLine(cx + cosf(rad) * (r + 3), cy + sinf(rad) * (r + 3),
                 cx + cosf(rad) * (r + 7), cy + sinf(rad) * (r + 7), col);
  }
}
void drawCloud(int cx, int cy, int w, uint16_t col) {
  int r = w / 3;
  tft.fillCircle(cx - r, cy, r, col);
  tft.fillCircle(cx + r, cy, (int)(r * 0.85), col);
  tft.fillCircle(cx, cy - (int)(r * 0.7), (int)(r * 1.05), col);
  tft.fillRect(cx - r, cy, 2 * r, r, col);
}
void drawWxIcon(int cx, int cy, int scale, int code) {
  int r = scale / 3;
  if (code <= 1) { drawSun(cx, cy, scale / 2, TFT_YELLOW); return; }
  if (code == 2) { drawSun(cx - scale / 3, cy - scale / 4, scale / 4, TFT_YELLOW);
                   drawCloud(cx + scale / 6, cy + scale / 6, scale, CLOUDC); return; }
  if (code == 3 || code == 45 || code == 48) {
    drawCloud(cx, cy, scale, CLOUDC);
    if (code >= 45) for (int i = 0; i < 2; i++) tft.drawLine(cx - r, cy + r + 4 + i * 4, cx + r, cy + r + 4 + i * 4, CLOUDC);
    return;
  }
  if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82)) {
    drawCloud(cx, cy - 2, scale, CLOUDC);
    int yb = cy - 2 + r;
    for (int i = 0; i < 3; i++) { int x = cx - r + i * r; tft.drawLine(x, yb + 3, x - 3, yb + 10, ACCENT); }
    return;
  }
  if ((code >= 71 && code <= 77) || code == 85 || code == 86) {
    drawCloud(cx, cy - 2, scale, CLOUDC);
    int yb = cy - 2 + r;
    for (int i = 0; i < 3; i++) { int x = cx - r + i * r; tft.fillCircle(x, yb + 6, 2, FG); }
    return;
  }
  if (code >= 95) {
    drawCloud(cx, cy - 2, scale, CLOUDC);
    int yb = cy - 2 + r;
    tft.fillTriangle(cx - 2, yb + 2, cx + 4, yb + 2, cx - 1, yb + 9, TFT_YELLOW);
    tft.fillTriangle(cx - 1, yb + 6, cx + 5, yb + 6, cx, yb + 13, TFT_YELLOW);
    return;
  }
  drawCloud(cx, cy, scale, CLOUDC);
}

// =====================================================================
void clearContent() { tft.fillRect(0, CONTENT_Y, SCR_W, SCR_H - CONTENT_Y, BG); }

void drawTabs() {
  int w = SCR_W / NTABS;
  for (int i = 0; i < NTABS; i++) {
    int x = i * w;
    uint16_t bg = (i == curTab) ? TABSEL : TABBG;
    tft.fillRect(x, 0, w - 1, TABBAR_H, bg);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor((i == curTab) ? FG : DIM, bg);
    tft.drawString(TAB_NAMES[i], x + w / 2, TABBAR_H / 2, 2);
  }
}

void drawLocFooter() {
  tft.setTextDatum(BC_DATUM);
  tft.setTextColor(DIM, BG);
  String loc;
  if (gPlace.length()) { loc = gPlace; if (gState.length()) loc += ", " + gState; }
  else if (gZip.length()) loc = "ZIP " + gZip;
  else loc = String(gLat, 2) + ", " + String(gLon, 2);
  tft.drawString(loc, SCR_W / 2, SCR_H - 4, 2);
}

void drawUpdated() {
  tft.fillRect(0, SCR_H - 18, 78, 18, BG);
  tft.setTextDatum(BL_DATUM);
  tft.setTextColor(DIM, BG);
  String s;
  if (!wx.valid) s = "no data";
  else { unsigned long m = (millis() - lastFetch) / 60000UL; s = "upd " + String((unsigned long)m) + "m"; }
  tft.drawString(s, 6, SCR_H - 3, 2);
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

void drawScrollbar() {
  int vis = (LIST_BOT - LIST_TOP) / LIST_ROWH;
  int maxStart = wx.n - vis; if (maxStart <= 0) return;
  int trackH = LIST_BOT - LIST_TOP;
  tft.fillRect(SCR_W - 6, LIST_TOP, 4, trackH, TABBG);
  int thumbH = trackH * vis / wx.n; if (thumbH < 16) thumbH = 16;
  int thumbY = LIST_TOP + (trackH - thumbH) * scrollRow / maxStart;
  tft.fillRect(SCR_W - 6, thumbY, 4, thumbH, ACCENT);
}

// ---------- Now (current) ----------
void drawCurrent() {
  clearContent();
  if (!wx.valid) { drawNoData(); drawUpdated(); return; }
  int ti = wx.todayIdx;
  drawWxIcon(58, 116, 34, wx.code);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(FG, BG);
  tft.drawString(f1(wx.temp), SCR_W / 2 - 24, 116, 7);
  tft.setTextDatum(ML_DATUM);
  tft.drawString("F", SCR_W / 2 + 98, 100, 4);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(ACCENT, BG);
  tft.drawString(wmo(wx.code), SCR_W / 2, 168, 4);
  int y = 200;
  rowLV(y, "Feels like", f1(wx.feels, " F"));  y += 37;
  rowLV(y, "Dew point",  f1(wx.dew, " F"));    y += 37;
  rowLV(y, "Humidity",   f1(wx.rh, " %"));     y += 37;
  rowLV(y, "Wind",       f1(wx.wind, " mph")); y += 37;
  rowLV(y, "Gusts",      f1(wx.gust, " mph")); y += 37;
  if (wx.n > 0) {
    rowLV(y, "High / Low", f1(wx.dmax[ti]) + " / " + f1(wx.dmin[ti])); y += 37;
    rowLV(y, "Rain today", f2(wx.drain[ti], " in")); y += 37;
  }
  drawLocFooter();
  drawUpdated();
}

// ---------- Fcst (7-day: hi/lo, wind, humidity, dewpoint) ----------
void drawForecast() {
  clearContent();
  tft.setTextDatum(TC_DATUM);
  tft.setTextColor(ACCENT, BG);
  tft.drawString("7-day forecast", SCR_W / 2, 58, 4);
  if (!wx.valid) { drawNoData(); drawUpdated(); return; }
  int y = 86;
  for (int i = wx.todayIdx; i < wx.n && i <= wx.todayIdx + 6; i++) {
    tft.setTextDatum(TL_DATUM); tft.setTextColor(FG, BG);
    tft.drawString(i == wx.todayIdx ? "Today" : mmdd(wx.date[i]), 18, y, 4);
    drawWxIcon(158, y + 13, 18, wx.dcode[i]);
    tft.setTextDatum(TR_DATUM); tft.setTextColor(FG, BG);
    tft.drawString(f0(wx.dmax[i]) + " / " + f0(wx.dmin[i]), SCR_W - 18, y, 4);
    int y2 = y + 27;
    tft.setTextColor(DIM, BG);
    tft.setTextDatum(TL_DATUM); tft.drawString("Wind " + f0(wx.dwind[i]) + " mph", 18, y2, 2);
    tft.setTextDatum(TC_DATUM); tft.drawString("RH " + f0(wx.dhum[i], "%"), 182, y2, 2);
    tft.setTextDatum(TR_DATUM); tft.drawString("Dew " + f0(wx.ddwp[i]), SCR_W - 18, y2, 2);
    y += 50;
  }
  drawLocFooter();
  drawUpdated();
}

// ---------- Rain (past week + forecast, scrollable) ----------
void drawRain() {
  clearContent();
  tft.setTextDatum(TC_DATUM);
  tft.setTextColor(ACCENT, BG);
  tft.drawString("Rain", SCR_W / 2, 58, 4);
  if (!wx.valid) { drawNoData(); drawUpdated(); return; }
  tft.setTextDatum(TC_DATUM); tft.setTextColor(DIM, BG);
  tft.drawString("past week + forecast", SCR_W / 2, 84, 2);
  tft.setTextColor(DIM, BG);
  tft.setTextDatum(TL_DATUM); tft.drawString("Day", 18, 100, 2);
  tft.setTextDatum(TC_DATUM); tft.drawString("Chance", 170, 100, 2);
  tft.setTextDatum(TR_DATUM); tft.drawString("Amount", SCR_W - 24, 100, 2);

  int vis = (LIST_BOT - LIST_TOP) / LIST_ROWH;
  for (int r = 0; r < vis; r++) {
    int idx = scrollRow + r;
    if (idx >= wx.n) break;
    int y = LIST_TOP + r * LIST_ROWH;
    bool isToday = (idx == wx.todayIdx);
    bool past = (idx < wx.todayIdx);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(isToday ? ACCENT : FG, BG);
    tft.drawString(isToday ? "Today" : mmdd(wx.date[idx]), 18, y, 2);
    tft.setTextDatum(TC_DATUM); tft.setTextColor(past ? DIM : FG, BG);
    tft.drawString(past ? "--" : f0(wx.dprob[idx], "%"), 170, y, 2);
    tft.setTextDatum(TR_DATUM);
    tft.setTextColor((wx.drain[idx] > 0.004) ? ACCENT : DIM, BG);
    tft.drawString(f2(wx.drain[idx]), SCR_W - 24, y, 2);
  }
  drawScrollbar();
  drawLocFooter();
  drawUpdated();
}

// ---------- Soil ----------
void drawSoil() {
  clearContent();
  tft.setTextDatum(TC_DATUM);
  tft.setTextColor(ACCENT, BG);
  tft.drawString("Soil (current)", SCR_W / 2, 60, 4);
  if (!wx.valid) { drawNoData(); drawUpdated(); return; }
  int y = 104;
  tft.setTextDatum(TL_DATUM); tft.setTextColor(DIM, BG);
  tft.drawString("Moisture (vol %)", 18, y, 2); y += 30;
  rowLV(y, "0-0.4 in",   f2(wx.sm[0] * 100.0, " %")); y += 36;
  rowLV(y, "0.4-1.2 in", f2(wx.sm[1] * 100.0, " %")); y += 36;
  rowLV(y, "1.2-3.5 in", f2(wx.sm[2] * 100.0, " %")); y += 36;
  rowLV(y, "3.5-10.6 in", f2(wx.sm[3] * 100.0, " %")); y += 42;
  tft.setTextDatum(TL_DATUM); tft.setTextColor(DIM, BG);
  tft.drawString("Temperature", 18, y, 2); y += 30;
  rowLV(y, "Surface", f1(wx.st[0], " F")); y += 36;
  rowLV(y, "2.4 in",  f1(wx.st[1], " F")); y += 36;
  rowLV(y, "7.1 in",  f1(wx.st[2], " F")); y += 36;
  drawLocFooter();
  drawUpdated();
}

// ---------- Water (running balance, past week + forecast, scrollable) ----------
void drawWater() {
  clearContent();
  tft.setTextDatum(TC_DATUM);
  tft.setTextColor(ACCENT, BG);
  tft.drawString("Water balance", SCR_W / 2, 58, 4);
  if (!wx.valid) { drawNoData(); drawUpdated(); return; }
  tft.setTextDatum(TC_DATUM); tft.setTextColor(DIM, BG);
  tft.drawString("running balance since last rain (in)", SCR_W / 2, 84, 2);
  tft.setTextColor(DIM, BG);
  tft.setTextDatum(TL_DATUM); tft.drawString("Day", 18, 100, 2);
  tft.setTextDatum(TC_DATUM); tft.drawString("ET0", 140, 100, 2);
  tft.setTextDatum(TC_DATUM); tft.drawString("Rain", 205, 100, 2);
  tft.setTextDatum(TR_DATUM); tft.drawString("Bal", SCR_W - 24, 100, 2);

  int vis = (LIST_BOT - LIST_TOP) / LIST_ROWH;
  for (int r = 0; r < vis; r++) {
    int idx = scrollRow + r;
    if (idx >= wx.n) break;
    int y = LIST_TOP + r * LIST_ROWH;
    bool isToday = (idx == wx.todayIdx);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(isToday ? ACCENT : FG, BG);
    tft.drawString(isToday ? "Today" : mmdd(wx.date[idx]), 18, y, 2);
    tft.setTextDatum(TC_DATUM); tft.setTextColor(FG, BG);
    tft.drawString(f2(wx.det0[idx]), 140, y, 2);
    tft.setTextDatum(TC_DATUM);
    tft.drawString(f2(wx.drain[idx]), 205, y, 2);
    float b = wx.ddef[idx];
    uint16_t c = (b <= -1.0) ? TFT_RED : (b < -0.01 ? TFT_ORANGE : TFT_GREEN);
    tft.setTextDatum(TR_DATUM); tft.setTextColor(c, BG);
    tft.drawString(f2(b), SCR_W - 24, y, 2);
  }
  drawScrollbar();
  drawLocFooter();
  drawUpdated();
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
  String cur = gPlace.length() ? gPlace : (gZip.length() ? ("ZIP " + gZip) : "");
  if (gState.length()) cur += ", " + gState;
  cur += "  " + String(gLat, 2) + ", " + String(gLon, 2);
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
    case 0: drawCurrent();  break;
    case 1: drawForecast(); break;
    case 2: drawRain();     break;
    case 3: drawSoil();     break;
    case 4: drawWater();    break;
    case 5: drawSettings(); break;
  }
}

bool isScrollTab(int t) { return (t == 2 || t == 4); }

void clampScroll() {
  int vis = (LIST_BOT - LIST_TOP) / LIST_ROWH;
  int maxStart = wx.n - vis; if (maxStart < 0) maxStart = 0;
  if (scrollRow < 0) scrollRow = 0;
  if (scrollRow > maxStart) scrollRow = maxStart;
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
    int w = SCR_W / NTABS; int t = x / w;
    if (t < 0) t = 0; if (t > NTABS - 1) t = NTABS - 1;
    if (t != curTab) {
      curTab = t;
      scrollRow = isScrollTab(t) ? wx.todayIdx : 0;
      clampScroll();
      drawTabs(); drawCurrentTab();
    }
    return;
  }
  if (curTab == 5) handleSettingsTap(x, y);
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

#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttach(BL_PIN, 5000, 8);
#else
  ledcSetup(BL_CH, 5000, 8);
  ledcAttachPin(BL_PIN, BL_CH);
#endif
  blWrite(DAY_BRI);
  curBri = DAY_BRI;
#if USE_PIR
  pinMode(PIR_PIN, INPUT);
#endif

  tft.init(); tft.setRotation(0); tft.fillScreen(BG);

  Wire.begin(TOUCH_SDA, TOUCH_SCL);
  ts.begin(); ts.setRotation(ROTATION_NORMAL);

  prefs.begin("cyd", false);
  gLat   = prefs.getFloat("lat", WX_LATITUDE);
  gLon   = prefs.getFloat("lon", WX_LONGITUDE);
  gZip   = prefs.getString("zip", "");
  gPlace = prefs.getString("place", "");
  gState = prefs.getString("st", "");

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
  if (now) {
    int tx = (SCR_W - 1) - ts.points[0].x;   // GT911 reads 180 rotated vs display
    int ty = (SCR_H - 1) - ts.points[0].y;
    if (!wasTouched) {
      pressX = tx; pressY = ty; lastDragY = ty; dragAccum = 0; dragging = false;
    } else if (isScrollTab(curTab) && pressY >= LIST_TOP) {   // drag-scroll the list
      dragAccum += ty - lastDragY; lastDragY = ty;
      bool changed = false;
      while (dragAccum <= -LIST_ROWH) { scrollRow++; dragAccum += LIST_ROWH; changed = true; dragging = true; }
      while (dragAccum >=  LIST_ROWH) { scrollRow--; dragAccum -= LIST_ROWH; changed = true; dragging = true; }
      if (changed) { clampScroll(); drawCurrentTab(); }
    }
  } else {
    if (wasTouched && !dragging) handleTap(pressX, pressY);
  }
  wasTouched = now;

#if USE_PIR
  if (digitalRead(PIR_PIN) == HIGH) lastMotion = millis();
#endif
  applyBrightness();

  if (millis() - lastClockDraw > 30000) { lastClockDraw = millis(); if (curTab != 5) drawUpdated(); }

  if (WiFi.status() == WL_CONNECTED && millis() - lastFetch > (unsigned long)REFRESH_MIN * 60UL * 1000UL) {
    if (fetchWeather() && curTab != 5) drawCurrentTab();
  }
  delay(20);
}
