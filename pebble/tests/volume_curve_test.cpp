// Host test (fw 53/54): c++ -std=c++17 -fsanitize=address,undefined -Ipebble/include pebble/tests/volume_curve_test.cpp -o /tmp/vol && /tmp/vol
#include "volume_curve.h"
#include <cstdio>
#include <cassert>
int reg(int arg){ return arg==0?0:arg*256/100-1; }
int main(){
  int prev=-1;
  for(int v=0;v<=100;v++){
    int a=pebble_volume::codecVolumeArg(v), r=reg(a);
    assert(r<=203);            // never above +6 dB (old 80%)
    assert(r>=prev);           // monotonic
    prev=r;
    if(v%10==0||v==1||v==75) printf("vol %3d -> arg %2d reg %3d (%+.1f dB)  [old reg %3d (%+.1f dB)]\n",v,a,r,(r-191)/2.0, reg(v), v? (reg(v)-191)/2.0:-95.5);
  }
  assert(reg(pebble_volume::codecVolumeArg(100))==203);
  assert(pebble_volume::codecVolumeArg(0)==0);
  puts("ok");
}
