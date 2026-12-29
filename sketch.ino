// WIF3008 Group 14 | One ESP32-C3 | Part 2 and Part 3
// 0 = all, 1 = normal, 2 = stress, 3 = communication only
#include <Arduino.h>
#define TEST_MODE 0
constexpr bool FULL_CSV = false; // true prints all Part 2 jobs
static_assert(TEST_MODE>=0 && TEST_MODE<=3, "Choose a mode from 0 to 3");
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <stdint.h>

struct Event { uint32_t offsetUs; bool urgent; };
struct Workload { const char *name; int count; Event events[6]; };
constexpr Workload cases[] = {
  {"minimum", 3, {{0,false},{2000,false},{4000,true}}},
  {"backlog", 6, {{0,false},{2000,false},{3000,false},{4000,false},{5000,false},{6000,true}}}
};
constexpr uint32_t deadlineUs = 50000;
struct Message { uint32_t id; bool urgent; uint32_t eventUs; };

struct Timing { uint32_t selected, txStart, txEnd, received, completed; };

// Only CommLinkTask owns this buffer. Stable removal preserves both class orders.
struct Pending {
  Message items[6];
  int count = 0;
  bool contested() const {
    for (int i=1; i<count; ++i)
      if (items[i].urgent != items[0].urgent) return true;
    return false;
  }
  Message take(bool urgentFirst) {
    int pick = 0;
    if (urgentFirst)
      for (int i=0; i<count; ++i)
        if (items[i].urgent) { pick=i; break; }
    Message result = items[pick];
    for (int i=pick+1; i<count; ++i) items[i-1]=items[i];
    --count;
    return result;
  }
};
inline bool missed(const Message &m, bool complete, uint32_t completionUs=0) {
  return m.urgent && (!complete || completionUs-m.eventUs > deadlineUs);
}

static_assert(configTICK_RATE_HZ == 1000, "Use ESP32 Arduino with a 1 ms tick");
constexpr int gatePin = 4; // HIGH commands simulated gate closure
const uint32_t ITER_PER_MS = 2575;   // from the Part 1 calibration
const uint32_t LINK_DELAY_MS = 10;
const int LED_PIN = 8;               // status indicator

QueueHandle_t senderQueue, receiverQueue;
TickType_t startTick;

const uint32_t RUN_MS = 1000;
uint32_t sensorPeriodMs, runEndUs;
portMUX_TYPE logMux = portMUX_INITIALIZER_UNLOCKED;
TaskHandle_t workers[4];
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

Timing timing[6];
TaskHandle_t controller, sensor;
const Workload *work;
bool urgentFirst, contention;
uint32_t epoch;
uint32_t baseId;
int delivered;
Message sent[6], trace[6];

void requireOK(bool ok) {
  if (!ok) { Serial.println("ERROR: RTOS operation failed"); abort(); }
}

// Only one set of four workers is active at a time.
void stopWorkers() {
  for (auto &task : workers) {
    vTaskDelete(task);
    task = nullptr;
  }
  xQueueReset(senderQueue);
  xQueueReset(receiverQueue);
  digitalWrite(gatePin, LOW);
  digitalWrite(LED_PIN, LOW);
}

// Priority 4: receiver
void GateControlTask(void *p) {
  Message m;
  for (;;) {
    xQueueReceive(receiverQueue, &m, portMAX_DELAY);
    uint32_t start = micros();

    busyWork(msToIter(2.0));

    if (m.urgent) digitalWrite(gatePin, HIGH);
    uint32_t finish = micros();
    if (m.urgent) {
      logJob(T_GATE_URGENT, m.id, m.eventUs, start, finish, 50000);
    } else {
      logJob(T_GATE_ROUTINE, m.id, m.eventUs, start, finish, 0);
    }
  }
}

// Priority 3: simulated link (FIFO for Part 2)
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

