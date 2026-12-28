// CYD_Weather.ino -- Open-Meteo fetch test for the ESP32-3248S035C "Cheap Yellow Display"
// Step 1 of the weather dashboard: connect to WiFi, pull one Open-Meteo call,
// print everything to Serial (115200), and show a basic readout on screen.
// Board: ESP32 Dev Module. Needs TFT_eSPI, ArduinoJson, and arduino_secrets.h.
//
// Copy arduino_secrets.example.h to arduino_secrets.h in this folder and fill in
// your WiFi + location. arduino_secrets.h is gitignored and never committed.

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <TFT_eSPI.h>
#include "arduino_secrets.h"

#define BL_PIN 27
TFT_eSPI tft = TFT_eSPI();
unsigned long lastFetch = 0;

void showStatus(const char* msg, uint16_t color) {
  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(color, TFT_BLACK);
  tft.drawString(msg, tft.width() / 2, tft.height() / 2, 4);
}

bool fetchWeather() {
  String url = "https://api.open-meteo.com/v1/forecast";
  url += "?latitude=" + String(WX_LATITUDE, 4);
  url += "&longitude=" + String(WX_LONGITUDE, 4);
  url += "&current=temperature_2m,relative_humidity_2m,wind_speed_10m,precipitation,weather_code";
  url += "&daily=et0_fao_evapotranspiration,precipitation_sum,precipitation_probability_max,temperature_2m_max,temperature_2m_min";
  url += "&hourly=soil_moisture_3_to_9cm,soil_temperature_6cm";
  url += "&temperature_unit=fahrenheit&wind_speed_unit=mph&precipitation_unit=inch";
  url += "&timezone=auto&forecast_days=1";

  Serial.println("GET " + url);

  WiFiClientSecure client;
  client.setInsecure();                 // skip cert check (fine for a public API)
  HTTPClient https;
  if (!https.begin(client, url)) { Serial.println("https.begin() failed"); return false; }
  int code = https.GET();
  Serial.printf("HTTP %d\n", code);
  if (code != 200) { https.end(); return false; }

  String payload = https.getString();
  https.end();

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, payload);
  if (err) { Serial.print("JSON parse failed: "); Serial.println(err.c_str()); return false; }

  float temp  = doc["current"]["temperature_2m"]       | NAN;
  float rh    = doc["current"]["relative_humidity_2m"] | NAN;
  float wind  = doc["current"]["wind_speed_10m"]       | NAN;
  float pnow  = doc["current"]["precipitation"]        | NAN;

  float et0   = doc["daily"]["et0_fao_evapotranspiration"][0]  | NAN;
  float psum  = doc["daily"]["precipitation_sum"][0]           | NAN;
  float pprob = doc["daily"]["precipitation_probability_max"][0]| NAN;
  float tmax  = doc["daily"]["temperature_2m_max"][0]          | NAN;
  float tmin  = doc["daily"]["temperature_2m_min"][0]          | NAN;

  float soilm = doc["hourly"]["soil_moisture_3_to_9cm"][0]     | NAN;
  float soilt = doc["hourly"]["soil_temperature_6cm"][0]       | NAN;

  Serial.println("----- Open-Meteo -----");
  Serial.printf("Now:   %.1f F, RH %.0f%%, wind %.1f mph, precip %.2f in\n", temp, rh, wind, pnow);
  Serial.printf("Today: ET0 %.2f in, rain %.2f in, chance %.0f%%, Hi %.0f / Lo %.0f F\n", et0, psum, pprob, tmax, tmin);
  Serial.printf("Soil:  moisture %.3f m3/m3, temp %.1f F\n", soilm, soilt);

  // --- basic on-screen readout (portrait 320x480) ---
  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(TC_DATUM);
  tft.setTextColor(TFT_CYAN, TFT_BLACK);
  tft.drawString("NOW", tft.width() / 2, 12, 4);

  char nbuf[8];
  sprintf(nbuf, "%d", (int)round(temp));
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextDatum(MC_DATUM);
  tft.drawString(nbuf, tft.width() / 2 - 24, 96, 6);
  tft.setTextDatum(ML_DATUM);
  tft.drawString("F", tft.width() / 2 + 44, 96, 4);

  tft.setTextDatum(TL_DATUM);
  char buf[40];
  int x = 24, y = 160;
  sprintf(buf, "Humidity   %.0f %%",  rh);    tft.drawString(buf, x, y, 4); y += 38;
  sprintf(buf, "Wind       %.1f mph", wind);  tft.drawString(buf, x, y, 4); y += 38;
  sprintf(buf, "Rain today %.2f in",  psum);  tft.drawString(buf, x, y, 4); y += 38;
  sprintf(buf, "Rain prob  %.0f %%",  pprob); tft.drawString(buf, x, y, 4); y += 38;
  sprintf(buf, "ET0 today  %.2f in",  et0);   tft.drawString(buf, x, y, 4); y += 38;
  sprintf(buf, "Soil temp  %.1f F",   soilt); tft.drawString(buf, x, y, 4); y += 38;
  sprintf(buf, "Soil moist %.2f",     soilm); tft.drawString(buf, x, y, 4); y += 38;

  return true;
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println();
  Serial.println("=== CYD weather test ===");

  pinMode(BL_PIN, OUTPUT);
  digitalWrite(BL_PIN, HIGH);
  tft.init();
  tft.setRotation(0);

  showStatus("Connecting WiFi...", TFT_YELLOW);
  Serial.printf("Connecting to \"%s\"\n", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) {
    delay(300); Serial.print(".");
  }
  Serial.println();

  if (WiFi.status() != WL_CONNECTED) {
    showStatus("WiFi FAILED", TFT_RED);
    Serial.println("WiFi failed -- check SSID/password in arduino_secrets.h");
    return;
  }
  Serial.print("WiFi OK, IP: "); Serial.println(WiFi.localIP());

  showStatus("Fetching weather...", TFT_GREEN);
  delay(400);
  if (fetchWeather()) {
    lastFetch = millis();
  } else {
    showStatus("Fetch FAILED", TFT_RED);
    Serial.println("Weather fetch failed -- see messages above.");
  }
}

void loop() {
  // refresh every 15 minutes
  if (WiFi.status() == WL_CONNECTED && millis() - lastFetch > 15UL * 60UL * 1000UL) {
    if (fetchWeather()) lastFetch = millis();
  }
  delay(1000);
}
