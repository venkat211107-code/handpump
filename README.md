# Public Handpump Usage and Failure Monitor

**Problem, in two lines:** Village handpumps break and stay broken for weeks because a
failure is only known once someone walks to the panchayat office to report it. This node
detects a failed pump itself, from its own readings, and reports it as soon as connectivity
returns — no complaint required.

---

## How to run this

1. Go to [wokwi.com](https://wokwi.com) and start a new **ESP32** project.
2. Paste `handpump_monitor.ino` in as the sketch, and paste `diagram.json` in as the wiring
   (or use "Import" if your Wokwi project supports it).
3. Click **Start simulation** and open the Serial Monitor.
4. `TEST_MODE` is a `#define` at the top of `handpump_monitor.ino` that switches what feeds
   the sensing pipeline: `1` replays the four fixed test-signal arrays from Task 1 instead of
   reading the real potentiometer/button, so the exact same evidence prints every run. With it
   set to `1` (the default), the four fixed test signals — Normal, genuine Excursion, Noisy,
   and Stuck — play automatically, one after another, each under its own
   `=== TEST CASE: ... ===` header. Let all four finish; this is your Task 4 evidence.
5. For the **network-outage test** and the **live integration demo** (Task 5):
   - In the code, change `#define TEST_MODE 1` to `#define TEST_MODE 0` and restart the simulation.
   - Drag the potentiometer to set a flow value, click the pushbutton to mark the handle active.
   - Flip the network slide switch **off**: readings now log as `[STORE]` with a growing backlog
     instead of `[PUBLISH]`.
   - Flip it back **on**: the backlog drains oldest-first as `[PUBLISH]` lines, proving nothing
     was lost and the original reading timestamps (not the send time) are preserved.

---

## What every Serial log field means

| Field | Meaning |
|---|---|
| `t=` | Timestamp in milliseconds since boot, taken **at the moment the reading was sampled** — this is what gets stored and later published, not the time it happens to be sent |
| `handle=` | Whether handle movement was detected on this sample (`ON`/`OFF`) |
| `raw=` | Raw ADC value (0–4095) straight from the sensor pin, before any processing |
| `flow=` | Raw value converted to L/min: `flow = (raw / 4095) × 20` |
| `smoothed=` | The **median of the last 5 flow readings** — this is the number the failure decision actually uses, and the number that gets published/stored |
| `consecutiveBad=` | Running count of consecutive samples where handle was active and `smoothed` was below 0.5 L/min |
| `ALERT=PUMP_FAILURE` | Appears once `consecutiveBad` reaches 5 — the local failure alert, independent of network state |
| `[FAULT]` | The sensor itself is not trustworthy this round (stuck or an impossible value) — no failure decision is made from this reading |
| `[STORE]` / `[PUBLISH]` | Whether the reading was queued (network down) or sent immediately/on catch-up (network up) |

## How the one derived figure is calculated

The number that would actually drive a repair order is **`smoothed`**, the median flow rate.
It is calculated as:
1. Convert the raw ADC reading to L/min: `flow = (raw / 4095) × 20`.
2. Keep the last 5 `flow` values in a rolling buffer.
3. Sort a copy of that buffer and take the middle value (the median).

Using the median rather than a mean means one wild single-sample spike is *thrown out
completely* rather than just pulling the average slightly off — this is what the Noisy test
case is there to prove.

**Hand check (fill in with your own run):** pick one `[READ]` line from your Serial log,
take its last 5 `raw` values from the lines just above it, convert each to L/min by hand,
sort them, and confirm the middle one matches the `smoothed=` value printed. Paste your
worked example here:

```
(paste your 5 raw values, the 5 flow conversions, the sorted list, and the middle value here)
```

---

## What is not finished / simplified for this assessment

- The "network" is a slide switch, not real Wi-Fi/MQTT — this stands in for connectivity
  going up and down, per the Easy-level scope. A real deployment would replace
  `publish()` with an actual MQTT/HTTP call and keep everything else unchanged.
- The flow sensor is a potentiometer standing in for a real flow sensor; the 0–20 L/min
  mapping and the safe/plausible ranges in `01_requirements.md` would need recalibrating
  against a real sensor's datasheet before field use.
- Only one failure mode (low flow while handle is active) is modelled; a future version
  could add a "handle never moves at all" idle-too-long check.

---

## Screenshots

*(Take 3–4 screenshots of your own running simulation — one per test case is a good set —
and drop them in an `/screenshots` folder, then reference them here, e.g.)*

- `screenshots/01_normal.png` — Normal test case, steady `[PUBLISH]` lines, no alerts.
- `screenshots/02_excursion.png` — Excursion test case, `ALERT=PUMP_FAILURE` appearing after 5 consecutive bad readings and clearing on recovery.
- `screenshots/03_noisy_stuck.png` — Noisy case showing spikes absorbed by `smoothed=`, and the Stuck case showing `[FAULT] reason=STUCK`.
- `screenshots/04_network_outage.png` — `[STORE]` backlog growing with the switch off, then draining as `[PUBLISH]` oldest-first once switched back on.

## Demonstration video

*(Add your video link here — a 2–3 minute screen recording walking through: the four test
cases running, then the live network-outage/reconnect test, then the hand-calculated check.)*

## Repository

*(Add your public GitHub repo link here once uploaded — should contain this README,
`handpump_monitor.ino`, `diagram.json`, `01_requirements.md`, and the `/screenshots` folder.)*