// Priority 2: periodic sender, 50 or 25 ms, first release 2 ms after Monitor
void TrackSensorTask(void *p) {
  const TickType_t period = pdMS_TO_TICKS(sensorPeriodMs);
  TickType_t wake = startTick + pdMS_TO_TICKS(2);
  vTaskDelay(wake - xTaskGetTickCount());
  uint32_t job = 1;
  uint32_t nextMsgId = 1;
  for (;;) {
    uint32_t release = tickToUs(wake);
    if (release >= runEndUs) vTaskSuspend(nullptr);
    markReleased(T_SENSOR, release);
    uint32_t start = micros();

    Message routine = { nextMsgId++, false, (uint32_t)micros() };
    markReleased(T_LINK, routine.eventUs);
    markReleased(T_GATE_ROUTINE, routine.eventUs);
    requireOK(xQueueSend(senderQueue, &routine, 0)==pdPASS);

    busyWork(msToIter(2.0));
    Message alert = { nextMsgId++, true, (uint32_t)micros() };
    markReleased(T_LINK, alert.eventUs);
    markReleased(T_GATE_URGENT, alert.eventUs);
    requireOK(xQueueSend(senderQueue, &alert, 0)==pdPASS);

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
    if (release >= runEndUs) vTaskSuspend(nullptr);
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

  uint32_t maxDelay[NUM_TASKS]={};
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

    if (startDelay>maxDelay[j.task]) maxDelay[j.task]=startDelay;
    // Show early preemption and every miss even in compact mode.
    if (FULL_CSV || i<7 || !met) Serial.printf("%s,%lu,%.3f,%.3f,%.3f,%.3f,%.3f,%.1f,%s\n",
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
    Serial.printf("%s: released %lu, completed %lu, max response %.3f ms, max start delay %.3f ms, misses %lu\n",
                  taskNames[t], (unsigned long)released[t], (unsigned long)logged[t],
                  maxResp[t] / 1000.0, maxDelay[t] / 1000.0,
                  (unsigned long)(misses[t] + (taskHasDeadline[t] ? unfinished : 0)));
  }
}

void launch(TaskFunction_t gate, TaskFunction_t link, TaskFunction_t track, TaskFunction_t monitor) {
  requireOK(xTaskCreate(gate,"Gate",4096,nullptr,4,&workers[0])==pdPASS);
  requireOK(xTaskCreate(link,"Link",4096,nullptr,3,&workers[1])==pdPASS);
  requireOK(xTaskCreate(track,"Track",4096,nullptr,2,&workers[2])==pdPASS);
  requireOK(xTaskCreate(monitor,"Monitor",4096,nullptr,1,&workers[3])==pdPASS);
}

void runTiming(bool stress) {
  sensorPeriodMs=stress ? 25 : 50;
  Serial.printf("\nPART 2 %s | sensor period %lu ms | sensor deadline 50 ms\n",
                stress?"STRESS":"NORMAL",(unsigned long)sensorPeriodMs);
  Serial.flush();
  jobCount=0;
  for (int i=0;i<NUM_TASKS;++i) released[i]=0;
  syncClocks();
  startTick=baseTick+pdMS_TO_TICKS(100);
  runEndUs=tickToUs(startTick)+RUN_MS*1000;
  launch(GateControlTask,CommLinkTask,TrackSensorTask,SystemMonitorTask);
  // Stop new releases at the window boundary. Keep processing queued jobs
  // through the last deadline before stopping the workers.
  vTaskDelay(pdMS_TO_TICKS(100+RUN_MS+200));
  stopWorkers();
  requireOK(jobCount<MAX_JOBS);
  printReport();
  Serial.flush();
  delay(50);
}

// ---- Small RAM log, printed later so Serial does not disturb timing ----
struct LogEntry { uint32_t us; const char *what; uint32_t id; };
const int LOG_SIZE = 200;
LogEntry logBuf[LOG_SIZE];
volatile int logCount = 0;


void logEvent(const char *what, uint32_t id) {
  portENTER_CRITICAL(&logMux);
  if (logCount < LOG_SIZE) {
    logBuf[logCount] = { (uint32_t)micros(), what, id };
    logCount++;
  }
  portEXIT_CRITICAL(&logMux);
}

void burstTrackSensorTask(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    epoch = micros();
    for (int i=0; i<work->count; ++i) {
      Event e = work->events[i];
      // Short scripted burst replaces the normal 50 ms sensor poll.
      while (uint32_t(micros()-epoch) < e.offsetUs) {}
      Message m = {};
      m.id = baseId+i+1;
      m.urgent = e.urgent;
      m.eventUs = micros();
      sent[i] = m;
      logEvent(m.urgent ? "URGENT sent" : "Routine sent", m.id);
      requireOK(xQueueSendToBack(senderQueue, &m, 0)==pdPASS);
    }
    xTaskNotifyGive(controller); // generation finished
  }
}

void burstCommLinkTask(void *) {
  Pending waiting;
  for (;;) {
    Message m;
    if (!waiting.count) {
      requireOK(xQueueReceive(senderQueue,&m,portMAX_DELAY)==pdPASS);
      waiting.items[waiting.count++] = m;
    }
    // On this single core the lower-priority producer cannot run during selection.
    while (waiting.count<6 && xQueueReceive(senderQueue,&m,0)==pdPASS)
      waiting.items[waiting.count++] = m;
    contention |= waiting.contested();
    m = waiting.take(urgentFirst);
    Timing &t=timing[m.id-baseId-1];
    t.selected = micros();
    logEvent("Link start", m.id);
    busyWork(msToIter(1.0)); // nominal link CPU work
    t.txStart = micros();
    vTaskDelay(pdMS_TO_TICKS(LINK_DELAY_MS)); // non-preemptive message service, CPU available
    t.txEnd = micros();
    requireOK(xQueueSendToBack(receiverQueue,&m,0)==pdPASS);
  }
}

