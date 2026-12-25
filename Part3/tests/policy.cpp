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
        m.generated=w.events[next++].offsetUs;
        p.items[p.count++]=m;
      }
      assert(p.count);
      if (i==1) assert(p.contested() && p.count==w.count-1);
      Message m=p.take(policy);
      int expected=(!policy || !i)?i+1:(i==1?w.count:i);
      assert(m.id==expected);
      printf(" %d",m.id);
      now+=11100;
      m.completed=now+2100;
      assert(missed(m,true)==(m.urgent && !policy && w.count==6));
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
  int order[]={2,4,1,3};
  for(int id:order) assert(p.take(true).id==id);
  Message m={};
  m.urgent=true;
  m.generated=100;
  m.completed=50100;
  assert(!missed(m,true) && missed(m,false));
  ++m.completed;
  assert(missed(m,true));
  m.urgent=false;
  assert(!missed(m,false));
}
