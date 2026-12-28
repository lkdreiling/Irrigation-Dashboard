# CYD Display — physical companion panel

A small always-on touchscreen that shows the local weather, soil and water
conditions driving the Irrigation Dashboard — a glance-and-go panel for a
counter or wall, so you can see what's happening around the property without
opening the app.

It is the hardware sibling of the `pi/` home station: `pi/` *feeds* the
dashboard your own readings; this panel *displays* conditions pulled live.

## Hardware

- **Board:** ESP32-3248S035C "Cheap Yellow Display" (CYD)
  - MCU: **ESP32-WROOM-32** (dual-core, 240 MHz) — note: some listings
    mislabel it "ESP32-S3"; it is not. Build target is **ESP32 Dev Module**.
  - Display: 3.5" **480×320**, **ST7796** driver (SPI)
  - Touch: **GT911** capacitive (I2C)
  - USB: micro-USB (CH340 USB-UART)
  - Power: 5 V over USB. No onboard battery or charging circuit; a mobile
    build would add an external LiPo + TP4056 charger + 5 V boost.

## Data source

Open-Meteo JSON API (no key required) — the same source the web app uses, so
the panel and the app agree. Hits the plain REST endpoint (not the Python
SDK) so a microcontroller can parse it with ArduinoJson.

Variables, matching the app's engine:
- `et0_fao_evapotranspiration` — FAO-56 reference ET
- `precipitation`, `precipitation_probability_max`
- current `temperature_2m`, `relative_humidity_2m`, `wind_speed_10m`
- `soil_moisture_*` and `soil_temperature_*` at depth

Location is set in the sketch's config (coordinates), **not committed here**.

## Planned tabs

1. **Now** — temperature, humidity, wind, conditions
2. **Rain** — recent + forecast precipitation and chance of rain
3. **Soil** — modeled soil moisture and temperature at root-zone depths
4. **Water** — reference ET₀ (crop water demand)

Later: overlay the property's own sensor readings against the modeled values.

## Build

- Arduino IDE, board **ESP32 Dev Module**
- Libraries: **TFT_eSPI** (Bodmer), **TAMC_GT911** (TAMC), ArduinoJson
- TFT_eSPI is configured via its `User_Setup.h` with the pins below.

### Pin reference (ESP32-3248S035C)

| Function | GPIO |
|---|---|
| TFT SCLK | 14 |
| TFT MOSI | 13 |
| TFT MISO | 12 |
| TFT CS | 15 |
| TFT DC | 2 |
| TFT RST | -1 (tied to board reset) |
| TFT backlight | 27 |
| Touch SDA (I2C) | 33 |
| Touch SCL (I2C) | 32 |
| Touch INT | 21 |
| Touch RST | 25 |

Display uses the HSPI bus; ST7796 driver. If the screen stays dark, the
backlight pin is the first thing to re-check.

## Status

In progress. First milestone: confirm the board (screen + touch), then one
Open-Meteo fetch to serial, then draw the Now tab, then add the rest.
