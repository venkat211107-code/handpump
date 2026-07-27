/*
  Public Handpump Usage and Failure Monitor
  SIH 2026 Internal Practical Assessment — ECE Year II — Easy level
  Target: ESP32, simulated in Wokwi

  Wiring (see diagram.json):
    GPIO34 - potentiometer wiper   -> simulates the flow sensor's analog output
    GPIO27 - pushbutton / switch   -> simulates handle movement (HIGH = handle active)
    GPIO32 - slide switch          -> simulates network availability (HIGH = network up)
    GPIO25 - red LED               -> pump-failure alert
    GPIO26 - yellow LED            -> sensor-fault indicator
    GPIO33 - green LED             -> handle-active indicator

  Set TEST_MODE to 1 to replay the four fixed test signals (Task 1 & 4 evidence) from
  Serial automatically. Set it to 0 to read the real potentiometer/button for the live
  integration demo (Task 5) and for the network-outage/reconnect test.
*/

#define TEST_MODE 1

// ---------------- Pins ----------------
const int FLOW_SENSOR_PIN     = 34;
const int HANDLE_PIN          = 27;
const int NETWORK_SWITCH_PIN  = 32;
const int FAILURE_LED_PIN     = 25;
const int FAULT_LED_PIN       = 26;
const int USAGE_LED_PIN       = 33;

// ---------------- Requirement constants (Task 1) ----------------
const unsigned long SAMPLE_INTERVAL_MS = 2000;   // sampling interval
const float FLOW_PLAUSIBLE_MIN = 0.0;            // hard sensor limits
const float FLOW_PLAUSIBLE_MAX = 20.0;
const float FAILURE_THRESHOLD  = 0.5;            // L/min, below this while handle active = bad
const int   CONSECUTIVE_FOR_ALERT = 5;
const int   STUCK_COUNT_LIMIT     = 6;
const int   SMOOTHING_WINDOW      = 5;
const int   STORE_BUFFER_SIZE     = 50;

// ---------------- Store-and-forward data structure ----------------
struct Reading {
  unsigned long timestamp;
  float flow;
  bool handleActive;
  bool fault;
};

Reading buffer[STORE_BUFFER_SIZE];
int bufferHead = 0;
int bufferCount = 0;

// ---------------- Smoothing state ----------------
float flowHistory[SMOOTHING_WINDOW];
int historyIndex = 0;
bool historyFilled = false;

// ---------------- Stuck-sensor state ----------------
int lastRawValue = -1;
int stuckCounter = 0;

// ---------------- Local decision state ----------------
int consecutiveBadReadings = 0;
bool pumpFailureAlert = false;
bool sensorFault = false;

// ---------------- Timing ----------------
unsigned long lastSampleTime = 0;

// ================= TEST_MODE fixtures (Task 1 signals) =================
#if TEST_MODE
struct TestCase {
  const char* name;
  const int* raw;
  const bool* handle;
  int length;
};

const int  rawNormal[]     = {820, 1024, 1200, 950, 1100, 890, 1300, 1050, 970, 1150,
                               1000, 1080, 940, 1120, 990, 1060, 1010, 1090, 950, 1030};
const bool handleNormal[]  = {1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1};

const int  rawExcursion[]     = {900, 950, 1000, 50, 40, 30, 20, 25, 30, 20, 900, 950};
const bool handleExcursion[]  = {1,1,1,1,1,1,1,1,1,1,1,1};

const int  rawNoisy[]     = {900, 4000, 950, 1000, 980, 10, 1020, 990, 1010, 960};
const bool handleNoisy[]  = {1,1,1,1,1,1,1,1,1,1};

const int  rawStuck[]     = {1024,1024,1024,1024,1024,1024,1024,1024,1024,1024};
const bool handleStuck[]  = {1,1,1,1,1,1,1,1,1,1};

