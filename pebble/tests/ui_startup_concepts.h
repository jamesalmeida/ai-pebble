#pragma once
#include "ui_draw.h"

// Host/gallery concepts only. Not included by firmware. `ready` models actual
// device readiness; elapsed animation time must never decide readiness or add
// a minimum boot duration. Gallery playback uses an illustrative transition.
namespace startup_concepts {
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
template<class Canvas> void line(Canvas &c,int x0,int y0,int x1,int y1,uint16_t color) {
  const int dx=x1-x0,dy=y1-y0;
  const int count=(std::abs(dx)>std::abs(dy)?std::abs(dx):std::abs(dy))/2+1;
  for(int i=0;i<=count;++i) ui::rect(c,x0+dx*i/count,y0+dy*i/count,2,2,color);
}
template<class Canvas> void caption(Canvas &c,bool ready) {
  ui::center(c,"pebble",320,ui::title);
  ui::center(c,ready?"Hold to talk":"Starting up",366,ui::label,ui::muted);
}
// A: light gathers into a core, then settles into slow orbital movement.
template<class Canvas> void ignition(Canvas &c,uint32_t ms,bool ready) {
  c.fillScreen(ui::black);
  const int arrival=ease(ms),phase=(ms/28)%192;
  for(int i=0;i<16;++i) {
    const int angle=i*12+phase/3;
    const int r=30+(1024-arrival)*(62+(i%3)*10)/1024;
    const int x=232+ui::sine(angle+48)*r/1024,y=206+ui::sine(angle)*r/1024;
    ui::disc(c,x,y,arrival<950?4:2,ui::orbitColor(i*12,phase));
  }
  if(arrival>300) for(int i=0;i<192;++i) {
    const int r=58+arrival/24;
    const int x=ui::sine(i+48)*r/1024,y=ui::sine(i)*r/1800;
    const int co=ui::sine(phase+48),si=ui::sine(phase);
    ui::rect(c,232+(x*co-y*si)/1024,206+(x*si+y*co)/1024,2,2,ui::rgb(35,74,101));
  }
  const int r=4+arrival*24/1024+(ready?ui::sine(phase)/512:0);
  glow(c,232,206,r,ui::accent);
  ui::disc(c,226,200,8+arrival/160,ui::ink);
  ui::center(c,ready?"Hold to talk":"Starting up",352,ui::label,ui::muted);
}
// B: a single ring assembles around the wordmark. No fake percent/progress bar.
template<class Canvas> void halo(Canvas &c,uint32_t ms,bool ready) {
  c.fillScreen(ui::black);
  const int phase=(ms/32)%192,arc=24+ease(ms)*168/1024;
  const int r=94+(ready?ui::sine(phase)/400:0);
  for(int pass=0;pass<2;++pass) for(int i=0;i<arc;++i) {
    const int angle=i-48;
    const int x=232+ui::sine(angle+48)*r/1024,y=208+ui::sine(angle)*r/1024;
    const int size=pass?4:10;
    ui::rect(c,x-size/2,y-size/2,size,size,pass?ui::orbitColor(i,phase):ui::rgb(8,25,36));
  }
  ui::center(c,ready?"Ready":"pebble",182,ui::title);
  ui::center(c,ready?"Hold to talk":"Starting up",352,ui::label,ui::muted);
}
// C: a sparse network lights from the center outward, then gently shimmers.
template<class Canvas> void constellation(Canvas &c,uint32_t ms,bool ready) {
  c.fillScreen(ui::black);
  const int x[]={232,174,278,320,278,188,144};
  const int y[]={208,148,126,210,280,292,220};
  const int links[][2]={{0,1},{0,2},{0,3},{0,4},{0,5},{0,6},{1,2},{2,3},{3,4},{4,5},{5,6},{6,1}};
  const int progress=ease(ms),phase=(ms/36)%192;
  for(int i=0;i<12;++i) {
    const int amount=std::max(0,std::min(1024,progress*2-i*72));
    const int a=links[i][0],b=links[i][1];
    line(c,x[a],y[a],x[a]+(x[b]-x[a])*amount/1024,y[a]+(y[b]-y[a])*amount/1024,ui::rgb(24,53,71));
  }
  for(int i=0;i<7;++i) {
    if(i && progress<i*90) continue;
    const int r=i?4+(ui::sine(phase+i*26)>700?2:0):10;
    ui::disc(c,x[i],y[i],r+6,ui::rgb(7,24,34));
    ui::disc(c,x[i],y[i],r,ui::orbitColor(i*24,phase));
    if(!i) ui::disc(c,x[i],y[i],4,ui::ink);
  }
  caption(c,ready);
}
} // namespace startup_concepts
