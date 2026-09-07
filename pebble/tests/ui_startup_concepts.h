#pragma once
#include "ui_draw.h"
#include "ui_startup.h"

// Halo/Constellation are host-only; Ignition uses the shared firmware renderer.
// `ready` models actual
// device readiness; elapsed animation time must never decide readiness or add
// a minimum boot duration. Gallery playback uses an illustrative transition.
namespace startup_concepts {
namespace ui = pebble_ui;
using pebble_startup::ease;
using pebble_startup::ignition;
template<class Canvas> void line(Canvas &c,int x0,int y0,int x1,int y1,uint16_t color) {
  const int dx=x1-x0,dy=y1-y0;
  const int count=(std::abs(dx)>std::abs(dy)?std::abs(dx):std::abs(dy))/2+1;
  for(int i=0;i<=count;++i) ui::rect(c,x0+dx*i/count,y0+dy*i/count,2,2,color);
}
template<class Canvas> void caption(Canvas &c,bool ready) {
  ui::center(c,"pebble",320,ui::title);
  ui::center(c,ready?"Hold to talk":"Starting up",366,ui::label,ui::muted);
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
