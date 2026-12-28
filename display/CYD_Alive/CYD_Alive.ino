// CYD_Alive.ino -- hardware alive test for the ESP32-3248S035C "Cheap Yellow Display"
// Confirms the screen (ST7796) and capacitive touch (GT911) both work.
// Board: ESP32 Dev Module. Needs TFT_eSPI (its User_Setup.h set for this board)
// and the TAMC_GT911 library.

#include <TFT_eSPI.h>
#include <Wire.h>
#include <TAMC_GT911.h>

// GT911 capacitive touch pins for the ESP32-3248S035C
#define TOUCH_SDA 33
#define TOUCH_SCL 32
#define TOUCH_INT 21
#define TOUCH_RST 25
#define TOUCH_WIDTH  320
#define TOUCH_HEIGHT 480

#define BL_PIN 27  // backlight

TFT_eSPI tft = TFT_eSPI();
TAMC_GT911 ts = TAMC_GT911(TOUCH_SDA, TOUCH_SCL, TOUCH_INT, TOUCH_RST, TOUCH_WIDTH, TOUCH_HEIGHT);

const uint16_t dotColors[] = {TFT_RED, TFT_GREEN, TFT_CYAN, TFT_YELLOW, TFT_MAGENTA, TFT_WHITE};
int colorIdx = 0;

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println();
  Serial.println("=== CYD alive test ===");

  pinMode(BL_PIN, OUTPUT);
  digitalWrite(BL_PIN, HIGH);          // backlight on

  tft.init();
  tft.setRotation(0);                  // portrait, 320x480
  tft.fillScreen(TFT_BLACK);

  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.drawString("CYD ALIVE", tft.width() / 2, 60, 4);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawString("Touch the screen", tft.width() / 2, 110, 2);

  Wire.begin(TOUCH_SDA, TOUCH_SCL);
  ts.begin();
  ts.setRotation(ROTATION_NORMAL);
  Serial.println("Setup done -- screen should show CYD ALIVE.");
}

void loop() {
  ts.read();
  if (ts.isTouched) {
    // GT911 on this board reads 180 degrees rotated vs the display,
    // so flip both axes to map touch onto screen coordinates.
    int x = (tft.width()  - 1) - ts.points[0].x;
    int y = (tft.height() - 1) - ts.points[0].y;

    tft.fillCircle(x, y, 5, dotColors[colorIdx]);
    colorIdx = (colorIdx + 1) % 6;

    tft.fillRect(0, tft.height() - 26, tft.width(), 26, TFT_BLACK);
    tft.setTextDatum(ML_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    char buf[40];
    sprintf(buf, "Touch  x=%d  y=%d", x, y);
    tft.drawString(buf, 8, tft.height() - 13, 2);

    Serial.println(buf);
  }
  delay(20);
}
