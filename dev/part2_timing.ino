// WIF3008 Railway Crossing: Part 2 No. 1 starter (ESP32-C3 + FreeRTOS)

const uint32_t ITER_PER_MS = 2575;   // from the Part 1 calibration
const uint32_t LINK_DELAY_MS = 10;
const uint32_t RUN_MS = 1000;
#define TEST_MODE 1   // 1 = normal (50 ms), 2 = stress (25 ms)
const uint32_t SENSOR_PERIOD_MS = (TEST_MODE == 2) ? 25 : 50;
uint32_t runEndUs;
const int LED_PIN = 8;               // status indicator

struct Message { uint32_t id; bool urgent; uint32_t eventUs; };

QueueHandle_t senderQueue, receiverQueue;
TickType_t startTick;

TickType_t baseTick;
uint32_t baseUs;

void syncClocks() {
  TickType_t t0 = xTaskGetTickCount();
  while (xTaskGetTickCount() == t0) {}
  baseTick = xTaskGetTickCount();
  baseUs = micros();
}

uint32_t tickToUs(TickType_t t) {
  return baseUs + (uint32_t)(t - baseTick) * (1000000UL / configTICK_RATE_HZ);
}

// ---- Small RAM log, printed later so Serial does not disturb timing ----
struct LogEntry { uint32_t us; const char *what; uint32_t id; };
const int LOG_SIZE = 200;
LogEntry logBuf[LOG_SIZE];
volatile int logCount = 0;
portMUX_TYPE logMux = portMUX_INITIALIZER_UNLOCKED;

void logEvent(const char *what, uint32_t id) {
  portENTER_CRITICAL(&logMux);
  if (logCount < LOG_SIZE) {
    logBuf[logCount] = { (uint32_t)micros(), what, id };
    logCount++;
  }
  portEXIT_CRITICAL(&logMux);
}

enum TaskId { T_GATE_URGENT, T_GATE_ROUTINE, T_LINK, T_SENSOR, T_MONITOR, NUM_TASKS };
const char* taskNames[NUM_TASKS] = {"GateUrgent", "GateRoutine", "Link", "Sensor", "Monitor"};
const bool taskHasDeadline[NUM_TASKS] = {true, false, false, true, true};

struct JobRecord {
  uint8_t  task;
  uint32_t job;
  uint32_t release;
  uint32_t start;
  uint32_t finish;
  uint32_t deadline;
};

const int MAX_JOBS = 500;
JobRecord jobLog[MAX_JOBS];
volatile int jobCount = 0;
volatile uint32_t released[NUM_TASKS] = {0};

void markReleased(uint8_t task, uint32_t release) {
  if (release >= runEndUs) return;
  portENTER_CRITICAL(&logMux);
  released[task]++;
  portEXIT_CRITICAL(&logMux);
}

void logJob(uint8_t task, uint32_t job, uint32_t release,
            uint32_t start, uint32_t finish, uint32_t deadline) {
  if (release >= runEndUs) return;
  portENTER_CRITICAL(&logMux);
  if (jobCount < MAX_JOBS) {
    jobLog[jobCount++] = {task, job, release, start, finish, deadline};
  }
  portEXIT_CRITICAL(&logMux);
}

// CPU load: keeps the CPU busy (unlike vTaskDelay, which blocks)
void busyWork(uint32_t iterations) {
  for (volatile uint32_t i = 0; i < iterations; i++) {}
}
uint32_t msToIter(float ms) { return (uint32_t)(ms * ITER_PER_MS); }

// Priority 4: receiver
void GateControlTask(void *p) {
  Message m;
  for (;;) {
    xQueueReceive(receiverQueue, &m, portMAX_DELAY);
    uint32_t start = micros();

    busyWork(msToIter(2.0));

    uint32_t finish = micros();
    if (m.urgent) {
      logJob(T_GATE_URGENT, m.id, m.eventUs, start, finish, 50000);
    } else {
      logJob(T_GATE_ROUTINE, m.id, m.eventUs, start, finish, 0);
    }
  }
}

// Priority 3: simulated link (FIFO for now; Member 3 adds urgent-first)
void CommLinkTask(void *p) {
  Message m;
  for (;;) {
    xQueueReceive(senderQueue, &m, portMAX_DELAY);
    uint32_t start = micros();

    busyWork(msToIter(1.0));
    vTaskDelay(pdMS_TO_TICKS(LINK_DELAY_MS));

    uint32_t finish = micros();
    logJob(T_LINK, m.id, m.eventUs, start, finish, 0);
    xQueueSend(receiverQueue, &m, portMAX_DELAY);
  }
}

