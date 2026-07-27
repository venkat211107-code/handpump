# Task 1 — Requirements and Test Signals
## Public Handpump Usage and Failure Monitor

## 1. What is actually being measured

The node measures **water flow rate (L/min) sampled while the handle is being moved**.
Handle movement alone is not enough evidence — a handle that moves with no flow behind it
*is* the failure this project exists to catch. So the design decision is: treat "flow while
handle is active" as the health signal, and use handle movement only as the gate that tells
us a usage attempt is happening right now.

## 2. Requirement table (fixed design decisions)

| Design decision | Value | Why |
|---|---|---|
| Quantity measured | Flow rate (L/min), read while handle is active | Flow, not motion, proves the pump is delivering water |
| Sampling interval | 2 s (simulation) — a real deployment would use ~5 min to save power/bandwidth | Fast enough to demonstrate every behaviour in a short video; interval is a single constant (`SAMPLE_INTERVAL_MS`) so it's trivial to change for real hardware |
| Safe range | 2–15 L/min while handle active | Normal output band of a hand pump in working order |
| Plausible range (hard sensor limits) | 0–20 L/min | Anything outside this is physically impossible for this sensor and means the *sensor*, not the pump, has a problem |
| Failure threshold | < 0.5 L/min while handle active | Handle is being worked but effectively no water is coming out |
| Consecutive readings before acting | 5 | Absorbs a single noisy sample; still reacts within 5 × sampling interval (~10 s in sim, ~25 min in real deployment) |
| Stuck-sensor limit | 6 identical consecutive raw ADC values | Real sensor noise means the raw value should move by at least 1 count between reads; 6-in-a-row identical is only possible if the sensor has frozen |
| Smoothing method | Median of the last 5 readings | Median *discards* an isolated spike outright rather than just diluting it the way an average would |

## 3. The three test signals

All three are implemented as literal arrays in `handpump_monitor.ino` under `TEST_MODE`, so
they replay identically every time — this is the evidence Task 4 asks you to record.

1. **Normal** (`rawNormal[]`) — handle active throughout, flow oscillating ~3–10 L/min.
   Nothing should alert; every reading publishes normally.
2. **Genuine excursion** (`rawExcursion[]`) — handle active throughout, flow starts normal
   then collapses below 0.5 L/min for 7 consecutive samples (simulating a snapped rod or a
   dry source) before recovering. Must cross the 5-consecutive threshold and raise
   `ALERT=PUMP_FAILURE`, then clear once flow returns.
3. **Noisy** (`rawNoisy[]`) — same normal baseline, with one single-sample high spike and one
   single-sample low spike inserted. Because of median smoothing, neither spike should move
   the *smoothed* value enough to trigger a false alert — this is the evidence that the
   smoothing step actually works, not just that it exists.

A fourth array, **stuck** (`rawStuck[]`), is kept separate from the noisy signal so the
stuck-sensor fault (Task 4) can be demonstrated in isolation from ordinary noise.

## 4. Fifth scenario (not a fixed array)

**Network outage → reconnection** is not a data array — it's tested live by flipping the
network switch while the board runs in normal (non-test) mode. See Task 4/5 in the README.
