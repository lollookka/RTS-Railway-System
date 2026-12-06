// Step 2: check each task's busy loop over 100 runs

volatile uint32_t sink = 0;

void burnCPU(uint32_t iterations) {
  for (uint32_t i = 0; i < iterations; i++) {
    sink += i;
  }
}

const uint32_t GATE_ITERS    = 5150;   // target 2 ms
const uint32_t LINK_ITERS    = 2575;   // target 1 ms
const uint32_t SENSOR_ITERS  = 12875;   // target 5 ms
const uint32_t MONITOR_ITERS = 77250;   // target 30 ms

void measure(const char* name, uint32_t iterations, int runs) {
  uint32_t worst = 0;
  uint32_t best = 0xFFFFFFFF;
  uint64_t total = 0;

  for (int r = 0; r < runs; r++) {
    uint32_t t0 = micros();
    burnCPU(iterations);
    uint32_t elapsed = micros() - t0;
    if (elapsed > worst) worst = elapsed;
    if (elapsed < best)  best = elapsed;
    total += elapsed;
  }

  Serial.print(name);
  Serial.print(": best ");   Serial.print(best);
  Serial.print(" us, avg "); Serial.print((uint32_t)(total / runs));
  Serial.print(" us, worst "); Serial.print(worst);
  Serial.println(" us");
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("=== WCET check, 100 runs each ===");
  measure("GateControlTask  ", GATE_ITERS,    100);
  measure("CommLinkTask     ", LINK_ITERS,    100);
  measure("TrackSensorTask  ", SENSOR_ITERS,  100);
  measure("SystemMonitorTask", MONITOR_ITERS, 100);
  Serial.println("=== Done ===");
}

void loop() {
  delay(1000);
}