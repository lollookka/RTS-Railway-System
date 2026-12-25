#include <Arduino.h>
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

void TrackSensorTask(void *) {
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

void CommLinkTask(void *) {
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

void GateControlTask(void *) {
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

void SystemMonitorTask(void *p) {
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
  startTick=xTaskGetTickCount()+pdMS_TO_TICKS(100);
  requireOK(xTaskCreate(GateControlTask,"GateControlTask",4096,nullptr,4,nullptr)==pdPASS);
  requireOK(xTaskCreate(CommLinkTask,"CommLinkTask",4096,nullptr,3,nullptr)==pdPASS);
  requireOK(xTaskCreate(TrackSensorTask,"TrackSensorTask",4096,nullptr,2,&sensor)==pdPASS);
  requireOK(xTaskCreate(SystemMonitorTask,"SystemMonitorTask",4096,nullptr,1,nullptr)==pdPASS);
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
      if (!done) { Serial.println("TIMEOUT: reset before retry"); return; }
      baseId+=w.count;
      // Align each burst 2 ms after a monitor release.
      interval = pdMS_TO_TICKS(300);
    }
  }
  // Preserve the baseline event trace separately from the response table.
  int n=logCount;
  for (int i=0; i<n; ++i)
    Serial.printf("%8.3f ms  %-17s #%lu\n", (logBuf[i].us-logBuf[0].us)/1000.0,
                  logBuf[i].what, (unsigned long)logBuf[i].id);
  Serial.println("END PART 3");
}

void loop() { delay(1000); }
