#include "wifi_fallback.h"
#include <cassert>
#include <iostream>
#include <limits>
using pebble_wifi::Fallback;
int main() {
  Fallback f;
  assert(f.start(0,0)==-1 && !f.active());
  assert(f.start(3,0)==0);
  assert(f.tick(false,true,3,999)==-1); // ignore stale failure at begin
  assert(f.tick(false,true,3,1000)==1);
  assert(f.tick(false,false,3,5999)==-1);
  assert(f.tick(false,false,3,6000)==2);
  assert(f.tick(false,false,3,11000)==-2);
  for (int i=0;i<100;++i) assert(f.tick(false,true,3,20000+i)==-1);
  assert(!f.active()); // exhausted does not keep retrying in idle
  assert(f.start(3,30000)==0); // new wake/hold restarts
  assert(f.tick(true,false,3,31000)==-1 && !f.active());
  assert(f.tick(true,false,3,90000)==-1); // never roam a working link
  assert(f.tick(false,true,3,90001)==0); // one pass on connection loss
  f.sleep();
  assert(f.tick(false,true,3,99999)==-1); // sleep cancels old pass
  uint32_t now=std::numeric_limits<uint32_t>::max()-100;
  assert(f.start(2,now)==0);
  assert(f.tick(false,false,2,static_cast<uint32_t>(now+5000))==1);
  assert(f.tick(true,false,2,static_cast<uint32_t>(now+5001))==-1);
  assert(f.start(16,0)==0);
  for(int i=1;i<16;++i) assert(f.tick(false,false,16,i*5000)==i);
  assert(f.tick(false,false,16,80000)==-2);
  // #151: association near the 5 s join deadline gets a 15 s DHCP grace window.
  assert(f.start(2,0)==0);
  assert(f.tick(false,false,2,4500,true)==-1);
  assert(f.tick(false,false,2,6000,true)==-1);
  assert(f.tick(false,false,2,19499,true)==-1);
  assert(f.tick(false,false,2,19500,true)==1); // grace expired without IP → next candidate
  // Succeeding with IP during DHCP grace stops the pass.
  assert(f.start(2,0)==0);
  assert(f.tick(false,false,2,4800,true)==-1);
  assert(f.tick(true,false,2,9000,true)==-1 && !f.active());
  // Losing association after 5 s falls back immediately.
  assert(f.start(2,0)==0);
  assert(f.tick(false,false,2,4500,true)==-1);
  assert(f.tick(false,false,2,6000,false)==1);
  std::cout << "Wi-Fi fallback: all candidates, early failure, DHCP grace, bounded passes, no roaming, loss, sleep, wrap passed\n";
}
