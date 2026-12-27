#include "../Policy.h"
#include <cassert>
#include <cstdio>

int main() {
  for (const auto &w : cases) for (int policy=0; policy<2; ++policy) {
    Pending p;
    unsigned now=0;
    int next=0;
    printf("%s %s:",w.name,policy?"urgent-first":"FIFO");
    for (int i=0; i<w.count; ++i) {
      while (next<w.count && w.events[next].offsetUs<=now) {
        Message m={};
        m.id=next+1;
        m.urgent=w.events[next].urgent;
        m.eventUs=w.events[next++].offsetUs;
        p.items[p.count++]=m;
      }
      assert(p.count);
      if (i==1) assert(p.contested() && p.count==w.count-1);
      Message m=p.take(policy);
      unsigned expected=(!policy || !i)?i+1:(i==1?w.count:i);
      assert(m.id==expected);
      printf(" %u",m.id);
      now+=11100;
      unsigned completed=now+2100;
      assert(missed(m,true,completed)==(m.urgent && !policy && w.count==6));
    }
    puts("");
  }
  Pending p;
  for(int i=1;i<=4;i++) {
    Message m={};
    m.id=i;
    m.urgent=i%2==0;
    p.items[p.count++]=m;
  }
  unsigned order[]={2,4,1,3};
  for(unsigned id:order) assert(p.take(true).id==id);
  Message m={};
  m.urgent=true;
  m.eventUs=100;
  unsigned completed=50100;
  assert(!missed(m,true,completed) && missed(m,false));
  ++completed;
  assert(missed(m,true,completed));
  m.urgent=false;
  assert(!missed(m,false));
}
