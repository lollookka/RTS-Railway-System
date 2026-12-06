// Calibration sketch: how many loop iterations = 1 ms on the ESP32-C3?

volatile uint32_t sink = 0;   // volatile stops the compiler deleting the loop

// Fake "homework" that just burns CPU time
void burnCPU(uint32_t iterations) {
  for (uint32_t i = 0; i < iterations; i++) {
    sink += i;
  }
}

// Run the loop several times and keep the slowest time (worst case)
uint32_t worstOf(uint32_t iterations, int runs) {
  uint32_t worst = 0;
  for (int r = 0; r < runs; r++) {
    uint32_t t0 = micros();
    burnCPU(iterations);
    uint32_t elapsed = micros() - t0;
    if (elapsed > worst) worst = elapsed;
  }
  return worst;
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("=== Calibration: iterations vs time ===");

  uint32_t sizes[] = {10000, 50000, 100000, 200000};

  for (int i = 0; i < 4; i++) {
    uint32_t worstUs = worstOf(sizes[i], 20);
    uint32_t perMs = (uint64_t)sizes[i] * 1000 / worstUs;

    Serial.print(sizes[i]);
    Serial.print(" iterations -> worst ");
    Serial.print(worstUs);
    Serial.print(" us -> about ");
    Serial.print(perMs);
    Serial.println(" iterations per ms");
  }
  Serial.println("=== Done ===");
}

void loop() {
  delay(1000);
}