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
struct Message {
  int id;
  bool urgent;
  uint32_t generated, selected, txStart, txEnd, received, completed;
};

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
inline bool missed(const Message &m, bool complete) {
  return m.urgent && (!complete || m.completed-m.generated > deadlineUs);
}

static_assert(configTICK_RATE_HZ == 1000, "Use ESP32 Arduino with a 1 ms tick");
constexpr int gatePin = 4; // HIGH commands simulated gate closure
QueueHandle_t senderQ, receiverQ;
TaskHandle_t controller, sensor;
const Workload *work;
bool urgentFirst, contention;
uint32_t epoch;
int baseId, delivered;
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
      m.generated = micros();
      sent[i] = m;
      requireOK(xQueueSendToBack(senderQ, &m, 0)==pdPASS);
    }
    xTaskNotifyGive(controller); // generation finished
  }
}

void CommLinkTask(void *) {
  Pending waiting;
  for (;;) {
    Message m;
    if (!waiting.count) {
      requireOK(xQueueReceive(senderQ,&m,portMAX_DELAY)==pdPASS);
      waiting.items[waiting.count++] = m;
    }
    // On this single core the lower-priority producer cannot run during selection.
    while (waiting.count<6 && xQueueReceive(senderQ,&m,0)==pdPASS)
      waiting.items[waiting.count++] = m;
    contention |= waiting.contested();
    m = waiting.take(urgentFirst);
    m.selected = micros();
    delayMicroseconds(1100); // nominal link CPU work
    m.txStart = micros();
    vTaskDelay(pdMS_TO_TICKS(10)); // non-preemptive message service, CPU available
    m.txEnd = micros();
    requireOK(xQueueSendToBack(receiverQ,&m,0)==pdPASS);
  }
}

void GateControlTask(void *) {
  Message m;
  for (;;) {
    requireOK(xQueueReceive(receiverQ,&m,portMAX_DELAY)==pdPASS);
    m.received = micros();
    delayMicroseconds(2100); // same processing for either class
    if (m.urgent) digitalWrite(gatePin,HIGH);
    m.completed = micros();
    trace[delivered++] = m;
    if (delivered==work->count) xTaskNotifyGive(controller);
  }
}

void SystemMonitorTask(void *) {
  TickType_t wake = xTaskGetTickCount();
  for (;;) {
    for (volatile int i=0; i<77250; ++i) {}
    vTaskDelayUntil(&wake,pdMS_TO_TICKS(100));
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
    int index=m.id-baseId-1;
    requireOK(index>=0 && index<work->count && !seen[index]);
    seen[index]=true;
    bool late=missed(m,true);
    misses+=late;
    Serial.printf("%d,%d,%c,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%s\n",
      i+1,m.id,m.urgent?'U':'R',(unsigned long)work->events[index].offsetUs,
      (unsigned long)(m.generated-epoch),(unsigned long)(m.selected-epoch),
      (unsigned long)(m.txStart-epoch),(unsigned long)(m.txEnd-epoch),
      (unsigned long)(m.received-epoch),(unsigned long)(m.completed-epoch),
      (unsigned long)(m.completed-m.generated),m.urgent?(late?"MISS":"MET"):"NA");
  }
  for (int i=0; i<work->count; ++i) if (!seen[i]) {
    misses+=missed(sent[i],false);
    Serial.printf("INCOMPLETE id=%d event_us=%lu\n",sent[i].id,(unsigned long)(sent[i].generated-epoch));
  }
  Serial.printf("urgent_misses=%d valid=%d\n\n",misses,contention && delivered==work->count);
  Serial.flush();
}

void setup() {
  Serial.begin(115200);
  delay(1000);
  pinMode(gatePin,OUTPUT);
  controller=xTaskGetCurrentTaskHandle();
  senderQ=xQueueCreate(6,sizeof(Message));
  receiverQ=xQueueCreate(6,sizeof(Message));
  requireOK(senderQ && receiverQ);
  requireOK(xTaskCreate(GateControlTask,"GateControlTask",4096,nullptr,4,nullptr)==pdPASS);
  requireOK(xTaskCreate(CommLinkTask,"CommLinkTask",4096,nullptr,3,nullptr)==pdPASS);
  requireOK(xTaskCreate(TrackSensorTask,"TrackSensorTask",4096,nullptr,2,&sensor)==pdPASS);
  requireOK(xTaskCreate(SystemMonitorTask,"SystemMonitorTask",3072,nullptr,1,nullptr)==pdPASS);
  for (const Workload &w : cases) {
    work=&w;
    for (int policy=0; policy<2; ++policy) {
      digitalWrite(gatePin,LOW);
      urgentFirst=policy;
      delivered=0;
      contention=false;
      xTaskNotifyGive(sensor);
      requireOK(ulTaskNotifyTake(pdFALSE,pdMS_TO_TICKS(500))>0);
      bool done=ulTaskNotifyTake(pdFALSE,pdMS_TO_TICKS(500))>0;
      reportRun();
      if (!done) { Serial.println("TIMEOUT: reset before retry"); return; }
      baseId+=w.count;
      delay(150);
    }
  }
  Serial.println("END PART 3");
}

void loop() { delay(1000); }
