#pragma once
#include "ui_draw.h"

// Approved Ignition renderer, shared by firmware cold startup and gallery.
// `ready` is a rendering input, never a timer-derived readiness decision.
// Firmware42 uses false during setup, then returns to its existing idle screen.
namespace pebble_startup {
namespace ui = pebble_ui;
inline int ease(uint32_t ms) {
  const int t=static_cast<int>(ms>1200?1200:ms)*1024/1200;
  return t*t*(3072-2*t)/(1024*1024);
}
template<class Canvas> void glow(Canvas &c,int x,int y,int radius,uint16_t color) {
  for(int r=radius+20;r>=radius;r-=4) {
    const int a=radius+20-r;
    ui::disc(c,x,y,r,ui::rgb(3+a/3,8+a,14+a));
  }
  ui::disc(c,x,y,radius,color);
}
// A: light gathers into a core, then settles into slow orbital movement.
template<class Canvas> void ignition(Canvas &c,uint32_t ms,bool ready,float scale=1,float reveal=1,int phaseOverride=-1) {
  c.fillScreen(ui::black);
  const int arrival=ease(ms),phase=phaseOverride<0?int((ms/28)%192):phaseOverride;
  for(int i=0;i<16;++i) {
    const int angle=i*12+phase/3;
    const int r=30+(1024-arrival)*(62+(i%3)*10)/1024;
    const int x=233+int(ui::sine(angle+48)*r*scale/1024),y=233+int(ui::sine(angle)*r*scale/1024);
    ui::disc(c,x,y,arrival<950?4:2,ui::fade(ui::orbitColor(i*12,phase),reveal));
  }
  if(arrival>300) for(int i=0;i<192;++i) {
    const int r=58+arrival/24;
    const int x=ui::sine(i+48)*r/1024,y=ui::sine(i)*r/1800;
    const int co=ui::sine(phase+48),si=ui::sine(phase);
    ui::rect(c,233+int((x*co-y*si)*scale/1024),233+int((x*si+y*co)*scale/1024),2,2,ui::fade(ui::rgb(35,74,101),reveal));
  }
  const int r=6+int(arrival*22*reveal/1024)+(ready?ui::sine(phase)/512:0);
  glow(c,233,233,r,ui::accent);
  ui::disc(c,233-int(4*reveal),233-int(4*reveal),4+int(arrival*10*reveal/1024),ui::ink);
  ui::center(c,ready?"Hold to talk":"Starting up",372,ui::label,ui::fade(ui::muted,reveal));
}
} // namespace pebble_startup