TestCase testCases[] = {
  {"NORMAL",    rawNormal,    handleNormal,    20},
  {"EXCURSION", rawExcursion, handleExcursion, 12},
  {"NOISY",     rawNoisy,     handleNoisy,     10},
  {"STUCK",     rawStuck,     handleStuck,     10},
};
const int NUM_TEST_CASES = 4;
int currentCase = 0;
int currentIndex = 0;
bool caseHeaderPrinted = false;
bool doneMsgPrinted = false;
#endif

// ================= Setup =================
void setup() {
  Serial.begin(115200);
  pinMode(HANDLE_PIN, INPUT_PULLDOWN);
  pinMode(NETWORK_SWITCH_PIN, INPUT_PULLDOWN);
  pinMode(FAILURE_LED_PIN, OUTPUT);
  pinMode(FAULT_LED_PIN, OUTPUT);
  pinMode(USAGE_LED_PIN, OUTPUT);
  analogReadResolution(12);

  Serial.println("=== Handpump Usage & Failure Monitor booting ===");
#if TEST_MODE
  Serial.println("=== TEST_MODE=1: replaying fixed test signals ===");
#else
  Serial.println("=== TEST_MODE=0: live potentiometer/button demo ===");
#endif
}

// ================= Main loop (non-blocking) =================
void loop() {
  unsigned long now = millis();

  if (now - lastSampleTime >= SAMPLE_INTERVAL_MS) {
    lastSampleTime = now;

#if TEST_MODE
    runTestModeStep(now);
#else
    int raw = analogRead(FLOW_SENSOR_PIN);
    bool handleActive = digitalRead(HANDLE_PIN) == HIGH;
    processSample(now, raw, handleActive);
#endif
  }

  // Network may come back at any time, independent of the sample schedule —
  // check it every loop iteration so a reconnect is caught promptly.
  if (digitalRead(NETWORK_SWITCH_PIN) == HIGH) {
    flushBuffer();
  }
}

#if TEST_MODE
void runTestModeStep(unsigned long now) {
  if (currentCase >= NUM_TEST_CASES) {
    if (!doneMsgPrinted) {
      Serial.println("=== ALL FOUR TEST CASES COMPLETE ===");
      Serial.println("=== Set TEST_MODE to 0 and use the switches for the network-outage test and the live demo ===");
      doneMsgPrinted = true;
    }
    return;
  }

  TestCase &tc = testCases[currentCase];
  if (!caseHeaderPrinted) {
    Serial.print("=== TEST CASE: ");
    Serial.print(tc.name);
    Serial.println(" ===");
    caseHeaderPrinted = true;
  }

  processSample(now, tc.raw[currentIndex], tc.handle[currentIndex]);

  currentIndex++;
  if (currentIndex >= tc.length) {
    currentIndex = 0;
    currentCase++;
    caseHeaderPrinted = false;
  }
}
#endif

// ================= Sensing + decision pipeline =================
void processSample(unsigned long timestamp, int raw, bool handleActive) {
  digitalWrite(USAGE_LED_PIN, handleActive ? HIGH : LOW);

  // ---- Stuck-sensor check: raw value not updating at all ----
  if (raw == lastRawValue) {
    stuckCounter++;
  } else {
    stuckCounter = 0;
  }
  lastRawValue = raw;

  float flow = mapRawToFlow(raw);

  // ---- Plausibility check: value outside what the sensor can physically produce ----
  bool implausible = (flow < FLOW_PLAUSIBLE_MIN || flow > FLOW_PLAUSIBLE_MAX);
  bool stuck = (stuckCounter >= STUCK_COUNT_LIMIT);
  sensorFault = implausible || stuck;
  digitalWrite(FAULT_LED_PIN, sensorFault ? HIGH : LOW);

  if (sensorFault) {
    Serial.print("[FAULT] t="); Serial.print(timestamp);
    Serial.print(" raw="); Serial.print(raw);
    Serial.println(stuck ? " reason=STUCK" : " reason=IMPLAUSIBLE");
    // A stuck or impossible reading is not a measurement — do not feed it into the
    // pump-failure decision. Still record it, tagged as a fault, so the history stays honest.
    recordReading(timestamp, flow, handleActive, true);
    return;
  }

  // ---- Smoothing: median of the last N readings rejects an isolated spike outright ----
  float smoothed = medianSmooth(flow);

  // ---- Local decision: N consecutive bad readings while handle is active ----
  bool badNow = handleActive && (smoothed < FAILURE_THRESHOLD);
  consecutiveBadReadings = badNow ? consecutiveBadReadings + 1 : 0;
  pumpFailureAlert = (consecutiveBadReadings >= CONSECUTIVE_FOR_ALERT);
  digitalWrite(FAILURE_LED_PIN, pumpFailureAlert ? HIGH : LOW);

  Serial.print("[READ] t="); Serial.print(timestamp);
  Serial.print(" handle="); Serial.print(handleActive ? "ON " : "OFF");
  Serial.print(" raw="); Serial.print(raw);
  Serial.print(" flow="); Serial.print(flow, 2);
  Serial.print(" smoothed="); Serial.print(smoothed, 2);
  Serial.print(" consecutiveBad="); Serial.print(consecutiveBadReadings);
  if (pumpFailureAlert) Serial.print(" ALERT=PUMP_FAILURE");
  Serial.println();

  recordReading(timestamp, smoothed, handleActive, false);
}

