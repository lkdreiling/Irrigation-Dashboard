# 🌱 Irrigation Dashboard v0.42.0

Irrigation Dashboard tells you, zone by zone, **whether to water today and how many minutes to set on the controller**. It keeps a daily soil-water "tank" for each zone from your soil, what is planted, your sprinklers and the local weather, and plans the next 16 days around your watering days, the rain forecast and freezes.

Starting with v0.41 it is a single installable web app (phone home screen or Windows taskbar), built the same way as the [Crop & Water Field Book](https://github.com/lkdreiling/field-book). No server, no sign-up, no database: your zones are saved in your browser.

## 🚀 Quick Start (Web App)

Once GitHub Pages is turned on for this repository, open **https://lkdreiling.github.io/Irrigation-Dashboard/**. You can also double-click `run_irrigation_app.bat` (or `index.html`) in a downloaded copy.

1. **Look around the sample yard:** three sample zones (spray lawn, rotor lawn, drip beds) with made-up summer weather.
2. **Add a zone:** tap **New zone**. Give the property a name and a ZIP code, address, or latitude, longitude, and tick your watering days. Then describe the zone: what is planted, sun, soil texture, slope, root depth, and the sprinklers. There are three ways to describe the sprinklers:
   * **Count the heads** (easiest): head type and how many.
   * **Area and flow:** square feet and GPM, with a water-meter helper to find the GPM.
   * **Catch-can test** (most accurate): your can readings give the zone's real rate and distribution uniformity (DU).
3. **Read the page:** today's answer (water, skip, hold off for a freeze, off season), the minutes to set and how to split them into cycles, the 16-day plan, cards for every zone at the property, the soil-water chart, the next 7 days of weather, and a month-by-month table for the year.
4. **Move through the days:** drag the **Viewing** slider at the top (or tap ‹ › for one day) to see the root-zone tank, the plan and every zone card on any day from March 1 to the end of the year. Past days show what happened with your logged watering; later days use the forecast, then normal weather, and assume you follow the plan. **Today** jumps back.
5. **Keep it honest:** log what you ran (minutes or inches), and enter a soil check (feel or moisture meter) whenever you dig. The tank resets to what you found.
6. **Rain delay:** pause the plan for 1 to 3 days with one tap.
7. **Backup:** download a backup file and load it on another device (bottom of the page).

### 📱 Install as an app

* **iPhone (Safari):** Share, then **Add to Home Screen**.
* **Android (Chrome):** ⋮ menu, then **Add to Home screen** (or **Install app**).
* **Windows taskbar (Edge):** … menu, then **Apps**, then **Install this site as an app**, then right-click the taskbar icon and **Pin to taskbar**. In Chrome: ⋮ menu, **Cast, save, and share**, **Install page as app**.

## 🛠️ How it Works

* **Weather engine:** daily high and low, rain, chance of rain, wind and FAO-56 reference ET (ET₀) from Open-Meteo: recorded weather since March 1, a 16-day forecast, and a 10-year history for normals and freeze dates. No API key.
* **Soil tank:** usable water = (field capacity − wilting point) × root depth (Saxton & Rawls 2006 texture classes; Kirkham 2023). Water when the share you choose (default 50%) is used.
* **Plant water use:** ET₀ × plant factor (WUCOLS) × sun-and-heat factor, with the FAO-56 stress factor past the water-now line. Rain counts after runoff (USDA TR-55 curve numbers for lawns).
* **Minutes to set:** water needed ÷ sprinkler rate × 60 (Irrigation Association BMP Appendix C), times the scheduling multiplier 1 ÷ (0.4 + 0.6 × DU) (IA Landscape Irrigation Auditor).
* **Cycle and soak:** cycles keep each run under the soil's maximum intake rate for its texture and slope, or under your own minutes-to-runoff.

Every method and number is listed in `SOURCES.md` and inside the app.

## 📂 Project Structure

* `index.html`: the whole app (layout, soil, plant and sprinkler tables, weather, calculations).
* `manifest.webmanifest`, `sw.js`, `icon-*.png`: install and offline support.
* `run_irrigation_app.bat`: opens the app from a downloaded copy on Windows.
* `irrigation_head_specs/`: manufacturer nozzle data behind the head-count averages.
* `SOURCES.md`: references and methods. `TODO.md`: backlog. `CLAUDE.md`: working notes for Claude.

## 🐍 Legacy Streamlit version (v0.39 and earlier)

The earlier Streamlit + Supabase app (`et_dashboard.py`, `core_logic.py`, `data_manager.py`, `run_irrigation_dashboard.bat`, `requirements.txt`, `supabase_schema.sql`) is still in the repository and unchanged, so the Streamlit Cloud deployment keeps working until it is retired. Its zones and logs do not move to the web app automatically; re-enter them with **New zone**.
