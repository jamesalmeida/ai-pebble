#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

// Pure visual state, owned only by the orb task. No timers/tasks/I/O of its own.
namespace pebble_motion {
enum class State { Idle, Listening, Thinking, Talking, Startup };
inline bool active(State s) { return s==State::Listening || s==State::Talking; }
inline float speed(State s) {
  return s==State::Thinking ? 1.65f : active(s) ? 0.42f : s==State::Startup ? 0.9f : 0.65f;
}
struct Motion {
  State state=State::Idle, target=State::Idle;
  float phase=0, angularSpeed=0.65f, activity=0, seconds=0, age=0;
  float scale=1, velocity=0, labels[5]={1,0,0,0,0};
  enum class Stage { Rest, Contract, Expand } stage=Stage::Rest;
  void settle(State s) {
    state=target=s; angularSpeed=speed(s); activity=active(s)?1:0;
    scale=1; velocity=0; stage=Stage::Rest; age=0;
    for(int i=0;i<5;++i) labels[i]=i==int(s)?1:0;
  }
  void request(State s) {
    if(s==target) return;
    target=s;
    if(state==State::Startup && s!=State::Startup) stage=Stage::Contract;
    else { state=s; age=0; }
  }
  void advance(uint32_t elapsedMs, bool rotate=true) {
    // Clamp long pauses, including sleep and clock wrap. No catch-up workload.
    float left=std::min<uint32_t>(elapsedMs,125)/1000.0f;
    while(left>0) {
      const float dt=std::min(left,0.008f); left-=dt; seconds+=dt; age+=dt;
      const float blend=dt/(0.167f+dt);
      angularSpeed+=(speed(state)-angularSpeed)*blend;
      activity+=((active(state)?1.0f:0.0f)-activity)*blend;
      for(int i=0;i<5;++i) labels[i]+=((i==int(state)?1.0f:0.0f)-labels[i])*blend;
      if(rotate) phase=std::fmod(phase+angularSpeed*dt*30.557749f,192.0f);
      if(stage!=Stage::Rest) {
        const float goal=stage==Stage::Contract?0.06f:1.0f;
        velocity+=((goal-scale)*484.0f-44.0f*velocity)*dt;
        scale+=velocity*dt;
        if(stage==Stage::Contract && scale<=0.12f) {
          state=target; age=0; stage=Stage::Expand;
          for(int i=0;i<5;++i) labels[i]=i==int(state)?1:0;
        } else if(stage==Stage::Expand && std::abs(1-scale)<0.002f && std::abs(velocity)<0.03f) {
          scale=1; velocity=0; stage=Stage::Rest;
        }
      }
    }
    // Bound visual clocks so float precision remains stable after long uptime.
    if(seconds>1920) seconds-=1920;
    age=std::min(age,60.0f);
  }
  float reveal() const {
    const float t=std::max(0.0f,std::min(1.0f,(scale-0.15f)/0.7f));
    return t*t*(3-2*t);
  }
};
} // namespace pebble_motion