float mapRawToFlow(int raw) {
  // Potentiometer / ADC 0-4095 mapped to a 0-20 L/min sensor range for the simulation.
  return (raw / 4095.0) * 20.0;
}

float medianSmooth(float newValue) {
  flowHistory[historyIndex] = newValue;
  historyIndex = (historyIndex + 1) % SMOOTHING_WINDOW;
  if (historyIndex == 0) historyFilled = true;

  int count = historyFilled ? SMOOTHING_WINDOW : historyIndex;
  if (count == 0) return newValue;

  float sorted[SMOOTHING_WINDOW];
  for (int i = 0; i < count; i++) sorted[i] = flowHistory[i];
  for (int i = 1; i < count; i++) {
    float key = sorted[i];
    int j = i - 1;
    while (j >= 0 && sorted[j] > key) { sorted[j + 1] = sorted[j]; j--; }
    sorted[j + 1] = key;
  }
  return sorted[count / 2];
}

// ================= Store-and-forward =================
void recordReading(unsigned long timestamp, float flow, bool handleActive, bool fault) {
  bool networkUp = digitalRead(NETWORK_SWITCH_PIN) == HIGH;

  if (networkUp && bufferCount == 0) {
    publish(timestamp, flow, handleActive, fault);
    return;
  }

  // Network down, or there's already a backlog to preserve time order: queue it.
  storeReading(timestamp, flow, handleActive, fault);

  if (networkUp) flushBuffer(); // try to catch straight up, oldest first
}

void storeReading(unsigned long timestamp, float flow, bool handleActive, bool fault) {
  if (bufferCount >= STORE_BUFFER_SIZE) {
    Serial.println("[WARN] store buffer full — dropping oldest unsent reading");
    bufferHead = (bufferHead + 1) % STORE_BUFFER_SIZE;
    bufferCount--;
  }
  int writeIndex = (bufferHead + bufferCount) % STORE_BUFFER_SIZE;
  buffer[writeIndex] = { timestamp, flow, handleActive, fault };
  bufferCount++;
  Serial.print("[STORE] queued reading, backlog="); Serial.println(bufferCount);
}

void flushBuffer() {
  while (bufferCount > 0 && digitalRead(NETWORK_SWITCH_PIN) == HIGH) {
    Reading r = buffer[bufferHead];
    publish(r.timestamp, r.flow, r.handleActive, r.fault);
    bufferHead = (bufferHead + 1) % STORE_BUFFER_SIZE;
    bufferCount--;
  }
}

void publish(unsigned long timestamp, float flow, bool handleActive, bool fault) {
  Serial.print("[PUBLISH] t="); Serial.print(timestamp);
  Serial.print(" flow="); Serial.print(flow, 2);
  Serial.print(" handle="); Serial.print(handleActive ? "ON" : "OFF");
  Serial.print(" fault="); Serial.println(fault ? "YES" : "NO");
}
