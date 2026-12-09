# Home station for Irrigation Dashboard (Raspberry Pi)

This small program turns a Raspberry Pi into a home weather hub for the dashboard. It keeps one row per day of **your own** rain, high and low temperature, and soil moisture, and it serves the dashboard on your home Wi-Fi so those readings load by themselves. Nothing is sent to the internet, there is no account, and the program is free.

Why bother: rain is the least certain number a weather service gives. A summer storm can drop an inch on your yard and nothing at the grid point the service uses, or the other way round. Your own gauge fixes the biggest error in the soil water tank.

## What it can read

Use any mix of these:

| Source | What you get | Rough cost | Notes |
|---|---|---|---|
| Tipping-bucket rain gauge wired to the Pi | Rain | $15 to $30 | Any gauge with a reed switch (two wires). Most hobby gauges tip at 0.011 in (0.2794 mm); check yours. |
| DS18B20 waterproof thermometer | High and low | $5 to $10 | Put it in shade, about 5 ft up, away from walls and pavement. |
| Ecowitt gateway (GW1100, GW2000) or console | Rain, temperature, soil moisture (WH51 probes) | $35 gateway, about $20 per soil probe | Best value for soil moisture. Uses the Ecowitt "Customized" upload, which stays on your network. |
| Ambient Weather console with "Custom server" | Rain, temperature | already owned | Sends to the Pi in the Weather Underground format. |

Plus the Pi itself: a Raspberry Pi Zero 2 W (about $15) is plenty; any newer Pi works. You also need a microSD card (16 GB or more) and a USB power supply.

## Set it up

1. **Put Raspberry Pi OS on the card** with Raspberry Pi Imager (free, raspberrypi.com/software). In the Imager settings, set a name for the Pi (for example `yardpi`), your Wi-Fi name and password, and turn on SSH.
2. **Start the Pi and connect to it** from a computer: `ssh pi@yardpi.local` (use the user name you set).
3. **Copy this app to the Pi:**
   ```
   git clone https://github.com/lkdreiling/Irrigation-Dashboard.git
   cd Irrigation-Dashboard
   ```
4. **Tell it what is connected:** `cp pi/config.example.json pi/config.json`, then edit `pi/config.json` (`nano pi/config.json`):
   - `rain_gpio`: the GPIO number your rain gauge is on, or `null` if you have none.
   - `inches_per_tip`: from your gauge's spec sheet.
   - `ds18b20`: `true` if you wired the thermometer, otherwise `false`.
   - `soil_zones`: which Ecowitt soil channel belongs to which zone, using the zone names exactly as they are in the dashboard, for example `{"1": "Front lawn"}`.
5. **Try it:** `python3 pi/station.py`. It prints the address to open, such as `http://yardpi.local:8080/`. Open that on your phone while on home Wi-Fi.
6. **Make it start on its own** after a power cut:
   ```
   sudo cp pi/irrigation-station.service /etc/systemd/system/
   sudo systemctl enable --now irrigation-station
   ```
   Edit the service file first if your user name is not `pi` or the folder is somewhere else.

To try it without any hardware, run `python3 pi/station.py --demo`. It adds two weeks of made-up readings. Delete `pi/data/days.json` afterwards to clear them.

## Wiring

- **Rain gauge:** one wire to GPIO 6 (physical pin 31), the other to ground (pin 30 or 34). No resistor needed; the Pi's own pull-up is used.
- **DS18B20 thermometer:** red to 3.3 V (pin 1), black to ground (pin 6), yellow (data) to GPIO 4 (pin 7), and a 4.7 kΩ resistor between data and 3.3 V. Turn on 1-Wire with `sudo raspi-config` → Interface Options → 1-Wire, then reboot.

## Point a weather station at the Pi

Give the Pi a fixed address first: in your router's settings, reserve an IP address for it (often called "DHCP reservation"). Then:

- **Ecowitt:** in the Ecowitt app (or WS View Plus), open your gateway → Weather Services → Customized. Turn it on, protocol **Ecowitt**, server IP = the Pi's address, path `/data/report/`, port `8080`, upload interval 60 seconds.
- **Ambient Weather:** in the awnet app, open your console → Custom server. Server IP = the Pi's address, path `/data/report/?`, port `8080`, interval 60 seconds.

If you set a `passkey` in `config.json`, uploads that don't carry it are refused.

## Using the readings in the dashboard

- **On the Pi's address** (`http://yardpi.local:8080/`): open "Your rain gauge and weather station", tick "Pull readings from this Raspberry Pi", and the readings load every time the page opens.
- **On the hosted app** (`https://lkdreiling.github.io/Irrigation-Dashboard/`): browsers will not let a secure web page fetch from a plain home address, so open `http://yardpi.local:8080/readings.csv` on that device to download the file, then use "Load a readings file".

Zones and logs are saved in each browser and for each web address separately, so the Pi address starts empty. Use "Download backup" on the hosted app and "Load a backup" on the Pi address to bring your zones over.

## The readings file

`readings.csv` has one row per day for weather, and one row per day per zone for soil moisture:

```
date,rain_in,tmax_f,tmin_f,zone,soil_vwc
2026-07-10,0.42,91.0,68.3,,
2026-07-10,,,,Front lawn,24.5
```

Rain is the total for the day from midnight (Pi's clock). A soil row resets that zone's tank the same way "Check the soil" does. Cheap capacitive probes read differently in each soil; compare one with a hand check before trusting it.

The dashboard also reads files you make yourself in a spreadsheet with the same column names, and the metric names `rain_mm`, `tmax_c`, `tmin_c`, `et0_mm`, or `et0_in` if your station reports reference ET.