// Priority 2: periodic sender, 50 ms, first release 2 ms after Monitor
void TrackSensorTask(void *p) {
  const TickType_t period = pdMS_TO_TICKS(SENSOR_PERIOD_MS);
  TickType_t wake = startTick + pdMS_TO_TICKS(2);
  vTaskDelay(wake - xTaskGetTickCount());
  uint32_t job = 1;
  uint32_t nextMsgId = 1;
  for (;;) {
    uint32_t release = tickToUs(wake);
    markReleased(T_SENSOR, release);
    uint32_t start = micros();

    Message routine = { nextMsgId++, false, (uint32_t)micros() };
    markReleased(T_LINK, routine.eventUs);
    markReleased(T_GATE_ROUTINE, routine.eventUs);
    xQueueSend(senderQueue, &routine, 0);

    busyWork(msToIter(2.0));
    Message alert = { nextMsgId++, true, (uint32_t)micros() };
    markReleased(T_LINK, alert.eventUs);
    markReleased(T_GATE_URGENT, alert.eventUs);
    xQueueSend(senderQueue, &alert, 0);

    busyWork(msToIter(3.0));
    uint32_t finish = micros();
    logJob(T_SENSOR, job++, release, start, finish, 50000);
    vTaskDelayUntil(&wake, period);
  }
}

// Priority 1: periodic background load, 100 ms
void SystemMonitorTask(void *p) {
  const TickType_t period = pdMS_TO_TICKS(100);
  TickType_t wake = startTick;
  vTaskDelay(wake - xTaskGetTickCount());
  uint32_t job = 1;
  for (;;) {
    uint32_t release = tickToUs(wake);
    markReleased(T_MONITOR, release);
    uint32_t start = micros();

    busyWork(msToIter(30.0));
    digitalWrite(LED_PIN, !digitalRead(LED_PIN));

    uint32_t finish = micros();
    logJob(T_MONITOR, job++, release, start, finish, 100000);
    vTaskDelayUntil(&wake, period);
  }
}

void printReport() {
  uint32_t t0 = tickToUs(startTick);
  uint32_t logged[NUM_TASKS] = {0};
  uint32_t misses[NUM_TASKS] = {0};
  uint32_t maxResp[NUM_TASKS] = {0};

  Serial.println("task,job,release_ms,start_ms,finish_ms,start_delay_ms,response_ms,deadline_ms,result");
  for (int i = 0; i < jobCount; i++) {
    JobRecord &j = jobLog[i];
    uint32_t startDelay = j.start - j.release;
    uint32_t response = j.finish - j.release;
    bool hasDeadline = j.deadline > 0;
    bool met = !hasDeadline || response <= j.deadline;

    logged[j.task]++;
    if (!met) misses[j.task]++;
    if (response > maxResp[j.task]) maxResp[j.task] = response;

    Serial.printf("%s,%lu,%.3f,%.3f,%.3f,%.3f,%.3f,%.1f,%s\n",
                  taskNames[j.task], (unsigned long)j.job,
                  (j.release - t0) / 1000.0, (j.start - t0) / 1000.0,
                  (j.finish - t0) / 1000.0, startDelay / 1000.0,
                  response / 1000.0, j.deadline / 1000.0,
                  !hasDeadline ? "-" : (met ? "MET" : "MISS"));
  }

  Serial.println("--- summary ---");
  Serial.printf("run window %lu ms, tick rate %d Hz\n",
                (unsigned long)RUN_MS, (int)configTICK_RATE_HZ);
  for (int t = 0; t < NUM_TASKS; t++) {
    if (released[t] == 0) continue;
    uint32_t unfinished = released[t] - logged[t];
    Serial.printf("%s: released %lu, completed %lu, max response %.3f ms, misses %lu\n",
                  taskNames[t], (unsigned long)released[t], (unsigned long)logged[t],
                  maxResp[t] / 1000.0,
                  (unsigned long)(misses[t] + (taskHasDeadline[t] ? unfinished : 0)));
  }
}

void setup() {
  Serial.begin(115200);
  delay(500);
  pinMode(LED_PIN, OUTPUT);

  // Calibration check: should print close to 1000 us
  uint32_t t = micros();
  busyWork(ITER_PER_MS);
  Serial.printf("1 ms busy loop = %lu us, tick rate = %d Hz\n",
                (unsigned long)(micros() - t), (int)configTICK_RATE_HZ);

  senderQueue = xQueueCreate(10, sizeof(Message));
  receiverQueue = xQueueCreate(10, sizeof(Message));
  syncClocks();
  startTick = baseTick + pdMS_TO_TICKS(100);
  runEndUs = tickToUs(startTick) + RUN_MS * 1000;

  vTaskDelay(pdMS_TO_TICKS(5));
  uint32_t nowUs = micros();
  uint32_t predictedUs = tickToUs(xTaskGetTickCount());
  Serial.printf("clock check: micros=%lu, from ticks=%lu, diff=%ld us\n",
    (unsigned long)nowUs, (unsigned long)predictedUs,
    (long)(nowUs - predictedUs));

  xTaskCreate(GateControlTask,   "Gate",    4096, NULL, 4, NULL);
  xTaskCreate(CommLinkTask,      "Link",    4096, NULL, 3, NULL);
  xTaskCreate(TrackSensorTask,   "Track",   4096, NULL, 2, NULL);
  xTaskCreate(SystemMonitorTask, "Monitor", 4096, NULL, 1, NULL);
}

void loop() {
  vTaskDelay(startTick + pdMS_TO_TICKS(RUN_MS + 200) - xTaskGetTickCount());
  printReport();
  vTaskDelete(NULL);
}
