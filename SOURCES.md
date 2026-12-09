# Irrigation Dashboard — Sources & Methods

Everything the web app (`index.html`, v0.41+) calculates, where each number comes from, and which numbers are estimates.

## Core references

* **Kirkham, M.B. (2023).** *Principles of Soil and Plant Water Relations*, 3rd ed. Elsevier. The owner's core book. Used for: ch. 4 and 10 (field capacity, wilting point, available water), ch. 5 and 8 (tensiometers, TDR moisture sensors: basis for the "moisture meter" soil check), ch. 7 (saturated flow and conductivity), ch. 13 (infiltration: why sprays need cycle and soak), ch. 15 and 16 (roots and water uptake: root depth sets tank size), ch. 28 (potential evapotranspiration). TODO 30: add page numbers.
* **Allen, Pereira, Raes & Smith (1998).** FAO Irrigation and Drainage Paper 56. Root-zone depletion water balance, readily available water, water stress coefficient Ks = (TAW − Dr) ÷ (TAW − RAW).
* **Irrigation Association & ASIC (2014).** *Landscape Irrigation Best Management Practices*, Appendix C "Basic Landscape Irrigation Scheduling". d_max = AW × Zr × MAD; PR = 96.3 × GPM ÷ area; RT = need × 60 ÷ PR.
* **Irrigation Association (2011).** *Landscape Irrigation Auditor*, 2nd ed. Catch-can test, lower-quarter DU (average of lowest quarter ÷ overall average), net precipitation rate, scheduling multiplier SM = 1 ÷ (0.4 + 0.6 × DU). Formula as reproduced by Oki (2016, UC Davis) and the QWEL audit worksheet.
* **Mecham, B. (2004).** Using distribution uniformity to evaluate the quality of a sprinkler system. IA technical paper. DU ratings: fixed spray excellent 0.75, very good 0.65, good 0.55, fair 0.50; rotors excellent 0.80, very good 0.70, good 0.65, fair 0.60. Average of 6,800+ audits ≈ 0.50.
* **Grabow, Miller & Pinnix (2018, rev. 2022).** *Landscape Irrigation Auditing Made Simple*, NC State Extension AG-838. Catch-can run times and placement.
* **Costello & Jones (2014).** WUCOLS IV. Plant factors (cool-season turf 0.8, warm-season 0.6; high 0.7–0.9, moderate 0.4–0.6, low 0.1–0.3).
* **Costello, Matheny, Clark & Jones (2000).** Landscape Coefficient Method and WUCOLS III. KL = species × density × microclimate (microclimate 0.5–0.9 low, 1.0 average, 1.1–1.4 high).
* **U.S. EPA WaterSense (2014).** Water Budget Approach v1.02. KL ranges, gallons = inches × sq ft × 0.6233.
* **Saxton & Rawls (2006)**, SSSAJ 70:1569-1578. Field capacity and wilting point by texture class, Table 3 (2.5% organic matter). v0.41.1 switched to the published Table 3 values; the Streamlit app and v0.41.0 carried hand-adjusted numbers labelled as Saxton & Rawls, which held 15 to 35% less water in loam, silt loam, silt and the clays.
  Own soil numbers: choosing "My own numbers" takes sand %, clay % and organic matter % (default 2.5, limited to 0 to 8) and computes field capacity and wilting point with the Saxton & Rawls (2006) equations (Table 1, eq. 1 and 2: the same study as the texture table, which matches these equations to within about 0.01). The USDA texture triangle names the class, which supplies the hydrologic soil group and the Hunter intake row (v0.6.1).
* **Rawls, Brakensiek & Saxton (1982)**, Trans. ASAE 25:1316-1320, and **USDA SCS (1986) TR-55**. Hydrologic soil group by texture (App. A) and curve numbers for open space/lawns (Table 2-2a: good A39 B61 C74 D80; fair A49 B69 C79 D84).
* **Hunter Industries, "Scheduling Irrigation" technical note.** Maximum precipitation rates by soil and slope (covered / bare), in/hr:

  | Soil (app texture) | 0–5% | 5–8% | 8–12% | 12%+ |
  |---|---|---|---|---|
  | Coarse sandy (sand, loamy sand) | 2.00 / 2.00 | 2.00 / 1.50 | 1.50 / 1.00 | 1.00 / 0.50 |
  | Coarse sandy over compact subsoil | 1.75 / 1.50 | 1.25 / 1.00 | 1.00 / 0.75 | 0.75 / 0.40 |
  | Uniform light sandy loam (sandy loam) | 1.75 / 1.00 | 1.25 / 0.80 | 1.00 / 0.60 | 0.75 / 0.40 |
  | Light sandy loam over compact subsoil | 1.25 / 0.75 | 1.00 / 0.50 | 0.75 / 0.40 | 0.50 / 0.30 |
  | Uniform silt loam (loam, silt loam, silt) | 1.00 / 0.50 | 0.80 / 0.40 | 0.60 / 0.30 | 0.40 / 0.20 |
  | Silt loam over compact subsoil (and sandy clay loam*) | 0.60 / 0.30 | 0.50 / 0.25 | 0.40 / 0.15 | 0.30 / 0.10 |
  | Heavy clay or clay loam (all clays) | 0.20 / 0.15 | 0.15 / 0.10 | 0.12 / 0.08 | 0.10 / 0.06 |

  The text extraction of Hunter's PDF was jumbled; rows were reassembled by matching the seven-value columns and checked against the commonly published version of this table. *Sandy clay loam placement is Claude's estimate. "Soil is compacted" moves sand, sandy loam and silt loam to their "over compact subsoil" rows. Annual and vegetable beds use the bare column.
