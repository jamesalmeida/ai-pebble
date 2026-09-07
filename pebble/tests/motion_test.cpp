#include <cassert>
#include <cmath>
#include <iostream>
#include "ui_motion.h"
using namespace pebble_motion;
void run(Motion &m,int ms,bool rotate=true) { for(int t=0;t<ms;t+=10)m.advance(10,rotate); }
int main() {
  for(auto from:{State::Idle,State::Listening,State::Thinking,State::Talking})
    for(auto to:{State::Idle,State::Listening,State::Thinking,State::Talking}) {
      Motion m; m.settle(from); run(m,100);
      const auto before=m; m.request(to);
      assert(m.phase==before.phase && m.angularSpeed==before.angularSpeed && m.activity==before.activity);
      for(int i=0;i<300;++i) {
        m.advance(10); assert(m.scale==1); assert(m.phase>=0 && m.phase<192);
        assert(m.activity>=0 && m.activity<=1);
      }
      assert(std::abs(m.angularSpeed-speed(to))<0.001f);
      assert(std::abs(m.activity-(active(to)?1:0))<0.001f);
    }
  Motion m; m.settle(State::Startup); run(m,10000);
  assert(m.state==State::Startup); // elapsed time must NEVER invent readiness
  m.request(State::Idle); bool swapped=false;
  while(m.state==State::Startup) {m.advance(10);assert(m.scale>0 && m.scale<=1);}
  assert(m.scale<0.15f); swapped=true;
  m.request(State::Listening); run(m,2000);
  assert(swapped && m.state==State::Listening && m.scale==1);
  run(m,100);const auto before=m;
  m.request(State::Thinking);m.request(State::Idle);m.request(State::Talking);
  assert(m.phase==before.phase && m.activity==before.activity && m.angularSpeed==before.angularSpeed);
  const auto frozen=m.phase; run(m,2000,false);
  assert(m.phase==frozen && m.activity>0.999f && m.state==State::Talking);
  const float time=m.seconds;m.advance(0xffffffffu);
  assert(m.seconds-time<0.13f && std::isfinite(m.phase));
  std::cout<<"Motion: phase/activity continuity, all state pairs, real readiness, interruption and frozen Talking orbit passed\n";
}
