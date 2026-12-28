// REFERENCE COPY of the TFT_eSPI User_Setup.h used for the CYD display.
// This is NOT auto-applied. On a build machine it must be placed at:
//   <Arduino sketchbook>/libraries/TFT_eSPI/User_Setup.h
// (back up the stock file first). Kept here so the board config is never lost.
//
// Board: ESP32-3248S035C "Cheap Yellow Display" -- 3.5" 480x320, ST7796, GT911 touch.

#define USER_SETUP_INFO "CYD_ESP32_3248S035C"

#define ST7796_DRIVER

#define TFT_WIDTH  320
#define TFT_HEIGHT 480

// Display SPI pins (ESP32-3248S035C)
#define TFT_MISO 12
#define TFT_MOSI 13
#define TFT_SCLK 14
#define TFT_CS   15
#define TFT_DC    2
#define TFT_RST  -1

// Backlight
#define TFT_BL   27
#define TFT_BACKLIGHT_ON HIGH

// Fonts
#define LOAD_GLCD
#define LOAD_FONT2
#define LOAD_FONT4
#define LOAD_FONT6
#define LOAD_FONT7
#define LOAD_FONT8
#define LOAD_GFXFF
#define SMOOTH_FONT

#define SPI_FREQUENCY       27000000
#define SPI_READ_FREQUENCY  16000000