* **USDA NRCS (1997).** Estimating soil moisture by feel and appearance, NEH Part 652. The soil-check options (full, ~3/4, ~1/2, ≤1/4 of available water).
* **Klett & Cox, CSU Extension 7.211.** Fall and winter watering: only above 40 °F with no snow cover, at midday, once or twice a month in dry spells.
* **Manufacturer catalogs** (Rain Bird, Hunter, Toro, Orbit), compiled in `irrigation_head_specs/` (see its own SOURCES.md).
* **Open-Meteo.** ERA5 reanalysis history, 16-day forecasts, `precipitation_probability_max` (ensemble rain chance), FAO-56 Penman-Monteith ET₀.

## Model, step by step

1. **Tank size.** TAW (in) = (FC − PWP) × 12 × root depth (in) ÷ 12. RAW = TAW × chosen depletion (30–60%, default 50%).
2. **Daily balance** from March 1 (tank assumed full): Dr = Dr − (rain − runoff) − irrigation + ETc × Ks, kept between 0 and TAW; water above full is counted as drainage. A soil check sets Dr = TAW × (1 − % full) at the start of its day (so a check entered today shows in today's tank and answer; v0.41.3).
3. **ETc** = ET₀ × plant factor × sun/heat factor (0.8 shade, 0.9 part shade, 1.0 sun, 1.2 hot spot).
4. **Sprinkler rate.** Typical heads: fixed spray 2.4 GPM full-circle at 12 ft (1.6 in/hr; matches Rain Bird 12F/12-VAN and Hunter 12A at square spacing), rotary nozzles 2.52 GPM at 21.6 ft (0.52 in/hr), rotors 6.7 GPM at 37 ft (0.47 in/hr). v0.41.0 used a spray average of 2.8 GPM at 10.5 ft (2.4 in/hr), which cut spray run times by about a third. Head count: area = heads × radius² × 0.5, flow = heads × GPM × 0.5 (0.5 = the average head counted as a half circle; Claude's assumption, which changes area and gallons only), PR = 96.25 × GPM ÷ area. Drip: plants × footprint, 0.6 GPH per sq ft. Area and flow: PR = 96.25 × GPM ÷ area. Catch-can: PR = average depth × 60 ÷ minutes; mL converted with 1 in³ = 16.387 mL over the can opening.
5. **Typical DU without a test:** spray 0.55 and rotor 0.65 (Mecham "good"); rotary nozzles 0.65 (Claude's estimate, treated like rotors); drip 0.80 (Claude's estimate).
6. **Run time** = net need ÷ PR × 60 × SM. Applied water credited to the tank = minutes × PR ÷ 60 (the average depth; the extra over the average drains).
7. **Cycles** = ceil(PR ÷ max soil rate), or ceil(run time ÷ your minutes-to-runoff), at most 6 and no shorter than about 4 minutes each. Soak 30–60 minutes between starts (IA BMP worked example uses 30–40).
8. **Plan (today and next 16 days).** On an allowed day in season and not paused: water if Dr + ETc × (days to the next allowed day) ≥ RAW. Hold off if the forecast low is ≤ 34 °F (Claude's margin above freezing). Skip if rain on that day and the next with ≥ 50% chance (the threshold the Streamlit app used) brings the projection back under RAW.
9. **Season.** From the day after the 10-year median last 32 °F spring frost to the day before the median first 28 °F fall freeze, unless the owner sets dates.

## Known estimates and gaps

* Rotary-nozzle and drip DU defaults, the half-circle head factor, the sandy clay loam intake row, the 34 °F hold-off, and the March 1 full-tank start are Claude's choices, flagged in the app's assumptions list.
* Plant factors are year-round values; no monthly turf coefficients yet (TODO 31).
* Kirkham chapter citations need page numbers from the owner's copy (TODO 30).

## Audit log

* **Dec 2026 (v0.41.1):** Checked PR = 96.25 × GPM ÷ area, SM = 1 ÷ (0.4 + 0.6 × DU), run time, Ks, curve-number runoff, Hunter intake table, Mecham DU ratings, WUCOLS factors, gallons = in × sq ft × 0.6233 and the Hargreaves fallback: all matched their sources. Fixed the soil table (now Saxton & Rawls Table 3) and the fixed-spray default (1.6 in/hr, not 2.4).