void burstGateControlTask(void *) {
  Message m;
  for (;;) {
    requireOK(xQueueReceive(receiverQueue,&m,portMAX_DELAY)==pdPASS);
    Timing &t=timing[m.id-baseId-1];
    t.received = micros();
    logEvent("Gate start", m.id);
    busyWork(msToIter(2.0)); // same processing for either class
    if (m.urgent) digitalWrite(gatePin,HIGH);
    t.completed = micros();
    logEvent(m.urgent ? "Gate CLOSING" : "Gate status done", m.id);
    trace[delivered++] = m;
    if (delivered==work->count) xTaskNotifyGive(controller);
  }
}

void burstSystemMonitorTask(void *p) {
  const TickType_t period = pdMS_TO_TICKS(100);
  TickType_t wake = startTick;
  vTaskDelay(wake - xTaskGetTickCount());   // wait for first release
  uint32_t job = 1;
  for (;;) {
    logEvent("Monitor start", job);
    busyWork(msToIter(30.0));
    digitalWrite(LED_PIN, !digitalRead(LED_PIN));
    logEvent("Monitor finish", job++);
    vTaskDelayUntil(&wake, period);
  }
}

void reportRun() {
  Serial.printf("case=%s policy=%s contention=%d delivered=%d\n",
    work->name,urgentFirst?"URGENT_FIRST":"FIFO",contention,delivered);
  Serial.println("order,id,type,planned_us,event_us,select_us,tx_start_us,tx_end_us,receive_us,complete_us,response_us,deadline");
  int misses=0;
  bool seen[6]={};
  for (int i=0; i<delivered; ++i) {
    const Message &m=trace[i];
    int index=int(m.id-baseId)-1;
    requireOK(index>=0 && index<work->count && !seen[index]);
    seen[index]=true;
    const Timing &t=timing[index];
    bool late=missed(m,true,t.completed);
    misses+=late;
    Serial.printf("%d,%lu,%c,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%s\n",
      i+1,(unsigned long)m.id,m.urgent?'U':'R',(unsigned long)work->events[index].offsetUs,
      (unsigned long)(m.eventUs-epoch),(unsigned long)(t.selected-epoch),
      (unsigned long)(t.txStart-epoch),(unsigned long)(t.txEnd-epoch),
      (unsigned long)(t.received-epoch),(unsigned long)(t.completed-epoch),
      (unsigned long)(t.completed-m.eventUs),m.urgent?(late?"MISS":"MET"):"NA");
  }
  for (int i=0; i<work->count; ++i) if (!seen[i]) {
    misses+=missed(sent[i],false);
    Serial.printf("INCOMPLETE id=%lu event_us=%lu\n",(unsigned long)sent[i].id,(unsigned long)(sent[i].eventUs-epoch));
  }
  Serial.printf("urgent_misses=%d valid=%d\n\n",misses,contention && delivered==work->count);
  Serial.flush();
}

void runCommunication() {
  Serial.println("\nPART 3 | FIFO vs urgent-first | urgent deadline 50 ms");
  Serial.flush();
  controller=xTaskGetCurrentTaskHandle();
  startTick=xTaskGetTickCount()+pdMS_TO_TICKS(100);
  launch(burstGateControlTask,burstCommLinkTask,burstTrackSensorTask,burstSystemMonitorTask);
  sensor=workers[2];
  TickType_t release=startTick-pdMS_TO_TICKS(100);
  TickType_t interval=pdMS_TO_TICKS(102);
  for (const Workload &w : cases) {
    work=&w;
    for (int policy=0; policy<2; ++policy) {
      digitalWrite(gatePin,LOW);
      urgentFirst=policy;
      delivered=0;
      contention=false;
      vTaskDelayUntil(&release,interval);
      xTaskNotifyGive(sensor);
      requireOK(ulTaskNotifyTake(pdFALSE,pdMS_TO_TICKS(500))>0);
      bool done=ulTaskNotifyTake(pdFALSE,pdMS_TO_TICKS(500))>0;
      reportRun();
      requireOK(done);
      baseId+=w.count;
      // Align each burst 2 ms after a monitor release.
      interval = pdMS_TO_TICKS(300);
    }
  }
  stopWorkers();
  if (FULL_CSV) {
    for (int i=0; i<logCount; ++i)
      Serial.printf("%8.3f ms  %-17s #%lu\n",(logBuf[i].us-logBuf[0].us)/1000.0,
                    logBuf[i].what,(unsigned long)logBuf[i].id);
  }
  Serial.println("END PART 3");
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
  pinMode(gatePin,OUTPUT);
  controller=xTaskGetCurrentTaskHandle();
  senderQueue=xQueueCreate(10,sizeof(Message));
  receiverQueue=xQueueCreate(10,sizeof(Message));
  requireOK(senderQueue && receiverQueue);
  if (TEST_MODE==0 || TEST_MODE==1) runTiming(false);
  if (TEST_MODE==0 || TEST_MODE==2) runTiming(true);
  if (TEST_MODE==0 || TEST_MODE==3) runCommunication();
  Serial.println("END OF SELECTED TESTS");
}

void loop() { delay(1000); }