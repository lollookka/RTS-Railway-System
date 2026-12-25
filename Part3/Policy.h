#pragma once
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
